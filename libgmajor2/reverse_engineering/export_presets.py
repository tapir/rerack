#!/usr/bin/env python3
"""Export the G-Major 2 factory presets as ReRack plugin effect blocks.

Decodes the ROM preset bank of the v1.02 firmware: every record's number, name,
the seven effect blocks, each block's algorithm subtype, its bypass flag and its
raw parameter words, and writes one JSON file describing every preset.

The record layout, the descriptor tables and the parameter windows are read from
the firmware's own load records. Each block word is mapped to a plugin knob
through the descriptor index list the library's recorder adapters use (the same
index order the firmware's descriptor tables name), and every stored word is
checked against the descriptor window the firmware clamps to before it is
written out.
"""

import argparse
import csv
import hashlib
import json
import math
import subprocess
import sys
from itertools import pairwise
from pathlib import Path

WORD = 3
RE_ROOT = Path(__file__).resolve().parent
PROJECT = RE_ROOT.parent
DEFAULT_FIRMWARE = RE_ROOT / "firmware"
DEFAULT_CATALOG = PROJECT.parent / "rerack-plugin" / "build" / "catalog.json"
DEFAULT_OUTPUT = PROJECT / "build" / "factory_presets.json"
PRESET_RECORD = "06_presets_088000_16701w.bin"

UNIT = "G Major 2"
FIRMWARE_VERSION = "G Major 2 v1.02"
BANK = "Factory Presets (ROM)"
PRESET_COUNT = 100
PRESET_WORDS = 167
NAME_WORDS = 20
FIRST_BLOCK = 55
BLOCK_WORDS = 16
ALGORITHMS = 7
# Both preset-level settings sit in the record's last two header words: word 53
# carries the routing in bits 0..1, the Preset Out Level in bits 2..8 (0..100,
# 100 = 0 dB), Relay 1 in bit 9 and Relay 2 in bit 10; word 54 is the tap time in
# milliseconds. `P:0x0836B9` copies the routing and the tap into the live words
# `X:0x099A6C` and `X:0x099A6B`, and `P:0x0830CD`'s cases 0x18, 0x44, 0x45 and
# 0x46 read exactly those fields with `extractu #$2018`, `#$701a`, `#$1021` and
# `#$1022`.
LEVEL_WORD = 53
TAP_WORD = 54
ROUTING_BITS = (0, 2)
OUT_LEVEL_BITS = (2, 7)
RELAY_1_BIT = 9
RELAY_2_BIT = 10
# The manual's matrix draws Serial, Serial 2, Semi Parallel, Parallel, but the
# firmware's own value is not that order: value 1 feeds the Delay and the Reverb
# from one tap (the manual's Semi Parallel), value 2 feeds the Pitch, Chorus, Delay
# and Reverb from one tap (Parallel) and value 3 is what is left (Serial 2). The DSP
# image carries no name strings, so the tap structures decide.
ROUTINGS = ("Serial", "Semi Parallel", "Parallel", "Serial 2")
# The routing stages one of four word sets, P:0x08E1F1 for the command ring and
# P:0x09790E for the audio chain. P:0x08E1F1 pushes message 0xD8 | task<<4 | level
# for all 22 chain slots of the table at X:0x09983B, with level 3 on the slots the
# mode mask at X:(0x09981F + routing) selects. The task ids and masks below are
# what the emulator reads back from the ring.
ROUTING_MASK = (0x3F, 0x41F, 0x104107, 0x21F)
ROUTING_TASKS = (
    ("a7", "93", "97", "87", "73", "63"),
    ("a7", "93", "97", "87", "73", "70"),
    ("a7", "93", "97", "94", "95", "96"),
    ("a7", "93", "97", "87", "73", "84"),
)
# The output mixer P:0x000499 (record Y:0x033D, entered the way the dispatcher
# does: r6 = record + 1, r0 = Y:(record + 1)). Its record fields are the coefficient
# table Y:0x0326, the tap pair X:0x01DC and the extra pair X:0x01EC; its own output
# pair is X:0x01DE, the Filter's input. Per coefficient, verified one at a time with
# distinct markers on the slot pairs (impulse test with the dispatcher's entry):
#
#   c1  -> X:0x01DE = c1 * S(01DC)
#   c2, c3, c4  -> X:0x01EC (Modulation input) from S(01E2), S(01E4), S(01E8)
#   c5, c6, c7  -> X:0x01EE (Delay input)      from S(01E2), S(01E6), S(01E4)
#   c8..c11     -> X:0x01F0 (Reverb input)     from S(01E2), S(01E4), S(01E6), S(01E8)
#   c12..c16    -> the output sum O            from S(01E2), S(01E4), S(01E6), S(01E8), S(01EA)
#   c17, c18    -> X:0x01F2 = c17 * O + c18 * D (D = the dry, X:0x01DA)
#   c19         -> the output ring X:0x0005 = c19 * X:0x01F2
#   c21         -> X:0x01F4, the meter term the second ring X:0x0006 adds
#
# The rebuild's own writes give every pair its owner (a before/after diff of
# `Y:0x0326..0x05DC` across `P:0x09790E`): the Gate & EQ record holds `0x01DA` and
# `0x01DC`, the Compressor `0x01E0` and `0x01E2`, the Filter `0x01DE` and `0x01E0`,
# the Pitch `0x01E2` and `0x01E4`, the Modulation `0x01EC` and `0x01E6`, the Delay
# `0x01EE` and `0x01E8` and the Reverb `0x01F0` and `0x01EA`. The pairs the mixer
# writes (`0x01EC`, `0x01EE`, `0x01F0`) are exactly the three blocks' inputs, which
# fixes the polarity: the second field of a block record is the pair it writes.
TAP_FIRST_COEF = 2
# Which block's output each S pair holds, and how late the reader sees it. Every
# mixer tap is one frame late because the mixer runs first in the frame; the copy
# tasks only feed it.
S_PAIRS = {
    0x01DC: ("gate", 1),
    0x01E2: ("comp", 1),
    0x01E4: ("pitch", 1),
    0x01E6: ("mod", 1),
    0x01E8: ("delay", 1),
    0x01EA: ("reverb", 1),
}
FIXED_CHAIN = ("in", "gate", "eq", "filter", "comp", "pitch")
# The recall-path gains: c0 input gain, c1 the ring's return into the Filter, c17
# and c18 the output stage, c19 the out level.
RECALL_GAINS = {"input": 0, "ring": 1, "out_sum": 17, "out_dry": 18, "out_level": 19}
TAP_TABLE = {
    1: (0x01DC, "filter"),
    2: (0x01E2, "mod"),
    3: (0x01E4, "mod"),
    4: (0x01E8, "mod"),
    5: (0x01E2, "delay"),
    6: (0x01E6, "delay"),
    7: (0x01E4, "delay"),
    8: (0x01E2, "reverb"),
    9: (0x01E4, "reverb"),
    10: (0x01E6, "reverb"),
    11: (0x01E8, "reverb"),
    12: (0x01E2, "out"),
    13: (0x01E4, "out"),
    14: (0x01E6, "out"),
    15: (0x01E8, "out"),
    16: (0x01EA, "out"),
}
# P:0x09790E sets X:0x09873B to the mode's routine from X:0x098741 and rebuilds
# the audio chain with P:0x0978FF, which assembles the task records from
# Y:0x033D in the order the block setup routines P:0x09784D link them. The
# rewritten records carry each block's input and output buffer and its level
# words, and the emulator reports the same chain for all four modes, so the
# routing does not reconnect them.
SERIES = ("gate", "eq", "comp", "filter", "pitch", "mod", "delay", "reverb")
# The chain is a ring of slot pairs that P:0x097B09 assigns: the Gate & EQ reads
# X:0x01DA and writes X:0x01E0, the Compressor reads 0x01E0 and writes 0x01DE, the
# Filter 0x01DE -> 0x01E2, the Pitch 0x01E2 -> 0x01EC, the Modulation
# 0x01EC -> 0x01EE, the Delay 0x01EE -> 0x01F0 and the Reverb 0x01F0 -> 0x01DA
# (probe lines `slot algorithm=...`). The seven copy tasks at Y:0x0344..0x035F
# shift the pairs one frame per hop, which is what makes the ring a chain:
# 0x01DC -> 0x01E0 -> 0x01E2 -> 0x01E4 and 0x01EC -> 0x01E6 -> 0x01E8 -> 0x01EA,
# plus 0x01DA -> 0x01DC, 0x01EE -> 0x01E8 and 0x01F0 -> 0x01EA.
SERIES_FACT = (
    "the seven copy tasks at `Y:0x0344..0x035F` shift the slot pairs one frame per hop "
    "(`0x01DA -> 0x01DC -> 0x01E0 -> 0x01E2 -> 0x01E4`, `0x01EC -> 0x01E6 -> 0x01E8 -> "
    "0x01EA`, `0x01EE -> 0x01E8`, `0x01F0 -> 0x01EA`), and `P:0x097B09` gives each block "
    "its pair (Gate & EQ `0x01DA/0x01E0`, Compressor `0x01E0/0x01DE`, Filter "
    "`0x01DE/0x01E2`, Pitch `0x01E2/0x01EC`, Modulation `0x01EC/0x01EE`, Delay "
    "`0x01EE/0x01F0`, Reverb `0x01F0/0x01DA`)"
)
ROUTING_FACT = (
    "the four modes rebuild one unchanged audio chain (`Y:0x033D`, `P:0x0978FF`) and "
    "differ only in the gain words they stage at `X:0x098729..X:0x098737`, which the "
    "smoothing job `P:0x0001FD` (record `X:0x01FC`) publishes into the output mixer's "
    "coefficient table `Y:0x0326..Y:0x0339` for `P:0x000499`, so these edges do not "
    "depend on the mode"
)
# The output mixer P:0x000499 is the chain's first record (Y:0x033D): its fields are
# the feed pair X:0x01D8, the coefficient table Y:0x0326, the tap pairs
# X:0x01DC/0x01DE and the extra pair X:0x01EC, and its output goes to the pair at
# X:0x01DE, which is the Filter's input. So the mode's words are the tap gains of the
# mixer's sum into the ring, not per-block wiring: every mode plays the same ring and
# differs in which taps of it the mixer sums on the way out.
MIXER_FIELDS = (
    "feed X:0x01D8",
    "coefs Y:0x0326",
    "taps X:0x01DC",
    "extra X:0x01EC",
    "out X:0x01DE",
)

