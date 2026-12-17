#!/usr/bin/env python3
"""H3500 knob windows from the firmware's own descriptor (static, read-only).

An algorithm's NRPN table sits at the page offset its code writes to $60F5, and $60F7
holds how many entries it has. A table entry is the page-relative handler for one knob;
the handler leads to the knob's 38-byte descriptor, which holds the knob's
window: min at offset $13, max at $15, step at $17, each a big-endian signed word. The
boot install $F223 copies min, max and step into $606E, $606C and $60DC, the edit path
$F039 clamps a knob at $606C, and $F2A8 (through $BCD8) clamps a value the page applies.
A handler that is a bare RTS or that never loads a descriptor has no window: a switch, a
Level, or a knob whose page routine stores the word unchecked.

Usage:
    knob_table.py [effect ...]    print each effect's windows in NRPN order
    knob_table.py --emit PATH     write the C table tests/h35k_check.c compares itself to

The windows are read from the split records under reverse_engineering/firmware/
(make firmware). --emit also needs each knob's NRPN number: the firmware adapters' k_*nrpn
arrays, the same map the recorder drives, or for the effects whose adapter computes it a
function of the knob, with the header enum that gives the knob count.
"""

import argparse
import re
import struct
from pathlib import Path

import capstone

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
ROM_DIR = HERE / "firmware"
TESTS = ROOT / "tests"

DISASSEMBLER = capstone.Cs(capstone.CS_ARCH_M680X, capstone.CS_MODE_M680X_6809)

# effect: the record under ROM_DIR, its NRPN table page offset and entries, then how its
# knobs' NRPN numbers are found: either the firmware adapter array that holds them (the map
# the recorder drives), or a function of the library's knob count, with the header enum that
# gives that count. Which segment holds which algorithm's table is in EFFECTS.md.
REC65 = "rom2_28000_t65_s02.bin"  # the shift family 100-104 share one code segment
REC69 = "rom4_04000_t69_s02.bin"
REC6B = "rom4_00000_t6b_s00.bin"
REC6C = "rom4_0c000_t6c_s00.bin"
REC72 = "rom2_00000_t72_s00.bin"
REC74 = "rom2_04000_t74_s00.bin"
REC75 = "rom2_08000_t75_s00.bin"
REC76 = "rom2_0c000_t76_s00.bin"
REC70 = "rom2_30000_t70_s00.bin"
REC6F = "rom2_34000_t6f_s00.bin"
REC73 = "rom2_3c000_t73_s00.bin"
REC77 = "rom2_38000_t77_s00.bin"
REC7A = "rom3_00000_t7a_s01.bin"
REC7B = "rom3_08000_t7b_s01.bin"


def nrpn_identity(knobs):
    """Every knob's NRPN number is its place in the table (108 Ultra-Tap)."""
    return list(range(knobs))


def nrpn_stutter(knobs):
    """Stutter's four Levels sit at NRPN 9..12, between Mix and Length 1."""
    return [knob if knob < 9 else knob + 4 for knob in range(knobs)]


def nrpn_modfactory1(knobs):
    """mod factory|one: the 28 patch destinations, then two knob NRPNs for its two knobs."""
    dests = enum_value("src/h35k_modfactory1.h", "H35K_MODFACTORY1_MOD_SCALE_2_IN") + 1
    return [knob if knob < dests else knob + 2 for knob in range(knobs)]


def nrpn_modfactory2(knobs):
    """mod factory|two: as |one, and two more for the Levels after Splice 2."""
    dests = enum_value("src/h35k_modfactory2.h", "H35K_MODFACTORY2_MOD_SCALE_2_IN") + 1
    last = enum_value("src/h35k_modfactory2.h", "H35K_MODFACTORY2_SPLICE_2")
    return [
        knob if knob < dests else knob + 2 if knob <= last else knob + 4
        for knob in range(knobs)
    ]


