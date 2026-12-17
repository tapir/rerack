#!/usr/bin/env python3
"""Decode every DP/4 algorithm's parameter records from the firmware images.

Reads the two hash-checked firmware views written by `build_workspace.py` plus the
extracted factory presets, and writes `firmware/algparams.json` and a text report:
for each of the 62 algorithms its descriptor, parameter-list records, every
record's value window, display name, program, and the value the first factory
preset carries.

Everything comes from OS v1.15 code. OS $8CAD finds a descriptor through the
pointer table at $CECB; $C20C walks the stream named by descriptor +7/+9. The
descriptor's parameter list (descriptor +4) holds `count+1` big-endian pointers to
records. A record is 8 bytes (flags, kind, b2, value offset, name pointer) and then
a bytecode program run by the interpreter at $CBE2, whose opcode table is at bank 9
$319D. Program bytes are consumed by the shared routine at bank 9 $3217, which
reads one byte, advances $FC and writes the held 24-bit value to that GPR number.
Record names are printed by $B390, which selects ROM bank 7 and walks the string:
$9F ends it, $9E continues at a 16-bit pointer, $87 is a two-byte display macro.
Each kind's window is enforced by the encoder edit routine $B036 and repeated by
the MIDI/value path $B67C; the value display formats are at $A8F6.

Standard library only.
"""

import argparse
import difflib
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
DEFAULT_FIRMWARE = RE_ROOT / "firmware"
DEFAULT_PRESETS = DEFAULT_FIRMWARE / "presets"
DEFAULT_MANUAL_REPORT = DEFAULT_FIRMWARE / "algparams_manual.txt"

OS_RECORD = "os_8000.bin"
UCODE_RECORD = "ucode.bin"
OS_SIZE = 32768
OS_BASE = 0x8000
OS_SHA256 = "664c7c0f89ca9a4055bc5d19b84e5f561065dd44ee8dd3282f87ac2e1d7c2465"
UCODE_SIZE = 131072
UCODE_SHA256 = "392f689ef2b9b2fcdfe0ce021fc8b5ea04d609fe5ce1d4928f47a321d7311302"

ALGORITHM_COUNT = 62
# 62 names of 14 bytes at CPU $CF4B, which the algorithm-selector record's b2
# descriptor also points at ($CF47: pointer $CF4B, entry 14 bytes, max index 61).
NAME_TABLE = 0x4F4B
NAME_BYTES = 14
# OS $8CAD: ldx #$CECB; abx; abx; ldd 0,x.
DESCRIPTOR_TABLE = 0xCECB
DESCRIPTOR_SIZE = 12
# A descriptor is handler(2), second handler(2), parameter list(2), count(1),
# stream address(2), bank(1), table pointer(2).
DESCRIPTOR_PARAM_LIST = 4
DESCRIPTOR_PARAM_COUNT = 6
DESCRIPTOR_STREAM = 7
DESCRIPTOR_BANK = 9
RECORD_HEADER = 8
RECORD_FLAGS = 0
RECORD_KIND = 1
RECORD_B2 = 2
RECORD_VALUE = 4
RECORD_NAME = 6

# The 8 KiB bank window at $2000..$3FFF; ucode offset = bank*$2000 + addr-$2000.
WINDOW_BASE = 0x2000
WINDOW_BYTES = 0x2000
# OS $B3C1 selects bank 7 before $B399 prints a string, so every name pointer in
# $2000..$3FFF is a bank-7 address. Kind $15 value tables live in bank 10 instead
# (OS $A923: lda #$0A; jsr $870C).
STRING_BANK = 7
VALUE_TEXT_BANK = 0x0A
# Preset data: one tag byte, 16 name bytes, then the 34-byte value array whose
# byte 0 is the algorithm number, Volume at 32 and Mix at 33.
PRESET_VALUE_BYTES = 34
PRESET_DATA = 1 + 16
VALUE_ARRAY_BYTES = 34
MIX_OFFSET = 33
VOLUME_OFFSET = 32

STRING_END = 0x9F
STRING_NEXT = 0x9E
STRING_MACRO = 0x87
OPCODE_TABLE = 0x319D
# The interpreter ends a program on an opcode whose low six bits are 0 or >=$3D.
OP_FIRST_INVALID = 0x3D
# Opcodes $02 ($3239) and $2B ($3787) both tail-call the ESP stream loader at
# $C2CF, so they end the record's program like the interpreter's own end.
TERMINAL_OPS = (0x00, 0x02)

# OS $B045..$B09C dispatches the encoder edit by kind; $B6C7..$B7B8 validates the
# same windows for values arriving from MIDI. Values below are the record's b2.
KIND_RULES = {
    0x00: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x01: "signed byte, min = b2 high byte, max = b2 low byte",
    0x02: "byte, min = b2 high byte, max = b2 low byte",
    0x03: "signed byte, min = b2 high byte, max = b2 low byte",
    0x04: "byte, max = b2 descriptor byte +3, min 0",
    0x05: "no window: the editor rejects the kind",
    0x06: "16-bit, 0..b2",
    0x07: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x08: "byte, 0..1 (toggle)",
    0x09: "no window: the editor does nothing",
    0x0A: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x0B: "no window: the editor rejects the kind",
    0x0C: "no window",
    0x0D: "byte, 0..$88 (the clamp at $B080 uses the count $89)",
    0x0E: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x0F: "byte, 0..$67",
    0x10: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x11: "byte, max = b2 descriptor byte +3, min 0",
    0x12: "16-bit, 100..b2",
    0x13: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x14: "unsigned byte, min = b2 high byte, max = b2 low byte",
    0x15: "byte, max = b2 descriptor byte +3, min 0",
}
KIND_FORMAT = {
    0x00: "unsigned decimal",
    0x01: "signed decimal",
    0x02: "decimal of the display-step table value",
    0x03: "signed decimal of the display-step table value",
    0x04: "text from the b2 value table",
    0x06: "16-bit decimal",
    0x07: "two hex digits",
    0x08: "text from the b2 two-entry table",
    0x09: "custom routine at b2",
    0x0C: "no value shown",
    0x0D: "Turned Off at $89, named control above 8, else b2",
    0x0E: "one character",
    0x0F: "100..103 = Bypasses/Un-bypasses/Kills/Is Ignored",
    0x10: "Bank at 50 and above, else Number",
    0x11: "text from the b2 value table plus a fixed suffix",
    0x12: "16-bit decimal",
    0x13: "Preset, or GotoStep1 at 100",
    0x14: "unsigned decimal, or Off when zero",
    0x15: "text from the b2 value table in bank 10",
}
# The value-display formatter switches on kind & $BF, so bit 6 of a kind is the
# "not editable, drawn by b2 code" flag ($B036 and $B684 both test it).
KIND_NO_EDIT = 0x40
KIND_MASK = 0x3F

# Value byte size per kind: only the 16-bit kinds store two bytes.
TWO_BYTE_KINDS = frozenset({0x06, 0x12})

# Record flags ($A818 uses bit 7 to start a screen and $A83B/bit 6 to continue it;
# $ABA2 prints ' ' for bit 5 and nothing for bit 4).
FLAG_PAGE_START = 0x80
FLAG_PAGE_MORE = 0x40
FLAG_SPACE_BEFORE_VALUE = 0x20
FLAG_NO_SEPARATOR = 0x10


class Op(NamedTuple):
    """One program opcode: how many bytes it eats and which of them name a GPR."""

    name: str
    handler: int
    operands: int
    gpr: int | None
    gprs: int
    note: str = ""


def _op(name, handler, operands, gpr, gprs, note=""):
    return Op(name, handler, operands, gpr, gprs, note)