# The descriptor index that holds a block's bypass flag: the last entry of every
# block table, named Bypass or BYPASS where it has a name.
BYPASS_INDEX = 15
# The Gate & EQ block's own EQ switch, descriptor index 4 of its table.
EQ_ACTIVE_INDEX = 4

# Block tables that do not depend on the subtype, as P:0x08627D (Compressor) and
# P:0x0845C9 (Gate & EQ) are loaded.
STATIC_TABLE = {0: 0x08627D, 5: 0x086375, 6: 0x0845C9}
# Per-subtype descriptor table for the Filter, Pitch, Modulation and Delay blocks:
# three-word records (dispatcher, table, word) for the Filter and Modulation
# blocks, and a table of table pointers for the Pitch and Delay blocks (X:0x098853
# and X:0x098ED5 in the device's RAM, copied there by the initializer).
SUBTYPE_TABLE = {1: 0x084B79, 3: 0x08532E}
POINTER_TABLE = {2: 0x098853, 4: 0x098ED5}
DESCRIPTOR_STRIDE = 15
DESCRIPTOR_NAME = 10
DESCRIPTOR_MIN = 10
DESCRIPTOR_MAX = 11

# The plugin effect each algorithm and subtype runs, and the descriptor index that
# feeds each catalog knob in catalog order. The index lists are the ones
# `tests/firmware_*.c` checks against the firmware's descriptor names and windows.
EFFECT_OF_SUBTYPE = {
    1: {
        0: "wahwah",
        1: "touchwah",
        2: "autowah",
        3: "resfilter",
        4: "touchres",
        5: "tremolo",
        6: "panner",
    },
    2: {0: "detune", 1: "whammy", 2: "octaver", 3: "pitch", 4: "ipitch"},
    3: {
        0: "cchorus",
        1: "achorus",
        2: "cflanger",
        3: "aflanger",
        4: "trichorus",
        5: "trichorus_asym",
        6: "tzflanger_neg",
        7: "tzflanger_pos",
        8: "vibrato",
        9: "vintphaser",
        10: "smoothphaser",
        11: "vintunivibe",
        12: "modunivibe",
    },
    4: {0: "pingpong", 1: "dyndelay", 2: "dualdelay", 3: "revdelay"},
    5: {0: "reverb_spring", 1: "reverb_hall", 2: "reverb_room", 3: "reverb_plate"},
}
EFFECT_INDEX = {
    "wahwah": [1, 9, 13, 14],
    "touchwah": [2, 3, 9, 13, 14],
    "autowah": [4, 6, 7, 9, 13, 14],
    "resfilter": [1, 11, 12, 13, 14],
    "touchres": [1, 2, 3, 6, 13, 14],
    "tremolo": [4, 5, 6, 7, 8, 11, 14],
    "panner": [4, 5, 6, 14],
    "detune": [1, 2, 5, 6, 12, 13],
    "whammy": [9, 10, 11, 13],
    "octaver": [10, 11, 12, 13],
    "pitch": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13],
    "ipitch": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13],
    "cchorus": [1, 3, 4, 5, 13, 14],
    "achorus": [1, 3, 4, 5, 8, 9, 12, 13, 14],
    "cflanger": [1, 3, 4, 5, 6, 7, 13, 14],
    "aflanger": [1, 3, 4, 5, 6, 7, 8, 9, 12, 13, 14],
    "trichorus": [1, 3, 4, 8, 12, 13, 14],
    "trichorus_asym": [1, 3, 4, 8, 12, 13, 14],
    "tzflanger_neg": [1, 3, 4, 6, 7, 14],
    "tzflanger_pos": [1, 3, 4, 6, 7, 14],
    "vibrato": [1, 3, 4, 5, 14],
    "vintphaser": [1, 3, 4, 6, 11, 12, 13, 14],
    "smoothphaser": [1, 3, 4, 6, 11, 12, 13, 14],
    "vintunivibe": [1, 2, 3, 4, 5, 8, 9, 10, 12, 13, 14],
    "modunivibe": [1, 2, 3, 4, 5, 8, 9, 10, 12, 13, 14],
    "pingpong": [1, 3, 4, 5, 7, 8, 13, 14],
    "dyndelay": [1, 3, 5, 7, 8, 9, 10, 11, 12, 13, 14],
    "dualdelay": [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 13, 14],
    "revdelay": [1, 3, 5, 7, 8, 13, 14],
    "reverb_spring": list(range(1, 14)),
    "reverb_hall": list(range(1, 14)),
    "reverb_room": list(range(1, 14)),
    "reverb_plate": list(range(1, 14)),
    "comp": [0, 1, 2, 3, 4],
    "gate": [0, 1, 2, 3],
    "eq": [5, 6, 7, 8, 9, 10, 11, 12, 13],
}

