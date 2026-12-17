# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Record and verify the Ambiator setup's write map.

Every factory preset of the Ambiator is recorded at the four rates, plus four
knob sets that reach what the presets leave at their defaults (a live dry and
wet level, the position ends, Diffusion off and the metal lengths, and material
row 4). `r4k_record --writes-pc` runs the real init, bind, load and mute
routines with the xemu DSP behind the write port, so the CSV is the transport
the host emitted.

The fixture keeps what survives: the last word of every address, which is the
state the kernel starts from. The six words the system trim path stages for
every effect are dropped by caller, and this script fails if a row it drops is
any other word:

  H8:0x04dde8, 0x04de14, 0x04de40, 0x04df2c, 0x04df58, 0x04df84
  stage Y:0x05c8 and the effect's gain-bank trims at Y:0x0598..0x059c

`test_ambiator_params` replays the fixture offline, and it also takes one fresh
capture as `writes.csv payload.hex hz dry`, which is what this script runs for
each case.
"""

import argparse
import os
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import NamedTuple

from build_workspace import preset_rows
from extract_wiz import ROOT, WIZ_PATH

FIXTURES = ROOT / "tests" / "fixtures"
FIRMWARE = ROOT / "reverse_engineering" / "firmware"
FIXTURE = "ambiator-params.bin"
MAGIC = b"R4KAM001"
IMAGE = "dsp_ambiator.be24.bin"
BOX = 0x0562D4
PAYLOAD_OFFSET = 0x20
WORDS = 9
RATE_LABELS = {44100: "44.1", 48000: "48", 88200: "88.2", 96000: "96"}
RATES = (44100, 48000, 88200, 96000)
RECORD_BYTES = 2 * WORDS + 1
CASE_BYTES = 4 + 4 + 8

# The trim path of every effect: H8:0x4dbe2 calculates the mixer trims and
# H8:0x4dd72 applies them. Their writes are not the Ambiator setup's.
SYSTEM_TRIM_CALLERS = frozenset(
    {0x04DDE8, 0x04DE14, 0x04DE40, 0x04DF2C, 0x04DF58, 0x04DF84}
)
SYSTEM_TRIM_WORDS = frozenset(
    {(1, 0x5C8), (1, 0x598), (1, 0x599), (1, 0x59A), (1, 0x59B), (1, 0x59C)}
)

# Descriptor entry 9: bind 0x45c4c, init 0x45d18, load 0x45fcc, the design,
# level and resampler helpers, and mute. A row from outside them is a job write
# the setup map does not model, so it is refused rather than dropped.
AMBIATOR_ROUTINE_FIRST = 0x45C4C
AMBIATOR_ROUTINE_LAST = 0x48700

# Knob sets the factory presets do not reach. All but the last start from the
# Box 80x80 payload and turn the System Kill Dry switch off, so the level code
# stages the dry pan pair too.
SYNTHETIC = (
    ("joint", (100, -10, -67, -67, 1, 2, 1, -21, 0)),
    ("extremes", (200, 30, 0, -20, 2, 8, 4, 63, 0)),
    ("off", (60, -30, 0, -100, 3, 4, 0, -63, 0)),
    ("quiet", (150, 0, -18, -6, 0, 6, 5, 30, 0)),
)


class Record(NamedTuple):
    name: str
    offset: int
    words: tuple[int, ...]
    dry: bool
    sets: tuple[tuple[int, int], ...]


class Case(NamedTuple):
    index: int
    hz: int
    name: str
    record: Record
    hash: int


def fnv(data: bytes) -> int:
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def payload(wiz: bytes, offset: int) -> tuple[int, ...]:
    raw = wiz[offset + PAYLOAD_OFFSET : offset + PAYLOAD_OFFSET + 2 * WORDS]
    return struct.unpack(f">{WORDS}h", raw)


def records(wiz: bytes) -> list[Record]:
    found = [
        Record(name, int(offset, 16), payload(wiz, int(offset, 16)), False, ())
        for _, _, name, effect, offset in preset_rows(wiz)
        if effect == "ambiator"
    ]
    if not found:
        msg = "the WIZ holds no Ambiator presets"
        raise ValueError(msg)
    for name, words in SYNTHETIC:
        found.append(Record(name, BOX, words, True, tuple(enumerate(words))))
    if len(found) != 16:
        msg = f"{len(found)} Ambiator records, expected 16"
        raise ValueError(msg)
    return found


def cases(found: list[Record]) -> list[Case]:
    return [
        Case(index, hz, record.name, record, 0)
        for index, record in enumerate(found)
        for hz in RATES
    ]


class Write(NamedTuple):
    space: int
    address: int
    word: int
    pc: int


def read_writes(path: Path) -> list[Write]:
    lines = path.read_text(encoding="ascii").splitlines(keepends=True)
    if not lines or lines[0] != "space,address,word,caller\n":
        msg = f"{path}: not a write log with callers"
        raise ValueError(msg)
    rows = []
    for number, line in enumerate(lines[1:], start=2):
        parts = line.rstrip("\n").split(",")
        if len(parts) != 4:
            msg = f"{path}: malformed write at line {number}"
            raise ValueError(msg)
        space, address, word, pc = (int(field, 16) for field in parts)
        if space not in (0, 1) or address >= 0x200000:
            msg = f"{path}: space {space} address {address:03x} at line {number}"
            raise ValueError(msg)
        rows.append(Write(space, address, word, pc))
    return rows


def folded(rows: list[Write]) -> dict[tuple[int, int], int]:
    """The last word of every address, in the bridge's space numbering."""
    trim = set()
    final: dict[tuple[int, int], int] = {}
    for row in rows:
        if row.pc in SYSTEM_TRIM_CALLERS:
            if (row.space, row.address) not in SYSTEM_TRIM_WORDS:
                msg = (
                    f"the trim path at {row.pc:06x} wrote space {row.space} "
                    f"address {row.address:03x}, which is not a system trim word"
                )
                raise ValueError(msg)
            trim.add((row.space, row.address))
            continue
        if (
            row.space > 1
            or not AMBIATOR_ROUTINE_FIRST <= row.pc < AMBIATOR_ROUTINE_LAST
        ):
            msg = (
                f"space {row.space} address {row.address:03x} came from "
                f"{row.pc:06x}, not the Ambiator routines"
            )
            raise ValueError(msg)
        space = 2 if row.space == 0 else 4
        final[(space, row.address)] = row.word
    if trim != SYSTEM_TRIM_WORDS:
        msg = (
            f"the trim path wrote {sorted(trim)}, expected {sorted(SYSTEM_TRIM_WORDS)}"
        )
        raise ValueError(msg)
    return final


