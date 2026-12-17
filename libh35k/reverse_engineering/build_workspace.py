#!/usr/bin/env python3
"""Build the portable H3500 workspace: disassembly, memory map, call graph, seeds, PALs.

Reads `firmware/manifest.csv` and its records, recursively disassembles every 6809
page and code segment with capstone, disassembles every DSP program with the
TMS32010 tool, records the bytes it does not reach as `fcb` data, and writes the
memory map, entry points, segment table, direct call graph, Ghidra seeds and the
decoded PAL16L8 equations.
"""

import argparse
import csv
import hashlib
import re
import subprocess
import sys
from bisect import bisect_right
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import NamedTuple

import capstone

import decode_pal
import segments

RE_ROOT = Path(__file__).resolve().parent
PROJECT_ROOT = RE_ROOT.parent
DEFAULT_FIRMWARE = RE_ROOT / "firmware"
DEFAULT_OUTPUT = RE_ROOT

SERVICE_TABLE_START = 0xFC00
SERVICE_TABLE_END = 0xFED2
SERVICE_TABLE_CODE = b"\x34\x36"  # PSHS A,B,X,Y

OS_BASE = 0x8000
OS_SIZE = 0x8000
PAGE_SIZE = 0x4000
OS_RECORD_KIND = "os"
OS_RECORD_STEM = "rom1_00000_os"
DSP_DASM = PROJECT_ROOT / "build/tools/tms32010-dasm"
DSP_TIMEOUT = 600
ROM_FILES = {
    "rom1": "OPSYS_2.17_ROM1.U53",
    "rom2": "H3500_1.0_ROM2.U252",
    "rom3": "215031-A_5D00_ROM3-22.U253",
    "rom4": "215033-A_A500_ROM4.U251",
}
DSP_BRANCHES = {"call", "b", "banz", "bgez", "blez", "blz", "bnz", "bioz"}

# Standard 6809 vector table entries; the target values are read from the ROM.
VECTORS = (
    ("swi3", 0xFFF2),
    ("swi2", 0xFFF4),
    ("firq", 0xFFF6),
    ("irq", 0xFFF8),
    ("swi", 0xFFFA),
    ("nmi", 0xFFFC),
    ("reset", 0xFFFE),
)


class InlineRule(NamedTuple):
    comment: str
    size: int | Callable[[bytes], int | None] | None = None
    entry_size: int = 0
    terminator: bytes | None = None


def bff3_inline_size(data: bytes) -> int:
    return 3 + (1 << (data[0] + 1))


def format_string_inline_size(data: bytes) -> int | None:
    cursor = 0
    while cursor < len(data):
        opcode = data[cursor]
        cursor += 1
        if opcode >= 8:
            continue
        if opcode == 0:
            return cursor
        if opcode == 2:
            cursor += 1
        elif opcode in (3, 4):
            cursor += 2
        elif opcode == 5:
            cursor += 1
    return None


# Calls to these routines are followed by inline data; the routine reads its return
# address through LDX/LDY/LDU n,S and writes the advanced address back.
INLINE_ARGS: dict[int, InlineRule] = {
    0x8A7C: InlineRule("two words", size=4),
    0x8B4A: InlineRule("two words", size=4),
    0x97E4: InlineRule(
        "format string to $00, with 1/2-byte operands", size=format_string_inline_size
    ),
    0x9A04: InlineRule("value byte and 8 data bytes", size=9),
    0x9B0C: InlineRule("one word", size=2),
    0x9B1B: InlineRule("one destination word", size=2),
    0x9CBC: InlineRule("one destination word", size=2),
    0x9CCC: InlineRule("two words", size=4),
    0x9CDD: InlineRule("one word", size=2),
    0x9D09: InlineRule("two words", size=4),
    0x9D15: InlineRule("two words", size=4),
    0xAC36: InlineRule("two words", size=4),
    0xAC72: InlineRule("two words", size=4),
    0xBFF3: InlineRule(
        "count byte N, then 2^(N+1)+2 table bytes", size=bff3_inline_size
    ),
    0xC1D2: InlineRule("count word and fill byte", size=3),
    0xC265: InlineRule(
        "pairs {key, target} words to {key $0000, target $FFFF}",
        entry_size=4,
        terminator=b"\x00\x00\xff\xff",
    ),
    0xC289: InlineRule(
        "pairs {destination, value} words to $FFFF",
        entry_size=4,
        terminator=b"\xff\xff",
    ),
    0xC2A0: InlineRule(
        "pairs {destination, value} bytes to $FFFF",
        entry_size=3,
        terminator=b"\xff\xff",
    ),
    0xC2B8: InlineRule(
        "pairs {destination, offset} words to $FFFF",
        entry_size=4,
        terminator=b"\xff\xff",
    ),
    0xC34D: InlineRule("one destination word", size=2),
    0xC35C: InlineRule("one destination word", size=2),
    0xC36D: InlineRule("one destination word", size=2),
    0xC397: InlineRule("one destination word", size=2),
    0xC59E: InlineRule(
        "pairs {destination, value} words to $FFFF",
        entry_size=4,
        terminator=b"\xff\xff",
    ),
    0xCBD9: InlineRule("index byte, flag byte, 8-byte name, byte, two words", size=15),
    0xCBE3: InlineRule("index byte, flag byte, 8-byte name, byte, two words", size=15),
    0xDC68: InlineRule("two words", size=4),
    0xEBE3: InlineRule("six words", size=12),
    0xEDA8: InlineRule("byte pairs to $00", entry_size=2, terminator=b"\x00"),
    0xEDC7: InlineRule("byte pairs to $00", entry_size=2, terminator=b"\x00"),
    0xEDE6: InlineRule("byte pairs to $00", entry_size=2, terminator=b"\x00"),
    0xF336: InlineRule("one destination word", size=2),
    0xF3D9: InlineRule("one destination word", size=2),
    0xF40E: InlineRule("one destination word", size=2),
    0xF424: InlineRule("one destination word", size=2),
    0xF43F: InlineRule("one destination word", size=2),
    0xF584: InlineRule("one destination word", size=2),
    0xF598: InlineRule("one destination word", size=2),
    0xF9FC: InlineRule("two words", size=4),
    0xFED2: InlineRule("one destination word", size=2),
    0xFEEC: InlineRule("one destination word", size=2),
    0xFF1F: InlineRule("one destination word", size=2),
}


