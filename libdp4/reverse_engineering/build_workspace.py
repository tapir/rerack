#!/usr/bin/env python3
"""Extract the DP/4 firmware's records and build the analysis workspace.

Verifies `firmware/manifest.csv` and its two images by size and SHA-256, then
writes under the output directory: every factory-preset record as its own file,
the typed load stream each of the OS's 62 algorithm descriptors names and the
instruction image that stream builds, address-correct HD6303 and
per-algorithm ESP listings, the descriptors as a table, a memory map, entry
points, Ghidra seeds, the candidate direct-call graph and a manifest of every
record written.

The HD6303 listing comes from MAME's unidasm and is cross-checked against
Capstone's M680X 6301 decoder. The two are compared and the disagreements
reported: a linear sweep over a ROM is not evidence that every byte is code.

Standard library Python except Capstone.
"""

import argparse
import csv
import hashlib
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
DEFAULT_INPUT = RE_ROOT / "firmware"
DEFAULT_OUTPUT = RE_ROOT
TOOL_TIMEOUT = 300

OS_RECORD = "os_8000.bin"
UCODE_RECORD = "ucode.bin"
OS_SIZE = 32768
OS_SHA256 = "664c7c0f89ca9a4055bc5d19b84e5f561065dd44ee8dd3282f87ac2e1d7c2465"
OS_BASE = 0x8000
OS_END = OS_BASE + OS_SIZE - 1
UCODE_SIZE = 131072
UCODE_SHA256 = "392f689ef2b9b2fcdfe0ce021fc8b5ea04d609fe5ce1d4928f47a321d7311302"

# The eight interrupt vectors of a 6801/6303, at CPU $FFF0 in table order.
VECTOR_OFFSET = 0x7FF0
VECTORS = (
    ("sci", 0xB91D),
    ("tof", 0x84E4),
    ("ocf", 0x838A),
    ("icf", 0xADE5),
    ("irq1", 0x8699),
    ("swi", 0x84CD),
    ("nmi", 0x84E4),
    ("reset", 0x84E4),
)
# What the reset vector targets: clr $0006, lds #$510C, ldaa #$40, staa $14 (RAM
# control), ldaa #$ff. This is what makes $84E4 the OS start rather than a guess.
OS_START = 0x84E4
OS_START_PREFIX = bytes.fromhex("7f06008e510c8640971486ff")

ALGORITHM_TABLE = 0x4F4B
ALGORITHM_COUNT = 62
ALGORITHM_NAME_BYTES = 14
ALGORITHM_NAMES_SIZE = ALGORITHM_COUNT * ALGORITHM_NAME_BYTES

# OS $8CAD picks an algorithm's descriptor by number: ldx #$CECB, abx, abx,
# ldd 0,x. The descriptor names the algorithm's parameter list and its program;
# OS $C20C reads +7/+9 of it, selects that ROM bank, then walks the stream.
DESCRIPTOR_TABLE = 0xCECB
DESCRIPTOR_POINTER = 2
DESCRIPTOR_SIZE = 12
DESCRIPTOR_HANDLER = 0
DESCRIPTOR_AUX = 2
DESCRIPTOR_PARAM_LIST = 4
DESCRIPTOR_PARAM_COUNT = 6
DESCRIPTOR_STREAM = 7
DESCRIPTOR_BANK = 9
DESCRIPTOR_UNKNOWN = 10

# Factory preset sets: two same-shaped sets of 50-record classes, each class at
# "base + relative" with a fixed stride. The first byte repeats the record size
# as a layout tag, then a 16-byte name, then the record body.
PRESET_BASES = (0x0000, 0x16000)
PRESET_GROUPS = (
    (0x0000, 0x33, "1U"),
    (0x09F6, 0x57, "2U"),
    (0x2000, 0x9E, "3U"),
    (0x4000, 0xA3, "4U"),
)
PRESET_RECORDS = 50
# One 4U record carries 0xE0 instead of 0xA3. Its offset, stride and name fit its
# neighbours, so it is a real record and is kept with the mismatch recorded.
PRESET_TAG_ANOMALY = 0x4847
PRESET_NAME_BYTES = 16

# The ESP host port takes a typed load stream: 0x45 plus two bytes, 0x00 plus four
# bytes, then blocks of 1 (GPR+instruction), 2 (instruction), 3 (GPR) or 4
# (register+value) steps, ending at 0xFF. OS $C2D2 walks it exactly that way:
# the next tag of a 0x45 record is at +3 and of a 0x00 record at +5.
ESP_HEADER_TAG = 0x45
ESP_HEADER_BYTES = 3
ESP_SETUP_TAG = 0x00
ESP_SETUP_BYTES = 5
ESP_END_TAG = 0xFF
ESP_BLOCK_WIDTHS = {1: 9, 2: 6, 3: 3}
ESP_PATCH_TAG = 4
ESP_PATCH_BYTES = 4
ESP_WORD = 6
ESP_GPR_BYTES = 3
ESP_NOP = bytes.fromhex("ffffffff9040")
# The chip holds 160 instructions per sample period, so a count above that is a
# byte pattern in data rather than a program.
ESP_MAX_INSTRUCTIONS = 160
# The normal load path drops host writes to select 79..85; the multi-chip path
# remaps them instead. The canonical image keeps every instruction either way.
ESP_SKIPPED_SELECTS = range(0x4F, 0x56)
# The $2000..$3FFF window shows one 8 KiB bank of ucode.bin; a descriptor's
# stream address lies inside it and its bank is the low nibble of latch $0600.
ESP_WINDOW = 0x2000
ESP_BANK_BYTES = 0x2000
# OS $C247 copies this stream into selects 79..85 of every normal load (ldx
# #$221B in bank 3): fourteen 7-word serial-I/O tails. No descriptor names it.
TAIL_LIBRARY = 0x621B

# MAME's 6803 disassembler subtype marks aim/oim/eim/tim/xgdx/slp illegal; the
# 6301 subtype decodes the full HD6303 set and the HD6303R is a 6301-class part.
# es5510 reads 6 big-endian instruction bytes, unlike es5510gpr's 3+6.
HOST_ARCH = "hd6301"
ESP_ARCH = "es5510"
ESP_BASE = 0x0