# Operand lengths are read off each handler: a handler consumes a byte by calling
# (or jumping to) $3217, and two more bytes with `inx inx`. Opcodes that appear in
# the 419 records are cross-checked by requiring every program to end at the next
# record, which pins all but a few lengths; see `check_opcode_lengths`.
OPCODES = {
    0x00: _op("end", 0x3238, 0, None, 0, "interpreter terminator, never dispatched"),
    0x01: _op("jump_to_fc", 0x3241, 2, None, 0, "unused; jumps to the address in $FC"),
    0x02: _op("load_stream", 0x3239, 2, None, 0, "tail call to the ESP load stream"),
    0x03: _op("nop", 0x3238, 0, None, 0),
    0x04: _op("write_signed_value", 0x3253, 1, 0, 1, "value sign-extended to 24 bits"),
    0x05: _op("write_value_doubled", 0x3268, 1, 0, 1),
    0x06: _op("write_neg_value_doubled", 0x326E, 1, 0, 1),
    0x07: _op("write_table_2002", 0x35A3, 1, 0, 1, "value indexes bank9 $2002"),
    0x08: _op("write_table_2366", 0x3550, 1, 0, 1),
    0x09: _op("write_pair_2102", 0x3287, 2, 0, 2),
    0x0A: _op("write_pair_2202", 0x32AD, 2, 0, 2),
    0x0B: _op("write_pair_2102_b", 0x327D, 2, 0, 2),
    0x0C: _op("write_scaled_pair_2102", 0x32E3, 2, 0, 2),
    0x0D: _op(
        "write_scaled_pair_2102_prev",
        0x32D6,
        2,
        0,
        2,
        "scale is the byte before the value",
    ),
    0x0E: _op("write_value_and_complement", 0x352B, 2, 0, 2),
    0x0F: _op("write_neg_value_and_complement", 0x353E, 2, 0, 2),
    0x10: _op(
        "write_value_optional_second",
        0x33F0,
        1,
        0,
        1,
        "second GPR byte only when it is nonzero",
    ),
    0x11: _op(
        "write_value_optional_second_prev",
        0x33E3,
        1,
        0,
        1,
        "as $10, scale is the byte before the value",
    ),
    0x12: _op(
        "write_clamped_value", 0x3416, 4, 2, 2, "two bound bytes, then two GPR bytes"
    ),
    0x13: _op("write_value_and_negation", 0x3430, 2, 0, 2),
    0x14: _op("write_value_scaled_cc", 0x3438, 2, 0, 2, "value * $CC / 256"),
    0x15: _op(
        "write_scaled_value",
        0x345E,
        3,
        0,
        1,
        "gpr, then two bytes added to a scaled 16-bit product",
    ),
    0x16: _op(
        "store_word_508d", 0x3247, 2, None, 0, "stores the operand word at $508D"
    ),
    0x17: _op("write_interpolated_2803", 0x335A, 2, 0, 2),
    0x18: _op("write_interpolated_2883", 0x334D, 2, 0, 2),
    0x19: _op("write_scaled_16bit", 0x34D9, 5, 0, 1),
    0x1A: _op("write_scaled_16bit_b", 0x3574, 3, 0, 1),
    0x1B: _op("load_stream_indirect", 0x3239, 2, None, 0, "same handler as $02"),
    0x1C: _op("write_table_2302_signed", 0x35C9, 1, 0, 1),
    0x1D: _op("write_complement", 0x35EE, 1, 0, 1),
    0x1E: _op("write_table_246c", 0x3617, 1, 0, 1),
    0x1F: _op("write_table_247b", 0x36A1, 1, 0, 1),
    0x20: _op("write_table_24f3", 0x36C4, 1, 0, 1),
    0x21: _op("write_table_2302", 0x35B5, 1, 0, 1),
    0x22: _op("write_table_2537", 0x3700, 1, 0, 1),
    0x23: _op("write_table_25fc", 0x3733, 1, 0, 1),
    0x24: _op("write_table_260b", 0x373C, 1, 0, 1),
    0x25: _op("write_table_25c3", 0x36E1, 1, 0, 1),
    0x26: _op("write_table_26ad", 0x3745, 1, 0, 1),
    0x27: _op("write_table_276a", 0x374E, 1, 0, 1),
    0x28: _op("write_table_276a_b", 0x3757, 1, 0, 1),
    0x29: _op("write_table_27b8", 0x375F, 1, 0, 1),
    0x2A: _op("write_table_27b8_b", 0x3768, 1, 0, 1),
    0x2B: _op(
        "load_stream_table",
        0x3787,
        0,
        None,
        0,
        "count byte then count 16-bit stream addresses",
    ),
    0x2C: _op("nop_b", 0x379F, 0, None, 0),
    0x2D: _op(
        "write_scaled_16bit_two", 0x3500, 4, 2, 2, "two data bytes, then two GPR bytes"
    ),
    0x2E: _op("write_table_2537_b", 0x3710, 1, 0, 1),
    0x2F: _op("write_table_2364", 0x3563, 1, 0, 1),
    0x30: _op("write_triple_scaled", 0x34C3, 15, 0, 3, "three gpr+4-byte groups"),
    0x31: _op(
        "write_triple_scaled_prev",
        0x34B4,
        15,
        0,
        3,
        "as $30, scale is the byte before the value",
    ),
    0x32: _op("write_scaled_16bit_c", 0x348C, 3, 0, 1),
    0x33: _op("write_scaled_16bit_d", 0x347D, 3, 0, 1),
    0x34: _op("write_table_2526", 0x3606, 1, 0, 1),
    0x35: _op("write_table_2ec1", 0x3695, 1, 0, 1),
    0x36: _op("write_sign_of_value", 0x37A0, 1, 0, 1, "0 or -1 in the upper two bytes"),
    0x37: _op("write_table_2535", 0x36F0, 1, 0, 1),
    0x38: _op("write_table_257d", 0x3723, 1, 0, 1),
    0x39: _op("write_table_2f3c", 0x35BD, 1, 0, 1),
    0x3A: _op("write_interpolated_2803_two", 0x3345, 2, 0, 2),
    0x3B: _op("write_interpolated_2883_two", 0x3338, 2, 0, 2),
    0x3C: _op(
        "write_table_indirect",
        0x36B3,
        3,
        0,
        1,
        "gpr, then a pointer into a bank9 table",
    ),
}
# Opcodes whose handler consumes its GPR byte conditionally: the count below is
# what every record in this firmware needs.
CONDITIONAL_OPS = frozenset({0x10, 0x11, 0x17, 0x18, 0x3A, 0x3B})


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def hex_number(value):
    return f"0x{value:x}"


def be16(data, offset):
    return int.from_bytes(data[offset : offset + 2], "big")


def signed_byte(value):
    return value - 0x100 if value & 0x80 else value


class Firmware(NamedTuple):
    """The two ROM views plus the readers every decoder needs."""

    os_image: bytes
    ucode: bytes

    def os_bytes(self, address, count):
        start = address - OS_BASE
        if not 0 <= start <= OS_SIZE - count:
            return None
        return self.os_image[start : start + count]

    def bank_bytes(self, bank, address, count):
        start = bank * WINDOW_BYTES + address - WINDOW_BASE
        if not 0 <= start <= UCODE_SIZE - count:
            return None
        return self.ucode[start : start + count]

    def word(self, address):
        data = self.os_bytes(address, 2)
        return None if data is None else int.from_bytes(data, "big")

    def string_byte(self, address, bank):
        """One byte of the display bank: bank window, or the unbanked OS ROM."""
        if WINDOW_BASE <= address < WINDOW_BASE + WINDOW_BYTES:
            data = self.bank_bytes(bank, address, 1)
        else:
            data = self.os_bytes(address, 1)
        return None if data is None else data[0]


def read_images(firmware_dir):
    images = []
    for name, size, digest in (
        (OS_RECORD, OS_SIZE, OS_SHA256),
        (UCODE_RECORD, UCODE_SIZE, UCODE_SHA256),
    ):
        path = firmware_dir / name
        if not path.is_file():
            raise SystemExit(f"{path} is missing; run `make ghidra-prepare` first")
        data = path.read_bytes()
        if len(data) != size:
            raise SystemExit(f"{path} is {len(data)} bytes, expected {size}")
        if sha256(data) != digest:
            raise SystemExit(f"{path} does not match its recorded SHA-256")
        images.append(data)
    return Firmware(*images)