md = capstone.Cs(capstone.CS_ARCH_M680X, capstone.CS_MODE_M680X_6809)

CALL_MNEMONICS = {"bsr", "lbsr", "jsr"}
JUMP_MNEMONICS = {"jmp"}
SHORT_BRANCHES = {
    "bcc",
    "bcs",
    "beq",
    "bge",
    "bgt",
    "bhi",
    "ble",
    "bls",
    "blt",
    "bmi",
    "bne",
    "bpl",
    "bra",
    "brn",
    "bvc",
    "bvs",
}
LONG_BRANCHES = {
    "lbcc",
    "lbcs",
    "lbeq",
    "lbge",
    "lbgt",
    "lbhi",
    "lble",
    "lbls",
    "lblt",
    "lbmi",
    "lbne",
    "lbpl",
    "lbra",
    "lbrn",
    "lbvc",
    "lbvs",
}
UNCONDITIONAL_BRANCHES = {"bra", "lbra"}

MNEMONIC = re.compile(r"^(?:[a-z][a-z0-9]*)$")


class Record(NamedTuple):
    filename: str
    source: str
    source_offset: int | None
    size: int
    processor: str
    cpu_address: int | None
    kind: str
    page_type: int | None
    sub_page: int | None
    sha256: str
    duplicate_of: str
    note: str
    tag: int | None = None
    segment_offset: int | None = None
    length: int | None = None

    @property
    def stem(self) -> str:
        return self.filename.removesuffix(".bin")

    @property
    def end(self) -> int:
        if self.cpu_address is None:
            raise ValueError(f"{self.filename}: record has no CPU address")
        return self.cpu_address + self.size - 1


class Insn(NamedTuple):
    address: int
    mnemonic: str
    operand: str
    size: int
    data: bytes


class Entry(NamedTuple):
    address: int
    record: str
    kind: str
    evidence: str


class Seed(NamedTuple):
    address: int
    record: str
    kind: str
    evidence: str


class Edge(NamedTuple):
    caller: int
    caller_function: str
    target: int
    kind: str
    record: str
    target_record: str
    processor: str = "6809"


class Conflict(NamedTuple):
    address: int
    existing: int


# Verified routine entries that are not reached from a vector through a direct path.
KNOWN_OS_ROUTINES = (
    Entry(
        0x88D6,
        OS_RECORD_STEM,
        "page_search",
        "walks the page list at $FF52 and checks the AA55 signature",
    ),
)


@dataclass(frozen=True)
class Listing:
    name: str
    record: Record
    text: str
    instructions: int
    data_bytes: int
    edges: tuple[Edge, ...]
    indirect: tuple[int, ...]
    linear: bool
    instruction_addresses: tuple[int, ...]
    instruction_ranges: tuple[tuple[int, int], ...]
    conflicts: tuple[Conflict, ...] = ()