CALL_MNEMONICS = ("jsr", "bsr")
BRANCH_MNEMONICS = {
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
JUMP_MNEMONIC = "jmp"
# Call-target classification: inside the OS image's 0x8000..0xffff, or elsewhere.
IN_OS = "os"
EXTERNAL = "external"

# The two decoders spell some opcodes differently; compare in Capstone's terms.
MNEMONIC_ALIASES = {
    "lda": "ldaa",
    "sta": "staa",
    "ldb": "ldab",
    "stb": "stab",
    "ora": "oraa",
    "orb": "orab",
    "cmpx": "cpx",
    "_std": "std",
    "illegal": "fcb",
}
# Capstone reports an opcode it cannot decode as `fcb`, MAME as `illegal`.
UNDECODED = "fcb"

# unidasm prints "<pc>: <raw bytes>  <instruction>". The raw bytes are the only
# leading tokens made of hex digits alone, so they can be dropped positionally;
# the PC column width varies with the file size, so it is parsed, not assumed.
LISTING_LINE = re.compile(r"^([0-9a-fA-F]+):\s*(.*?)\s*$")
LISTING_RAW_BYTE = re.compile(r"^[0-9a-fA-F]{1,2}$")
LISTING_COMMENT = ";"
SLUG_SEPARATORS = re.compile(r"[^a-z0-9]+")

MANIFEST_COLUMNS = (
    "filename",
    "source",
    "processor",
    "address",
    "offset",
    "size",
    "sha256",
    "kind",
    "algorithm",
    "name",
    "notes",
)
ALGORITHM_COLUMNS = (
    "index",
    "name",
    "descriptor",
    "handler",
    "aux",
    "param_list",
    "param_count",
    "stream_address",
    "bank",
    "ucode_offset",
    "stream_bytes",
    "slots",
    "highest_slot",
    "end_slots",
    "shares_stream_with",
)
MAP_COLUMNS = (
    "region",
    "processor",
    "address",
    "offset",
    "size",
    "kind",
    "source",
    "notes",
)


class Insn(NamedTuple):
    address: int
    mnemonic: str
    operand: str


class Edge(NamedTuple):
    caller: int
    target: int
    mnemonic: str
    status: str


class Descriptor(NamedTuple):
    index: int
    address: int
    handler: int
    aux: int
    param_list: int
    param_count: int
    stream_address: int
    bank: int
    unknown: int
    stream_offset: int


class Image(NamedTuple):
    """One named typed stream, the image it builds and where that is written."""

    stem: str
    start: int
    end: int
    stream: bytes
    words: bytes
    slots: int
    highest_slot: int
    drained: bool
    note: str
    # Set for the algorithms a descriptor names, left empty for the tail library.
    index: int | None = None
    name: str = ""
    descriptor: Descriptor | None = None

    @property
    def filename(self) -> str:
        return f"{self.stem}.bin"

    @property
    def stream_filename(self) -> str:
        return f"{self.stem}.stream.bin"

    @property
    def listing(self) -> str:
        return f"{self.stem}.asm"


class SlotCounts(NamedTuple):
    instructions: int
    ends: int
    nops: int
    end_slots: list[int]


class Preset(NamedTuple):
    offset: int
    size: int
    rom_class: str
    index: int
    tag: int
    name: str
    data: bytes

    @property
    def filename(self) -> str:
        return f"pset_{self.offset:05x}_{slugify(self.name, 'unnamed')}.bin"

    @property
    def tag_mismatch(self) -> bool:
        return self.tag != self.size


class Listing(NamedTuple):
    instructions: list[Insn]
    unparsed: int


class Crosscheck(NamedTuple):
    mame: Listing
    capstone: Listing
    shared: int
    boundary_only_mame: list[int]
    boundary_only_capstone: list[int]
    mnemonic_diffs: list[tuple[int, str, str]]
    mame_edges: list[Edge]
    capstone_edges: list[Edge]


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def hex_number(value: int) -> str:
    return f"0x{value:x}"


def be16(data: bytes, offset: int) -> int:
    return int.from_bytes(data[offset : offset + 2], "big")


def slugify(text: str, fallback: str) -> str:
    return SLUG_SEPARATORS.sub("_", text.lower()).strip("_") or fallback


def resolve_tool(value: str, option: str, what: str) -> str:
    """A tool by path or by name on PATH, or a stop naming what is missing."""
    candidate = Path(value).expanduser()
    if candidate.is_file():
        return str(candidate.resolve())
    found = shutil.which(value)
    if found is None:
        raise SystemExit(f"{option} {value!r}: no such executable, needed for {what}")
    return found


def run_tool(exe: str, args: list[str], what: str) -> str:
    try:
        done = subprocess.run(
            [exe, *args],
            capture_output=True,
            text=True,
            timeout=TOOL_TIMEOUT,
            check=False,
        )
    except subprocess.TimeoutExpired:
        raise SystemExit(f"{what}: {exe} did not finish in {TOOL_TIMEOUT}s") from None
    except OSError as error:
        raise SystemExit(f"{what}: cannot run {exe}: {error}") from None
    if done.returncode != 0:
        raise SystemExit(
            f"{what}: {exe} exited {done.returncode}: {done.stderr.strip()}"
        )
    if not done.stdout.strip():
        raise SystemExit(f"{what}: {exe} produced no output")
    return done.stdout


def read_inputs(indir: Path) -> tuple[bytes, bytes]:
    """The OS and microcode images, checked against the manifest and their hashes."""
    manifest = indir / "manifest.csv"
    if not manifest.is_file():
        raise SystemExit(f"missing {manifest}; run make ghidra-prepare")
    with manifest.open(newline="") as fh:
        rows = {row["filename"]: row for row in csv.DictReader(fh)}

    images: dict[str, bytes] = {}
    for record, size, digest in (
        (OS_RECORD, OS_SIZE, OS_SHA256),
        (UCODE_RECORD, UCODE_SIZE, UCODE_SHA256),
    ):
        path = indir / record
        row = rows.get(record)
        if row is None:
            raise SystemExit(f"{manifest}: no {record} record")
        if not path.is_file():
            raise SystemExit(f"missing {path}; run make ghidra-prepare")
        data = path.read_bytes()
        if len(data) != size or sha256(data) != digest:
            raise SystemExit(
                f"{path}: {len(data)} bytes with sha256 {sha256(data)},"
                f" expected {size} bytes with {digest}"
            )
        if int(row["size"]) != size or row["sha256"].lower() != digest:
            raise SystemExit(f"{manifest}: {record} disagrees with the image's hash")
        images[record] = data

    if int(rows[OS_RECORD]["address"], 0) != OS_BASE:
        raise SystemExit(
            f"{manifest}: {OS_RECORD} does not load at {hex_number(OS_BASE)}"
        )
    return images[OS_RECORD], images[UCODE_RECORD]


def check_vectors(os_image: bytes) -> None:
    table = os_image[VECTOR_OFFSET : VECTOR_OFFSET + 2 * len(VECTORS)]
    found = [
        int.from_bytes(table[index : index + 2], "big")
        for index in range(0, len(table), 2)
    ]
    wanted = [address for _, address in VECTORS]
    if found != wanted:
        raise SystemExit(
            f"vector table at file {hex_number(VECTOR_OFFSET)} holds "
            f"{', '.join(f'{a:04x}' for a in found)}, expected "
            f"{', '.join(f'{a:04x}' for a in wanted)}"
        )
    if not os_image[OS_START - OS_BASE :].startswith(OS_START_PREFIX):
        raise SystemExit(
            f"the reset target {hex_number(OS_START)} is not the init code"
        )


def read_algorithm_names(os_image: bytes) -> list[str]:
    """The 62 names of 14 bytes, index 0..61 in algorithm order."""
    table = os_image[ALGORITHM_TABLE : ALGORITHM_TABLE + ALGORITHM_NAMES_SIZE]
    if len(table) != ALGORITHM_NAMES_SIZE:
        raise SystemExit(
            f"algorithm table {hex_number(ALGORITHM_TABLE)} runs off the OS"
        )
    names = []
    for index in range(ALGORITHM_COUNT):
        raw = table[index * ALGORITHM_NAME_BYTES :][:ALGORITHM_NAME_BYTES]
        try:
            names.append(raw.decode("ascii").strip())
        except UnicodeDecodeError:
            raise SystemExit(
                f"algorithm {index} is not text at"
                f" {hex_number(ALGORITHM_TABLE + index * ALGORITHM_NAME_BYTES)}"
            ) from None
    return names


def read_algorithm_descriptors(os_image: bytes) -> list[Descriptor]:
    """The descriptor each algorithm index 0..61 points at, from OS $CECB."""
    table = DESCRIPTOR_TABLE - OS_BASE
    if table + ALGORITHM_COUNT * DESCRIPTOR_POINTER > ALGORITHM_TABLE:
        raise SystemExit(
            f"{ALGORITHM_COUNT} descriptor pointers at"
            f" {hex_number(DESCRIPTOR_TABLE)} run into the name table at"
            f" {hex_number(OS_BASE + ALGORITHM_TABLE)}"
        )

    descriptors = []
    for index in range(ALGORITHM_COUNT):
        at = table + index * DESCRIPTOR_POINTER
        address = int.from_bytes(os_image[at : at + DESCRIPTOR_POINTER], "big")
        body = address - OS_BASE
        if not 0 <= body <= OS_SIZE - DESCRIPTOR_SIZE:
            raise SystemExit(
                f"algorithm {index}: descriptor {hex_number(address)} is outside"
                " the OS image"
            )
        raw = os_image[body : body + DESCRIPTOR_SIZE]
        stream_address = be16(raw, DESCRIPTOR_STREAM)
        bank = raw[DESCRIPTOR_BANK]
        if not ESP_WINDOW <= stream_address < ESP_WINDOW + ESP_BANK_BYTES:
            raise SystemExit(
                f"algorithm {index}: descriptor {hex_number(address)} names stream"
                f" {hex_number(stream_address)}, outside the"
                f" {hex_number(ESP_WINDOW)} window"
            )
        stream_offset = bank * ESP_BANK_BYTES + stream_address - ESP_WINDOW
        if stream_offset >= UCODE_SIZE:
            raise SystemExit(
                f"algorithm {index}: descriptor {hex_number(address)} names stream"
                f" {hex_number(stream_offset)} in bank {bank}, past {UCODE_RECORD}"
            )
        descriptors.append(
            Descriptor(
                index=index,
                address=address,
                handler=be16(raw, DESCRIPTOR_HANDLER),
                aux=be16(raw, DESCRIPTOR_AUX),
                param_list=be16(raw, DESCRIPTOR_PARAM_LIST),
                param_count=raw[DESCRIPTOR_PARAM_COUNT],
                stream_address=stream_address,
                bank=bank,
                unknown=be16(raw, DESCRIPTOR_UNKNOWN),
                stream_offset=stream_offset,
            )
        )
    return descriptors


class Block(NamedTuple):
    tag: int
    count: int
    select: int
    body: bytes


class Stream(NamedTuple):
    blocks: list[Block]
    end: int
    note: str


def walk_stream(ucode: bytes, start: int, limit: int) -> Stream:
    """Read one typed load stream the way OS $C2D2 does, up to 0xFF or `limit`."""
    blocks: list[Block] = []
    pos = start
    while True:
        if pos >= limit:
            return Stream(blocks, pos, f"no 0xFF before {hex_number(limit)}")
        tag = ucode[pos]
        if tag == ESP_END_TAG:
            return Stream(blocks, pos + 1, "")
        if tag == ESP_HEADER_TAG:
            blocks.append(Block(tag, 1, 0, ucode[pos + 1 : pos + ESP_HEADER_BYTES]))
            pos += ESP_HEADER_BYTES
        elif tag == ESP_SETUP_TAG:
            blocks.append(Block(tag, 1, 0, ucode[pos + 1 : pos + ESP_SETUP_BYTES]))
            pos += ESP_SETUP_BYTES
        elif tag in ESP_BLOCK_WIDTHS:
            count, select = ucode[pos + 1], ucode[pos + 2]
            width = ESP_BLOCK_WIDTHS[tag]
            end = pos + 3 + width * count
            if not 1 <= count <= ESP_MAX_INSTRUCTIONS or end > limit:
                return Stream(
                    blocks,
                    pos,
                    f"type {tag} block of {count} at {hex_number(pos)} does not fit",
                )
            blocks.append(Block(tag, count, select, ucode[pos + 3 : end]))
            pos = end
        elif tag == ESP_PATCH_TAG:
            count = ucode[pos + 1]
            end = pos + 3 + ESP_PATCH_BYTES * count
            if not 1 <= count <= ESP_MAX_INSTRUCTIONS or end > limit:
                return Stream(
                    blocks,
                    pos,
                    f"type 4 block of {count} at {hex_number(pos)} does not fit",
                )
            blocks.append(Block(tag, count, ucode[pos + 2], ucode[pos + 3 : end]))
            pos = end
        else:
            return Stream(
                blocks, pos, f"tag {tag:#04x} at {hex_number(pos)} is not a block"
            )


def instruction_slots(stream: Stream) -> dict[int, bytes]:
    """The instruction image the stream loads: select -> 6 bytes, later blocks patching."""
    slots: dict[int, bytes] = {}
    for block in stream.blocks:
        if block.tag not in (1, 2):
            continue
        width = ESP_BLOCK_WIDTHS[block.tag]
        for step in range(block.count):
            start = step * width + (ESP_GPR_BYTES if block.tag == 1 else 0)
            slots[block.select + step] = block.body[start : start + ESP_WORD]
    return slots


def skipped_selects(stream: Stream) -> str:
    """The selects an instruction block starts on that the normal load path drops."""
    starts = {
        block.select
        for block in stream.blocks
        if block.tag in (1, 2) and block.select in ESP_SKIPPED_SELECTS
    }
    if not starts:
        return ""
    return f"{min(starts)}" if len(starts) == 1 else f"{min(starts)}..{max(starts)}"


def slot_image(slots: dict[int, bytes]) -> tuple[bytes, list[int]]:
    """Slots 0..highest in order, and the slots no block loaded."""
    highest = max(slots)
    gaps = [slot for slot in range(highest + 1) if slot not in slots]
    # No descriptor stream leaves a gap today; an unloaded select holds whatever
    # the previous load left there, so the image carries a NOP and the note says so.
    return b"".join(slots.get(slot, ESP_NOP) for slot in range(highest + 1)), gaps


def build_image(ucode: bytes, start: int, stream: Stream, stem: str) -> Image:
    slots = instruction_slots(stream)
    words, gaps = slot_image(slots)
    notes = [stream.note] if stream.note else []
    covered = skipped_selects(stream)
    if covered:
        notes.append(f"an instruction block starts at select {covered}")
    if gaps:
        notes.append(
            f"{len(gaps)} slots hold no instruction ({gaps[0]}..{gaps[-1]})"
            " and carry the NOP word"
        )
    return Image(
        stem=stem,
        start=start,
        end=stream.end,
        stream=ucode[start : stream.end],
        words=words,
        slots=len(slots),
        highest_slot=max(slots),
        drained=not stream.note,
        note="; ".join(notes),
    )


def descriptor_streams(
    ucode: bytes, descriptors: list[Descriptor]
) -> dict[int, Stream]:
    """Walk every stream a descriptor names, bounded by the next one."""
    starts = sorted({descriptor.stream_offset for descriptor in descriptors})
    streams: dict[int, Stream] = {}
    for index, start in enumerate(starts):
        limit = starts[index + 1] if index + 1 < len(starts) else len(ucode)
        if ucode[start] != ESP_HEADER_TAG:
            raise SystemExit(
                f"a descriptor names {hex_number(start)} in {UCODE_RECORD}, whose"
                f" byte is {ucode[start]:#04x}, not an {ESP_HEADER_TAG:#04x} tag"
            )
        stream = walk_stream(ucode, start, limit)
        if not instruction_slots(stream):
            raise SystemExit(
                f"a descriptor names {hex_number(start)} in {UCODE_RECORD}, which"
                f" is not a typed stream: {stream.note or 'no instruction block'}"
            )
        streams[start] = stream
    return streams


def find_orphans(ucode: bytes, streams: dict[int, Stream]) -> dict[int, Stream]:
    """Typed streams no descriptor names, keyed by their ucode offset."""
    spans = sorted((start, stream.end) for start, stream in streams.items())
    orphans: dict[int, Stream] = {}
    for start in range(len(ucode) - 1):
        if ucode[start] != ESP_HEADER_TAG:
            continue
        if any(low <= start < high for low, high in spans):
            continue
        stream = walk_stream(ucode, start, len(ucode))
        if stream.note or not any(block.tag in (1, 2) for block in stream.blocks):
            continue
        if any(start < high and low < stream.end for low, high in spans):
            continue
        orphans[start] = stream
    return orphans


def find_programs(
    ucode: bytes,
    names: list[str],
    descriptors: list[Descriptor],
    streams: dict[int, Stream],
) -> list[Image]:
    """One image per algorithm index, in descriptor order."""
    programs = []
    for descriptor in descriptors:
        name = names[descriptor.index]
        slug = slugify(name, f"algorithm_{descriptor.index}")
        image = build_image(
            ucode,
            descriptor.stream_offset,
            streams[descriptor.stream_offset],
            f"alg{descriptor.index:02d}_{slug}",
        )
        programs.append(
            image._replace(index=descriptor.index, name=name, descriptor=descriptor)
        )
    return programs


def find_presets(ucode: bytes) -> list[Preset]:
    presets: list[Preset] = []
    for base in PRESET_BASES:
        for relative, size, rom_class in PRESET_GROUPS:
            for index in range(PRESET_RECORDS):
                offset = base + relative + index * size
                data = ucode[offset : offset + size]
                if len(data) != size:
                    raise SystemExit(
                        f"preset record at {hex_number(offset)} runs past"
                        f" {UCODE_RECORD}"
                    )
                presets.append(
                    Preset(
                        offset=offset,
                        size=size,
                        rom_class=rom_class,
                        index=index,
                        tag=data[0],
                        name=data[1 : 1 + PRESET_NAME_BYTES]
                        .decode("ascii", "replace")
                        .strip(),
                        data=data,
                    )
                )
    return presets


def check_preset_tags(presets: list[Preset]) -> None:
    unexpected = [
        preset
        for preset in presets
        if preset.tag_mismatch and preset.offset != PRESET_TAG_ANOMALY
    ]
    if unexpected:
        found = ", ".join(
            f"{hex_number(preset.offset)} tag {preset.tag:#04x}"
            for preset in unexpected
        )
        raise SystemExit(
            f"preset tag mismatches outside {hex_number(PRESET_TAG_ANOMALY)}: {found}"
        )


def parse_listing(text: str) -> Listing:
    instructions: list[Insn] = []
    unparsed = 0
    for line in text.splitlines():
        if line.startswith(LISTING_COMMENT):
            continue
        match = LISTING_LINE.match(line)
        if match is None:
            unparsed += 1 if line.strip() else 0
            continue
        tokens = match.group(2).split()
        skip = 0
        while skip < len(tokens) and LISTING_RAW_BYTE.match(tokens[skip]):
            skip += 1
        if skip >= len(tokens):
            unparsed += 1
            continue
        instructions.append(
            Insn(
                address=int(match.group(1), 16),
                # The ESP listing glues a ";" MAC or RAM part onto the mnemonic.
                mnemonic=tokens[skip].lstrip("*").split(";", 1)[0].lower(),
                operand=" ".join(tokens[skip + 1 :]),
            )
        )
    return Listing(instructions=instructions, unparsed=unparsed)


def check_host_listing(listing: Listing) -> None:
    """The HD6303 listing must start at the image base and reach its last byte."""
    if not listing.instructions:
        raise SystemExit("the HD6303 listing holds no instructions")
    first = listing.instructions[0].address
    last = max(insn.address for insn in listing.instructions)
    if first != OS_BASE or last < OS_END - 3:
        raise SystemExit(
            f"the HD6303 listing runs {hex_number(first)}..{hex_number(last)},"
            f" not {hex_number(OS_BASE)}..{hex_number(OS_END)}"
        )


def direct_target(operand: str) -> int | None:
    """A direct absolute operand, or None for an indexed or non-numeric one."""
    # Capstone marks absolute operands with ""; MAME prints them bare.
    text = operand.strip().removeprefix(">")
    if not text.startswith("$") or "," in text:
        return None
    try:
        return int(text[1:], 16)
    except ValueError:
        return None


def direct_calls(listing: Listing) -> tuple[list[Edge], int]:
    edges: list[Edge] = []
    indirect = 0
    for insn in listing.instructions:
        if insn.mnemonic not in CALL_MNEMONICS:
            continue
        target = direct_target(insn.operand)
        if target is None:
            indirect += 1
            continue
        status = IN_OS if OS_BASE <= target <= OS_END else EXTERNAL
        edges.append(Edge(insn.address, target, insn.mnemonic, status))
    return edges, indirect


def normalized_mnemonic(mnemonic: str) -> str:
    return MNEMONIC_ALIASES.get(mnemonic, mnemonic)


def crosscheck_listings(mame: Listing, capstone: Listing) -> Crosscheck:
    mine = {insn.address: insn for insn in mame.instructions}
    theirs = {insn.address: insn for insn in capstone.instructions}
    shared = mine.keys() & theirs.keys()
    diffs = [
        (address, mine[address].mnemonic, theirs[address].mnemonic)
        for address in sorted(shared)
        if normalized_mnemonic(mine[address].mnemonic)
        != normalized_mnemonic(theirs[address].mnemonic)
    ]
    return Crosscheck(
        mame=mame,
        capstone=capstone,
        shared=len(shared),
        boundary_only_mame=sorted(mine.keys() - theirs.keys()),
        boundary_only_capstone=sorted(theirs.keys() - mine.keys()),
        mnemonic_diffs=diffs,
        mame_edges=direct_calls(mame)[0],
        capstone_edges=direct_calls(capstone)[0],
    )


def build_entries() -> list[tuple[str, int, str, str]]:
    """(name, CPU address, kind, evidence) for every vector and the OS start."""
    entries = [
        (
            f"{name}_vector",
            address,
            "vector",
            (
                f"vector table at file {hex_number(VECTOR_OFFSET)} + {index * 2:#04x}"
                f" ({name.upper()}) holds ${address:04X}"
            ),
        )
        for index, (name, address) in enumerate(VECTORS)
    ]
    entries.append(
        (
            "os_start",
            OS_START,
            "reset",
            (
                f"reset vector target ${OS_START:04X}: clr $0006, lds #$510C,"
                " staa $14 (RAM control), ldaa #$ff"
            ),
        )
    )
    return entries


def build_seeds(
    entries: list[tuple[str, int, str, str]],
    edges: list[Edge],
    listing: Listing,
) -> dict[int, dict[str, list[str]]]:
    seeds: dict[int, dict[str, list[str]]] = {}

    def add(address: int, kind: str, source: str) -> None:
        entry = seeds.setdefault(address, {"kind": [], "source": []})
        for key, value in (("kind", kind), ("source", source)):
            if value not in entry[key]:
                entry[key].append(value)

    add(OS_BASE, "region_start", OS_RECORD)
    for name, address, kind, _ in entries:
        add(address, kind, name)
    for edge in edges:
        if edge.status == IN_OS:
            add(
                edge.target,
                "call_target",
                f"{edge.mnemonic}_from_{hex_number(edge.caller)}",
            )
    for insn in listing.instructions:
        if insn.mnemonic in BRANCH_MNEMONICS:
            kind = "branch_target"
        elif insn.mnemonic == JUMP_MNEMONIC:
            kind = "jump_target"
        else:
            continue
        target = direct_target(insn.operand)
        if target is None or not OS_BASE <= target <= OS_END:
            continue
        add(target, kind, f"{insn.mnemonic}_from_{hex_number(insn.address)}")
    return seeds


def join_sources(sources: list[str]) -> str:
    # Hot targets have dozens of call sites; direct_calls.csv holds them all.
    if len(sources) <= 3:
        return ";".join(sources)
    return ";".join(sources[:3]) + f";+{len(sources) - 3}_more"


def clear_directory(directory: Path) -> None:
    """The script owns these directories, so no stale algorithm file survives."""
    directory.mkdir(parents=True, exist_ok=True)
    for path in directory.iterdir():
        if path.is_file():
            path.unlink()


def write_binaries(outdir: Path, presets: list[Preset], images: list[Image]) -> None:
    preset_dir = outdir / "firmware" / "presets"
    program_dir = outdir / "firmware" / "esp"
    preset_dir.mkdir(parents=True, exist_ok=True)
    clear_directory(program_dir)
    clear_directory(outdir / "asm" / "esp")
    for preset in presets:
        (preset_dir / preset.filename).write_bytes(preset.data)
    for image in images:
        (program_dir / image.filename).write_bytes(image.words)
        (program_dir / image.stream_filename).write_bytes(image.stream)


def write_unidasm_listing(
    exe: str, source: Path, arch: str, base: int, target: Path
) -> str:
    # A bare 0 would be read as octal, so both ends of the base are explicit hex.
    text = run_tool(
        exe,
        [str(source), "-arch", arch, "-basepc", f"0x{base:x}"],
        f"{arch} listing of {source.name}",
    )
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text)
    return text


