# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Record and verify the VSS-4 TS coefficient fixture.

The reference is the H8 firmware, not the native port. `r4k_record` runs the
real init/load routines with the xemu DSP behind the write port, so its writes
log names every X and Y word the host touches and `--snapshot` holds the value
the image settles on. This script packs both into
`tests/fixtures/vss4ts-params.bin` for `tests/test_vss4ts_params.c`:

    8 bytes  magic "R4KTM001"
    u32      preset records (4)
    u32      case records (4 presets x 4 rates)
    presets: 24-byte NUL-padded name, u32 WIZ record offset, 162-byte payload
    cases:   u32 preset, u32 rate, u32 word count, then one five-byte entry per
             touched word: u16 key (bit 15 the bank, bits 0 to 10 the address)
             and the u24 word, sorted by key.

Only the recorder runs here, so a fixture can be regenerated from the WIZ, the
DSP image and `r4k_record` alone:

    python3 reverse_engineering/verify_vss4ts_params.py --record
"""

import argparse
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from tempfile import TemporaryDirectory
from typing import NamedTuple

from build_workspace import preset_rows
from extract_wiz import ROOT, WIZ_PATH
from verify_params import RATE_LABELS, read_writes

FIXTURES = ROOT / "tests" / "fixtures"
FIRMWARE = ROOT / "reverse_engineering" / "firmware"
FIXTURE = "vss4ts-params.bin"
MAGIC = b"R4KTM001"
EFFECT = "vss4ts"
PRESETS = 4
NAME_BYTES = 24
PAYLOAD_BYTES = 0xA2
PAYLOAD_OFFSET = 0x20
PRESET_BYTES = NAME_BYTES + 4 + PAYLOAD_BYTES
PRESET_WIZ = NAME_BYTES
PRESET_PAYLOAD = NAME_BYTES + 4
BANKS = 2
BANK_WORDS = 0x800
ADDRESS_MASK = 0x7FF
ADDRESS_BITS = 0x7800
BANK_BIT = 15
SNAPSHOT_MAGIC = b"R4KXY001"
SNAPSHOT_BYTES = 8 + BANKS * BANK_WORDS * 3
# One load touches 608 words; the case record is fixed-size, so the reader in
# tests/test_vss4ts_params.c carries the same count.
MAP_WORDS = 608
CASE_HEAD_BYTES = 12
MAP_ENTRY_BYTES = 5
CASE_BYTES = CASE_HEAD_BYTES + MAP_WORDS * MAP_ENTRY_BYTES
RATES = tuple(RATE_LABELS)


class Preset(NamedTuple):
    name: str
    offset: int
    payload: bytes


class Case(NamedTuple):
    preset: int
    hz: int
    words: dict[tuple[int, int], int]


def wiz_presets(wiz: bytes) -> list[Preset]:
    found = []
    for _, _, name, algorithm, offset in preset_rows(wiz):
        if algorithm == EFFECT:
            start = int(offset, 16)
            payload = wiz[
                start + PAYLOAD_OFFSET : start + PAYLOAD_OFFSET + PAYLOAD_BYTES
            ]
            found.append(Preset(name, start, payload))
    if len(found) != PRESETS:
        msg = f"{len(found)} {EFFECT} presets in the WIZ, expected {PRESETS}"
        raise ValueError(msg)
    if any(len(preset.payload) != PAYLOAD_BYTES for preset in found):
        msg = "a preset record is shorter than its payload"
        raise ValueError(msg)
    return found


def snapshot_words(path: Path) -> dict[tuple[int, int], int]:
    data = path.read_bytes()
    if len(data) != SNAPSHOT_BYTES or data[:8] != SNAPSHOT_MAGIC:
        msg = f"{path}: not a {SNAPSHOT_BYTES}-byte X/Y snapshot"
        raise ValueError(msg)
    words = {}
    for bank in range(BANKS):
        base = 8 + bank * BANK_WORDS * 3
        for address in range(BANK_WORDS):
            start = base + address * 3
            words[bank, address] = int.from_bytes(data[start : start + 3], "big")
    return words


def capture(
    recorder: Path, wiz: Path, firmware: Path, preset: Preset, hz: int, out: Path
) -> dict[tuple[int, int], int]:
    stem = f"{preset.offset:06x}-{hz}"
    writes = out / f"{stem}-writes.csv"
    snapshot = out / f"{stem}-state.u24be"
    command = [
        str(recorder),
        str(wiz),
        str(firmware / f"dsp_{EFFECT}.be24.bin"),
        f"0x{preset.offset:06x}",
        RATE_LABELS[hz],
        str(writes),
        "--snapshot",
        str(snapshot),
    ]
    result = subprocess.run(
        command,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or f"exit status {result.returncode}"
        msg = f"{preset.name} {RATE_LABELS[hz]}: r4k_record reported {detail}"
        raise subprocess.SubprocessError(msg)
    settled = snapshot_words(snapshot)
    words = {}
    for row in read_writes(writes, need_pc=False):
        if row.space not in (0, 1) or row.address >= BANK_WORDS:
            msg = f"{writes}: space {row.space} address {row.address:#x} is outside X and Y"
            raise ValueError(msg)
        words[row.space, row.address] = settled[row.space, row.address]
    if len(words) != MAP_WORDS:
        msg = f"{writes}: {len(words)} touched words, expected {MAP_WORDS}"
        raise ValueError(msg)
    return words


def pack_preset(preset: Preset) -> bytes:
    name = preset.name.encode("latin-1")[:NAME_BYTES].ljust(NAME_BYTES, b"\x00")
    return name + struct.pack(">I", preset.offset) + preset.payload


def pack_case(case: Case) -> bytes:
    entries = b"".join(
        struct.pack(">H", space << BANK_BIT | address) + word.to_bytes(3, "big")
        for (space, address), word in sorted(case.words.items())
    )
    return struct.pack(">3I", case.preset, case.hz, len(case.words)) + entries


def unpack(data: bytes) -> tuple[list[Preset], list[Case]]:
    if len(data) < 16 or data[:8] != MAGIC:
        msg = f"not a {EFFECT} coefficient fixture"
        raise ValueError(msg)
    presets, cases = struct.unpack_from(">2I", data, 8)
    expected = 16 + presets * PRESET_BYTES + cases * CASE_BYTES
    if len(data) != expected:
        msg = f"{len(data)} bytes do not hold {presets} presets and {cases} cases"
        raise ValueError(msg)
    found = []
    for index in range(presets):
        start = 16 + index * PRESET_BYTES
        record = data[start : start + PRESET_BYTES]
        name = record[:NAME_BYTES].rstrip(b"\x00").decode("latin-1")
        (offset,) = struct.unpack_from(">I", record, PRESET_WIZ)
        found.append(Preset(name, offset, record[PRESET_PAYLOAD:]))
    base = 16 + presets * PRESET_BYTES
    matrix = []
    for index in range(cases):
        record = data[base + index * CASE_BYTES : base + (index + 1) * CASE_BYTES]
        preset, hz, count = struct.unpack_from(">3I", record)
        if count != MAP_WORDS or preset >= presets or hz not in RATES:
            msg = f"case {index} replays preset {preset} at {hz} Hz with {count} words"
            raise ValueError(msg)
        words = {}
        previous = -1
        for entry_index in range(count):
            entry = CASE_HEAD_BYTES + entry_index * MAP_ENTRY_BYTES
            (key,) = struct.unpack_from(">H", record, entry)
            if key <= previous or key & ADDRESS_BITS or key >> BANK_BIT >= BANKS:
                msg = f"case {index} entry {entry_index} is not a sorted X or Y word"
                raise ValueError(msg)
            previous = key
            words[key >> BANK_BIT, key & ADDRESS_MASK] = int.from_bytes(
                record[entry + 2 : entry + MAP_ENTRY_BYTES], "big"
            )
        matrix.append(Case(preset, hz, words))
    return found, matrix


def measure(
    args: argparse.Namespace, found: list[Preset], matrix: list[tuple[int, int]]
) -> list[dict[tuple[int, int], int]]:
    recorder = args.build.resolve() / "r4k_record"
    if not recorder.is_file():
        msg = f"missing executable: {recorder}"
        raise ValueError(msg)
    with TemporaryDirectory() as directory, ThreadPoolExecutor(args.jobs) as workers:
        return list(
            workers.map(
                lambda case: capture(
                    recorder,
                    args.wiz,
                    args.firmware,
                    found[case[0]],
                    case[1],
                    Path(directory),
                ),
                matrix,
            )
        )


def record(args: argparse.Namespace) -> None:
    found = wiz_presets(args.wiz.read_bytes())
    matrix = [(index, hz) for index in range(len(found)) for hz in RATES]
    words = measure(args, found, matrix)
    cases = [
        Case(index, hz, word) for (index, hz), word in zip(matrix, words, strict=True)
    ]
    data = (
        MAGIC
        + struct.pack(">2I", len(found), len(cases))
        + b"".join(pack_preset(preset) for preset in found)
        + b"".join(pack_case(case) for case in cases)
    )
    path = (args.out or args.fixtures) / FIXTURE
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    print(f"{path}: {len(cases)} firmware cases, {len(data)} bytes")


def bank_name(key: tuple[int, int]) -> str:
    return f"{'X' if key[0] == 0 else 'Y'}{key[1]:03x}"


def verify(args: argparse.Namespace) -> int:
    path = args.fixtures / FIXTURE
    found, cases = unpack(path.read_bytes())
    if found != wiz_presets(args.wiz.read_bytes()):
        msg = f"{path}: the preset records differ from the WIZ"
        raise ValueError(msg)
    words = measure(args, found, [(case.preset, case.hz) for case in cases])
    failed = 0
    for case, measured in zip(cases, words, strict=True):
        changed = [key for key, word in case.words.items() if measured.get(key) != word]
        added = [key for key in measured if key not in case.words]
        if not changed and not added:
            continue
        failed += 1
        name = found[case.preset].name
        print(
            f"{name} {RATE_LABELS[case.hz]}: {len(changed)} changed, {len(added)} new words"
        )
        for key in changed[:8]:
            print(
                f"  {bank_name(key)}: fixture {case.words[key]:06x}, firmware {measured[key]:06x}"
            )
        for key in sorted(added)[:8]:
            print(f"  {bank_name(key)}: unrecorded, firmware {measured[key]:06x}")
    if failed:
        print(f"{path}: {failed} of {len(cases)} cases differ from the firmware")
        return 1
    print(f"{path}: {len(cases)} cases match the firmware")
    return 0


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--fixtures", type=Path, default=FIXTURES)
    parser.add_argument("--out", type=Path, help="write the recorded fixture here")
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument(
        "--record",
        action="store_true",
        help="write the fixture instead of verifying it",
    )
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    args.wiz = args.wiz.resolve()
    args.firmware = args.firmware.resolve()
    args.fixtures = args.fixtures.resolve()
    if not args.firmware.is_dir():
        parser.error(f"missing firmware directory: {args.firmware}")
    try:
        if args.record:
            record(args)
            return
        status = verify(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    if status:
        parser.exit(status)


if __name__ == "__main__":
    main()