def hex_address(address: int) -> str:
    return f"0x{address:04x}"


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_manifest(firmware: Path) -> list[Record]:
    path = firmware / "manifest.csv"
    if not path.is_file():
        raise SystemExit(f"missing {path}; run make firmware")
    records = []
    with path.open(newline="") as fh:
        for row in csv.DictReader(fh):
            records.append(
                Record(
                    filename=row["filename"],
                    source=row["source"],
                    source_offset=(
                        int(row["source_offset"], 0) if row["source_offset"] else None
                    ),
                    size=int(row["size"]),
                    processor=row["processor"],
                    cpu_address=(
                        int(row["cpu_address"], 0) if row["cpu_address"] else None
                    ),
                    kind=row["kind"],
                    page_type=int(row["page_type"], 0) if row["page_type"] else None,
                    sub_page=int(row["sub_page"], 0) if row["sub_page"] else None,
                    sha256=row["sha256"],
                    duplicate_of=row["duplicate_of"],
                    note=row["note"],
                    tag=int(row["tag"], 0) if row["tag"] else None,
                    segment_offset=(
                        int(row["segment_offset"], 0) if row["segment_offset"] else None
                    ),
                    length=int(row["length"]) if row["length"] else None,
                )
            )
    return records


def check_records(firmware: Path, records: list[Record]) -> None:
    for record in records:
        if record.kind in ("empty", "fill"):
            continue
        if record.tag is not None and record.kind != "dsp-program":
            continue
        path = firmware / record.filename
        if not path.is_file():
            raise SystemExit(f"missing record {path}")
        data = path.read_bytes()
        if len(data) != record.size:
            raise SystemExit(
                f"{record.filename}: {len(data)} bytes, manifest {record.size}"
            )
        if sha256(data) != record.sha256:
            raise SystemExit(f"{record.filename}: SHA-256 does not match the manifest")


def read_vectors(os_data: bytes) -> list[Entry]:
    entries = []
    for name, cpu_address in VECTORS:
        offset = cpu_address - OS_BASE
        target = int.from_bytes(os_data[offset : offset + 2], "big")
        if OS_BASE <= target < OS_BASE + OS_SIZE:
            record = OS_RECORD_STEM
        elif 0x6000 <= target < OS_BASE:
            record = "ram"
        else:
            raise SystemExit(
                f"{name} vector at ${cpu_address:04X} points outside ROM and RAM: "
                f"${target:04X}"
            )
        entries.append(Entry(target, record, name, f"vector at ${cpu_address:04X}"))
    return entries


def read_service_table(os_data: bytes) -> tuple[list[Entry], dict[int, int]]:
    entries = []
    slots = {}
    for slot in range(SERVICE_TABLE_START, SERVICE_TABLE_END, 2):
        target = int.from_bytes(os_data[slot - OS_BASE : slot - OS_BASE + 2], "big")
        if not 0x8400 <= target <= 0xFFFF:
            raise SystemExit(
                f"service table slot ${slot:04X} points outside the OS: ${target:04X}"
            )
        slots[slot] = target
        entries.append(Entry(target, OS_RECORD_STEM, "service", f"${slot:04X}"))
    code = os_data[SERVICE_TABLE_END - OS_BASE : SERVICE_TABLE_END - OS_BASE + 2]
    if code != SERVICE_TABLE_CODE:
        raise SystemExit(
            f"service table does not end at ${SERVICE_TABLE_END:04X}: {code.hex()}"
        )
    return entries, slots


def page_entry_points(record: Record, data: bytes) -> list[Entry]:
    entries = []
    for segment in segments.parse_page(data, record.filename):
        kind = segments.kind(segment.tag, segment.payload)
        if kind != "code":
            continue
        entries.append(
            Entry(
                segment.offset + segments.HEADER_SIZE,
                record.stem,
                f"code_{segment.tag:04x}",
                f"code segment 0x{segment.tag:04x} at page offset 0x{segment.offset:05x}",
            )
        )
    return entries


def build_entries(
    os_entries: list[Entry],
    service_entries: list[Entry],
    records: list[Record],
    firmware: Path,
) -> list[Entry]:
    entries = list(os_entries) + list(service_entries) + list(KNOWN_OS_ROUTINES)
    for record in records:
        if (
            record.tag is not None
            or record.processor != "6809"
            or record.kind != "code"
        ):
            continue
        data = (firmware / record.filename).read_bytes()
        entries.extend(page_entry_points(record, data))
    return sorted(entries, key=lambda entry: (entry.record, entry.address))


def build_seeds(entries: list[Entry], records: list[Record]) -> list[Seed]:
    known_records = {
        record.stem
        for record in records
        if record.processor == "6809" and record.kind in ("os", "code")
    }
    seeds = [
        Seed(entry.address, entry.record, entry.kind, entry.evidence)
        for entry in entries
        if entry.record in known_records
    ]
    have_seeds = {seed.record for seed in seeds}
    for record in records:
        if (
            record.tag is not None
            or record.processor != "6809"
            or record.kind != "code"
        ):
            continue
        if record.stem not in have_seeds:
            seeds.append(
                Seed(
                    record.cpu_address or 0,
                    record.stem,
                    "linear_sweep",
                    "no known entry points; whole page swept linearly, unverified",
                )
            )
    return seeds