def write_esp_listings(
    exe: str, outdir: Path, images: list[Image]
) -> dict[str, SlotCounts]:
    """One listing per image; instruction, END and NOP counts by file stem."""
    counts: dict[str, SlotCounts] = {}
    for image in images:
        source = outdir / "firmware" / "esp" / image.filename
        target = outdir / "asm" / "esp" / image.listing
        text = write_unidasm_listing(exe, source, ESP_ARCH, ESP_BASE, target)
        listing = parse_listing(text)
        if len(listing.instructions) != image.highest_slot + 1:
            raise SystemExit(
                f"{target}: {len(listing.instructions)} instructions,"
                f" the stream loads slots 0..{image.highest_slot}"
            )
        if listing.instructions[-1].mnemonic != "end":
            raise SystemExit(
                f"{target}: the last instruction is not END, so the stream walk is"
                " wrong"
            )
        ends = sum(1 for insn in listing.instructions if insn.mnemonic == "end")
        nops = sum(1 for insn in listing.instructions if insn.mnemonic == "nop")
        end_slots = [
            insn.address // ESP_WORD
            for insn in listing.instructions
            if insn.mnemonic == "end"
        ]
        counts[image.stem] = SlotCounts(
            len(listing.instructions), ends, nops, end_slots
        )
    return counts