def read_names(fw):
    table = fw.os_image[NAME_TABLE : NAME_TABLE + ALGORITHM_COUNT * NAME_BYTES]
    if len(table) != ALGORITHM_COUNT * NAME_BYTES:
        raise SystemExit("the algorithm name table runs past the OS image")
    names = []
    for index in range(ALGORITHM_COUNT):
        raw = table[index * NAME_BYTES :][:NAME_BYTES]
        try:
            names.append(raw.decode("ascii").strip())
        except UnicodeDecodeError:
            raise SystemExit(f"algorithm {index} is not text") from None
    return names


class Descriptor(NamedTuple):
    index: int
    address: int
    handler: int
    aux: int
    param_list: int
    param_count: int
    stream_address: int
    bank: int
    table: int


def read_descriptors(fw):
    descriptors = []
    for index in range(ALGORITHM_COUNT):
        address = fw.word(DESCRIPTOR_TABLE + 2 * index)
        raw = fw.os_bytes(address, DESCRIPTOR_SIZE) if address is not None else None
        if raw is None:
            raise SystemExit(
                f"algorithm {index}: descriptor {address} is outside the OS"
            )
        param_list = be16(raw, DESCRIPTOR_PARAM_LIST)
        descriptors.append(
            Descriptor(
                index=index,
                address=address,
                handler=be16(raw, 0),
                aux=be16(raw, 2),
                param_list=param_list,
                param_count=raw[DESCRIPTOR_PARAM_COUNT],
                stream_address=be16(raw, DESCRIPTOR_STREAM),
                bank=raw[DESCRIPTOR_BANK],
                table=be16(raw, 10),
            )
        )
    return descriptors


def read_record_pointers(fw, descriptor):
    raw = fw.os_bytes(descriptor.param_list, 2 * (descriptor.param_count + 1))
    if raw is None:
        raise SystemExit(
            f"algorithm {descriptor.index}: parameter list"
            f" {hex_number(descriptor.param_list)} is outside the OS"
        )
    return [be16(raw, 2 * i) for i in range(descriptor.param_count + 1)]


def read_string(fw, address, bank=STRING_BANK, depth=0):
    """Display text of a $9F-terminated string: $9E continues, $87 takes a byte.

    Returns the text with display macros dropped and runs of spaces collapsed, or
    None and the reason when the pointer is not in ROM.
    """
    if depth > 8:
        return None, "string continuation nests too deep"
    text = []
    cursor = address
    walked = 0
    while True:
        walked += 1
        if walked > 0x100:
            return None, "string runs past 256 bytes"
        value = fw.string_byte(cursor, bank)
        if value is None:
            return None, f"string byte at {hex_number(cursor)} is not in ROM"
        if value == STRING_END:
            break
        if value == STRING_NEXT:
            high = fw.string_byte(cursor + 1, bank)
            low = fw.string_byte(cursor + 2, bank)
            if high is None or low is None:
                return None, f"continuation at {hex_number(cursor)} is not in ROM"
            inner, reason = read_string(fw, (high << 8) | low, bank, depth + 1)
            if inner is None:
                return None, reason
            text.append(inner)
            cursor += 3
            continue
        if value == STRING_MACRO:
            cursor += 2
            continue
        if 0x20 <= value < 0x7F:
            text.append(chr(value))
        cursor += 1
    return " ".join("".join(text).split()), None


def clean_ascii(text):
    return all(0x20 <= ord(char) < 0x7F for char in text)


def read_value_table(fw, descriptor_address, bank):
    """The b2 descriptor of kinds $04/$11/$15: text pointer, entry size, max index."""
    raw = fw.os_bytes(descriptor_address, 4)
    if raw is None:
        return None, f"b2 descriptor {hex_number(descriptor_address)} is not in ROM"
    table = be16(raw, 0)
    width = raw[2]
    maximum = raw[3]
    if not 1 <= width <= 40 or maximum > 200:
        return None, f"b2 descriptor {hex_number(descriptor_address)} does not fit"
    entries = []
    for index in range(maximum + 1):
        address = table + index * width
        entry = []
        for step in range(width):
            value = fw.string_byte(address + step, bank)
            if value is None:
                entry = None
                break
            entry.append(chr(value) if 0x20 <= value < 0x7F else "")
        if entry is None:
            break
        entries.append("".join(entry).rstrip())
    return {
        "descriptor": hex_number(descriptor_address),
        "table": hex_number(table),
        "entry_bytes": width,
        "max_index": maximum,
        "entries": entries,
    }, None


def step_table(fw):
    return fw.os_bytes(STEP_TABLE, STEP_TABLE_BYTES)


def decode_window(fw, kind, record):
    """Window the editor and the MIDI path enforce for one kind (see KIND_RULES)."""
    base = kind & KIND_MASK
    if kind & KIND_NO_EDIT:
        return (
            None,
            f"kind {hex_number(kind)}: bit 6 set, no stored value, +4 is a code pointer",
        )
    rule = KIND_RULES.get(base)
    if rule is None:
        return None, f"kind {hex_number(base)} has no known rule"
    if base in (0x06, 0x12):
        maximum = be16(record, RECORD_B2)
        minimum = 100 if base == 0x12 else 0
        return {
            "min": minimum,
            "max": maximum,
            "signed": False,
            "bytes": 2,
            "rule": rule,
        }, None
    if base in (0x04, 0x11, 0x15):
        bank = VALUE_TEXT_BANK if base == 0x15 else STRING_BANK
        table, reason = read_value_table(fw, be16(record, RECORD_B2), bank)
        if table is None:
            return None, reason
        return {
            "min": 0,
            "max": table["max_index"],
            "signed": False,
            "bytes": 1,
            "rule": rule,
            "value_text": table,
        }, None
    if base in (0x05, 0x09, 0x0B, 0x0C):
        return None, None
    if base in (0x01, 0x03):
        minimum = signed_byte(record[RECORD_B2])
        maximum = signed_byte(record[RECORD_B2 + 1])
        window = {
            "min": minimum,
            "max": maximum,
            "signed": True,
            "bytes": 1,
            "rule": rule,
        }
        if base == 0x03:
            table = step_table(fw)
            if table is not None:
                window["display"] = {
                    "min": -table[min(-minimum, 0x7F)],
                    "max": table[max(maximum, 0)],
                }
        return window, None
    if base == 0x08:
        return {
            "min": 0,
            "max": 1,
            "signed": False,
            "bytes": 1,
            "rule": rule,
        }, None
    if base == 0x0D:
        return {
            "min": 0,
            "max": 0x88,
            "signed": False,
            "bytes": 1,
            "rule": rule,
        }, None
    if base == 0x0F:
        return {
            "min": 0,
            "max": 0x67,
            "signed": False,
            "bytes": 1,
            "rule": rule,
        }, None
    window = {
        "min": record[RECORD_B2],
        "max": record[RECORD_B2 + 1],
        "signed": False,
        "bytes": 1,
        "rule": rule,
    }
    if base == 0x02:
        table = step_table(fw)
        if table is not None:
            window["display"] = {
                "min": table[min(window["min"], len(table) - 1)],
                "max": table[min(window["max"], len(table) - 1)],
            }
    return window, None


class ProgramOp(NamedTuple):
    op: int
    name: str
    handler: int | None
    flags: int
    operands: bytes
    gpr: int | None
    raw: bytes


def opcode_length(op, code, position):
    """Bytes after the opcode, from the handler's own consumption."""
    if op == 0x2B:
        count = code[position + 1] if position + 1 < len(code) else 0
        return 1 + 2 * count
    if op in (0x10, 0x11):
        following = code[position + 2] if position + 2 < len(code) else 0
        return 2 if following else 1
    info = OPCODES.get(op)
    return 0 if info is None else info.operands