def decode_one(data: bytes, offset: int, base: int) -> Insn | None:
    insn = next(md.disasm(data[offset : offset + 8], base + offset), None)
    if insn is None or insn.size == 0 or not MNEMONIC.match(insn.mnemonic):
        return None
    if insn.mnemonic.startswith("fcb"):
        return None
    return Insn(insn.address, insn.mnemonic, insn.op_str, insn.size, insn.bytes)


def direct_target(operand: str) -> int | None:
    match = re.fullmatch(r">?\$([0-9a-fA-F]+)", operand.strip())
    return int(match.group(1), 16) if match else None


def indirect_address(operand: str) -> int | None:
    match = re.fullmatch(r"\[\$([0-9a-fA-F]+)\]", operand.strip())
    return int(match.group(1), 16) if match else None


def target_record(record: Record, target: int, os_stem: str) -> str:
    if record.cpu_address is None:
        return ""
    if record.cpu_address <= target <= record.end:
        return record.stem
    if record.kind == "code" and OS_BASE <= target < OS_BASE + OS_SIZE:
        return os_stem
    return ""


def rom_word(record: Record, data: bytes, os_data: bytes, address: int) -> int | None:
    base = record.cpu_address or 0
    if base <= address <= record.end - 1:
        offset = address - base
        return int.from_bytes(data[offset : offset + 2], "big")
    if OS_BASE <= address < OS_BASE + OS_SIZE - 1:
        offset = address - OS_BASE
        return int.from_bytes(os_data[offset : offset + 2], "big")
    return None


def inline_skip(rule: InlineRule, data: bytes, offset: int) -> int | None:
    if rule.size is not None:
        if callable(rule.size):
            if offset >= len(data):
                return None
            return rule.size(data[offset:])
        return rule.size
    terminator = rule.terminator or b""
    cursor = offset
    while cursor + len(terminator) <= len(data):
        if data[cursor : cursor + len(terminator)] == terminator:
            return cursor + len(terminator) - offset
        cursor += rule.entry_size
    return None


def walk(record: Record, data: bytes, seeds: list[Seed], os_stem: str, os_data: bytes):
    base = record.cpu_address or 0
    reached: dict[int, Insn] = {}
    occupied: dict[int, int] = {}
    edges: dict[tuple[int, int, str], Edge] = {}
    indirect: set[int] = set()
    conflicts: set[Conflict] = set()
    pending = [seed.address for seed in seeds if seed.kind != "linear_sweep"]
    function_starts = {seed.address for seed in seeds if seed.kind != "linear_sweep"}
    seen_pending = set(pending)

    while pending:
        address = pending.pop()
        while base <= address <= record.end:
            if address in reached:
                break
            if address in occupied:
                conflicts.add(Conflict(address, occupied[address]))
                break
            insn = decode_one(data, address - base, base)
            if insn is None:
                break
            end_address = insn.address + insn.size - 1
            overlap = next(
                (
                    occupied[byte]
                    for byte in range(insn.address, end_address + 1)
                    if byte in occupied
                ),
                None,
            )
            if overlap is not None:
                conflicts.add(Conflict(insn.address, overlap))
                break
            reached[address] = insn
            for byte in range(insn.address, end_address + 1):
                occupied[byte] = address
            mnemonic = insn.mnemonic
            operand = insn.operand
            target = direct_target(operand)
            next_address = address + insn.size

            if mnemonic in UNCONDITIONAL_BRANCHES:
                if target is not None and base <= target <= record.end:
                    address = target
                    continue
                break

            if mnemonic in SHORT_BRANCHES or mnemonic in LONG_BRANCHES:
                if (
                    target is not None
                    and base <= target <= record.end
                    and target not in seen_pending
                ):
                    pending.append(target)
                    seen_pending.add(target)
                address = next_address
                continue

            if mnemonic in CALL_MNEMONICS:
                indirect_target = indirect_address(operand) if target is None else None
                resolved = (
                    rom_word(record, data, os_data, indirect_target)
                    if indirect_target is not None
                    else None
                )
                call_target = target if target is not None else resolved
                if call_target is not None:
                    kind = mnemonic if target is not None else "jsr-indirect"
                    hit = target_record(record, call_target, os_stem)
                    edges[(address, call_target, kind)] = Edge(
                        address, "", call_target, kind, record.stem, hit
                    )
                    if hit == record.stem:
                        function_starts.add(call_target)
                        if call_target not in seen_pending:
                            pending.append(call_target)
                            seen_pending.add(call_target)
                else:
                    indirect.add(address)
                skip = 0
                rule = INLINE_ARGS.get(call_target) if call_target is not None else None
                if rule is not None:
                    size = inline_skip(rule, data, next_address - base)
                    if size is None:
                        raise SystemExit(
                            f"{record.filename}: no inline data after "
                            f"${address:04X} ({rule.comment})"
                        )
                    skip = size
                address = next_address + skip
                continue

            if mnemonic in JUMP_MNEMONICS:
                indirect_target = indirect_address(operand) if target is None else None
                resolved = (
                    rom_word(record, data, os_data, indirect_target)
                    if indirect_target is not None
                    else None
                )
                jump_target = target if target is not None else resolved
                if jump_target is not None:
                    kind = "jmp" if target is not None else "jmp-indirect"
                    hit = target_record(record, jump_target, os_stem)
                    edges[(address, jump_target, kind)] = Edge(
                        address, "", jump_target, kind, record.stem, hit
                    )
                    if hit == record.stem:
                        address = jump_target
                        continue
                else:
                    indirect.add(address)
                break

            if mnemonic in ("rts", "rti"):
                break
            if mnemonic in ("puls", "pulu") and "pc" in {
                part.strip() for part in operand.split(",")
            }:
                break
            address = next_address

    starts = sorted(function_starts)
    for key, edge in list(edges.items()):
        position = bisect_right(starts, edge.caller) - 1
        caller_function = hex_address(starts[position]) if position >= 0 else ""
        edges[key] = edge._replace(caller_function=caller_function)
    return reached, edges, indirect, tuple(sorted(conflicts))


