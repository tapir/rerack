# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Record the Reverb 4 preset setup fixture from the H8 firmware.

Each of the fourteen selected factory cases re-runs the real preset load in the
H8 simulator with the xemu DSP behind the write port (`r4k_record --writes-pc
--silent`), so the write log holds the transport as the host emitted it. The
fixture keeps two things per case, both folded from that log:

- the effect's staged words: the final word of every address the bind, the two
  modulation bank copies and the three gate ramps write, which is the address
  map the Reverb 4 record stages for every preset;
- a hash of every X/Y word the load leaves in the machine's 0x800-word window,
  so the boot words that must survive the apply stay checked even though no
  list names them.

Two words in that window are not the effect's and are dropped from both: Y:0x000,
the host gate word at H8:0x039b3c, and Y:0x448, the system mixer's output ack
at H8:0x04dde8. The script fails if either word moves to another caller.

The fresh fixture is replayed through `test_reverb4_params` before it is saved,
so an expectation that the native port cannot meet never reaches the tree.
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
FIXTURE = "reverb4-params.bin"
MAGIC = b"R4KRM001"
IMAGE = "dsp_reverb4.be24.bin"
PAYLOAD_OFFSET = 0x20
NAME_BYTES = 24
WORDS = 14
LOAD_WORDS = 209
RATE_LABELS = {44100: "44.1", 48000: "48", 88200: "88.2", 96000: "96"}
MASK64 = 0xFFFFFFFFFFFFFFFF

# The factory cases the fixture replays, as the WIZ names them, with the rate
# each load was recorded at. Soft Hall covers all four.
CASES = (
    ("Soft Hall", 48000),
    ("Soft Hall", 44100),
    ("Soft Hall", 88200),
    ("Soft Hall", 96000),
    ("Showtime", 48000),
    ("Cozy Corner", 48000),
    ("Cheap Spring", 48000),
    ("EMT 140", 44100),
    ("Spanking Room", 48000),
    ("Indoor Arena", 48000),
    ("DTuned Plate", 48000),
    ("Studio Live Room", 48000),
    ("Slaugterhouse", 48000),
    ("Music Club", 44100),
)

# The Reverb 4 record's own routines, by the caller the recorder logs: the bind
# that stages the coefficient groups, the two modulation bank copies, the scale
# word, and the gate, zero and mid ramps at H8:0x02405e. Every other X/Y write
# is boot state, which only the window hash checks.
LOAD_ROUTINES = (
    (0x03A0B8, 0x03AC5E),
    (0x03AE46, 0x03B4E8),
    (0x03B62C, 0x03B9C6),
    (0x03BA3A, 0x03BA94),
    (0x03BF16, 0x03BFEC),
    (0x03C330, 0x03CA44),
    (0x02405E, 0x024244),
)

# The two words outside the effect, and the routine that owns each.
EXTERNAL_CALLERS = {
    (1, 0x000): 0x039B3C,  # the host gate's word
    (1, 0x448): 0x04DDE8,  # the system mixer's output ack
}


class Write(NamedTuple):
    space: int
    address: int
    word: int
    pc: int


class Case(NamedTuple):
    preset: int
    hz: int
    offset: int