def decode_program(fw, address, limit):
    """Parse a record's program; returns the ops, the end address and any error."""
    code = fw.os_bytes(address, max(0, limit - address))
    if code is None:
        return None, None, f"program at {hex_number(address)} is outside the OS"
    position = 0
    ops = []
    while True:
        if position >= len(code):
            return None, None, "program runs past the record"
        raw_op = code[position]
        op = raw_op & KIND_MASK
        if op in TERMINAL_OPS or op >= OP_FIRST_INVALID:
            info = OPCODES.get(op)
            ops.append(
                ProgramOp(
                    op=op,
                    name=info.name if info else "end",
                    handler=info.handler if info else None,
                    flags=raw_op >> 6,
                    operands=b"",
                    gpr=None,
                    raw=bytes([raw_op]),
                )
            )
            return ops, address + position + 1, None
        length = opcode_length(op, code, position)
        end = position + 1 + length
        if end > len(code):
            return (
                None,
                None,
                f"op {hex_number(op)} at {hex_number(address + position)} overruns",
            )
        info = OPCODES.get(op)
        operands = code[position + 1 : end]
        gpr = None
        if info is not None and info.gpr is not None and info.gpr < len(operands):
            gpr = operands[info.gpr]
        ops.append(
            ProgramOp(
                op=op,
                name=info.name if info else "unknown",
                handler=info.handler if info else None,
                flags=raw_op >> 6,
                operands=bytes(operands),
                gpr=gpr,
                raw=bytes(code[position:end]),
            )
        )
        position = end


def op_json(item):
    return {
        "op": item.op,
        "name": item.name,
        "flags": item.flags,
        "operands": item.operands.hex(),
        "gpr": item.gpr,
        "raw": item.raw.hex(),
    }


class Preset(NamedTuple):
    offset: int
    path: Path
    name: str
    algorithm: int
    values: bytes

    @property
    def filename(self):
        return self.path.name


def read_presets(directory):
    if not directory.is_dir():
        return []
    presets = []
    for path in sorted(directory.glob("pset_*.bin")):
        match = re.match(r"pset_([0-9a-f]+)_", path.name)
        if match is None:
            continue
        data = path.read_bytes()
        if len(data) < PRESET_DATA + PRESET_VALUE_BYTES:
            continue
        block = data[PRESET_DATA : PRESET_DATA + PRESET_VALUE_BYTES]
        presets.append(
            Preset(
                offset=int(match.group(1), 16),
                path=path,
                name=data[1:17].decode("ascii", "replace").strip(),
                algorithm=block[0],
                values=block,
            )
        )
    presets.sort(key=lambda preset: preset.offset)
    return presets


def parameter_records(fw, descriptors):
    """Every distinct record a parameter list names, with the entries naming it."""
    users = {}
    for descriptor in descriptors:
        for entry, address in enumerate(read_record_pointers(fw, descriptor)):
            users.setdefault(address, []).append((descriptor.index, entry))
    return users


def record_extents(addresses):
    """Upper bound for each record: the next record, string data sits in between."""
    ordered = sorted(addresses)
    return {
        address: (ordered[index + 1] if index + 1 < len(ordered) else OS_BASE + OS_SIZE)
        for index, address in enumerate(ordered)
    }


def decode_record(fw, address, limit, header):
    raw = fw.os_bytes(address, RECORD_HEADER)
    if raw is None:
        return None, f"record {hex_number(address)} is outside the OS"
    flags = raw[RECORD_FLAGS]
    kind = raw[RECORD_KIND]
    base = kind & KIND_MASK
    window, reason = decode_window(fw, kind, raw)
    name_address = be16(raw, RECORD_NAME)
    display, name_reason = read_string(fw, name_address)
    editable = not (kind & KIND_NO_EDIT) and window is not None
    if header:
        role = "algorithm_selector"
    elif kind & KIND_NO_EDIT:
        role = "computed"
    else:
        role = "knob" if editable else "label"
    if role == "algorithm_selector":
        name_reason = (
            f"name pointer {hex_number(name_address)} is RAM: the OS writes the"
            " algorithm name there, the value text table names it"
        )
    program, program_end, program_error = decode_program(
        fw, address + RECORD_HEADER, limit
    )
    value_size = window["bytes"] if window else (2 if base in TWO_BYTE_KINDS else 1)
    computed = bool(kind & KIND_NO_EDIT)
    value_offset = None if computed else be16(raw, RECORD_VALUE)
    entry = {
        "record": hex_number(address),
        "flags": {
            "raw": hex_number(flags),
            "page_start": bool(flags & FLAG_PAGE_START),
            "page_more": bool(flags & FLAG_PAGE_MORE),
            "space_before_value": bool(flags & FLAG_SPACE_BEFORE_VALUE),
            "no_separator": bool(flags & FLAG_NO_SEPARATOR),
        },
        "kind": hex_number(kind),
        "kind_base": hex_number(base),
        "editable": editable,
        "role": role,
        "window": window,
        "value_offset": value_offset,
        "value_bytes": None if computed else value_size,
        "name_pointer": hex_number(name_address),
        "display_name": display,
        "display_ascii": clean_ascii(display) if display is not None else False,
        "format": KIND_FORMAT.get(base),
        "program": [op_json(item) for item in program] if program else None,
        "program_raw": (
            fw.os_bytes(
                address + RECORD_HEADER, program_end - address - RECORD_HEADER
            ).hex()
            if program_end is not None
            else None
        ),
        "program_end": hex_number(program_end) if program_end is not None else None,
        "program_error": program_error,
        "reason": reason or name_reason,
    }
    if entry["role"] == "computed":
        pointer = be16(raw, RECORD_VALUE)
        entry["display_routine"] = hex_number(be16(raw, RECORD_B2))
        entry["code_pointer"] = hex_number(pointer)
        code = fw.os_bytes(pointer, 8)
        entry["code_bytes"] = code.hex() if code is not None else None
        entry["code_parses"] = decode_program(fw, pointer, pointer + 8)[0] is not None
    return entry, None


def decode_algorithms(fw, descriptors, names, presets):
    users = parameter_records(fw, descriptors)
    extents = record_extents(users)
    first_preset = {}
    for preset in presets:
        first_preset.setdefault(preset.algorithm, preset)
    shared_lists = {}
    shared_streams = {}
    for descriptor in descriptors:
        shared_lists.setdefault(descriptor.param_list, []).append(descriptor.index)
        shared_streams.setdefault(
            (descriptor.stream_address, descriptor.bank), []
        ).append(descriptor.index)
    algorithms = []
    for descriptor in descriptors:
        record_addresses = read_record_pointers(fw, descriptor)
        preset = first_preset.get(descriptor.index)
        parameters = []
        for entry_index, address in enumerate(record_addresses):
            entry, reason = decode_record(
                fw, address, extents[address], entry_index == 0
            )
            if entry is None:
                parameters.append(
                    {
                        "entry": entry_index,
                        "record": hex_number(address),
                        "error": reason,
                    }
                )
                continue
            entry["entry"] = entry_index
            entry["users"] = [f"alg {alg} entry {ent}" for alg, ent in users[address]]
            if preset is not None and entry["editable"]:
                default = read_value(
                    preset, entry["value_offset"], entry["value_bytes"]
                )
                window = entry.get("window")
                if window is not None and window["signed"] and default is not None:
                    default = signed_byte(default)
                entry["default"] = default
                entry["default_preset"] = preset.filename
            else:
                entry["default"] = None
                entry["default_preset"] = None
            parameters.append(entry)
        algorithms.append(
            {
                "index": descriptor.index,
                "name": names[descriptor.index],
                "descriptor": hex_number(descriptor.address),
                "handler": hex_number(descriptor.handler),
                "second_handler": hex_number(descriptor.aux),
                "param_list": hex_number(descriptor.param_list),
                "param_count": descriptor.param_count,
                "stream_address": hex_number(descriptor.stream_address),
                "bank": descriptor.bank,
                "table": hex_number(descriptor.table),
                "shares_list_with": [
                    index
                    for index in shared_lists[descriptor.param_list]
                    if index != descriptor.index
                ],
                "shares_stream_with": [
                    index
                    for index in shared_streams[
                        (descriptor.stream_address, descriptor.bank)
                    ]
                    if index != descriptor.index
                ],
                "factory_presets": sum(
                    1
                    for candidate in presets
                    if candidate.algorithm == descriptor.index
                ),
                "first_preset": (
                    {
                        "file": preset.filename,
                        "name": preset.name,
                        "offset": hex_number(preset.offset),
                    }
                    if preset is not None
                    else None
                ),
                "parameters": parameters,
            }
        )
    return algorithms