def linear_sweep(record: Record, data: bytes):
    base = record.cpu_address or 0
    reached: dict[int, Insn] = {}
    offset = 0
    while offset < len(data):
        insn = decode_one(data, offset, base)
        if insn is None:
            offset += 1
            continue
        reached[insn.address] = insn
        offset += insn.size
    return reached


def format_instruction(insn: Insn) -> str:
    return (
        f"{insn.address:04X}  {insn.data.hex():<10} "
        f"{insn.mnemonic} {insn.operand}".rstrip()
    )


def format_data(address: int, data: bytes) -> str:
    values = ",".join(f"${byte:02x}" for byte in data)
    return f"{address:04X}  {'':<10} fcb {values}"


def format_word(address: int, value: int) -> str:
    return f"{address:04X}  {'':<10} fdb ${value:04x}"


def labels_at(entries: list[Entry], seeds: list[Seed]) -> dict[int, list[str]]:
    labels: dict[int, list[str]] = {}

    def add(address: int, kind: str) -> None:
        names = labels.setdefault(address, [])
        if kind not in names:
            names.append(kind)

    for entry in entries:
        add(entry.address, entry.kind)
    for seed in seeds:
        if seed.kind != "vector" and seed.kind != "linear_sweep":
            add(seed.address, seed.kind)
    return labels


def recursive_listing(
    record: Record,
    data: bytes,
    seeds: list[Seed],
    entries: list[Entry],
    os_data: bytes,
    service_slots: dict[int, int],
) -> Listing:
    reached, edges, indirect, conflicts = walk(
        record, data, seeds, OS_RECORD_STEM, os_data
    )
    labels = labels_at(entries, seeds)
    base = record.cpu_address or 0
    lines = []
    offset = 0
    code_addresses = set(reached)
    while offset < len(data):
        address = base + offset
        insn = reached.get(address)
        if insn is not None:
            for label in labels.get(address, ()):
                lines.append(f"{label}:")
            lines.append(format_instruction(insn))
            if address in indirect:
                lines.append("; indirect jump not followed")
            offset += insn.size
            continue
        target = service_slots.get(address) if record.kind == OS_RECORD_KIND else None
        if target is not None:
            lines.append(f"service_{address:04X}: ; -> ${target:04X}")
            lines.append(format_word(address, target))
            offset += 2
            continue
        run_start = offset
        while offset < len(data) and base + offset not in code_addresses:
            if record.kind == OS_RECORD_KIND and base + offset in service_slots:
                break
            offset += 1
        run = data[run_start:offset]
        for start in range(0, len(run), 16):
            lines.append(format_data(base + run_start + start, run[start : start + 16]))
    if conflicts:
        lines.append("")
        lines.append("; conflicts")
        for conflict in conflicts:
            lines.append(
                f"; ${conflict.address:04X} overlaps instruction at "
                f"${conflict.existing:04X}; kept the first"
            )
    text = "\n".join(lines) + "\n"
    return Listing(
        name=record.stem,
        record=record,
        text=text,
        instructions=len(reached),
        data_bytes=len(data) - sum(insn.size for insn in reached.values()),
        edges=tuple(edges.values()),
        indirect=tuple(sorted(indirect)),
        linear=False,
        instruction_addresses=tuple(sorted(reached)),
        instruction_ranges=tuple(
            (insn.address, insn.size)
            for insn in sorted(reached.values(), key=lambda item: item.address)
        ),
        conflicts=conflicts,
    )