# Two records whose stored name and contents disagree.
MISNAMED = {
    60: (
        "the stored name says Touch Wah, the Filter block holds algorithm subtype 4, Touch Res; "
        "presets 59 (spring reverb) and 62 (touch wah) match their names, so the swap is in the "
        "ROM and not an offset in this decode"
    ),
    61: (
        "the stored name says Touch Res, the Filter block holds algorithm subtype 0, Wah Wah; "
        "presets 59 (spring reverb) and 62 (touch wah) match their names, so the swap is in the "
        "ROM and not an offset in this decode"
    ),
}


def load_image(firmware: Path) -> list:
    """The program image the load stream builds, one flat word address space."""
    image = [0] * 0x100000
    for row in csv.DictReader((firmware / "manifest.csv").open()):
        if row["kind"] in ("terminator", "filler"):
            continue
        data = (firmware / row["filename"]).read_bytes()
        address = int(row["load_address"], 16)
        for i in range(len(data) // WORD):
            image[address + i] = int.from_bytes(data[WORD * i : WORD * i + WORD], "big")
    return image


def ram_offset(image: list, address: int) -> int:
    """The P word the initializer copies to X:address, for the tables it stages."""
    descriptor = 0x80000
    while True:
        flags, destination, source, count = image[descriptor : descriptor + 4]
        descriptor += 4
        if flags == 0:
            raise KeyError(f"X:0x{address:06x} is not initialized from the image")
        if flags == 0x201 and destination <= address < destination + count:
            return source + (address - destination)


def table_of(image: list, algorithm: int, subtype: int) -> int:
    if algorithm in STATIC_TABLE:
        return STATIC_TABLE[algorithm]
    if algorithm in SUBTYPE_TABLE:
        entry = SUBTYPE_TABLE[algorithm] + 3 * subtype
        return image[entry + 1]
    base = ram_offset(image, POINTER_TABLE[algorithm])
    return image[base + subtype]


def descriptor(image: list, table: int, index: int) -> tuple:
    entry = table + DESCRIPTOR_STRIDE * index
    name = "".join(
        chr(image[entry + i] & 0x7F) for i in range(DESCRIPTOR_NAME)
    ).rstrip()
    low = image[entry + DESCRIPTOR_MIN]
    high = image[entry + DESCRIPTOR_MAX]
    return name, sign24(low), sign24(high)


def sign24(word: int) -> int:
    word &= 0xFFFFFF
    return word - 0x1000000 if word & 0x800000 else word


def load_catalog(path: Path) -> dict:
    catalog = json.loads(path.read_text())
    units = [unit for unit in catalog["units"] if unit["unit"] == UNIT]
    if not units:
        raise SystemExit(f"{path} has no {UNIT} unit")
    return {effect["key"]: effect for effect in units[0]["effects"]}


def decode_preset(image: list, number: int) -> dict:
    base = 0x088001 + PRESET_WORDS * (number - 1)
    record = image[base : base + PRESET_WORDS]
    name = "".join(chr(word & 0x7F) for word in record[1 : 1 + NAME_WORDS]).rstrip()
    level = record[LEVEL_WORD]
    return {
        "id": str(record[0]),
        "number": number,
        "name": name,
        "routing": (level >> ROUTING_BITS[0]) & 3,
        "out_level_db": ((level >> OUT_LEVEL_BITS[0]) & 0x7F) - 100,
        "tap_ms": sign24(record[TAP_WORD]),
        "relay_1": (level >> RELAY_1_BIT) & 1,
        "relay_2": (level >> RELAY_2_BIT) & 1,
        "blocks": [
            [
                sign24(word)
                for word in record[FIRST_BLOCK + BLOCK_WORDS * alg :][:BLOCK_WORDS]
            ]
            for alg in range(ALGORITHMS)
        ],
    }


def block_effect(algorithm: int, subtype: int) -> str:
    if algorithm in (0, 6):
        return "comp" if algorithm == 0 else "gate"
    return EFFECT_OF_SUBTYPE[algorithm].get(subtype)


def knobs_for(
    catalog: dict,
    effect: str,
    words: list,
    table: int,
    image: list,
    findings: list,
    number: int,
    clamped: list,
) -> tuple:
    """The plugin knob values and the device's own words for one effect."""
    knobs = {}
    device = {}
    indices = EFFECT_INDEX[effect]
    fields = catalog[effect]["knobs"]
    if len(fields) != len(indices):
        raise SystemExit(
            f"{effect}: {len(fields)} catalog knobs, {len(indices)} descriptor slots"
        )
    for field, index in zip(fields, indices):
        stored = words[index]
        low, high = field["min"], field["max"]
        name, window_low, window_high = descriptor(image, table, index)
        if (window_low, window_high) != (low, high):
            findings.append(
                f"{effect}.{field['field']}: descriptor {name!r} is {window_low}..{window_high}, "
                f"catalog {low}..{high}"
            )
        value = min(max(stored, low), high)
        knobs[field["field"]] = value
        if value != stored:
            device[field["field"]] = stored
            clamped.append(f"{effect}.{field['field']}")
            findings.append(
                f"preset {number} {effect}.{field['field']}: stored {stored} is outside "
                f"{low}..{high}, the firmware clamps it to {value}"
            )
    return knobs, device


def tap_gain(word: str) -> float:
    """A 1.23 firmware word as the linear gain it stands for."""
    return round(sign24(int(word, 16)) / 0x800000, 9)


def edges_for(taps: list, levels: list) -> list:
    edges = [{"from": source, "to": target} for source, target in pairwise(FIXED_CHAIN)]
    if levels and tap_gain(levels[3]) > 0:
        edges.append({"from": "in", "to": "out"})
    edges.extend({"from": tap["from"], "to": tap["to"]} for tap in taps)
    return edges


def unreachable(blocks: list, edges: list) -> list:
    """Blocks with no path from in to out: the plugin would drop their output."""
    forward = {"in": set()}
    backward = {"out": set()}
    for edge in edges:
        forward.setdefault(edge["from"], set()).add(edge["to"])
        backward.setdefault(edge["to"], set()).add(edge["from"])

    def walk(start: str, graph: dict) -> set:
        seen, stack = set(), [start]
        while stack:
            node = stack.pop()
            for nxt in graph.get(node, ()):
                if nxt not in seen:
                    seen.add(nxt)
                    stack.append(nxt)
        return seen

    from_in = walk("in", forward)
    to_out = walk("out", backward)
    return [
        block["id"]
        for block in blocks
        if block["id"] not in from_in or block["id"] not in to_out
    ]


def build_blocks(
    preset: dict, catalog: dict, image: list, findings: list, clamped: list
) -> list:
    words = preset["blocks"]
    blocks = []
    bypass = {}
    for algorithm in range(ALGORITHMS):
        words_of_block = words[algorithm]
        subtype = words_of_block[0]
        table = table_of(image, algorithm, subtype)
        bypass[algorithm] = words_of_block[BYPASS_INDEX] != 0
        if algorithm == 0:
            knobs, device = knobs_for(
                catalog,
                "comp",
                words_of_block,
                table,
                image,
                findings,
                preset["number"],
                clamped,
            )
            blocks.append(
                {
                    "id": "comp",
                    "effect": "comp",
                    "active": not bypass[0],
                    "knobs": knobs,
                    "device_values": device,
                    "_order": 2,
                }
            )
        elif algorithm == 6:
            knobs, device = knobs_for(
                catalog,
                "gate",
                words_of_block,
                table,
                image,
                findings,
                preset["number"],
                clamped,
            )
            blocks.append(
                {
                    "id": "gate",
                    "effect": "gate",
                    "active": not bypass[6],
                    "knobs": knobs,
                    "device_values": device,
                    "_order": 0,
                }
            )
            eq_knobs, eq_device = knobs_for(
                catalog,
                "eq",
                words_of_block,
                table,
                image,
                findings,
                preset["number"],
                clamped,
            )
            eq_active = words_of_block[EQ_ACTIVE_INDEX] == 1
            blocks.append(
                {
                    "id": "eq",
                    "effect": "eq",
                    "active": (not bypass[6]) and eq_active,
                    "knobs": eq_knobs,
                    "device_values": eq_device,
                    "_order": 1,
                }
            )
        else:
            effect = block_effect(algorithm, subtype)
            order = {1: 3, 2: 4, 3: 5, 4: 6, 5: 7}[algorithm]
            if effect is None:
                raise SystemExit(
                    f"algorithm {algorithm} subtype {subtype} has no plugin effect"
                )
            knobs, device = knobs_for(
                catalog,
                effect,
                words_of_block,
                table,
                image,
                findings,
                preset["number"],
                clamped,
            )
            blocks.append(
                {
                    "id": SERIES[order],
                    "effect": effect,
                    "active": not bypass[algorithm],
                    "knobs": knobs,
                    "device_values": device,
                    "_order": order,
                }
            )
    blocks.sort(key=lambda block: block["_order"])
    for block in blocks:
        del block["_order"]
    return blocks


def notes_for(preset: dict, blocks: list, clamped: list) -> list:
    """The firmware evidence a reader of this preset needs."""
    notes = [
        (
            "blocks, subtypes, bypass flags and raw words are the record's own; each word "
            "is the descriptor slot the block table names"
        ),
        (
            f"routing is record word {LEVEL_WORD} bits 0..1, the field `P:0x0836B9` copies "
            f"into `X:0x099A6C` and `P:0x0830CD` case 0x18 returns; the Preset Out Level is "
            f"bits 2..8 of the same word and the tap time is word {TAP_WORD}"
        ),
        (
            f"the mode's staged list is the firmware's: mask 0x{ROUTING_MASK[preset['routing']]:06x} "
            f"over the 22 slots at `X:0x09983B` enables task ids "
            f"{', '.join(ROUTING_TASKS[preset['routing']])}, pushed by `P:0x08E1F1` into the "
            f"command ring at `X:0x0980`; " + ROUTING_FACT
        ),
        (
            "the EQ sits inside the Gate & EQ block after the gate (`P:0x000CC0` runs on "
            "`X:0x02A5`, the gate's output) and the block's output is what the mixer's `c1` "
            "tap (`X:0x01DC`) feeds to the Filter, so the EQ is the last stage before the "
            "Filter"
        ),
        (
            "the level words are the firmware's own: `P:0x083400` -> `P:0x097934` stages "
            "`X:0x098727` (c0, the input gain on `in -> gate`), `X:0x098728` (c1, the "
            "mixer's return into the Filter) and `X:0x098738` (c17, the output sum), and "
            "`P:0x097994` stages `X:0x09873A` (c19) for the D/A ring `X:0x0005` = "
            "`c19 * X:0x01F2`, where 0.881 cancels the fixed `1 + c0` input boost, and the "
            "input stage is that boost `1 + c0` (the mixer's dry, `P:0x0004A2/0x0004A3`); "
            "`X:0x098739` (c18) reads zero, so no dry reaches the D/A, and Kill Dry (factory "
            "off, `X:0x099A85` zero) would only mute each block's own dry"
        ),
        "the chain's slot ring: " + SERIES_FACT,
        (
            f"the output mixer `P:0x000499` (record `Y:0x033D`) carries {', '.join(MIXER_FIELDS)} "
            f"and writes its sum into the pair the Filter reads, so the mode's 15 words are the "
            f"gains of `globals.routing_taps`, one per mixer coefficient `c2..c16`"
        ),
    ]
    if preset["number"] in MISNAMED:
        notes.append(MISNAMED[preset["number"]])
    if clamped:
        notes.append(
            "stored outside its knob window, clamped in the knobs: "
            + ", ".join(clamped)
        )
    return notes


def gaps_for(preset: dict, blocks: list, clamped: list) -> tuple[list, list]:
    """The hardware gaps, and the notes the plugin preset carries for them."""
    routing = ROUTINGS[preset["routing"]]
    gaps = []
    preset_notes = []

    def add(text: str, noted: bool = True) -> None:
        gaps.append(text)
        if noted:
            preset_notes.append(text)

    add(f"{routing} routing. Input and output levels are on the master strip.")
    off = [block["id"] for block in blocks if not block["active"]]
    if off:
        add("Bypassed blocks pass their input through: " + ", ".join(off) + ".")
    if any(block["effect"] == "eq" and not block["active"] for block in blocks) and any(
        block["id"] == "gate" and block["active"] for block in blocks
    ):
        add("the Gate & EQ block is on but its EQ is switched off inside it")
    if clamped:
        add(
            "stored words outside their knob window: knobs hold the clamped value and "
            "device_values the stored one",
            False,
        )
    if preset["relay_1"] or preset["relay_2"]:
        add(
            f"the preset closes Relay 1: {bool(preset['relay_1'])}, Relay 2: "
            f"{bool(preset['relay_2'])}; the grid has no relay output"
        )
    return gaps, preset_notes


def settings_for(preset: dict, blocks: list) -> dict:
    settings = {}
    tempo = preset["tap_ms"]
    if isinstance(tempo, (int, float)) and not isinstance(tempo, bool) and tempo > 0:
        settings.update(bpm_source="Manual", manual_bpm=60000 / tempo)

    levels = preset["levels"]
    if not levels:
        return settings

    # The input mixer adds the original A/D pair to its c0-scaled copy.
    settings["master_input"] = round(20 * math.log10(1 + tap_gain(levels[0])), 2)
    outputs = {
        tap["from"]: tap_gain(tap["word"])
        for tap in preset["taps"]
        if tap["to"] == "out"
    }
    common = min(outputs.values(), default=1.0)
    stage = tap_gain(levels[2]) * tap_gain(levels[4])
    output_db = 20 * math.log10(stage) if stage > 0 else preset["out_level_db"]
    settings["master_output"] = round(output_db + 20 * math.log10(common), 2)
    for block in blocks:
        level = outputs.get(block["id"], common)
        if level != common:
            block["strip"] = {"output": round(20 * math.log10(level / common), 2)}
    return settings


def run_probe(firmware: Path, output: list) -> list | None:
    """Build and run the emulator probe; its lines, or None with the reason."""
    harness = RE_ROOT / "harness"
    binary = PROJECT / "build" / "gm2_preset_verify"
    binary.parent.mkdir(parents=True, exist_ok=True)
    compile_cmd = [
        "cc",
        "-O1",
        "-std=c17",
        f"-I{harness}",
        "-o",
        str(binary),
        str(harness / "gm2_preset_verify.c"),
        str(harness / "gm2_emu.c"),
        "-ldsp56300_emu_ffi",
        "-ldl",
        "-lpthread",
        "-lm",
    ]
    built = subprocess.run(
        compile_cmd, check=False, capture_output=True, text=True, cwd=PROJECT
    )
    if built.returncode != 0:
        output.append(
            "verification not run: the emulator probe does not build "
            f"({built.stderr.strip().splitlines()[:1]})"
        )
        return None
    run = subprocess.run(
        [str(binary)], check=False, capture_output=True, text=True, cwd=PROJECT
    )
    lines = run.stdout.splitlines()
    if not any(line.startswith("summary") for line in lines):
        output.append(f"verification failed: {run.stderr.strip()}")
        return None
    return lines


def probe_geometry(lines: list) -> dict:
    """The chain's static geometry, from the probe's `mixer`, `copy` and `slot` lines."""
    geometry = {"mixer": None, "copy": [], "slot": {}, "end": None}
    for line in lines:
        fields = dict(field.split("=") for field in line.split()[1:])
        if line.startswith("mixer "):
            geometry["mixer"] = tuple(
                fields[name] for name in ("feed", "coefs", "taps", "extra", "out")
            )
        elif line.startswith("copy "):
            geometry["copy"].append((fields["src"], fields["dst"]))
        elif line.startswith("slot "):
            geometry["slot"][int(fields["algorithm"])] = (fields["in"], fields["out"])
        elif line.startswith("template end="):
            geometry["end"] = fields["end"]
    return geometry


def check_geometry(lines: list, output: list) -> int:
    """The chain the probe reads against the one the decoder's notes describe."""
    geometry = probe_geometry(lines)
    if sorted(geometry["copy"]) != sorted(
        (
            ("0001dc", "0001e0"),
            ("0001e0", "0001e2"),
            ("0001e2", "0001e4"),
            ("0001ec", "0001e6"),
            ("0001ee", "0001e8"),
            ("0001f0", "0001ea"),
            ("0001da", "0001dc"),
        )
    ):
        output.append(f"the copy tasks differ from the decode: {geometry['copy']}")
        return 1
    expected = {
        0: ("0001e0", "0001de"),
        1: ("0001de", "0001e2"),
        2: ("0001e2", "0001ec"),
        3: ("0001ec", "0001ee"),
        4: ("0001ee", "0001f0"),
        5: ("0001f0", "0001da"),
        6: ("0001da", "0001e0"),
    }
    if geometry["slot"] != expected:
        output.append(
            f"P:0x097B09's slot pairs differ from the decode: {geometry['slot']}"
        )
        return 1
    if not any(line.startswith("taps checked=") for line in lines):
        output.append("the probe did not verify the mixer's tap coefficients")
        return 1
    if geometry["mixer"] != ("0001d8", "000326", "0001dc", "0001ec", "0001de"):
        output.append(
            f"the mixer record's fields differ from the decode: {geometry['mixer']}"
        )
        return 1
    if not any(line.startswith("gains preset=") for line in lines):
        output.append("the probe did not report a preset's recalled gain table")
        return 1
    taps = next(line for line in lines if line.startswith("taps checked=")).split("=")[
        1
    ]
    output.append(
        f"the mixer's {taps} tap coefficients move the slot pair each names into the block "
        "input its record field selects, with the dispatcher's entry (r6 = record + 1)"
    )
    output.append(
        "the chain's geometry is the image's own data: seven copy tasks "
        f"{' '.join(f'{src}->{dst}' for src, dst in geometry['copy'])} and "
        f"`P:0x097B09`'s slot pairs per algorithm, the mixer record's fields "
        f"{', '.join(geometry['mixer'])}"
    )
    return 0


def probe_levels(lines: list) -> dict:
    """The level words the firmware stages for each preset, from the `levels` lines."""
    levels = {}
    for line in lines:
        if not line.startswith("levels "):
            continue
        fields = dict(field.split("=") for field in line.split()[1:])
        levels[int(fields["preset"])] = [
            fields[name] for name in ("c0", "c1", "c17", "c18", "c19")
        ]
    return levels


def probe_recalls(lines: list) -> dict:
    """The staged gain table after each preset's own recall, from the `gains` lines."""
    recalls = {}
    for line in lines:
        if not line.startswith("gains "):
            continue
        fields = dict(field.split("=") for field in line.split()[1:])
        recalls[int(fields["preset"])] = fields["staged"].split(",")
    return recalls


def probe_chains(lines: list) -> dict:
    """The routing words each mode stages, from the probe's `chain` lines."""
    chains = {}
    for line in lines:
        if not line.startswith("chain "):
            continue
        fields = dict(field.split("=") for field in line.split()[1:])
        chains[int(fields["routing"])] = (
            fields["digest"],
            tuple(fields["table"].split(",")),
            tuple(fields["mixer"].split(",")),
        )
    return chains


def check_probe(lines: list, presets: list, output: list) -> int:
    """The probe's findings against the decode."""
    modes = {}
    for line in lines:
        if line.startswith("mode "):
            fields = dict(field.split("=") for field in line.split()[1:])
            modes[int(fields["routing"])] = (
                int(fields["mask"], 16),
                tuple(fields["tasks"].split(",")),
            )
    if modes != {
        index: (ROUTING_MASK[index], ROUTING_TASKS[index])
        for index in range(len(ROUTINGS))
    }:
        output.append(
            f"the firmware's routing chain table differs from the decode: {modes}"
        )
        return 1
    summary = next(line for line in lines if line.startswith("summary")).removeprefix(
        "summary "
    )
    clamped = sum(1 for line in lines if line.startswith("clamped "))
    chains = probe_chains(lines)
    if (
        len(chains) != len(ROUTINGS)
        or len({chain[0] for chain in chains.values()}) != 1
    ):
        output.append(
            "the four modes do not rebuild one audio chain: "
            + ", ".join(f"{mode}={chain[0]}" for mode, chain in sorted(chains.items()))
        )
        return 1
    if len({chain[1] for chain in chains.values()}) != len(ROUTINGS):
        output.append("the firmware stages the same routing words for two modes")
        return 1
    if any(not any(word != "000000" for word in chain[2]) for chain in chains.values()):
        output.append("the routing words never reach the output mixer's table")
        return 1
    output.append(
        "the four modes rebuild one audio chain (`Y:0x033D`, digest "
        f"{chains[0][0]}), stage four different word sets at `X:0x098729` and carry them "
        "into the mixer's table `Y:0x0326..Y:0x0339` through `P:0x0001FD`: the device does "
        "not rewire its blocks for a routing"
    )
    live = {}
    for line in lines:
        if not line.startswith("live "):
            continue
        fields = dict(field.split("=") for field in line.split()[1:])
        live[int(fields["preset"])] = (int(fields["routing"]), int(fields["tap"]))
    differs = [
        preset
        for preset in presets
        if live.get(int(preset["id"]))
        != (
            ROUTINGS.index(preset["globals"]["routing"]),
            preset["globals"]["tap_tempo_ms"],
        )
    ]
    output.append(
        "the firmware's recall P:0x0836B9 and its clamp P:0x0832CB, one fresh image per "
        f"preset: {summary}; routing and tap tempo of {len(presets) - len(differs)} of "
        f"{len(presets)} presets equal the decoded record words"
    )
    if differs:
        output.append(
            "the recall leaves a different live routing or tap tempo than the record for "
            + ", ".join(preset["id"] for preset in differs)
            + " (it is called with A = preset number + 1 and takes A = 4 as its store "
            "branch, so that record is not applied)"
        )
    if clamped:
        output.append(f"the clamp would change {clamped} stored block words")
    return check_geometry(lines, output)


def parse_args() -> argparse.Namespace:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--firmware", type=Path, default=DEFAULT_FIRMWARE)
    ap.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    ap.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    ap.add_argument(
        "--verify",
        action="store_true",
        help="run the emulator probe: the recall, the clamp and the routing chain",
    )
    return ap.parse_args()


def main() -> int:
    args = parse_args()
    image = load_image(args.firmware)
    catalog = load_catalog(args.catalog)
    findings = []
    probe = []
    lines = run_probe(args.firmware, probe) if args.verify else None
    chains = probe_chains(lines) if lines is not None else {}
    recalls = probe_recalls(lines) if lines is not None else {}
    levels = probe_levels(lines) if lines is not None else {}
    presets = []
    for number in range(1, PRESET_COUNT + 1):
        preset = decode_preset(image, number)
        routing = ROUTINGS[preset["routing"]]
        words = (
            list(chains[preset["routing"]][1]) if preset["routing"] in chains else []
        )
        # The recall path P:0x0977F6 rewrites c12..c16 (X:0x098733..737) with the
        # active-block count gain, so the out taps are the preset's, not the mode's.
        preset["recall"] = recalls.get(int(preset["id"]), [])
        preset["levels"] = levels.get(int(preset["id"]), [])
        # One value per coefficient: the recall's own word for c12..c16 where `P:0x0977F6`
        # stages it, the routing apply's word otherwise. The two are alternatives, never a
        # second tap on the same pair, and the recall is the later of the two in the load
        # path (`P:0x083719` re-arms the job after the mode routine has run), which is why
        # Serial and Serial 2 reach the out at all: their modes leave c12..c16 at zero.
        for offset, value in enumerate(preset["recall"][12:17]):
            if value != "000000":
                words[10 + offset] = value
        preset["taps"] = []
        for index, word in enumerate(words):
            if word == "000000":
                continue
            coef = TAP_FIRST_COEF + index
            pair, destination = TAP_TABLE[coef]
            producer, hops = S_PAIRS[pair]
            preset["taps"].append(
                {
                    "coef": f"c{coef}",
                    "word": word,
                    "from": producer,
                    "to": destination,
                    "delay_frames": hops,
                }
            )
        clamped = []
        blocks = build_blocks(preset, catalog, image, findings, clamped)
        edges = edges_for(preset["taps"], preset["levels"])
        if args.verify:
            off_path = unreachable(blocks, edges)
            if off_path:
                findings.append(
                    f"preset {preset['id']} ({routing}): no in to out path for "
                    + ", ".join(off_path)
                )
        grid_gaps, preset_notes = gaps_for(preset, blocks, clamped)
        entry = {
            "id": preset["id"],
            "bank": BANK,
            "name": preset["name"],
            "blocks": blocks,
            "edges": edges,
            "globals": {
                "routing": routing,
                "routing_index": preset["routing"],
                "routing_mask": f"0x{ROUTING_MASK[preset['routing']]:06x}",
                "routing_tasks": list(ROUTING_TASKS[preset["routing"]]),
                **(
                    {"routing_words": list(chains[preset["routing"]][1])}
                    if preset["routing"] in chains
                    else {}
                ),
                "routing_taps": preset["taps"],
                "level_words": {
                    name: preset["levels"][index]
                    for index, name in enumerate(
                        (
                            "c0_input_gain",
                            "c1_filter_feed",
                            "c17_out_sum",
                            "c18_out_dry",
                            "c19_out_level",
                        )
                    )
                    if index < len(preset["levels"])
                },
                "preset_out_level_db": preset["out_level_db"],
                "tap_tempo_ms": preset["tap_ms"],
                "relay_1": preset["relay_1"],
                "relay_2": preset["relay_2"],
                "modifiers": "not decoded",
            },
            "grid_gaps": grid_gaps,
            "preset_notes": preset_notes,
            "notes": notes_for(preset, blocks, clamped),
        }
        settings = settings_for(preset, blocks)
        if entry["id"] in {"40", "41"}:
            pitch = next(block for block in blocks if block["effect"] == "ipitch")
            pitch.setdefault("strip", {})["mix"] = 50
            preset_notes.append(
                "The stored mix mutes both harmony voices. The pitch strip uses a 50% blend."
            )
        if settings:
            entry["settings"] = settings
        presets.append(entry)
    hashes = {}
    for name in sorted(
        {
            row["filename"]
            for row in csv.DictReader((args.firmware / "manifest.csv").open())
        }
    ):
        path = args.firmware / name
        if path.exists():
            hashes[name] = hashlib.sha256(path.read_bytes()).hexdigest()
    document = {
        "device": UNIT,
        "titles": json.loads(
            Path(__file__).with_name("preset_titles.json").read_text()
        ),
        "firmware": FIRMWARE_VERSION,
        "source": {
            "firmware": [PRESET_RECORD, "manifest.csv"],
            "sha256": {
                name: hashes[name] for name in (PRESET_RECORD,) if name in hashes
            },
            "extractor": "reverse_engineering/export_presets.py",
        },
        "presets": presets,
        "skipped": [],
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(document, indent=1) + "\n")
    print(f"wrote {args.output}: {len(presets)} presets")
    report = list(probe)
    status = 0
    if args.verify:
        status = 1 if lines is None else check_probe(lines, presets, report)
    for line in report:
        print(line, file=sys.stderr if status != 0 else sys.stdout)
    off_path = [line for line in findings if "no in to out path" in line]
    if args.verify:
        if off_path:
            print(
                f"{len(off_path)} presets leave a block out of the path:",
                file=sys.stderr,
            )
            for line in off_path:
                print(f"  {line}", file=sys.stderr)
            status = 1
        print(
            f"signal paths: {len(presets) - len(off_path)} of {len(presets)} presets"
            " reach out"
        )
    else:
        print("signal paths: not checked without --verify")
    window_problems = [
        line for line in findings if "descriptor" in line and "catalog" in line
    ]
    stored_problems = [line for line in findings if line.startswith("preset ")]
    if window_problems:
        print(
            f"{len(window_problems)} descriptor windows differ from the catalog:",
            file=sys.stderr,
        )
        for line in sorted(set(window_problems)):
            print(f"  {line}", file=sys.stderr)
    print(f"descriptor windows: {len(window_problems)} differ from the catalog")
    if window_problems:
        status = 1
    print(
        f"stored knob words: {len(stored_problems)} outside their window, clamped in knobs"
    )
    return status


if __name__ == "__main__":
    sys.exit(main())