def hash_map(final: dict[tuple[int, int], int]) -> int:
    return fnv(
        b"".join(
            bytes(
                [
                    space,
                    address >> 16,
                    (address >> 8) & 0xFF,
                    address & 0xFF,
                    word >> 16,
                    (word >> 8) & 0xFF,
                    word & 0xFF,
                ]
            )
            for (space, address), word in sorted(final.items())
        )
    )


def write_fixture(
    path: Path, found: list[Record], hashes: dict[tuple[int, int], int]
) -> None:
    data = bytearray(MAGIC)
    data += struct.pack(">2I", len(found), len(found) * len(RATES))
    for record in found:
        data += struct.pack(f">{WORDS}h", *record.words)
        data += b"\x01" if record.dry else b"\x00"
    for index in range(len(found)):
        for hz in RATES:
            if (index, hz) not in hashes:
                msg = f"no capture for record {index} at {hz} Hz"
                raise ValueError(msg)
            data += struct.pack(">2IQ", index, hz, hashes[(index, hz)])
    if (
        len(data)
        != 16 + len(found) * RECORD_BYTES + len(found) * len(RATES) * CASE_BYTES
    ):
        msg = "the fixture size does not follow its records"
        raise ValueError(msg)
    path.write_bytes(data)


def read_fixture(path: Path, found: list[Record]) -> dict[tuple[int, int], int]:
    data = path.read_bytes()
    if data[:8] != MAGIC:
        msg = f"{path}: not a {FIXTURE}"
        raise ValueError(msg)
    count, case_count = struct.unpack_from(">2I", data, 8)
    expected = 16 + len(found) * RECORD_BYTES + len(found) * len(RATES) * CASE_BYTES
    if (
        count != len(found)
        or case_count != len(found) * len(RATES)
        or len(data) != expected
    ):
        msg = (
            f"{path}: {count} records and {case_count} cases in {len(data)} bytes; "
            f"expected {len(found)} records and {expected} bytes"
        )
        raise ValueError(msg)
    base = 16
    for index, record in enumerate(found):
        stored = data[base + index * RECORD_BYTES : base + (index + 1) * RECORD_BYTES]
        words = struct.unpack(f">{WORDS}h", stored[: 2 * WORDS])
        dry = stored[2 * WORDS] != 0
        if words != record.words or dry != record.dry:
            msg = (
                f"{path}: record {index} is {words} dry {dry}, expected {record.words}"
            )
            raise ValueError(msg)
    base += len(found) * RECORD_BYTES
    hashes = {}
    for index in range(case_count):
        record, hz, value = struct.unpack_from(">2IQ", data, base + index * CASE_BYTES)
        if record >= len(found) or hz not in RATES or (record, hz) in hashes:
            msg = f"{path}: case {index} replays record {record} at {hz} Hz"
            raise ValueError(msg)
        hashes[(record, hz)] = value
    return hashes