def sweep_listing(record: Record, data: bytes) -> Listing:
    base = record.cpu_address or 0
    reached = linear_sweep(record, data)
    code_addresses = {
        address + index
        for address, insn in reached.items()
        for index in range(insn.size)
    }
    lines = []
    offset = 0
    while offset < len(data):
        address = base + offset
        insn = reached.get(address)
        if insn is not None:
            lines.append(format_instruction(insn))
            offset += insn.size
            continue
        run_start = offset
        while offset < len(data) and base + offset not in code_addresses:
            offset += 1
        for start in range(0, offset - run_start, 16):
            lines.append(
                format_data(
                    base + run_start + start,
                    data[run_start + start : min(run_start + start + 16, offset)],
                )
            )
    return Listing(
        name=record.stem,
        record=record,
        text="\n".join(lines) + "\n",
        instructions=len(reached),
        data_bytes=len(data) - sum(insn.size for insn in reached.values()),
        edges=(),
        indirect=(),
        linear=True,
        instruction_addresses=tuple(sorted(reached)),
        instruction_ranges=tuple(
            (insn.address, insn.size)
            for insn in sorted(reached.values(), key=lambda item: item.address)
        ),
    )


def listing_header(listing: Listing, seeds: list[Seed], entries: list[Entry]) -> str:
    record = listing.record
    if record.cpu_address is None:
        origin = f"; {record.source}, {record.size} bytes"
    elif record.source_offset is None:
        origin = (
            f"; {record.source}, {record.size} bytes, CPU ${record.cpu_address:04X}"
        )
    else:
        origin = (
            f"; {record.source} at 0x{record.source_offset:05x}, {record.size} bytes, "
            f"CPU ${record.cpu_address:04X}"
        )
    lines = [f"; {record.filename}", origin]
    if record.processor == "tms32010":
        lines.append("; TMS32010 linear disassembly")
    elif listing.linear:
        lines.append("; linear sweep, unverified")
    else:
        lines.append(f"; recursive descent from {len(seeds)} seeds")
    if entries:
        lines.append(
            "; entries: "
            + ", ".join(f"{entry.kind} ${entry.address:04X}" for entry in entries)
        )
    lines.append("")
    return "\n".join(lines)


def write_asm(
    output: Path, listing: Listing, seeds: list[Seed], entries: list[Entry]
) -> None:
    text = listing_header(listing, seeds, entries) + listing.text
    (output / "asm" / f"{listing.name}.asm").write_text(text)


def rom_label(source: str) -> str:
    name = Path(source).name
    for rom, filename in ROM_FILES.items():
        if name == filename:
            return rom
    raise SystemExit(f"no ROM label for {source}")


def region_name(record: Record) -> str:
    if record.tag is None or record.kind == "dsp-program":
        return record.stem
    return f"seg_{record.tag:04x}_{rom_label(record.source)}_{record.source_offset:05x}"


def ensure_dsp_dasm() -> str:
    if not DSP_DASM.is_file():
        done = subprocess.run(
            ["make", "-C", str(RE_ROOT / "tools")],
            capture_output=True,
            text=True,
            timeout=DSP_TIMEOUT,
            check=False,
        )
        if done.returncode != 0:
            raise SystemExit(f"could not build {DSP_DASM}: {done.stderr}")
    if not DSP_DASM.is_file():
        raise SystemExit(f"missing DSP disassembler {DSP_DASM}")
    return str(DSP_DASM)


def dsp_disassembly(record: Record, firmware: Path) -> str:
    tool = ensure_dsp_dasm()
    origin = record.cpu_address or 0
    done = subprocess.run(
        [tool, "--origin", f"0x{origin:x}", str(firmware / record.filename)],
        capture_output=True,
        text=True,
        timeout=DSP_TIMEOUT,
        check=False,
    )
    if done.returncode != 0:
        raise SystemExit(f"{record.filename}: {done.stderr}")
    return done.stdout


DSP_LINE = re.compile(
    r"^([0-9A-F]{4}):\s+((?:[0-9A-F]{4}\s+)+)([a-z][a-z0-9]*)\s*(.*)$"
)
DSP_TARGET = re.compile(r"^([0-9A-Fa-f]{4})h$")


def parse_dsp_edges(record: Record, text: str) -> tuple[list[Edge], list[int]]:
    origin = record.cpu_address or 0
    end = origin + record.size // 2
    edges = []
    addresses = []
    for line in text.splitlines():
        match = DSP_LINE.match(line)
        if match is None:
            continue
        address = int(match.group(1), 16)
        addresses.append(address)
        mnemonic = match.group(3).lower()
        if mnemonic not in DSP_BRANCHES:
            continue
        target_match = DSP_TARGET.match(match.group(4).strip())
        if target_match is None:
            continue
        target = int(target_match.group(1), 16)
        edges.append(
            Edge(
                address,
                hex_address(origin),
                target,
                mnemonic,
                record.stem,
                record.stem if origin <= target < end else "",
                "tms32010",
            )
        )
    return edges, addresses


def dsp_listing(record: Record, firmware: Path) -> Listing:
    text = dsp_disassembly(record, firmware)
    edges, addresses = parse_dsp_edges(record, text)
    return Listing(
        name=record.stem,
        record=record,
        text=text,
        instructions=len(addresses),
        data_bytes=0,
        edges=tuple(edges),
        indirect=(),
        linear=True,
        instruction_addresses=tuple(addresses),
        instruction_ranges=(),
    )