def read_value(preset, offset, size):
    if offset < 0 or offset + size > len(preset.values):
        return None
    chunk = preset.values[offset : offset + size]
    return int.from_bytes(chunk, "big") if size == 2 else chunk[0]


def value_in_window(value, window):
    if value is None:
        return True
    low, high = window["min"], window["max"]
    if window["signed"]:
        value = signed_byte(value) if value > 0x7F else value
    return low <= value <= high


VIOLATION_NOTES = {
    "0x0": "the encoder clamps the minimum at $B0DA, the value path at $B67C checks only the maximum",
    "0x2": "the byte is outside the stored window; preset data loads verbatim and is clamped only on edit",
    "0x3": "the byte is outside the stored window; preset data loads verbatim and is clamped only on edit",
    "0x6": "the 16-bit value is above the record's maximum",
    "0x12": "the 16-bit value is outside 100..b2",
    "0x15": "the value is past the last entry of the record's display table",
}


def check_windows(algorithms, presets):
    """Every value a preset holds for an editable knob must sit in its window."""
    violations = []
    checked = 0
    skipped = []
    for algorithm in algorithms:
        candidates = [p for p in presets if p.algorithm == algorithm["index"]]
        for entry in algorithm["parameters"]:
            if not entry.get("editable") or entry.get("window") is None:
                continue
            if entry.get("default_preset") is None:
                continue
            for preset in candidates:
                value = read_value(preset, entry["value_offset"], entry["value_bytes"])
                if value is None:
                    skipped.append(
                        {
                            "record": entry["record"],
                            "preset": preset.filename,
                            "reason": "offset past the data",
                        }
                    )
                    continue
                checked += 1
                if not value_in_window(value, entry["window"]):
                    violations.append(
                        {
                            "algorithm": algorithm["index"],
                            "record": entry["record"],
                            "preset": preset.filename,
                            "value": value,
                            "window": [entry["window"]["min"], entry["window"]["max"]],
                            "signed": entry["window"]["signed"],
                            "kind": entry["kind"],
                            "note": VIOLATION_NOTES.get(entry["kind_base"], ""),
                        }
                    )
    return {
        "presets": len(presets),
        "values_checked": checked,
        "violation_count": len(violations),
        "violations": violations[:40],
        "skipped": skipped[:20],
    }


def check_names(algorithms):
    """Every knob's name must decode to plain ASCII; selector rows name nothing."""
    knobs = 0
    not_ascii = []
    undecodable = []
    selector_rows = 0
    for algorithm in algorithms:
        for entry in algorithm["parameters"]:
            if entry.get("role") == "algorithm_selector":
                selector_rows += 1
                continue
            if entry.get("role") != "knob":
                continue
            knobs += 1
            if entry.get("display_name") is None:
                undecodable.append(
                    {
                        "algorithm": algorithm["index"],
                        "entry": entry["entry"],
                        "record": entry["record"],
                        "pointer": entry.get("name_pointer"),
                        "reason": entry.get("reason"),
                    }
                )
            elif not entry["display_ascii"]:
                not_ascii.append(
                    {
                        "algorithm": algorithm["index"],
                        "entry": entry["entry"],
                        "record": entry["record"],
                        "name": entry["display_name"],
                    }
                )
    return {
        "knobs": knobs,
        "selector_rows": selector_rows,
        "non_ascii": not_ascii,
        "undecodable": undecodable,
    }


def check_opcode_lengths(fw, users):
    """Re-parse every program with each opcode length shifted; report which break."""
    extents = record_extents(users)
    used = {}
    pinned = {}
    for address in sorted(users):
        program, _, error = decode_program(
            fw, address + RECORD_HEADER, extents[address]
        )
        if program is None:
            raise SystemExit(f"record {hex_number(address)} does not parse: {error}")
        for item in program:
            used[item.op] = used.get(item.op, 0) + 1
    for op in sorted(used):
        if op in CONDITIONAL_OPS or op == 0x2B or op in TERMINAL_OPS:
            continue
        pinned[op] = True
        base = OPCODES[op].operands
        for delta in (-1, 1):
            if base + delta < 0:
                continue
            replaced = dict(OPCODES)
            replaced[op] = OPCODES[op]._replace(operands=base + delta)
            if _all_programs_fit(fw, users, extents, replaced):
                pinned[op] = False
                break
    return used, pinned


def _all_programs_fit(fw, users, extents, table):
    for address in sorted(users):
        code = fw.os_bytes(
            address + RECORD_HEADER, extents[address] - address - RECORD_HEADER
        )
        position = 0
        while True:
            if position >= len(code):
                return False
            raw_op = code[position]
            op = raw_op & KIND_MASK
            if op in TERMINAL_OPS or op >= OP_FIRST_INVALID:
                break
            if op == 0x2B:
                length = 1 + 2 * (code[position + 1] if position + 1 < len(code) else 0)
            elif op in (0x10, 0x11):
                following = code[position + 2] if position + 2 < len(code) else 0
                length = 2 if following else 1
            else:
                length = table[op].operands
            position += 1 + length
            if position > len(code):
                return False
    return True


class ManualEntry(NamedTuple):
    index: int
    name: str
    low: int | None
    high: int | None
    unit: str


# OS $CE05 maps a stored byte to the number shown for kinds $02/$03 ($B173 is the
# lookup, $AB4C and $AB67 apply it), so their display range differs from the window.
STEP_TABLE = 0xCE05
STEP_TABLE_BYTES = 0x80
TABLE_KINDS = frozenset({"0x4", "0x8", "0x9", "0xd", "0xf", "0x11", "0x15"})
MANUAL_PARAM = re.compile(r"^\s*(\d{2})\s*[-\u2013=]\s*(\S.*?)\s{2,}Range:\s*(.+?)\s*$")
MANUAL_RANGE = re.compile(r"^(-?\d+)\s*(?:to|through)\s*(-?\d+)")
# One manual page can name several algorithms ("SMALL ROOM REV, LARGE ROOM REV").
MANUAL_HEADING = re.compile(r"^[A-Z0-9][A-Z0-9 /&+.,'-]{2,}$")


def read_manual(path, names):
    """The manual's per-algorithm parameter names and ranges, by OCR text.

    Only the lines that state a range are read: printed page N is PDF page N+16,
    so every algorithm section repeats its parameters with their ranges there.
    """
    try:
        done = subprocess.run(
            ["pdftotext", "-layout", str(path), "-"],
            capture_output=True,
            text=True,
            timeout=300,
            check=False,
        )
    except (OSError, subprocess.TimeoutExpired):
        return None, "pdftotext is not available"
    if done.returncode != 0:
        return None, f"pdftotext exited {done.returncode}"
    known = {normalize(name): name for name in names}
    sections = {}
    current = None
    for line in done.stdout.splitlines():
        stripped = line.strip()
        if MANUAL_HEADING.match(stripped) and len(stripped) < 80:
            keys = section_keys(known, stripped)
            if keys:
                current = [
                    sections.setdefault(key, {"section": stripped, "entries": {}})
                    for key in keys
                ]
                continue
        match = MANUAL_PARAM.match(line)
        if match is None or current is None:
            continue
        index = int(match.group(1))
        text = match.group(3)
        numbers = MANUAL_RANGE.match(text)
        low = high = None
        if numbers is not None:
            low, high = int(numbers.group(1)), int(numbers.group(2))
        unit = text[numbers.end() :].strip() if numbers is not None else text.strip()
        entry = ManualEntry(index, match.group(2).strip(), low, high, unit)
        for section in current:
            # A section numbers its parameters once; a lower number restarts the
            # list, which is a later page quoting the same algorithm.
            if index <= section.get("last", 0):
                continue
            section["last"] = index
            previous = section["entries"].get(index)
            if previous is None or (previous.low is None and entry.low is not None):
                section["entries"][index] = entry
    return sections, None


