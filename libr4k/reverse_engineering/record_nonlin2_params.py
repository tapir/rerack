# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Record the NonLin-2 parameter fixture from the H8 firmware.

`r4k_record` runs the real descriptor load with the xemu DSP behind the write
port. Two captures describe one preset at one rate: the write log names every
X and Y word the host writes, with the caller when `--writes-pc` asks for it,
and the snapshot holds the words the image settles on. A coefficient word is
the host's last write when the load writes that address, and the settled word
when the DSP computes it itself. That is the same split the state keeps: the
load decides the words it sends, the image decides the words it derives. The
log is read with the caller column required, so a capture that lost it is
refused instead of being read as a shorter row.

The coefficient map is the fifteen spans `r4k_nonlin2_coef_spans` names, so a
word outside them is not recorded, and every recorded word is a word the map
reads. Each case carries a hash over the whole map in span order and the first
and the last word of every span, which the test prints by name when one of them
differs. `tests/test_nonlin2_params.c` reads the fixture:

    8 bytes  magic "R4KN2001"
    u32      preset records (26)
    u32      case records (26 presets x 4 rates)
    presets: 24-byte NUL-padded name, u32 WIZ record offset, 30-byte payload
    cases:   u32 preset, u32 rate, u64 FNV-1a of the span words, u32 count of
             the spot words, then one five-byte entry per spot word: u16 key
             (bit 15 the space, bits 0 to 10 the address) and the u24 word,
             sorted by key.