def write_segments(output: Path, records: list[Record]) -> None:
    with (output / "segments.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("rom", "page", "offset", "tag", "length", "kind"))
        for record in records:
            if record.tag is None or record.segment_offset is None:
                continue
            page = (record.source_offset or 0) - record.segment_offset
            writer.writerow(
                (
                    rom_label(record.source),
                    f"0x{page:05x}",
                    f"0x{record.segment_offset:05x}",
                    f"0x{record.tag:04x}",
                    record.length,
                    record.kind,
                )
            )


def write_memory_map(output: Path, records: list[Record]) -> None:
    with (output / "memory_map.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(
            (
                "region",
                "processor",
                "cpu_address",
                "size",
                "kind",
                "source",
                "notes",
            )
        )
        for record in records:
            writer.writerow(
                (
                    region_name(record),
                    record.processor,
                    ""
                    if record.cpu_address is None
                    else hex_address(record.cpu_address),
                    record.size,
                    record.kind,
                    record.source,
                    record.note,
                )
            )


def write_entrypoints(output: Path, entries: list[Entry]) -> None:
    with (output / "entrypoints.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("address", "record", "kind", "evidence"))
        for entry in entries:
            writer.writerow(
                (hex_address(entry.address), entry.record, entry.kind, entry.evidence)
            )


def write_seeds(output: Path, seeds: list[Seed]) -> None:
    with (output / "seeds.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("address", "record", "kind", "evidence"))
        for seed in seeds:
            writer.writerow(
                (hex_address(seed.address), seed.record, seed.kind, seed.evidence)
            )


def write_callgraph(
    output: Path, listings: list[Listing], entries: list[Entry]
) -> None:
    graph = output / "callgraph"
    graph.mkdir(parents=True, exist_ok=True)
    edges = [edge for listing in listings for edge in listing.edges]

    with (graph / "direct_calls.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(
            (
                "caller",
                "caller_function",
                "target",
                "kind",
                "record",
                "target_record",
                "processor",
            )
        )
        for edge in edges:
            writer.writerow(
                (
                    hex_address(edge.caller),
                    edge.caller_function,
                    hex_address(edge.target),
                    edge.kind,
                    edge.record,
                    edge.target_record,
                    edge.processor,
                )
            )

    functions: dict[tuple[int, str, str], list[int]] = {}
    for entry in entries:
        if entry.kind == "service":
            functions.setdefault((entry.address, entry.record, "6809"), [])
    for edge in edges:
        if edge.kind not in CALL_MNEMONICS and edge.kind not in (
            "call",
            "jsr-indirect",
        ):
            continue
        if edge.target_record:
            functions.setdefault(
                (edge.target, edge.target_record, edge.processor), []
            ).append(edge.caller)
    with (graph / "functions.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(
            ("target", "record", "incoming_direct_calls", "first_caller", "processor")
        )
        for (target, record, processor), callers in sorted(functions.items()):
            writer.writerow(
                (
                    hex_address(target),
                    record,
                    len(callers),
                    hex_address(min(callers)) if callers else "",
                    processor,
                )
            )

    labels: dict[int, list[str]] = {}
    for entry in entries:
        labels.setdefault(entry.address, []).append(entry.kind)
    nodes = (
        {edge.caller for edge in edges} | {edge.target for edge in edges} | set(labels)
    )
    lines = [
        "digraph direct_calls {",
        '  rankdir="LR";',
        '  node [shape="box", fontname="monospace", fontsize=9];',
    ]
    for address in sorted(nodes):
        text = hex_address(address)
        if address in labels:
            text += ":" + ",".join(labels[address])
        lines.append(f'  "{hex_address(address)}" [label="{text}"];')
    for edge in edges:
        lines.append(
            f'  "{hex_address(edge.caller)}" -> "{hex_address(edge.target)}" '
            f'[label="{edge.kind}"];'
        )
    lines.append("}")
    (graph / "direct_calls.dot").write_text("\n".join(lines) + "\n")


def write_pals(output: Path, source: Path) -> int:
    pal_dir = output / "pal"
    pal_dir.mkdir(parents=True, exist_ok=True)
    written = 0
    for filename in ("PALS1-4.U56.jed", "PALS2-6.U103.jed"):
        text = decode_pal.decode_file(source / filename)
        (pal_dir / f"{filename.removesuffix('.jed')}.eqn").write_text(text)
        written += len(text.splitlines())
        print(f"pal: {filename} -> pal/{filename.removesuffix('.jed')}.eqn")
    return written


def report(listings: list[Listing], entries: list[Entry], seeds: list[Seed]) -> None:
    print("disassembly:")
    for listing in listings:
        if listing.record.processor == "tms32010":
            print(f"  {listing.name:28s} {listing.instructions:6d} instr (tms32010)")
            continue
        suffix = " (linear sweep, unverified)" if listing.linear else ""
        code_bytes = listing.record.size - listing.data_bytes
        share = 100 * code_bytes / listing.record.size
        print(
            f"  {listing.name:28s} {listing.instructions:6d} instr "
            f"{code_bytes:6d} code bytes {share:5.1f}% "
            f"{listing.data_bytes:6d} data bytes{suffix}"
        )
    edges = [edge for listing in listings for edge in listing.edges]
    conflicts = sum(len(listing.conflicts) for listing in listings)
    print(f"instructions: {sum(listing.instructions for listing in listings)}")
    print(f"direct call/jump edges: {len(edges)}")
    print(f"conflicts: {conflicts}")
    print(f"entry points: {len(entries)}")
    print(f"seeds: {len(seeds)}")


def run_checks(listings: list[Listing], entries: list[Entry], output: Path) -> None:
    by_name = {listing.name: listing for listing in listings}
    if OS_RECORD_STEM not in by_name:
        raise SystemExit(f"no {OS_RECORD_STEM} in the manifest")
    os_listing = by_name[OS_RECORD_STEM]
    for address in (0x8400, 0x88D6):
        if address not in os_listing.instruction_addresses:
            raise SystemExit(f"OS listing has no instruction at ${address:04X}")
    for entry in entries:
        listing = by_name.get(entry.record)
        if listing is None:
            continue
        if entry.address not in listing.instruction_addresses:
            raise SystemExit(
                f"{entry.kind}: ${entry.address:04X} is not an instruction start"
            )
    for listing in listings:
        if listing.linear and listing.record.processor == "6809":
            text = (output / "asm" / f"{listing.name}.asm").read_text()
            if "; linear sweep, unverified" not in text:
                raise SystemExit(f"{listing.name}: linear sweep marker missing")
    for listing in listings:
        if listing.record.processor != "6809":
            continue
        previous_end = -1
        for address, size in listing.instruction_ranges:
            if address <= previous_end:
                raise SystemExit(
                    f"{listing.name}: instruction at ${address:04X} overlaps "
                    f"the previous one ending at ${previous_end:04X}"
                )
            previous_end = address + size - 1
    conflicts = sum(len(listing.conflicts) for listing in listings)
    print(
        "checks: OS vectors read, $8400/$88D6 reached, entry points are "
        f"instruction starts, no overlaps, {conflicts} conflicts kept first"
    )


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--firmware", type=Path, default=DEFAULT_FIRMWARE)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    records = read_manifest(args.firmware)
    check_records(args.firmware, records)
    os_record = next(
        (record for record in records if record.kind == OS_RECORD_KIND), None
    )
    if os_record is None:
        raise SystemExit("manifest has no OS record")
    os_data = (args.firmware / os_record.filename).read_bytes()

    service_entries, service_slots = read_service_table(os_data)
    entries = build_entries(
        read_vectors(os_data), service_entries, records, args.firmware
    )
    seeds = build_seeds(entries, records)
    seeds_by_record: dict[str, list[Seed]] = {}
    for seed in seeds:
        seeds_by_record.setdefault(seed.record, []).append(seed)
    entries_by_record: dict[str, list[Entry]] = {}
    for entry in entries:
        entries_by_record.setdefault(entry.record, []).append(entry)

    (args.output / "asm").mkdir(parents=True, exist_ok=True)
    (args.output / "callgraph").mkdir(parents=True, exist_ok=True)

    listings = []
    for record in records:
        if (
            record.tag is not None
            or record.processor != "6809"
            or record.kind not in ("os", "code")
        ):
            continue
        data = (args.firmware / record.filename).read_bytes()
        record_seeds = seeds_by_record.get(record.stem, [])
        if any(seed.kind == "linear_sweep" for seed in record_seeds):
            listing = sweep_listing(record, data)
        else:
            listing = recursive_listing(
                record,
                data,
                record_seeds,
                entries_by_record.get(record.stem, []),
                os_data,
                service_slots,
            )
        write_asm(
            args.output, listing, record_seeds, entries_by_record.get(record.stem, [])
        )
        listings.append(listing)

    for record in records:
        if record.processor != "tms32010" or record.kind not in (
            "dsp-program",
            "boot-prom",
        ):
            continue
        listing = dsp_listing(record, args.firmware)
        write_asm(args.output, listing, [], [])
        listings.append(listing)

    write_segments(args.output, records)
    write_memory_map(args.output, records)
    write_entrypoints(args.output, entries)
    write_seeds(args.output, seeds)
    write_callgraph(args.output, listings, entries)
    write_pals(args.output, args.firmware)

    run_checks(listings, entries, args.output)
    report(listings, entries, seeds)
    print(f"written to {args.output}/")
    return 0


if __name__ == "__main__":
    sys.exit(main())