def run(args: list[str]) -> str:
    result = subprocess.run(
        args,
        capture_output=True,
        text=True,
        timeout=300,
        check=False,
    )
    if result.returncode != 0:
        detail = (
            result.stderr.strip()
            or result.stdout.strip()
            or f"exit {result.returncode}"
        )
        msg = f"{Path(args[0]).name}: {detail}"
        raise subprocess.SubprocessError(msg)
    return result.stdout


def capture(
    case: Case,
    wiz: Path,
    firmware: Path,
    recorder: Path,
    out: Path,
) -> int:
    writes = out / f"ambiator-{case.index}-{case.hz}.csv"
    command = [
        str(recorder),
        str(wiz),
        str(firmware / IMAGE),
        f"0x{case.record.offset:06x}",
        RATE_LABELS[case.hz],
        str(writes),
        "--writes-pc",
        "--silent",
    ]
    if case.record.dry:
        command.append("--dry")
    for parameter, value in case.record.sets:
        command += ["--set", str(parameter), str(value)]
    run(command)
    return hash_map(folded(read_writes(writes)))


def replay_native(checker: Path, case: Case, writes: Path) -> None:
    output = run(
        [
            str(checker),
            "--diagnostic",
            "ambiator_params",
            str(writes),
            struct.pack(f">{WORDS}h", *case.record.words).hex(),
            str(case.hz),
            "1" if case.record.dry else "0",
        ]
    )
    if " 0 mismatches" not in output:
        msg = f"the native map reported {output.strip()!r}"
        raise ValueError(msg)


def replay_saved(checker: Path, fixtures: Path) -> None:
    result = subprocess.run(
        [str(checker), "--diagnostic", "ambiator_params"],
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
            or f"exit {result.returncode}"
        )
        msg = f"saved fixture replay: {detail}"
        raise subprocess.SubprocessError(msg)


def verify(
    case: Case,
    expected: int | None,
    wiz: Path,
    firmware: Path,
    recorder: Path,
    checker: Path,
    out: Path,
) -> tuple[str, int]:
    try:
        actual = capture(case, wiz, firmware, recorder, out)
        replay_native(checker, case, out / f"ambiator-{case.index}-{case.hz}.csv")
        if expected is not None and actual != expected:
            return f"map {actual:016x}, fixture holds {expected:016x}", actual
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        return str(error), 0
    return "", actual


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--fixtures", type=Path, default=FIXTURES)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--out", type=Path, help="keep the fresh captures here")
    parser.add_argument(
        "--write",
        action="store_true",
        help=f"rewrite {FIXTURE} from fresh captures instead of checking it",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build = args.build.resolve()
    recorder, checker = build / "r4k_record", build / "r4k_check"
    for program in (recorder, checker):
        if not program.is_file():
            parser.error(f"missing executable: {program}")
    wiz = args.wiz.resolve()
    firmware = args.firmware.resolve()
    fixtures = args.fixtures.resolve()
    if not firmware.is_dir():
        parser.error(f"missing firmware directory: {firmware}")
    try:
        data = wiz.read_bytes()
        found = records(data)
        all_cases = cases(found)
        fixture_path = fixtures / FIXTURE
        if args.write:
            expected = {}
        else:
            replay_saved(checker, fixtures)
            expected = read_fixture(fixture_path, found)
        failures = 0
        fresh: dict[tuple[int, int], int] = {}
        with TemporaryDirectory() as directory:
            out = args.out or Path(directory)
            out.mkdir(parents=True, exist_ok=True)
            with ThreadPoolExecutor(args.jobs) as workers:
                results = workers.map(
                    lambda case: verify(
                        case,
                        None if args.write else expected[(case.index, case.hz)],
                        wiz,
                        firmware,
                        recorder,
                        checker,
                        out,
                    ),
                    all_cases,
                )
                for case, (error, actual) in zip(all_cases, results, strict=True):
                    if error:
                        print(
                            f"case {case.index} {case.name} {case.hz} Hz: {error}",
                            flush=True,
                        )
                        failures += 1
                    else:
                        fresh[(case.index, case.hz)] = actual
        if args.write and not failures:
            write_fixture(fixture_path, found, fresh)
            replay_saved(checker, fixtures)
            print(
                f"{fixture_path.name}: {len(found)} records, {len(all_cases)} maps written"
            )
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    if failures:
        parser.exit(1, f"{failures} of {len(all_cases)} Ambiator setup cases failed\n")
    if not args.write:
        print(f"{FIXTURE}: {len(all_cases)} setup maps match fresh H8 captures")


if __name__ == "__main__":
    main()