EFFECTS = {
    "longdigiplex": (REC69, 0x0432, 51, ("firmware_digiplex.c", "k_long_nrpn")),
    "dualdigiplex": (REC69, 0x02D4, 51, ("firmware_digiplex.c", "k_dual_nrpn")),
    "sweptcombs": (REC69, 0x05A5, 51, ("firmware_digiplex.c", "k_sweptcombs_nrpn")),
    "sweptreverb": (REC69, 0x08BC, 51, ("firmware_digiplex.c", "k_sweptreverb_nrpn")),
    "reverbfactory": (REC6B, 0x02F2, 26, ("firmware_reverbfactory.c", "k_nrpn")),
    "ultratap": (
        REC6C,
        0x033F,
        55,
        nrpn_identity,
        ("src/h35k_ultratap.h", "H35K_ULTRATAP_KNOBS"),
    ),
    "denseroom": (REC72, 0x03B5, 37, ("firmware_denseroom.c", "k_nrpn")),
    "phaser": (REC77, 0x046A, 21, ("firmware_phaser.c", "k_nrpn")),
    "banddelay": (REC75, 0x04B0, 60, ("firmware_banddelay.c", "k_nrpn")),
    "stringmodeller": (REC76, 0x04D7, 45, ("firmware_stringmodeller.c", "k_nrpn")),
    "vocoder": (REC73, 0x02BE, 13, ("firmware_vocoder.c", "k_nrpn")),
    "multishift": (REC74, 0x05AB, 37, ("firmware_multishift.c", "k_nrpn")),
    "patchfactory": (REC6F, 0x0401, 32, ("firmware_patchfactory.c", "k_nrpn")),
    "stutter": (
        REC70,
        0x0462,
        44,
        nrpn_stutter,
        ("src/h35k_stutter.h", "H35K_STUTTER_KNOBS"),
    ),
    "diatonicshift": (REC65, 0x0911, 40, ("firmware_shift.c", "k_diatonic_nrpn")),
    "layeredshift": (REC65, 0x04D8, 40, ("firmware_shift.c", "k_dual_nrpn")),
    "dualshift": (REC65, 0x04D8, 40, ("firmware_shift.c", "k_dual_nrpn")),
    "stereoshift": (REC65, 0x063C, 40, ("firmware_shift.c", "k_stereo_nrpn")),
    "reverseshift": (REC65, 0x07BB, 40, ("firmware_shift.c", "k_reverse_nrpn")),
    "modfactory1": (
        REC7A,
        0x05CA,
        89,
        nrpn_modfactory1,
        ("src/h35k_modfactory1.h", "H35K_MODFACTORY1_KNOBS"),
    ),
    "modfactory2": (
        REC7B,
        0x0624,
        89,
        nrpn_modfactory2,
        ("src/h35k_modfactory2.h", "H35K_MODFACTORY2_KNOBS"),
    ),
}

# A knob whose applied word is a multiple of its NRPN value, by effect and NRPN: the
# digiplex family's Glide Speed ($145E) applies hundredths of a percent where the library's
# raw is a percent.
SCALED = {
    ("longdigiplex", 4): 100,
    ("dualdigiplex", 4): 100,
    ("sweptcombs", 4): 100,
    ("sweptreverb", 4): 100,
}
# A knob whose applied word is the mirror of the library's raw, so the two windows say the
# same thing: 107's Enable and 108's Stereo are off/on switches the firmware stores as 0 or -1.
MIRRORED = {("reverbfactory", 15), ("ultratap", 5)}
# A knob whose page narrows its descriptor's window before it applies it, so the usable
# window is the one here. The shift family's delay descriptor $144D reads 0..1000, but the
# conversion routine $1516 clamps to 0..500 whenever $714C and $7154 are both set, which
# every algorithm's entry segment does except 100's and 101's ($6401 leaves $7154 = 0,
# $6501 leaves $714C = 0). So 102's and 103's delay stops at 500 ms applied.
# 123's detuner delays read 0..700 but the base board's detuner memory holds 0..175 ms
# (EFFECTS.md, mod factory|two's Windows).
NARROWED = {
    ("dualshift", 5): 500,
    ("dualshift", 7): 500,
    ("stereoshift", 7): 500,
    ("modfactory2", 35): 175,
    ("modfactory2", 36): 175,
}
STUB_HANDLERS = (0x0000, 0x10D9)