def run(args: list[str]) -> None:
    result = subprocess.run(
        args,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        text=True,
        timeout=300,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or f"exit status {result.returncode}"
        msg = f"{Path(args[0]).name}: {detail}"
        raise subprocess.SubprocessError(msg)


def read_writes(path: Path) -> list[Write]:
    lines = path.read_text(encoding="ascii").splitlines(keepends=True)
    if not lines or lines[0] != "space,address,word,caller\n":
        msg = f"{path}: not a write log with callers"
        raise ValueError(msg)
    rows = []
    for number, line in enumerate(lines[1:], start=2):
        if len(line) != 23 or not line.endswith("\n"):
            msg = f"{path}: malformed write at line {number}"
            raise ValueError(msg)
        space, address, word, pc = (
            int(field, 16) for field in line.rstrip("\n").split(",")
        )
        if space not in (0, 1, 2) or address >= 0x200000:
            msg = f"{path}: space {space} address {address:03x} at line {number}"
            raise ValueError(msg)
        rows.append(Write(space, address, word, pc))
    if not rows:
        msg = f"{path}: holds no writes"
        raise ValueError(msg)
    return rows


def in_load(pc: int) -> bool:
    return any(first <= pc <= last for first, last in LOAD_ROUTINES)


def fnv_window(window: dict[tuple[int, int], int]) -> int:
    value = 1469598103934665603
    for space in (0, 1):
        for address in range(0x800):
            word = window.get((space, address), 0)
            value = ((value ^ (word & 0xFFFFFF)) * 0x100000001B3) & MASK64
    return value


def fold(rows: list[Write]) -> tuple[dict[int, int], int]:
    """The effect's staged words and the hash of the whole X/Y window."""
    final: dict[tuple[int, int], Write] = {}
    for row in rows:
        if row.space in (0, 1):
            if row.address >= 0x800:
                msg = f"X/Y write at {row.address:03x} leaves the word window"
                raise ValueError(msg)
            final[(row.space, row.address)] = row
    for key, caller in EXTERNAL_CALLERS.items():
        row = final.pop(key, None)
        if row is None or row.pc != caller:
            msg = (
                f"Y:{key[1]:03x} is not the word the routine at {caller:06x} "
                f"writes (last: {row})"
            )
            raise ValueError(msg)
    load = {
        (row.space << 15) | row.address: row.word
        for row in final.values()
        if in_load(row.pc)
    }
    if len(load) != LOAD_WORDS:
        msg = f"{len(load)} staged words, expected {LOAD_WORDS}"
        raise ValueError(msg)
    return load, fnv_window({key: row.word for key, row in final.items()})


def payload(wiz: bytes, offset: int) -> tuple[int, ...]:
    raw = wiz[offset + PAYLOAD_OFFSET : offset + PAYLOAD_OFFSET + 2 * WORDS]
    return struct.unpack(f">{WORDS}h", raw)


def presets(wiz: bytes) -> dict[str, tuple[int, tuple[int, ...]]]:
    found: dict[str, tuple[int, tuple[int, ...]]] = {}
    for _, _, name, effect, offset in preset_rows(wiz):
        if effect == "reverb4":
            if name in found:
                msg = f"the WIZ holds two Reverb 4 presets named {name}"
                raise ValueError(msg)
            found[name] = (int(offset, 16), payload(wiz, int(offset, 16)))
    return found


def cases(
    found: dict[str, tuple[int, tuple[int, ...]]],
) -> tuple[list[tuple[str, tuple[int, ...]]], list[Case]]:
    records: list[tuple[str, tuple[int, ...]]] = []
    for name, _ in CASES:
        if name not in found:
            msg = f"the WIZ holds no Reverb 4 preset named {name}"
            raise ValueError(msg)
        if name not in (record[0] for record in records):
            records.append((name, found[name][1]))
    order = [name for name, _ in records]
    matrix = [Case(order.index(name), hz, found[name][0]) for name, hz in CASES]
    return records, matrix


def capture(
    case: Case, wiz: Path, firmware: Path, recorder: Path, out: Path
) -> tuple[dict[int, int], int]:
    writes = out / f"reverb4-{case.offset:06x}-{case.hz}.csv"
    run(
        [
            str(recorder),
            str(wiz),
            str(firmware / IMAGE),
            f"0x{case.offset:06x}",
            RATE_LABELS[case.hz],
            str(writes),
            "--writes-pc",
            "--silent",
        ]
    )
    return fold(read_writes(writes))


def fixture(
    records: list[tuple[str, tuple[int, ...]]],
    matrix: list[Case],
    folded: list[tuple[dict[int, int], int]],
) -> bytes:
    data = bytearray(MAGIC)
    data += struct.pack(">2I", len(records), len(matrix))
    for name, words in records:
        data += name.encode("latin-1")[:NAME_BYTES].ljust(NAME_BYTES, b"\x00")
        data += struct.pack(f">{WORDS}h", *words)
    for case, (load, hash_value) in zip(matrix, folded, strict=True):
        data += struct.pack(">2IQ", case.preset, case.hz, hash_value)
        for address in sorted(load):
            data += struct.pack(">HI", address, load[address] & 0xFFFFFF)
    expected = (
        16
        + len(records) * (NAME_BYTES + 2 * WORDS)
        + len(matrix) * (16 + 6 * LOAD_WORDS)
    )
    if len(data) != expected:
        msg = f"{len(data)} fixture bytes, expected {expected}"
        raise ValueError(msg)
    return bytes(data)


def replay(checker: Path, path: Path) -> None:
    result = subprocess.run(
        [str(checker)],
        capture_output=True,
        text=True,
        timeout=300,
        env=os.environ | {"FIXTURES": str(path.parent)},
        check=False,
    )
    if result.returncode != 0:
        detail = (
            result.stderr.strip()
            or result.stdout.strip()
            or f"exit status {result.returncode}"
        )
        msg = f"native replay reported {detail!r}"
        raise subprocess.SubprocessError(msg)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build" / "default")
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--out", type=Path, default=FIXTURES / FIXTURE)
    parser.add_argument("--checker", type=Path, help="the standalone fixture test")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build = args.build.resolve()
    recorder = build / "r4k_record"
    checker = (args.checker or build / "test_reverb4_params").resolve()
    for program in (recorder, checker):
        if not program.is_file():
            parser.error(f"missing executable: {program}")
    firmware = args.firmware.resolve()
    if not firmware.is_dir():
        parser.error(f"missing firmware directory: {firmware}")
    try:
        wiz = args.wiz.resolve()
        records, matrix = cases(presets(wiz.read_bytes()))
        with (
            TemporaryDirectory() as directory,
            ThreadPoolExecutor(args.jobs) as workers,
        ):
            out = Path(directory)
            folded = list(
                workers.map(
                    lambda case: capture(case, wiz, firmware, recorder, out),
                    matrix,
                )
            )
            stages = {frozenset(load) for load, _ in folded}
            if len(stages) != 1:
                msg = "the cases do not stage the same address map"
                raise ValueError(msg)
            data = fixture(records, matrix, folded)
            staged = out / FIXTURE
            staged.write_bytes(data)
            replay(checker, staged)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_bytes(data)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(f"{args.out}: {len(matrix)} H8 cases over {len(records)} presets")


if __name__ == "__main__":
    main()