Recording writes the fixture under `--out`, or under `--fixtures` when `--out
is omitted; `--verify` records again and compares the result with the fixture
in `--fixtures`:

    python3 reverse_engineering/record_nonlin2_params.py --out build/nonlin2-params-fixture
    python3 reverse_engineering/record_nonlin2_params.py --verify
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
from verify_params import RATE_LABELS, fnv, read_writes

FIXTURES = ROOT / "tests" / "fixtures"
FIRMWARE = ROOT / "reverse_engineering" / "firmware"
FIXTURE = "nonlin2-params.bin"
MAGIC = b"R4KN2001"
EFFECT = "nonlin2"
PRESETS = 26
NAME_BYTES = 24
WIZ_OFFSET_BYTES = 4
PAYLOAD_OFFSET = 0x20
PAYLOAD_BYTES = 30
PRESET_BYTES = NAME_BYTES + WIZ_OFFSET_BYTES + PAYLOAD_BYTES
PRESET_WIZ = NAME_BYTES
PRESET_PAYLOAD = NAME_BYTES + WIZ_OFFSET_BYTES
CASE_HEAD_BYTES = 20
SPOT_ENTRY_BYTES = 5
SNAPSHOT_BANKS = 2
SNAPSHOT_MAGIC = b"R4KXY001"
BANK_WORDS = 0x800
SPACE_BIT = 15
RATES = tuple(RATE_LABELS)
# The spans of r4k_nonlin2_coef_spans: space, base address and word count.
SPANS = (
    (0, 0x009, 2),
    (0, 0x11E, 80),
    (0, 0x16E, 256),
    (0, 0x26E, 9),
    (0, 0x4C8, 151),
    (1, 0x00D, 2),
    (1, 0x100, 10),
    (1, 0x10B, 80),
    (1, 0x15B, 8),
    (1, 0x163, 256),
    (1, 0x263, 22),
    (1, 0x304, 151),
    (1, 0x510, 6),
    (1, 0x518, 5),
    (1, 0x548, 1),
)
SPOT_WORDS = sum(2 if words > 1 else 1 for _, _, words in SPANS)
CASE_BYTES = CASE_HEAD_BYTES + SPOT_WORDS * SPOT_ENTRY_BYTES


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
    expected = 8 + SNAPSHOT_BANKS * BANK_WORDS * 3
    if len(data) != expected or data[:8] != SNAPSHOT_MAGIC:
        msg = f"{path}: not a {expected}-byte X/Y snapshot"
        raise ValueError(msg)
    words = {}
    for bank in range(SNAPSHOT_BANKS):
        base = 8 + bank * BANK_WORDS * 3
        for address in range(BANK_WORDS):
            start = base + address * 3
            words[bank, address] = int.from_bytes(data[start : start + 3], "big")
    return words


def span_words() -> list[tuple[int, int]]:
    return [
        (space, address + index)
        for space, address, words in SPANS
        for index in range(words)
    ]


def spot_keys() -> list[tuple[int, int]]:
    keys = set()
    for space, address, words in SPANS:
        keys.add((space, address))
        keys.add((space, address + words - 1))
    return sorted(keys)


def word_bytes(space: int, address: int, word: int) -> bytes:
    bits = word & 0xFFFFFF
    return bytes(
        (space, address >> 8, address & 0xFF, bits >> 16, bits >> 8 & 0xFF, bits & 0xFF)
    )


def hash_words(words: dict[tuple[int, int], int]) -> int:
    return fnv(
        b"".join(
            word_bytes(space, address, words[space, address])
            for space, address in span_words()
        )
    )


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
        "--writes-pc",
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
    host = {}
    for row in read_writes(writes, need_pc=True):
        if row.space not in (0, 1):
            continue  # Space 2 is the host's write port, not a memory word.
        if row.address >= BANK_WORDS:
            msg = f"{writes}: space {row.space} address {row.address:#x} is outside X and Y"
            raise ValueError(msg)
        host[row.space, row.address] = row.word
    return {key: host.get(key, settled[key]) for key in span_words()}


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


def build(args: argparse.Namespace) -> tuple[list[Preset], list[Case]]:
    found = wiz_presets(args.wiz.read_bytes())
    matrix = [(index, hz) for index in range(len(found)) for hz in RATES]
    words = measure(args, found, matrix)
    cases = [
        Case(index, hz, word) for (index, hz), word in zip(matrix, words, strict=True)
    ]
    return found, cases


def pack_preset(preset: Preset) -> bytes:
    name = preset.name.encode("latin-1")[:NAME_BYTES].ljust(NAME_BYTES, b"\x00")
    return name + struct.pack(">I", preset.offset) + preset.payload


def pack_case(case: Case) -> bytes:
    entries = b"".join(
        struct.pack(">H", space << SPACE_BIT | address)
        + case.words[space, address].to_bytes(3, "big")
        for space, address in spot_keys()
    )
    return (
        struct.pack(
            ">IIQI", case.preset, case.hz, hash_words(case.words), len(spot_keys())
        )
        + entries
    )


class Record(NamedTuple):
    preset: int
    hz: int
    hash_value: int
    words: dict[tuple[int, int], int]


def unpack(data: bytes) -> tuple[list[Preset], list[Record], list[tuple[int, int]]]:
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
    keys = spot_keys()
    matrix = []
    for index in range(cases):
        record = data[base + index * CASE_BYTES : base + (index + 1) * CASE_BYTES]
        preset, hz, hash_value, count = struct.unpack_from(">IIQI", record)
        if count != len(keys) or preset >= presets or hz not in RATES:
            msg = f"case {index} replays preset {preset} at {hz} Hz with {count} words"
            raise ValueError(msg)
        words = {}
        for entry_index, key in enumerate(keys):
            entry = CASE_HEAD_BYTES + entry_index * SPOT_ENTRY_BYTES
            (packed,) = struct.unpack_from(">H", record, entry)
            if packed != key[0] << SPACE_BIT | key[1]:
                msg = f"case {index} entry {entry_index} is not {bank_name(key)}"
                raise ValueError(msg)
            words[key] = int.from_bytes(
                record[entry + 2 : entry + SPOT_ENTRY_BYTES], "big"
            )
        matrix.append(Record(preset, hz, hash_value, words))
    return found, matrix, keys


def record(args: argparse.Namespace) -> None:
    found, cases = build(args)
    path = (args.out or args.fixtures) / FIXTURE
    path.parent.mkdir(parents=True, exist_ok=True)
    data = (
        MAGIC
        + struct.pack(">2I", len(found), len(cases))
        + b"".join(pack_preset(preset) for preset in found)
        + b"".join(pack_case(case) for case in cases)
    )
    path.write_bytes(data)
    print(f"{path}: {len(cases)} firmware cases, {len(data)} bytes")


def bank_name(key: tuple[int, int]) -> str:
    return f"{'X' if key[0] == 0 else 'Y'}{key[1]:03x}"


def verify(args: argparse.Namespace) -> int:
    path = args.fixtures / FIXTURE
    found, cases, keys = unpack(path.read_bytes())
    if found != wiz_presets(args.wiz.read_bytes()):
        msg = f"{path}: the preset records differ from the WIZ"
        raise ValueError(msg)
    recorded = build(args)
    if recorded[0] != found:
        msg = f"{path}: the WIZ presets differ from the records"
        raise ValueError(msg)
    failed = 0
    for case, measured in zip(cases, recorded[1], strict=True):
        if case.preset != measured.preset or case.hz != measured.hz:
            msg = f"{path}: case matrix does not follow the WIZ order"
            raise ValueError(msg)
        hash_value = hash_words(measured.words)
        changed = [key for key in keys if case.words[key] != measured.words[key]]
        if hash_value == case.hash_value and not changed:
            continue
        failed += 1
        name = found[case.preset].name
        print(
            f"{name} {RATE_LABELS[case.hz]}: hash {case.hash_value:016x}, "
            f"firmware {hash_value:016x}, {len(changed)} spot words differ"
        )
        for key in changed[:8]:
            print(
                f"  {bank_name(key)}: fixture {case.words[key]:06x}, firmware {measured.words[key]:06x}"
            )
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
        "--verify",
        action="store_true",
        help="record again and compare with the fixture instead of writing it",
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
        if args.verify:
            status = verify(args)
        else:
            record(args)
            status = 0
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    if status:
        parser.exit(status)


if __name__ == "__main__":
    main()