def u16(buf, at):
    return (buf[at] << 8) | buf[at + 1]


def s16(buf, at):
    return struct.unpack(">h", bytes(buf[at : at + 2]))[0]


# The OS routines that take a knob descriptor in X: $F02E/$F039 the edit path, $F08C,
# $F097, $F0A2, $F0C9, $F0D9, $F0E4, $F0EF, $F0F7, $F0FF, $F10A, $F115 and $F11D the
# apply paths, $F2A8 the one that clamps into the window first. A loader is an
# `ldx #descriptor` followed by an indirect call to one of them; a page routine that only
# stores the knob's word calls the display instead and has no window.
DESCRIPTOR_CALLS = frozenset(
    (
        0xF02E,
        0xF039,
        0xF08C,
        0xF097,
        0xF0A2,
        0xF0C9,
        0xF0D9,
        0xF0E4,
        0xF0EF,
        0xF0F7,
        0xF0FF,
        0xF10A,
        0xF115,
        0xF11D,
        0xF2A8,
    )
)
# ROM1 is the OS as the CPU sees it: file offset = address - $8000, which holds the
# vector page the pages call through.
OS_RECORD = None


def os_rom():
    """ROM1's bytes, read once."""
    global OS_RECORD
    if OS_RECORD is None:
        OS_RECORD = (ROM_DIR / "rom1_00000_os.bin").read_bytes()
    return OS_RECORD


def descriptor_called(rom, ins):
    """Whether an instruction calls one of the descriptor routines through the vector page."""
    if ins.mnemonic != "jsr" or not ins.op_str.startswith("[$"):
        return False
    vector = int(ins.op_str[2:-1], 16)
    target = u16(os_rom(), vector - 0x8000)
    return target in DESCRIPTOR_CALLS


def sane_descriptor(rom, offset):
    """Whether a page offset holds a descriptor: a page conversion routine, and a window
    whose min does not pass its max. Inline display text makes four bytes pass for an
    `ldx #` often enough to need this."""
    return (
        0 < offset < 0x4000
        and u16(rom, offset) < 0x4000
        and s16(rom, offset + 0x13) <= s16(rom, offset + 0x15)
    )


def loaded_descriptor(rom, at):
    """The page offset a routine loads and applies, or None."""
    instructions = list(DISASSEMBLER.disasm(rom[at : at + 48], at))
    for index, ins in enumerate(instructions):
        if ins.mnemonic == "rts":
            break
        if ins.mnemonic != "ldx" or not ins.op_str.startswith("#"):
            continue
        offset = int(ins.op_str[1:], 0)
        following = instructions[index + 1] if index + 1 < len(instructions) else None
        if (
            following is not None
            and descriptor_called(rom, following)
            and sane_descriptor(rom, offset)
        ):
            return offset
    return None


def descriptor(rom, handler):
    """The page offset of the descriptor an NRPN handler applies, or None.

    A handler either loads it itself or calls the page's descriptor routine, which
    follows the routine that stores the knob's word (109) and may not be the first
    call (100 calls it second), so every call is tried in order."""
    instructions = list(DISASSEMBLER.disasm(rom[handler : handler + 24], handler))
    if not instructions or instructions[0].mnemonic == "rts":
        return None
    offset = loaded_descriptor(rom, handler)
    if offset is not None:
        return offset
    for ins in instructions:
        if ins.mnemonic == "rts":
            break
        if ins.mnemonic in ("lbsr", "jsr") and ins.op_str.startswith("$"):
            target = int(ins.op_str[1:], 16)
            if 0 < target < 0x4000:
                offset = loaded_descriptor(rom, target)
                if offset is not None:
                    return offset
    return None


def windows(record, table, count):
    """One (min, max) per NRPN number, None where the knob has no window."""
    rom = (ROM_DIR / record).read_bytes()
    found = []
    for number in range(count):
        handler = u16(rom, table + 2 * number)
        desc = None if handler in STUB_HANDLERS else descriptor(rom, handler)
        found.append(
            None if desc is None else (s16(rom, desc + 0x13), s16(rom, desc + 0x15))
        )
    return found