def section_keys(known, heading):
    """The firmware algorithms a manual heading names; one page can cover several."""
    keys = []
    for part in heading.split(","):
        key = normalize(part)
        if not key:
            continue
        match = key if key in known else None
        if match is None:
            close = difflib.get_close_matches(key, list(known), n=1, cutoff=0.84)
            match = close[0] if close else None
        if match is not None and match not in keys:
            keys.append(match)
    return keys


def normalize(text):
    return re.sub(r"[^a-z0-9]+", " ", text.lower()).strip()


UNIT_WORDS = ("khz", "hz", "db", "ms")


def strip_units(text):
    for word in UNIT_WORDS:
        text = text.replace(word, "")
    return text


def name_grade(manual_text, firmware_text):
    """exact, extended, fragment (a row may show only part of the book's name)."""
    if not manual_text or not firmware_text:
        return None
    if manual_text == firmware_text:
        return "exact"
    if manual_text in firmware_text:
        return "extended"
    if firmware_text in manual_text:
        return "fragment"
    short = strip_units(firmware_text)
    if short and short in manual_text:
        return "fragment"
    return None


def check_manual(algorithms, manual):
    """Compare the manual's numbered parameters with the decoded records."""
    if manual is None:
        return {"available": False}, []
    firmware = {normalize(item["name"]): item for item in algorithms}
    name_checks = 0
    name_hits = 0
    name_grades = {}
    name_misses = []
    range_checks = 0
    range_hits = 0
    range_misses = []
    ranges_skipped = 0
    matched = []
    detail = []
    for key in sorted(manual):
        target = firmware.get(key)
        if target is None:
            continue
        matched.append(target["index"])
        entries = {entry["entry"]: entry for entry in target["parameters"]}
        for index in sorted(manual[key]["entries"]):
            item = manual[key]["entries"][index]
            record = entries.get(index)
            if record is None:
                continue
            name_checks += 1
            manual_tokens = normalize(item.name).replace(" ", "")
            firmware_tokens = normalize(record["display_name"] or "").replace(" ", "")
            grade = name_grade(manual_tokens, firmware_tokens)
            detail.append(
                {
                    "algorithm": target["index"],
                    "algorithm_name": target["name"],
                    "section": manual[key]["section"],
                    "entry": index,
                    "manual_name": item.name,
                    "firmware_name": record["display_name"],
                    "name_grade": grade,
                    "manual_range": None if item.low is None else [item.low, item.high],
                }
            )
            if grade is not None:
                name_hits += 1
                name_grades[grade] = name_grades.get(grade, 0) + 1
            else:
                name_misses.append(
                    {
                        "algorithm": target["index"],
                        "algorithm_name": target["name"],
                        "entry": index,
                        "manual": item.name,
                        "firmware": record["display_name"],
                        "page_more": record["flags"]["page_more"],
                    }
                )
            window = record.get("window")
            if window is None or item.low is None:
                continue
            if record["kind_base"] in TABLE_KINDS:
                ranges_skipped += 1
                continue
            range_checks += 1
            shown = window.get("display") or {
                "min": window["min"],
                "max": window["max"],
            }
            detail[-1]["firmware_range"] = [shown["min"], shown["max"]]
            detail[-1]["stored_range"] = [window["min"], window["max"]]
            detail[-1]["range_agrees"] = (
                item.low == shown["min"] and item.high == shown["max"]
            )
            if item.low == shown["min"] and item.high == shown["max"]:
                range_hits += 1
            else:
                range_misses.append(
                    {
                        "algorithm": target["index"],
                        "algorithm_name": target["name"],
                        "entry": index,
                        "name": record["display_name"],
                        "manual": [item.low, item.high, item.unit],
                        "firmware": [shown["min"], shown["max"]],
                        "stored": [window["min"], window["max"]],
                        "kind": record["kind"],
                    }
                )
    summary = {
        "available": True,
        "sections_read": len(manual),
        "algorithms_matched": sorted(set(matched)),
        "algorithms_with_rows": sorted({row["algorithm"] for row in detail}),
        "name_checks": name_checks,
        "name_agreements": name_hits,
        "name_grades": name_grades,
        "name_disagreements": name_misses,
        "range_checks": range_checks,
        "range_agreements": range_hits,
        "range_disagreements": range_misses,
        "ranges_skipped_as_table": ranges_skipped,
    }
    return summary, detail


def length_evidence(op, used, pinned):
    if not used.get(op):
        return "unused"
    if op in TERMINAL_OPS:
        return "terminator"
    if op == 0x2B or op in CONDITIONAL_OPS:
        return "variable"
    return "records" if pinned.get(op) else "handler"


def read_opcode_table(fw):
    """The interpreter's dispatch table at bank 9 $319D, one word per opcode."""
    data = fw.bank_bytes(9, OPCODE_TABLE, 2 * OP_FIRST_INVALID)
    if data is None:
        return None
    return [be16(data, 2 * op) for op in range(OP_FIRST_INVALID)]


def check_opcode_table(fw):
    table = read_opcode_table(fw)
    if table is None:
        return {"address": hex_number(OPCODE_TABLE), "read": False}
    mismatches = [
        {
            "op": hex_number(op),
            "table": hex_number(table[op]),
            "decoder": hex_number(OPCODES[op].handler),
        }
        for op in range(OP_FIRST_INVALID)
        if op in OPCODES and OPCODES[op].handler != table[op]
    ]
    return {
        "address": hex_number(OPCODE_TABLE),
        "read": True,
        "entries": len(table),
        "mismatches": mismatches,
    }


def check_computed(algorithms):
    """Records that store no value: bit 6 of the kind makes b2 a display routine."""
    seen = {}
    for algorithm in algorithms:
        for entry in algorithm["parameters"]:
            if entry.get("role") == "computed":
                seen[entry["record"]] = {
                    "record": entry["record"],
                    "kind": entry["kind"],
                    "display_routine": entry.get("display_routine"),
                    "code_pointer": entry.get("code_pointer"),
                    "code_bytes": entry.get("code_bytes"),
                    "code_parses": entry.get("code_parses"),
                }
    rows = [seen[address] for address in sorted(seen)]
    return {
        "records": len(rows),
        "unparsed_code": [row for row in rows if not row["code_parses"]],
        "detail": rows,
    }


def check_mix_volume(algorithms):
    """Entry 1 is Mix at offset 33 and entry 2 Volume at offset 32 where present."""
    with_params = 0
    mix = 0
    volume = 0
    exceptions = []
    for algorithm in algorithms:
        if not algorithm["param_count"]:
            exceptions.append(
                {"algorithm": algorithm["index"], "reason": "no parameters"}
            )
            continue
        with_params += 1
        entries = {entry["entry"]: entry for entry in algorithm["parameters"]}
        if entries.get(1, {}).get("value_offset") == MIX_OFFSET:
            mix += 1
        else:
            exceptions.append(
                {
                    "algorithm": algorithm["index"],
                    "entry": 1,
                    "record": entries.get(1, {}).get("record"),
                }
            )
        if entries.get(2, {}).get("value_offset") == VOLUME_OFFSET:
            volume += 1
        else:
            exceptions.append(
                {
                    "algorithm": algorithm["index"],
                    "entry": 2,
                    "record": entries.get(2, {}).get("record"),
                }
            )
    return {
        "algorithms_with_parameters": with_params,
        "entry1_is_mix": mix,
        "entry2_is_volume": volume,
        "exceptions": exceptions,
    }