def write_capstone_listing(os_image: bytes, target: Path) -> str:
    try:
        import capstone
    except ImportError:
        raise SystemExit(
            "capstone is not importable, needed for the independent M680X listing"
        ) from None
    decoder = capstone.Cs(capstone.CS_ARCH_M680X, capstone.CS_MODE_M680X_6301)
    lines = [
        (
            f"{LISTING_COMMENT} Capstone CS_ARCH_M680X CS_MODE_M680X_6301,"
            f" from {OS_RECORD} at {hex_number(OS_BASE)}"
        )
    ]
    for insn in decoder.disasm(os_image, OS_BASE):
        raw = os_image[insn.address - OS_BASE :][: insn.size].hex(" ")
        text = f" {insn.op_str}" if insn.op_str else ""
        lines.append(f"{insn.address:04x}: {raw:<8}  {insn.mnemonic}{text}")
    text = "\n".join(lines) + "\n"
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text)
    return text


def write_memory_map(outdir: Path, programs: list[Image], tail: Image) -> None:
    rows = [
        (
            "os",
            "hd6303",
            hex_number(OS_BASE),
            hex_number(0),
            OS_SIZE,
            "code",
            OS_RECORD,
            (
                f"whole OS image at CPU {hex_number(OS_BASE)}..{hex_number(OS_END)};"
                f" vectors at file {hex_number(VECTOR_OFFSET)}"
            ),
        ),
        (
            "algorithm_names",
            "hd6303",
            hex_number(OS_BASE + ALGORITHM_TABLE),
            hex_number(ALGORITHM_TABLE),
            ALGORITHM_NAMES_SIZE,
            "data",
            OS_RECORD,
            (
                f"{ALGORITHM_COUNT} names of {ALGORITHM_NAME_BYTES} bytes in algorithm"
                " order, name table not executed"
            ),
        ),
        (
            "algorithm_descriptors",
            "hd6303",
            hex_number(DESCRIPTOR_TABLE),
            hex_number(DESCRIPTOR_TABLE - OS_BASE),
            ALGORITHM_COUNT * DESCRIPTOR_POINTER,
            "data",
            OS_RECORD,
            (
                f"{ALGORITHM_COUNT} pointers to {DESCRIPTOR_SIZE}-byte descriptors,"
                " indexed by algorithm number at OS $8CAD; each descriptor names"
                " the stream the ESP is loaded with"
            ),
        ),
        (
            "ucode",
            "none",
            "",
            hex_number(0),
            UCODE_SIZE,
            "rom",
            UCODE_RECORD,
            "whole 128 KiB ROM; every record below is a view of it",
        ),
    ]
    for base in PRESET_BASES:
        for relative, size, rom_class in PRESET_GROUPS:
            rows.append(
                (
                    f"presets_{base:05x}_{rom_class.lower()}",
                    "none",
                    "",
                    hex_number(base + relative),
                    size * PRESET_RECORDS,
                    "presets",
                    UCODE_RECORD,
                    (
                        f"{PRESET_RECORDS} x {size:#04x} bytes, class {rom_class};"
                        f" tag then {PRESET_NAME_BYTES}-byte name then body"
                    ),
                )
            )
    for image in [*programs, tail]:
        notes = (
            f"typed load stream from {hex_number(image.start)} to"
            f" {hex_number(image.end - 1)}, builds slots"
            f" 0..{image.highest_slot}"
        )
        if image.descriptor is not None:
            notes = f"algorithm {image.index} {image.name}; {notes}"
        if image.note:
            notes += f"; {image.note}"
        rows.append(
            (
                f"esp_{image.stem}",
                "es5510",
                "",
                hex_number(image.start),
                len(image.stream),
                "esp_stream",
                UCODE_RECORD,
                notes,
            )
        )

    with (outdir / "memory_map.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(MAP_COLUMNS)
        writer.writerows(rows)


def write_algorithms(
    outdir: Path, programs: list[Image], esp_counts: dict[str, SlotCounts]
) -> None:
    """One row per algorithm index: its descriptor and the program it names."""
    shared: dict[int, list[int]] = {}
    for program in programs:
        shared.setdefault(program.descriptor.stream_offset, []).append(program.index)
    with (outdir / "firmware" / "algorithms.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(ALGORITHM_COLUMNS)
        for program in programs:
            descriptor = program.descriptor
            writer.writerow(
                (
                    program.index,
                    program.name,
                    hex_number(descriptor.address),
                    hex_number(descriptor.handler),
                    hex_number(descriptor.aux),
                    hex_number(descriptor.param_list),
                    descriptor.param_count,
                    hex_number(descriptor.stream_address),
                    descriptor.bank,
                    hex_number(program.start),
                    len(program.stream),
                    program.slots,
                    program.highest_slot,
                    ";".join(str(slot) for slot in esp_counts[program.stem].end_slots),
                    ";".join(
                        str(index)
                        for index in shared[descriptor.stream_offset]
                        if index != program.index
                    ),
                )
            )


def write_entrypoints(outdir: Path, entries: list[tuple[str, int, str, str]]) -> None:
    with (outdir / "entrypoints.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("name", "address", "processor", "kind", "evidence"))
        for name, address, kind, evidence in entries:
            writer.writerow((name, hex_number(address), "hd6303", kind, evidence))


def write_seeds(outdir: Path, seeds: dict[int, dict[str, list[str]]]) -> None:
    with (outdir / "seeds.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("address", "processor", "kind", "source"))
        for address in sorted(seeds):
            entry = seeds[address]
            writer.writerow(
                (
                    hex_number(address),
                    "hd6303",
                    ";".join(entry["kind"]),
                    join_sources(entry["source"]),
                )
            )


def write_callgraph(
    outdir: Path, edges: list[Edge], entries: list[tuple[str, int, str, str]]
) -> tuple[list[tuple[int, int, int]], int]:
    graph = outdir / "callgraph"
    graph.mkdir(parents=True, exist_ok=True)

    callers: dict[int, list[int]] = {}
    for edge in edges:
        if edge.status == IN_OS:
            callers.setdefault(edge.target, []).append(edge.caller)
    functions = [
        (target, len(calls), min(calls)) for target, calls in sorted(callers.items())
    ]
    unresolved = sum(1 for edge in edges if edge.status != IN_OS)

    with (graph / "direct_calls.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("caller", "target", "mnemonic", "target_status"))
        for edge in edges:
            writer.writerow(
                (
                    hex_number(edge.caller),
                    hex_number(edge.target),
                    edge.mnemonic,
                    edge.status,
                )
            )

    with (graph / "functions.csv").open("w", newline="") as fh:
        writer = csv.writer(fh, lineterminator="\n")
        writer.writerow(("target", "incoming_direct_calls", "first_caller"))
        for target, count, first in functions:
            writer.writerow((hex_number(target), count, hex_number(first)))

    labels: dict[int, list[str]] = {}
    for name, address, _, _ in entries:
        labels.setdefault(address, []).append(name)
    external = {edge.target for edge in edges if edge.status != IN_OS}
    nodes = (
        {edge.caller for edge in edges} | {edge.target for edge in edges} | set(labels)
    )
    lines = [
        "digraph direct_calls {",
        '  rankdir="LR";',
        '  node [shape="box", fontname="monospace", fontsize=9];',
        "  // candidates only: indirect calls, jump tables and data are omitted",
    ]
    for address in sorted(nodes):
        text = hex_number(address)
        if address in labels:
            text += ":" + ",".join(labels[address])
        attrs = ['label="' + text.replace('"', "'") + '"']
        if address in external:
            attrs += ['style="dashed"', 'color="gray40"', 'fontcolor="gray40"']
        lines.append(f'  "{hex_number(address)}" [{", ".join(attrs)}];')
    for edge in edges:
        lines.append(
            f'  "{hex_number(edge.caller)}" -> "{hex_number(edge.target)}"'
            f' [label="{edge.mnemonic}"];'
        )
    lines.append("}")
    (graph / "direct_calls.dot").write_text("\n".join(lines) + "\n")
    return functions, unresolved


def write_manifest(
    outdir: Path,
    os_image: bytes,
    presets: list[Preset],
    programs: list[Image],
    tail: Image,
    esp_counts: dict[str, SlotCounts],
) -> None:
    rows = [
        {
            "filename": OS_RECORD,
            "source": OS_RECORD,
            "processor": "hd6303",
            "address": hex_number(OS_BASE),
            "offset": hex_number(0),
            "size": OS_SIZE,
            "sha256": OS_SHA256,
            "kind": "os_image",
            "notes": "whole OS image, verified; referenced, not rewritten",
        },
        {
            "filename": OS_RECORD,
            "source": OS_RECORD,
            "processor": "hd6303",
            "address": hex_number(OS_BASE + ALGORITHM_TABLE),
            "offset": hex_number(ALGORITHM_TABLE),
            "size": ALGORITHM_NAMES_SIZE,
            "sha256": sha256(
                os_image[ALGORITHM_TABLE : ALGORITHM_TABLE + ALGORITHM_NAMES_SIZE]
            ),
            "kind": "algorithm_names",
            "notes": "slice of the OS image, not written as a separate file",
        },
        {
            "filename": UCODE_RECORD,
            "source": UCODE_RECORD,
            "processor": "none",
            "offset": hex_number(0),
            "size": UCODE_SIZE,
            "sha256": UCODE_SHA256,
            "kind": "rom",
            "notes": "whole 128 KiB ROM, verified; referenced, not rewritten",
        },
    ]
    for preset in presets:
        notes = f"class {preset.rom_class}, index {preset.index}, tag {preset.tag:#04x}"
        if preset.tag_mismatch:
            notes += (
                f"; tag mismatch, {preset.size:#04x} expected — kept because its"
                " offset, stride and name place it in the record set"
            )
        rows.append(
            {
                "filename": f"firmware/presets/{preset.filename}",
                "source": UCODE_RECORD,
                "processor": "none",
                "offset": hex_number(preset.offset),
                "size": preset.size,
                "sha256": sha256(preset.data),
                "kind": "preset",
                "name": preset.name,
                "notes": notes,
            }
        )
    for image in [*programs, tail]:
        instructions, ends, nops, _ = esp_counts[image.stem]
        owner = (
            {
                "kind": "esp_program",
                "algorithm": image.index,
                "name": image.name,
                "notes": (
                    f"instruction image: {instructions} slots of {ESP_WORD} bytes,"
                    f" selects 0..{image.highest_slot}, {ends} END, {nops} NOP;"
                    " type 1/2 instruction blocks applied in stream order, type 3/4"
                    " GPR writes stay in the stream file"
                ),
            }
            if image.descriptor is not None
            else {
                "kind": "esp_tail_library",
                "notes": (
                    f"library image: {instructions} slots of {ESP_WORD} bytes,"
                    f" selects 0..{image.highest_slot}, {ends} END, {nops} NOP;"
                    " OS $C247 copies its 7-word tails into selects 79..85 of"
                    " every normal load, no algorithm descriptor names it"
                ),
            }
        )
        rows.append(
            {
                "filename": f"firmware/esp/{image.filename}",
                "source": UCODE_RECORD,
                "processor": "es5510",
                "offset": hex_number(image.start),
                "size": len(image.words),
                "sha256": sha256(image.words),
                **owner,
            }
        )
        rows.append(
            {
                "filename": f"firmware/esp/{image.stream_filename}",
                "source": UCODE_RECORD,
                "processor": "es5510",
                "offset": hex_number(image.start),
                "size": len(image.stream),
                "sha256": sha256(image.stream),
                "kind": "esp_stream",
                "algorithm": image.index if image.descriptor is not None else "",
                "name": image.name,
                "notes": (
                    f"raw typed load stream {hex_number(image.start)}.."
                    f"{hex_number(image.end - 1)}, "
                    + (
                        "walked to the 0xFF tag"
                        if image.drained
                        else f"walk stops before the 0xFF tag: {image.note}"
                    )
                ),
            }
        )

    with (outdir / "manifest.csv").open("w", newline="") as fh:
        writer = csv.DictWriter(fh, MANIFEST_COLUMNS, lineterminator="\n")
        writer.writeheader()
        for row in rows:
            writer.writerow(
                {column: row.get(column, "") for column in MANIFEST_COLUMNS}
            )


def report_discrepancies(check: Crosscheck) -> None:
    print(
        f"crosscheck: MAME {len(check.mame.instructions)} instructions"
        f" ({check.mame.unparsed} unparsed), Capstone"
        f" {len(check.capstone.instructions)} instructions"
        f" ({check.capstone.unparsed} unparsed), {check.shared} shared addresses"
    )
    print(
        f"  boundaries: {len(check.boundary_only_mame)} MAME-only,"
        f" {len(check.boundary_only_capstone)} Capstone-only instruction starts"
    )
    for address in check.boundary_only_mame[:8]:
        print(f"    MAME-only start {hex_number(address)}")
    for address in check.boundary_only_capstone[:8]:
        print(f"    Capstone-only start {hex_number(address)}")
    undecoded = sum(
        1
        for address in check.mame.instructions
        if normalized_mnemonic(address.mnemonic) == UNDECODED
    )
    print(
        f"  {undecoded} addresses are undecodable bytes in both decoders ({UNDECODED})"
    )
    print(f"  mnemonics: {len(check.mnemonic_diffs)} addresses decode differently")
    conflicts = [
        diff
        for diff in check.mnemonic_diffs
        if UNDECODED not in (normalized_mnemonic(diff[1]), diff[2])
    ]
    print(
        f"    {len(check.mnemonic_diffs) - len(conflicts)} of them MAME-decoded where"
        f" Capstone says {UNDECODED}, {len(conflicts)} conflicting decodes"
    )
    for address, mame, capstone in check.mnemonic_diffs[:8]:
        print(f"    {hex_number(address)}: MAME {mame}, Capstone {capstone}")

    mame = {(edge.caller, edge.target, edge.mnemonic) for edge in check.mame_edges}
    capstone = {
        (edge.caller, edge.target, edge.mnemonic) for edge in check.capstone_edges
    }
    print(
        f"  direct calls: MAME {len(check.mame_edges)}, Capstone"
        f" {len(check.capstone_edges)}, {len(mame - capstone)} only in MAME,"
        f" {len(capstone - mame)} only in Capstone"
    )
    for caller, target, mnemonic in sorted(mame - capstone)[:8]:
        print(f"    MAME {hex_number(caller)} {mnemonic} {hex_number(target)}")
    for caller, target, mnemonic in sorted(capstone - mame)[:8]:
        print(f"    Capstone {hex_number(caller)} {mnemonic} {hex_number(target)}")


def report(
    outdir: Path,
    presets: list[Preset],
    programs: list[Image],
    tail: Image,
    orphans: dict[int, Stream],
    edges: list[Edge],
    indirect: int,
    unresolved: int,
    functions: list[tuple[int, int, int]],
    seeds: dict[int, dict[str, list[str]]],
    entries: list[tuple[str, int, str, str]],
    esp_counts: dict[str, SlotCounts],
) -> None:
    print(f"preset records: {len(presets)} in {outdir / 'firmware' / 'presets'}")
    for preset in presets:
        if preset.tag_mismatch:
            print(
                f"  tag mismatch kept: {hex_number(preset.offset)} tag"
                f" {preset.tag:#04x} for {preset.size:#04x} bytes,"
                f" name {preset.name!r}"
            )
    streams = {program.start for program in programs}
    print(
        f"ESP programs: {len(programs)} algorithm indices, {len(streams)} streams"
        f" from the {ALGORITHM_COUNT} descriptors at {hex_number(DESCRIPTOR_TABLE)}"
    )
    for program in programs:
        counts = esp_counts[program.stem]
        shared = [
            str(other.index)
            for other in programs
            if other.start == program.start and other.index != program.index
        ]
        print(
            f"  alg {program.index:2d} {program.name}: descriptor"
            f" {hex_number(program.descriptor.address)}, stream"
            f" {hex_number(program.start)}..{hex_number(program.end - 1)},"
            f" {program.slots} slots 0..{program.highest_slot},"
            f" {counts.ends} END at"
            f" {','.join(str(slot) for slot in counts.end_slots)}"
            + (f", shared with {','.join(shared)}" if shared else "")
            + (f"; {program.note}" if program.note else "")
        )
    print(
        f"  tail library {hex_number(tail.start)}..{hex_number(tail.end - 1)}:"
        f" {tail.slots} slots 0..{tail.highest_slot},"
        f" {esp_counts[tail.stem].ends} END; written as {tail.filename}"
    )
    print(
        f"orphan streams no descriptor names: {len(orphans)}"
        + "".join(
            f"\n  {hex_number(start)}..{hex_number(orphans[start].end - 1)}:"
            f" {len(instruction_slots(orphans[start]))} slots"
            for start in sorted(orphans)
        )
    )
    totals = [esp_counts[program.stem] for program in programs]
    print(
        f"  {sum(counts.instructions for counts in totals)} instruction slots,"
        f" {sum(counts.ends for counts in totals)} END,"
        f" {sum(counts.nops for counts in totals)} NOP; every image ends with END"
    )
    print(
        f"host: {len(edges)} direct call sites, {unresolved} target outside the OS,"
        f" {indirect} indirect skipped"
    )
    print(f"candidate functions: {len(functions)}")
    print(f"seed addresses: {len(seeds)}")
    print(f"entry points: {len(entries)}")


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--input", type=Path, default=DEFAULT_INPUT)
    ap.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    ap.add_argument(
        "--unidasm",
        default="unidasm",
        metavar="PATH",
        help="MAME unidasm, for the address-correct HD6303 listing",
    )
    ap.add_argument(
        "--esp-disassembler",
        default="es5510-disasm",
        metavar="PATH",
        help="MAME ES5510 disassembler CLI (may be the same unidasm executable)",
    )
    return ap.parse_args()


def main() -> int:
    args = parse_args()
    unidasm = resolve_tool(args.unidasm, "--unidasm", "the HD6303 listing")
    esp = resolve_tool(args.esp_disassembler, "--esp-disassembler", "ESP listings")

    os_image, ucode = read_inputs(args.input)
    check_vectors(os_image)
    algorithm_names = read_algorithm_names(os_image)
    descriptors = read_algorithm_descriptors(os_image)
    streams = descriptor_streams(ucode, descriptors)
    programs = find_programs(ucode, algorithm_names, descriptors, streams)
    orphans = find_orphans(ucode, streams)
    if TAIL_LIBRARY not in orphans:
        raise SystemExit(
            f"no typed stream at {hex_number(TAIL_LIBRARY)} in {UCODE_RECORD}, where"
            " OS $C247 takes the serial-I/O tails from"
        )
    tail = build_image(ucode, TAIL_LIBRARY, orphans[TAIL_LIBRARY], "tail_library")
    presets = find_presets(ucode)
    check_preset_tags(presets)

    outdir = args.output.resolve()
    outdir.mkdir(parents=True, exist_ok=True)
    write_binaries(outdir, presets, [*programs, tail])
    esp_counts = write_esp_listings(esp, outdir, [*programs, tail])

    host = write_unidasm_listing(
        unidasm,
        args.input / OS_RECORD,
        HOST_ARCH,
        OS_BASE,
        outdir / "asm" / "os_hd6303.asm",
    )
    independent = write_capstone_listing(os_image, outdir / "asm" / "os_capstone.asm")
    mame_listing = parse_listing(host)
    check_host_listing(mame_listing)
    check = crosscheck_listings(mame_listing, parse_listing(independent))

    edges, indirect = direct_calls(mame_listing)
    entries = build_entries()
    seeds = build_seeds(entries, edges, mame_listing)
    functions, unresolved = write_callgraph(outdir, edges, entries)

    write_memory_map(outdir, programs, tail)
    write_entrypoints(outdir, entries)
    write_seeds(outdir, seeds)
    write_algorithms(outdir, programs, esp_counts)
    write_manifest(outdir, os_image, presets, programs, tail, esp_counts)

    report_discrepancies(check)
    report(
        outdir,
        presets,
        programs,
        tail,
        orphans,
        edges,
        indirect,
        unresolved,
        functions,
        seeds,
        entries,
        esp_counts,
    )
    print(f"written to {outdir}/")
    return 0


if __name__ == "__main__":
    sys.exit(main())
