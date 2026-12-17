# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Verify the packed parameter fixtures against fresh H8 firmware captures.

Each fixture preset is matched to its firmware preset record by payload, then
the real init/load routines run in the H8 simulator with the DSP behind the
write port. The recorded write log is compared with the fixture's own hashes
and replayed through `r4k_check --diagnostic`, so no expectation is generated
from the native translation. The recorder supplies the `caller` CSV column
(`--writes-pc`) and the VSS4 tap order (`--snapshot-taps`).
"""

import argparse
import os
import re
import struct
import subprocess
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import NamedTuple

from build_workspace import preset_rows
from extract_wiz import ROOT, WIZ_PATH

FIXTURES = ROOT / "tests" / "fixtures"
FIRMWARE = ROOT / "reverse_engineering" / "firmware"
PAYLOAD_OFFSET = 0x20
RATE_LABELS = {44100: "44.1", 48000: "48", 88200: "88.2", 96000: "96"}


class Packed(NamedTuple):
    magic: bytes
    diagnostic: str
    effect: str
    name_bytes: int
    payload_bytes: int
    case_bytes: int
    presets: int
    rates: tuple[int, ...]


VSS3 = Packed(b"R4K3M001", "vss3_params", "vss3", 24, 104, 16, 43, tuple(RATE_LABELS))

PACKED = {
    "dvr2-params.bin": Packed(
        b"R4KDM001", "dvr2_params", "dvr2", 0, 70, 16, 14, (44100, 48000, 88200, 96000)
    ),
    "vss4-params.bin": Packed(
        b"R4K4M001", "vss4_params", "vss4", 24, 66, 52, 44, (44100, 48000, 88200, 96000)
    ),
    "vss4-long-params.bin": Packed(
        b"R4K4L001", "vss4_long_params", "vss4", 24, 66, 28, 44, (48000, 96000)
    ),
    "vss3-params.bin": VSS3,
}


class Write(NamedTuple):
    space: int
    address: int
    word: int
    pc: int


class Case(NamedTuple):
    fixture: str
    index: int
    hz: int
    offset: int
    name: str
    payload: bytes
    record: bytes


def fnv(data: bytes) -> int:
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def hash_words(words: list[int]) -> int:
    return fnv(b"".join(word.to_bytes(4, "big") for word in words))


def hex24(field: str) -> int:
    if len(field) != 6 or not all(c in "0123456789abcdefABCDEF" for c in field):
        msg = f"expected six hex digits: {field!r}"
        raise ValueError(msg)
    return int(field, 16)


def read_writes(path: Path, *, need_pc: bool) -> list[Write]:
    lines = path.read_text(encoding="ascii").splitlines(keepends=True)
    if not lines:
        msg = f"{path}: empty write log"
        raise ValueError(msg)
    four = lines[0] == "space,address,word,caller\n"
    if lines[0] not in ("space,address,word\n", "space,address,word,caller\n"):
        msg = f"{path}: not a write log"
        raise ValueError(msg)
    if need_pc and not four:
        msg = f"{path}: the write log holds no caller column"
        raise ValueError(msg)
    width = 23 if four else 16
    rows = []
    for number, line in enumerate(lines[1:], start=2):
        if len(line) != width or not line.endswith("\n"):
            msg = f"{path}: malformed write at line {number}"
            raise ValueError(msg)
        space = line[0]
        if space not in "012" or line[1] != "," or line[8] != ",":
            msg = f"{path}: malformed write at line {number}"
            raise ValueError(msg)
        address = hex24(line[2:8])
        word = hex24(line[9:15])
        if address >= (0x1000 if space == "2" else 0x200000):
            msg = f"{path}: write address out of range at line {number}"
            raise ValueError(msg)
        pc = hex24(line[16:22]) if four else 0
        rows.append(Write(int(space), address, word, pc))
    if not rows:
        msg = f"{path}: holds no writes"
        raise ValueError(msg)
    return rows


def contiguous_groups(rows: list[Write]) -> dict[int, list[int]]:
    groups: dict[int, list[int]] = {}
    previous = None
    base = 0
    for index, row in enumerate(rows):
        key = row.address - index
        if key != previous:
            base = row.address
            if base in groups:
                msg = f"two write groups start at {base:04x}"
                raise ValueError(msg)
            groups[base] = []
            previous = key
        groups[base].append(row.word)
    return groups


def name_matches(fixture: bytes, firmware: str) -> bool:
    raw = firmware.encode("latin-1")[: len(fixture)]
    return fixture in (raw, raw.replace(b" ", b"_").replace(b"/", b"_"))


def resolve(name: bytes, payload: bytes, effect: str, records, wiz: bytes) -> int:
    matches = [
        (offset, firmware)
        for firmware, algorithm, offset in records
        if algorithm == effect
        and wiz[offset + PAYLOAD_OFFSET : offset + PAYLOAD_OFFSET + len(payload)]
        == payload
    ]
    if name:
        matches = [
            (offset, firmware)
            for offset, firmware in matches
            if name_matches(name, firmware)
        ]
    if len(matches) != 1:
        msg = f"payload {payload.hex()} matches {len(matches)} {effect} presets"
        raise ValueError(msg)
    return matches[0][0]


def load(fixture: Path, spec: Packed, records, wiz: bytes) -> list[Case]:
    data = fixture.read_bytes()
    if len(data) < 16:
        msg = f"{fixture}: too short to hold a fixture header"
        raise ValueError(msg)
    presets, cases = struct.unpack_from(">2I", data, 8)
    record_bytes = spec.name_bytes + spec.payload_bytes
    expected = 16 + presets * record_bytes + cases * spec.case_bytes
    if data[:8] != spec.magic or presets != spec.presets or len(data) != expected:
        msg = (
            f"{fixture}: {presets} presets, {cases} cases, {len(data)} bytes; "
            f"expected {spec.presets} presets and {expected} bytes"
        )
        raise ValueError(msg)
    if cases != presets * len(spec.rates):
        msg = f"{fixture}: {cases} cases, expected {presets * len(spec.rates)}"
        raise ValueError(msg)
    starts = []
    for index in range(presets):
        record = data[16 + index * record_bytes : 16 + (index + 1) * record_bytes]
        name = record[: spec.name_bytes].rstrip(b"\0")
        payload = record[spec.name_bytes :]
        starts.append(
            (name, payload, resolve(name, payload, spec.effect, records, wiz))
        )
    base = 16 + presets * record_bytes
    seen = set()
    result = []
    for index in range(cases):
        record = data[
            base + index * spec.case_bytes : base + (index + 1) * spec.case_bytes
        ]
        preset, hz = struct.unpack_from(">2I", record, 0)
        if preset >= presets or hz not in spec.rates or (preset, hz) in seen:
            msg = f"{fixture}: case {index} replays preset {preset} at {hz} Hz"
            raise ValueError(msg)
        seen.add((preset, hz))
        name, payload, offset = starts[preset]
        result.append(
            Case(
                fixture.name, index, hz, offset, name.decode("latin-1"), payload, record
            )
        )
    if len(result) != presets * len(spec.rates):
        msg = f"{fixture}: {len(result)} cases do not cover every preset and rate"
        raise ValueError(msg)
    return result


def run(args: list[str], *, capture: bool = False) -> str:
    result = subprocess.run(
        args,
        stdout=subprocess.PIPE if capture else subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        timeout=120,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or f"exit status {result.returncode}"
        msg = f"{Path(args[0]).name}: {detail}"
        raise subprocess.SubprocessError(msg)
    return result.stdout


SUMMARY = re.compile(
    r"(?P<count>\d+) (?:words checked|writes), (?P<failures>\d+) (?:mismatches|failures)"
)


def replay(checker: Path, spec: Packed, case: Case, writes: Path) -> str:
    output = run(
        [
            str(checker),
            "--diagnostic",
            spec.diagnostic,
            str(writes),
            case.payload.hex(),
            str(case.hz),
        ],
        capture=True,
    )
    match = SUMMARY.search(output)
    if match is None or int(match["failures"]) != 0 or int(match["count"]) == 0:
        msg = f"native replay reported {output.strip()!r}"
        raise ValueError(msg)
    return output


def vss4_fields(
    hz: int, rows: list[Write], taps: Path
) -> tuple[int, int, int, int, int]:
    count = 60 if hz > 48000 else 120
    table = taps.read_bytes()
    if len(table) != 240:
        msg = f"{len(table)} tap bytes, expected 240"
        raise ValueError(msg)
    order = fnv(table[: count * 2 : 2])
    groups = contiguous_groups(
        [row for row in rows if row.space == 2 and row.pc == 0x02C3CE]
    )
    tails = (0x7BA, 0x892) if hz > 48000 else (0x7BE, 0x90C)
    if len(groups) != 4 or not all(address in groups for address in tails):
        msg = "expected two generated program copies and both VSS-4 tails"
        raise ValueError(msg)
    tail_a, tail_b = (hash_words(groups.pop(address)) for address in tails)
    programs = {hash_words(words) for words in groups.values()}
    if len(programs) != 1:
        msg = "generated VSS-4 program copies differ"
        raise ValueError(msg)
    return count, order, programs.pop(), tail_a, tail_b


def vss4_long_fields(rows: list[Write]) -> tuple[int, int, int, int]:
    selected = [
        row for row in rows if row.space in (1, 2) and 0x2856A <= row.pc <= 0x28970
    ]
    if not selected:
        msg = "capture contains no VSS-4 long-bank writes"
        raise ValueError(msg)
    final = {(row.space << 24) | row.address: row.word for row in selected}
    memory = fnv(
        b"".join(struct.pack(">2I", key, word) for key, word in sorted(final.items()))
    )
    sequence = fnv(
        b"".join(
            struct.pack(">2I", (row.space << 24) | row.address, row.word)
            for row in selected
        )
    )
    return memory, sequence, len(final), len(selected)


def vss3_hash(rows: list[Write]) -> int:
    # The setup test excludes the host mixer and system trims. Stage writes
    # count in order, but the boot clear of the stage destination does not.
    mix = set(range(0x490, 0x496)) | set(range(0x498, 0x49D)) | {0x4C8}
    staging = [
        row
        for row in rows
        if row.space == 0 and 0x5B <= row.address <= 0x60 and row.pc != 0x037A50
    ]
    final = {
        (row.space, row.address): row.word
        for row in rows
        if row.space != 1 or row.address not in mix
    }
    ordered = [(row.space, row.address, row.word) for row in staging]
    ordered.extend(
        (space, address, word) for (space, address), word in sorted(final.items())
    )
    return fnv(
        b"".join(
            bytes([space]) + address.to_bytes(3, "big") + word.to_bytes(3, "big")
            for space, address, word in ordered
        )
    )


def record_packed(
    path: Path,
    spec: Packed,
    args: argparse.Namespace,
    data: bytes,
    records,
    recorder: Path,
    checker: Path,
) -> None:
    presets = [
        (
            name,
            offset,
            data[
                offset + PAYLOAD_OFFSET : offset + PAYLOAD_OFFSET + spec.payload_bytes
            ],
        )
        for name, effect, offset in records
        if effect == spec.effect
    ]
    if len(presets) != spec.presets:
        msg = f"{len(presets)} {spec.effect} presets, expected {spec.presets}"
        raise ValueError(msg)
    matrix = [
        Case(path.name, index, hz, offset, name, payload, struct.pack(">2I", index, hz))
        for index, (name, offset, payload) in enumerate(presets)
        for hz in spec.rates
    ]
    header = spec.magic + struct.pack(">2I", len(presets), len(matrix))
    payloads = b"".join(
        name.encode("latin-1")[: spec.name_bytes].ljust(spec.name_bytes, b"\x00")
        + payload
        for name, _, payload in presets
    )
    with TemporaryDirectory() as directory, ThreadPoolExecutor(args.jobs) as workers:
        results = workers.map(
            lambda case: capture_record(
                case, spec, args.wiz, args.firmware, recorder, checker, Path(directory)
            ),
            matrix,
        )
        cases = b"".join(results)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(header + payloads + cases)
    print(f"{path}: {len(matrix)} H8 setup cases")


def replay_saved(checker: Path, spec: Packed, fixtures: Path) -> None:
    result = subprocess.run(
        [str(checker), "--diagnostic", spec.diagnostic],
        capture_output=True,
        text=True,
        timeout=120,
        env=os.environ | {"FIXTURES": str(fixtures)},
        check=False,
    )
    if result.returncode != 0:
        detail = (
            result.stderr.strip()
            or result.stdout.strip()
            or f"exit status {result.returncode}"
        )
        msg = f"saved fixture replay: {detail}"
        raise subprocess.SubprocessError(msg)


def capture_record(
    case: Case,
    spec: Packed,
    wiz: Path,
    firmware: Path,
    recorder: Path,
    checker: Path,
    out: Path,
) -> bytes:
    image = (
        f"vss4_{48 if case.hz <= 48000 else 96}k"
        if spec.effect == "vss4"
        else spec.effect
    )
    writes = out / f"{spec.diagnostic}-{case.offset:06x}-{case.hz}.csv"
    command = [
        str(recorder),
        str(wiz),
        str(firmware / f"dsp_{image}.be24.bin"),
        f"0x{case.offset:06x}",
        RATE_LABELS[case.hz],
        str(writes),
        "--writes-pc",
    ]
    taps = writes.with_suffix(".taps")
    if spec.diagnostic == "vss4_params":
        command += ["--snapshot-taps", str(taps)]
    run(command)
    rows = read_writes(writes, need_pc=True)
    prefix = case.record[:8]
    if spec == VSS3:
        return prefix + struct.pack(">Q", vss3_hash(rows))
    output = replay(checker, spec, case, writes)
    if spec.diagnostic == "vss4_long_params":
        return prefix + struct.pack(">2Q2H", *vss4_long_fields(rows))
    match = re.search(r"^reference ([0-9a-f]{16}), (\d+) words$", output, re.MULTILINE)
    if match is None or int(match[2]) == 0:
        msg = f"{spec.diagnostic}: missing reference hash in diagnostic output"
        raise ValueError(msg)
    digest = int(match[1], 16)
    if spec.diagnostic == "vss4_params":
        return prefix + struct.pack(
            ">H5QH", *vss4_fields(case.hz, rows, taps), digest, int(match[2])
        )
    return prefix + struct.pack(">Q", digest)


def verify(
    case: Case,
    spec: Packed,
    wiz: Path,
    firmware: Path,
    recorder: Path,
    checker: Path,
    out: Path,
) -> str:
    try:
        actual = capture_record(case, spec, wiz, firmware, recorder, checker, out)
        if actual != case.record:
            return f"record {actual[8:].hex()}, expected {case.record[8:].hex()}"
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        return str(error)
    return ""


def describe(case: Case) -> str:
    return f"case {case.index} {case.name or case.payload.hex()[:8]} {case.hz} Hz"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--fixtures", type=Path, default=FIXTURES)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--out", type=Path, help="keep the fresh captures here")
    parser.add_argument(
        "--record",
        action="append",
        choices=PACKED,
        help="regenerate a coefficient fixture under --out",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build = args.build.resolve()
    recorder, checker = build / "r4k_record", build / "r4k_check"
    only_vss3 = args.record == ["vss3-params.bin"]
    for program in (recorder,) if only_vss3 else (recorder, checker):
        if not program.is_file():
            parser.error(f"missing executable: {program}")
    wiz = args.wiz.resolve()
    firmware = args.firmware.resolve()
    fixtures = args.fixtures.resolve()
    if not firmware.is_dir():
        parser.error(f"missing firmware directory: {firmware}")
    try:
        data = wiz.read_bytes()
        records = [
            (name, algorithm, int(offset, 16))
            for _, _, name, algorithm, offset in preset_rows(data)
        ]
        if args.record:
            for name in args.record:
                record_packed(
                    (args.out or build) / name,
                    PACKED[name],
                    args,
                    data,
                    records,
                    recorder,
                    checker,
                )
            return
        for spec in PACKED.values():
            replay_saved(checker, spec, fixtures)
        cases = []
        for name, spec in PACKED.items():
            cases += load(fixtures / name, spec, records, data)
        failed = 0
        passed: Counter[str] = Counter()
        with TemporaryDirectory() as directory:
            out = args.out or Path(directory)
            out.mkdir(parents=True, exist_ok=True)
            with ThreadPoolExecutor(args.jobs) as workers:
                results = workers.map(
                    lambda case: verify(
                        case,
                        PACKED[case.fixture],
                        wiz,
                        firmware,
                        recorder,
                        checker,
                        out,
                    ),
                    cases,
                )
                for case, error in zip(cases, results, strict=True):
                    if error:
                        print(f"{case.fixture} {describe(case)}: {error}", flush=True)
                        failed += 1
                    else:
                        passed[PACKED[case.fixture].diagnostic] += 1
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    for diagnostic, count in sorted(passed.items()):
        print(f"{diagnostic}: {count} cases verified")
    if failed:
        parser.exit(1, f"{failed} of {len(cases)} parameter cases failed\n")


if __name__ == "__main__":
    main()