def enum_value(header, name):
    """An enumerator's value: each enum block in the header evaluated in order, an `= n`
    taken as written and the entries without one counting on from the entry before."""
    text = (ROOT / header).read_text()
    for block in re.findall(r"enum\s*\{([^}]*)\}", text):
        value = -1
        for entry in re.sub(r"/\*.*?\*/", "", block, flags=re.DOTALL).split(","):
            match = re.match(
                r"\s*(H35K_[A-Z0-9_]+)\s*(?:=\s*(\d+))?\s*$", entry.strip()
            )
            if match is None:
                continue
            value = int(match.group(2)) if match.group(2) else value + 1
            if match.group(1) == name:
                return value
    raise SystemExit(f"{header}: no {name}")


def nrpn_map(source, name):
    """One effect's knob order as NRPN numbers, from its firmware adapter."""
    text = (TESTS / source).read_text()
    match = re.search(
        r"static const unsigned char " + name + r"\[[^\]]*\] = \{([^}]*)\}", text
    )
    if match is None:
        raise SystemExit(f"{source}: no {name}")
    return [int(value) for value in re.findall(r"\d+", match.group(1))]


HEADER = """\
/* The window each knob has in the firmware's own descriptor, in this test table's knob
 * order: -1 where the knob has none (a switch, a Level, or a knob the page stores
 * unchecked). Generated by reverse_engineering/knob_table.py from the ROM splits; do not
 * edit, run `make windows` (and `make check-windows` to find drift). */
#ifndef H35K_WINDOWS_H
#define H35K_WINDOWS_H

typedef struct {
  int min;
  int max;
  int has;
} h35k_firmware_window;

typedef struct {
  const char *effect;
  unsigned knobs;
  const h35k_firmware_window *window;
} h35k_firmware_windows;
"""


def emit(effects):
    """The C header for `effects`, as text."""
    out = [HEADER]
    rows = []
    for effect, spec in effects.items():
        record, table, count, map_spec, *size = spec
        found = windows(record, table, count)
        knobs = map_spec(enum_value(*size[0])) if size else nrpn_map(*map_spec)
        out.append(
            f"\nstatic const h35k_firmware_window k_window_{effect}[{len(knobs)}] = {{"
        )
        entries = []
        for number in knobs:
            window = found[number] if number < count else None
            if (effect, number) in MIRRORED:
                window = None
            if window is None:
                entries.append((-1, -1, 0))
            else:
                scale = SCALED.get((effect, number), 1)
                top = NARROWED.get((effect, number), window[1])
                entries.append((window[0] // scale, top // scale, 1))
        for start in range(0, len(entries), 8):
            chunk = entries[start : start + 8]
            out.append("    " + " ".join(f"{{{a}, {b}, {c}}}," for a, b, c in chunk))
        out.append("};")
        rows.append(f'    {{"{effect}", {len(knobs)}, k_window_{effect}}},')
    out.append("\nstatic const h35k_firmware_windows k_firmware_windows[] = {")
    out.extend(rows)
    out.append("    {0, 0u, 0},")
    out.append("};")
    out.append("\n#endif /* H35K_WINDOWS_H */")
    return "\n".join(out) + "\n"


def main():
    if not ROM_DIR.is_dir():
        raise SystemExit(f"{ROM_DIR} is missing: make firmware")
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("effect", nargs="*", help="effects to print (default: all)")
    parser.add_argument("--emit", metavar="PATH", help="write the C window table")
    args = parser.parse_args()
    if args.emit is not None:
        Path(args.emit).write_text(emit(EFFECTS))
        return
    wanted = args.effect or list(EFFECTS)
    for effect in wanted:
        record, table, count = EFFECTS[effect][:3]
        print(f"{effect}: {record} table ${table:04X}, {count} entries")
        for number, window in enumerate(windows(record, table, count)):
            shown = "no window" if window is None else f"{window[0]}..{window[1]}"
            print(f"  {number:>2}  {shown}")


if __name__ == "__main__":
    main()