def opcode_report(used, pinned):
    rows = []
    for op in range(OP_FIRST_INVALID):
        info = OPCODES.get(op)
        if info is None:
            continue
        rows.append(
            {
                "op": hex_number(op),
                "name": info.name,
                "handler": hex_number(info.handler),
                "operand_bytes": info.operands,
                "gpr_operand": info.gpr,
                "gpr_operands": info.gprs,
                "conditional": op in CONDITIONAL_OPS,
                "records_using": used.get(op, 0),
                "length_evidence": length_evidence(op, used, pinned),
                "note": info.note,
            }
        )
    return rows


def kind_report():
    rows = []
    for kind in range(0x16):
        rule = KIND_RULES.get(kind, "")
        rows.append(
            {
                "kind": hex_number(kind),
                "bytes": 2 if kind in TWO_BYTE_KINDS else 1,
                "format": KIND_FORMAT.get(kind),
                "window_rule": rule,
                "editable": kind not in (0x05, 0x09, 0x0B, 0x0C),
            }
        )
    rows.append(
        {
            "kind": "+" + hex_number(KIND_NO_EDIT),
            "bytes": 1,
            "format": "custom routine at b2",
            "window_rule": "bit 6 of the kind: not editable, +4 is a code pointer",
            "editable": False,
        }
    )
    return rows


def format_window(window):
    if window is None:
        return "none"
    kind = "signed" if window["signed"] else "unsigned"
    return f"{window['min']}..{window['max']} {kind} {window['bytes']}B"


def write_report(path, document):
    lines = []
    validation = document["validation"]
    lines.append("DP/4 algorithm parameters, decoded from OS v1.15")
    lines.append("")
    lines.append(f"algorithms: {len(document['algorithms'])}")
    lines.append(f"parameter records: {validation['programs']['records']}")
    lines.append(f"factory presets read: {validation['windows']['presets']}")
    lines.append(f"opcodes used: {validation['opcodes']['used']} of {OP_FIRST_INVALID}")
    lines.append("")
    lines.append("Validation")
    lines.append(
        f"  programs: {validation['programs']['parsed']} parsed,"
        f" {validation['programs']['exact']} ending exactly at the next record,"
        f" {validation['programs']['followed_by_data']} followed by other data,"
        f" {len(validation['programs']['failures'])} failures"
    )
    windows = validation["windows"]
    lines.append(
        f"  windows: {windows['values_checked']} preset values checked,"
        f" {windows['violation_count']} outside their window"
    )
    for violation in windows["violations"][:5]:
        lines.append(
            f"    alg {violation['algorithm']} {violation['record']}"
            f" preset {violation['preset']} value {violation['value']}"
            f" window {violation['window']}"
        )
    table_check = validation["opcode_table"]
    lines.append(
        f"  opcode table at {table_check['address']}:"
        f" {table_check.get('entries', 0)} handlers,"
        f" {len(table_check.get('mismatches', []))} mismatches against the decoders"
    )
    mix_volume = validation["mix_volume"]
    lines.append(
        f"  entry 1 is Mix (offset 33) for {mix_volume['entry1_is_mix']}"
        f"/{mix_volume['algorithms_with_parameters']} algorithms,"
        f" entry 2 is Volume (offset 32) for {mix_volume['entry2_is_volume']};"
        f" {len(mix_volume['exceptions'])} algorithms carry no parameters"
    )
    computed = validation["computed"]
    lines.append(
        f"  computed records: {computed['records']}, of which"
        f" {len(computed['unparsed_code'])} hold code at +4 that does not parse as"
        " a program:"
    )
    for row in computed["detail"]:
        lines.append(
            f"    {row['record']} kind {row['kind']} drawn by {row['display_routine']}"
            f" code {row['code_pointer']} bytes {row['code_bytes']}"
            f" parses {'yes' if row['code_parses'] else 'no'}"
        )
    names = validation["names"]
    lines.append(
        f"  names: {len(names['non_ascii'])} not plain ASCII,"
        f" {len(names['undecodable'])} undecodable"
    )
    for item in names["undecodable"][:5]:
        lines.append(
            f"    alg {item['algorithm']} entry {item['entry']} {item['record']}: {item['reason']}"
        )
    manual = validation["manual"]
    if manual.get("available"):
        lines.append(
            f"  manual: {len(manual['algorithms_matched'])} algorithm sections"
            f" matched, {len(manual['algorithms_with_rows'])} with comparable rows"
            f" (detail in {DEFAULT_MANUAL_REPORT}),"
            f" names {manual['name_agreements']}/{manual['name_checks']},"
            f" ranges {manual['range_agreements']}/{manual['range_checks']}"
        )
        for item in manual["range_disagreements"][:6]:
            lines.append(
                f"    alg {item['algorithm']} {item['algorithm_name']} entry {item['entry']}"
                f" {item['name']!r}: manual {item['manual'][0]}..{item['manual'][1]}"
                f" firmware {item['firmware'][0]}..{item['firmware'][1]} kind {item['kind']}"
            )
        for item in manual["name_disagreements"][:6]:
            lines.append(
                f"    alg {item['algorithm']} entry {item['entry']}: manual {item['manual']!r}"
                f" firmware {item['firmware']!r}"
            )
    else:
        lines.append(f"  manual: skipped ({manual.get('reason')})")
    lines.append("")
    lines.append(
        "How to read a decoded name: the OS prints record+6 through $B390 with"
    )
    lines.append(
        "bank 7 selected, expanding $9E continuations and swallowing $87 display"
    )
    lines.append(
        "macros. A row whose flags carry bit 6 continues the row above it on the"
    )
    lines.append("same display line, so its string starts with the previous row's unit")
    lines.append("text (for example 'HzGain    db LoShv' is the Bass Gain row of the")
    lines.append(
        "Parametric EQ page). Rows with kind bit 6 set are not editable, carry a"
    )
    lines.append("code pointer in +4 instead of a value offset, and are drawn by the")
    lines.append("routine at b2. Entry 0 of every list is the algorithm selector: its")
    lines.append("value is the algorithm number and its name pointer is RAM.")
    lines.append("")
    lines.append("Opcodes (program bytes after the opcode; a GPR target is the byte")
    lines.append(
        "bank 9 $3217 consumes; lengths come from the handlers, marked as data"
    )
    lines.append("pinned when shifting one byte makes a record miss its end)")
    for row in document["opcodes"]:
        if not row["records_using"]:
            continue
        lines.append(
            f"  {row['op']:>4s} {row['name']:34s} handler {row['handler']}"
            f"  operands {row['operand_bytes']:2d}  gpr {row['gpr_operand']}"
            f"  records {row['records_using']:3d}  {row['length_evidence']}"
            + (f"  note: {row['note']}" if row["note"] else "")
        )
    unused = document["validation"]["opcodes"]["unused"]
    lines.append(f"  unused by any record: {unused}")
    lines.append(
        f"  variable length: {document['validation']['opcodes']['length_variable']}"
    )
    lines.append(
        f"  length from the handler alone: {document['validation']['opcodes']['length_not_pinned']}"
    )
    lines.append("")
    lines.append("Kinds (window enforced by $B036 and $B67C; display format at $A8F6)")
    for row in document["kinds"]:
        lines.append(
            f"  {row['kind']:>5s} {row['bytes']}B  {row['format'] or '-':52s}"
            f" {row['window_rule']}"
        )
    lines.append("")
    for algorithm in document["algorithms"]:
        lines.append(
            f"Algorithm {algorithm['index']:2d}  {algorithm['name']}"
            f"   descriptor {algorithm['descriptor']}  list {algorithm['param_list']}"
            f"  params {algorithm['param_count']}"
        )
        lines.append(
            f"  handler {algorithm['handler']} second {algorithm['second_handler']}"
            f"  stream {algorithm['stream_address']} bank {algorithm['bank']}"
            f"  table {algorithm['table']}"
        )
        if algorithm["shares_list_with"]:
            lines.append(f"  shares list with: {algorithm['shares_list_with']}")
        if algorithm["shares_stream_with"]:
            lines.append(f"  shares stream with: {algorithm['shares_stream_with']}")
        if algorithm["first_preset"]:
            lines.append(
                f"  factory presets: {algorithm['factory_presets']}, first"
                f" {algorithm['first_preset']['file']}"
                f" ({algorithm['first_preset']['name']!r})"
            )
        else:
            lines.append("  factory presets: none, no default available")
        for entry in algorithm["parameters"]:
            if "error" in entry:
                lines.append(
                    f"  [{entry['entry']:2d}] {entry['record']}  {entry['error']}"
                )
                continue
            flags = entry["flags"]
            marks = ""
            if flags["page_start"]:
                marks += "page-start "
            if flags["page_more"]:
                marks += "continues "
            where = (
                f"off {entry['value_offset']}/{entry['value_bytes']}B"
                if entry["value_offset"] is not None
                else f"code {entry.get('code_pointer')} drawn by {entry.get('display_routine')}"
            )
            lines.append(
                f"  [{entry['entry']:2d}] {entry['record']}  {entry['role']:17s}"
                f" flags {flags['raw']} {marks}"
                f"kind {entry['kind']}  {format_window(entry['window'])}  {where}"
            )
            lines.append(
                f"       name {entry['display_name']!r}"
                + (f"  format {entry['format']}" if entry["format"] else "")
            )
            if entry.get("window") and entry["window"].get("value_text"):
                table = entry["window"]["value_text"]
                sample = table["entries"][:6]
                lines.append(
                    f"       value text ({table['entry_bytes']} chars, max"
                    f" {table['max_index']}): {sample}"
                )
            if entry.get("default") is not None:
                lines.append(
                    f"       default {entry['default']} from {entry['default_preset']}"
                )
            if entry.get("program"):
                parts = []
                for item in entry["program"]:
                    text = f"{item['op']:02x}"
                    if item["operands"]:
                        text += " " + item["operands"]
                    if item["gpr"] is not None:
                        text += f" (gpr {item['gpr']})"
                    parts.append(text)
                lines.append(f"       program: {' | '.join(parts)}")
            if entry.get("program_error"):
                lines.append(f"       program error: {entry['program_error']}")
        lines.append("")
    path.write_text("\n".join(lines), encoding="utf-8")


def write_manual_report(path, detail):
    """Per-algorithm comparison of the manual's parameter list with the records."""
    lines = ["Manual parameter cross-check (manual text from pdftotext -layout)", ""]
    if not detail:
        lines.append("no manual text: nothing compared")
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return
    name_ok = sum(1 for row in detail if row["name_grade"])
    range_rows = [row for row in detail if row.get("firmware_range")]
    range_ok = sum(1 for row in range_rows if row.get("range_agrees"))
    lines.append(
        f"{len({row['algorithm'] for row in detail})} algorithms,"
        f" {len(detail)} parameters, names {name_ok} agreed,"
        f" ranges {range_ok}/{len(range_rows)}"
    )
    lines.append("")
    current = None
    for row in detail:
        if row["algorithm"] != current:
            current = row["algorithm"]
            lines.append(
                f"Algorithm {current} {row['algorithm_name']}  (manual: {row['section']!r})"
            )
        range_text = "-"
        if row.get("firmware_range"):
            range_text = (
                f"{row['manual_range'][0]}..{row['manual_range'][1]}"
                f" vs {row['firmware_range'][0]}..{row['firmware_range'][1]}"
                + (
                    ""
                    if row.get("range_agrees")
                    else f" (stored {row['stored_range'][0]}..{row['stored_range'][1]})"
                )
            )
        lines.append(
            f"  {row['entry']:2d} {row['name_grade'] or 'MISS':8s}"
            f" manual {row['manual_name']!r:44s} firmware {row['firmware_name']!r:40s} {range_text}"
        )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--firmware", type=Path, default=DEFAULT_FIRMWARE)
    parser.add_argument("--presets", type=Path, default=DEFAULT_PRESETS)
    parser.add_argument(
        "--json", type=Path, default=DEFAULT_FIRMWARE / "algparams.json"
    )
    parser.add_argument(
        "--report", type=Path, default=DEFAULT_FIRMWARE / "algparams.txt"
    )
    parser.add_argument("--manual-report", type=Path, default=DEFAULT_MANUAL_REPORT)
    parser.add_argument(
        "--manual",
        type=Path,
        default=RE_ROOT / "downloads" / "dp4_manual.pdf",
        help="manual PDF for the range cross-check; skipped when absent",
    )
    return parser.parse_args(argv)


def main(argv):
    args = parse_args(argv)
    fw = read_images(args.firmware)
    names = read_names(fw)
    descriptors = read_descriptors(fw)
    presets = read_presets(args.presets)
    algorithms = decode_algorithms(fw, descriptors, names, presets)
    users = parameter_records(fw, descriptors)
    extents = record_extents(users)

    programs = {
        "records": len(users),
        "parsed": 0,
        "exact": 0,
        "followed_by_data": 0,
        "failures": [],
    }
    for address in sorted(users):
        program, end, error = decode_program(
            fw, address + RECORD_HEADER, extents[address]
        )
        if program is None:
            programs["failures"].append({"record": hex_number(address), "error": error})
            continue
        programs["parsed"] += 1
        if end == extents[address]:
            programs["exact"] += 1
        else:
            programs["followed_by_data"] += 1
    used, pinned = check_opcode_lengths(fw, users)
    manual, manual_reason = (None, "not requested")
    if args.manual.is_file():
        manual, manual_reason = read_manual(args.manual, names)
    manual_summary, manual_detail = (
        check_manual(algorithms, manual)
        if manual is not None
        else ({"available": False, "reason": manual_reason}, [])
    )
    document = {
        "firmware": {
            "os": {
                "file": OS_RECORD,
                "bytes": OS_SIZE,
                "sha256": OS_SHA256,
                "base": hex_number(OS_BASE),
            },
            "ucode": {
                "file": UCODE_RECORD,
                "bytes": UCODE_SIZE,
                "sha256": UCODE_SHA256,
            },
            "window": {"base": hex_number(WINDOW_BASE), "bytes": WINDOW_BYTES},
            "string_bank": STRING_BANK,
            "value_text_bank": hex_number(VALUE_TEXT_BANK),
            "value_array_bytes": VALUE_ARRAY_BYTES,
            "preset_data": {
                "offset": PRESET_DATA,
                "bytes": PRESET_VALUE_BYTES,
                "note": "tag byte, 16 name bytes, then the value array; byte 0 is the algorithm",
            },
        },
        "opcodes": opcode_report(used, pinned),
        "kinds": kind_report(),
        "algorithms": algorithms,
        "validation": {
            "programs": programs,
            "windows": check_windows(algorithms, presets),
            "opcode_table": check_opcode_table(fw),
            "mix_volume": check_mix_volume(algorithms),
            "computed": check_computed(algorithms),
            "names": check_names(algorithms),
            "opcodes": {
                "used": len(used),
                "unused": [
                    hex_number(op) for op in range(OP_FIRST_INVALID) if op not in used
                ],
                "length_not_pinned": [
                    hex_number(op)
                    for op, state in sorted(pinned.items())
                    if state is not True
                ],
                "length_variable": [
                    hex_number(op)
                    for op in sorted(used)
                    if op in CONDITIONAL_OPS or op == 0x2B
                ],
            },
            "manual": manual_summary,
        },
    }
    write_manual_report(args.manual_report, manual_detail)
    args.json.parent.mkdir(parents=True, exist_ok=True)
    args.json.write_text(
        json.dumps(document, indent=1, sort_keys=False) + "\n", encoding="utf-8"
    )
    write_report(args.report, document)
    summary = document["validation"]
    print(
        f"{len(algorithms)} algorithms, {programs['records']} records,"
        f" {programs['parsed']} programs parsed"
        f" ({len(programs['failures'])} failures),"
        f" {summary['windows']['violation_count']} window violations,"
        f" {len(summary['names']['undecodable'])} undecodable names"
    )
    return 0 if not programs["failures"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
