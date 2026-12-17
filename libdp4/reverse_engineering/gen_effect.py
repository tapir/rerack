#!/usr/bin/env python3
"""Generate one native effect module and its test description from the firmware.

    gen_effect.py ALGORITHM --name NAME [--firmware DIR] [--rest-dump PATH]
                  [--dump FILE] [--root DIR] [--unidasm PATH]

What it writes, for effect NAME (algorithm ALGORITHM of firmware/algparams.json):

    src/dp4_NAME.h           the config, the state and the process entry points
    src/dp4_NAME.c           the frame function and the rest state_init
                             (both also the align call, when gen_align.py lists NAME)
    src/dp4_NAME_setup.h     the raw knob struct and dp4_NAME_setup_config
    src/dp4_NAME_setup.c     the knob programs as C
    src/dp4_NAME_pass.h      the lifted kernel's state (internal)
    src/dp4_NAME_pass.c      the lifted kernel (internal, from esp2c.py)
    tests/effect_NAME.c      the framework's knob table and native adapter
    tests/firmware_NAME.c    the generic firmware adapter

and prints the `dp4_effects.h` line, so an effect is one list entry plus these
files. An effect with an align call (gen_align.py) also needs its name in DP4_ALIGNS.

Inputs, all derived from the hash-checked firmware views:

- `firmware/algparams.json`: each algorithm's knobs, their display windows, their
  value-array offsets and defaults, and the bytecode programs the OS's parameter
  VM runs for them.
- `firmware/esp/algNN_*.bin`: the canonical instruction image.
- a rest dump (`reverse_engineering/harness/rest_dump.cpp`): the state the OS
  leaves the algorithm's ESP in, with every knob at its default. Its instruction
  dump is the program the OS actually loads, which differs from the canonical
  image in the serial-I/O tail window the loader installs; that is the image the
  kernel is lifted from.

A knob's name comes from the OS's own display string, its window, default and
value-array offset from the record the OS enforces them with; its setup comment
gives the window and, where the OS prints a differently scaled range, that range.
The knob table order is the algorithm's own knobs in record order, then Volume,
then Mix; the raw struct, the native adapter and the setup follow it. Config
words keep one entry per distinct (unit, GPR) in first-write order, because that
is the order the records write them.

An op without a dp4_param helper is not guessed at: the setup it would need is
written as a marked TODO that returns -1, and the generator exits non-zero naming
the algorithm, the knob and the op.
"""

from __future__ import annotations

import argparse
import copy
import json
import multiprocessing
import os
import re
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

RE_ROOT = Path(__file__).resolve().parent
REPO_ROOT = RE_ROOT.parent
DEFAULT_FIRMWARE = RE_ROOT / "firmware"

sys.path.insert(0, str(RE_ROOT))
import esp2c
import gen_align
import tail_windows

# The unit's value array as the OS holds it: byte 0 the algorithm number, Volume at
# 32 and Mix at 33 (reverse_engineering/EFFECTS.md, "Parameters").
VM_VALUE_BYTES = 34
VM_ALGORITHM = 0


VM_VOLUME = 32
VM_MIX = 33

# The preset ROM's four classes and their record strides, from
# reverse_engineering/EFFECTS.md "Preset ROM map": presets 50..99 are the ROM
# presets of each class, and the offset of a preset's record names its class.
PRESET_STARTS = (
    (0x0000, 0x33, 1),
    (0x09F6, 0x57, 2),
    (0x2000, 0x9E, 3),
    (0x4000, 0xA3, 4),
)
PRESET_FIRST = 50
# tests/dp4_effect.h's DP4_EFFECT_SELECT: recall a one-unit preset and then pick
# the algorithm with the OS's own selector, for the algorithms no one-unit
# factory preset carries.
DP4_EFFECT_SELECT = 0xFF

# What the ops this generator can emit need to know beyond their program bytes: op
# $1c indexes a table its handler hard-codes, and the mix ops each read one of the
# two balance curves.
TABLE_16_SIGNED = 0x2302
MIX_CURVES = {0x17: 0x2803, 0x18: 0x2883, 0x3A: 0x2883, 0x3B: 0x2883}
MIX_FROM_PREVIOUS = 0x18, 0x3B  # ops that read the value bytes at $fe-1 and $fe

# Display names a mechanical snake_case mangles: a unit suffix glued to the last
# word ("FilterGaindB"), a letter pair it splits ("GaindB"), a number the 3.3 sec DDL
# prefixes every knob with, or a truncated word the OS prints.
FIELD_FIXES = {
    "FilterGaindB": "filter_gain_db",
    "VocoderResponsTime": "vocoder_response_time",
    "3.3 Sec Delay Time ms": "delay_time_ms",
    "3.3 Sec DelayRegen": "regen",
    "3.3 Sec DelayRegen Damping": "damping",
    "3.3 Sec DelayMode": "mode",
}

# The module name of every algorithm this repository reimplements, keyed by the
# OS's algorithm number: the effect is dp4_<name>, its files src/dp4_<name>*.
MODULE_NAMES = {
    0: "no_effect",
    1: "hall_reverb",
    2: "large_room_rev",
    3: "small_room_rev",
    4: "nonlin_reverb1",
    5: "large_plate",
    6: "small_plate",
    7: "gated_reverb",
    8: "reverse_reverb",
    9: "multitap_delay",
    10: "dual_delay",
    11: "tempo_delay",
    12: "parametric_eq",
    13: "guitar_amp1",
    14: "vcf_distortion",
    15: "speaker_cabinet",
    16: "rotating_speaker",
    17: "eq_compressor",
    19: "expander",
    20: "inverse_expander",
    21: "voice_chorus8",
    22: "eq_chorus_ddl",
    23: "flanger",
    24: "phaser_ddl",
    25: "pitchshift_ddl",
    26: "pitch_shifter",
    27: "guitar_amp2",
    28: "vanderpol_filter",
    29: "sine_noise_gen",
    38: "eq_tremolo_ddl",
    39: "eq_vibrato_ddl",
    40: "eq_panner_ddl",
    41: "deesser",
    42: "ducker_gate",
    45: "tunable_speaker",
    46: "nonlin_reverb2",
    47: "eq_flanger_ddl",
    48: "fast_pitch_shift",
    50: "guitar_amp3",
    53: "eq_ddl_with_lfo",
    54: "reverse_reverb2",
    56: "ring_modulator",
    57: "octave_divider",
    58: "keyed_expander",
    59: "nonlin_reverb3",
    55: "rumble",
    32: "vocoder",
    36: "pitch_shift_2u",
    43: "ddl_2u",
}

# The second halves of the algorithms that span ESP units: their group's first algorithm
# is the effect (32, 36, 43), and this generator lifts the group as one kernel from it.
MULTI_UNIT = {33, 34, 35, 37, 44}

# Algorithms that are not effects: the OS's own test programs and the Inv.Compressor
# descriptor that OS v1.15 points at No Effect's stream. No Effect (algorithm 0) is
# one: a preset's unit can carry it, and the OS loads it a program like any other.
NOT_EFFECTS = {18, 30, 31, 49, 51, 52, 60, 61}

# The two gains the OS's serial-I/O tail multiplies by, whatever the algorithm:
# GPR $7c is the wet path and $7d the dry one (reverse_engineering/EFFECTS.md).
GPR_DEFAULTS = {0x7C: "wet", 0x7D: "dry"}

# The config field names for the words an algorithm stages. A GPR the tables do
# not name is named after the knob that stages it last.
GPR_NAMES = {
    55: {0x7C: "wet", 0x7D: "dry", 0x67: "highpass", 0x57: "lowpass", 0xA0: "gain"},
    # The DDL's two memories: $1f is the address word the Delay Time and the Delay Mode
    # knobs both stage, and $11/$13/$15, $16 and $17 are the mode and loop words the
    # program reads. A (unit, GPR) key names one unit's word.
    43: {
        (0, 0x1F): "delay_time_first",
        (1, 0x1F): "delay_time_second",
        (0, 0x11): "mode_first",
        (1, 0x13): "mode_second",
        (0, 0x15): "mode_third",
        (0, 0x16): "loop_first",
        (0, 0x17): "loop_second",
    },
}

# The framework's longest segment is 98,304 frames, which wraps one unit's memory; two
# memories in series hold 131,072 words, so the 3.3 sec DDL 2U's delay knob needs more.
MULTI_DELAY_FRAMES = {43: 200000}

# Frames of a lifted pass the canonical image and the loaded program may differ in:
# slots 79..85 are the serial-I/O tail window the loader installs over the stream's
# own last words (reverse_engineering/EFFECTS.md, "Serial-I/O tail windows"). A unit
# whose last seven slots are one of the tail library's windows runs that window from
# src/dp4_tail_slots.c, so its pass is lifted up to TAIL_SLOT alone; the two
# algorithms 36 and 43 end in their own serial-I/O code and keep it inline.
TAIL_SLOT = 79
TAIL_SLOTS = 7


class Unsupported(Exception):
    """A knob program uses an op this generator has no helper for."""


class InterpreterExit(Unsupported):
    """An op that leaves the parameter interpreter: $02 jumps into bank-9 code and
    $2b loads another ESP stream, so neither leaves a word this setup can stage."""


@dataclass
class Op:
    number: int
    step: int  # the window step, op byte bits 7..6, the op's writes go through
    operands: bytes
    offset: int  # the op byte's position in the record's program


@dataclass
class Knob:
    name: str  # the OS's display string
    field: str  # snake_case of `name`
    low: int
    high: int
    default: int
    offset: int
    size: int
    ops: list[Op]
    max_frames: int  # frames the framework's max segment holds, 0 for the default
    record: int  # the OS parameter record the knob's program lives in
    unit: int = 0  # the ESP unit whose record list and value array hold it
    array: str = "values"  # the C array the setup reads its value bytes from
    narrowed_from: int = 0  # the OS window's own top when the model stops short of it
    printed: tuple[int, int] | None = None  # the range the OS prints, when it differs


def snake_case(text: str) -> str:
    """ "HighPass Fc" -> high_pass_fc, the form every knob field is named in."""
    if text in FIELD_FIXES:
        return FIELD_FIXES[text]
    spaced = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", " ", text)
    name = "_".join(
        piece for piece in re.split(r"[^a-zA-Z0-9]+", spaced.lower()) if piece
    )
    # The OS glues a unit to the last word ("Timems") and splits the decibel suffix
    # whenever it carries a space ("Gain dB"): both read as one unit in a C name.
    name = re.sub(r"timems$", "time_ms", name)
    return re.sub(r"_d_b(?=_|$)", "_db", name)


def be16(data: bytes) -> int:
    return (data[0] << 8) | data[1]


def program_ops(param: dict) -> list[Op]:
    """The record's program: its op numbers, write steps, operands and positions."""
    ops = []
    at = 0
    for item in param.get("program") or []:
        raw = bytes.fromhex(item["raw"])
        number = raw[0] & 0x3F
        if number == 0:
            break
        ops.append(Op(number=number, step=raw[0] >> 6, operands=raw[1:], offset=at))
        at += len(raw)
    return ops


# The fixture's knob name field holds DP4_FIXTURE_NAME bytes including its NUL
# (tests/dp4_fixture.h), so a longer display string is cut to fit; the name is the
# fixture's diagnostic label only.
KNEE_NAME = 23

# The framework's longest segment: 98,304 frames, 24 device-rate segments, longer
# than the 64K-word delay line so a delay time at its maximum wraps its memory.
LONG_SEGMENT = 98304

# A knob whose value is a delay time in milliseconds: the name says ms, or names a
# delay-like length, and its window is a 16-bit value of at least 100.
DELAY_NAME = re.compile(r"ms|delay|time|predelay|length", re.IGNORECASE)


def delay_frames(name: str, size: int, high: int) -> int:
    if size != 2 or high < 100 or not DELAY_NAME.search(name or ""):
        return 0
    return LONG_SEGMENT


def preset_default(
    values: dict[int, int] | None, param: dict, low: int, high: int
) -> int:
    """The default of a knob the OS prints none for: the byte(s) the multi-unit preset
    left in that unit's value array, or the window's middle when it has nothing there."""
    if values is None:
        return (low + high) // 2
    offset = int(param["value_offset"])
    if int(param["value_bytes"]) == 2:
        return ((values.get(offset, 0) << 8) | values.get(offset + 1, 0)) & 0xFFFF
    byte = values.get(offset)
    if byte is None:
        return (low + high) // 2
    if param["window"].get("signed") and byte > 0x7F:
        return byte - 0x100
    return byte


def build_knobs(
    algorithm: dict, unit: int = 0, values: dict[int, int] | None = None
) -> tuple[list[Knob], list[Knob]]:
    """The knob records in the OS's record order, and in the knob-table order, of the
    algorithm one ESP unit runs. `values` is that unit's value array as the preset left
    it, which is where a unit without a factory preset of its own gets its defaults."""
    records = []
    # A record flagged "continues" (page_more) has no display name of its own: it is
    # one more value of the knob the run's first record names, which is how the OS
    # prints e.g. "Position Balance (1)" .. "(3)".
    group_name, group_count = "", 0
    for param in algorithm["parameters"]:
        if param["role"] != "knob":
            continue
        ops = program_ops(param)
        if not ops:
            continue  # a modulator record with no program stages nothing
        window = param["window"]
        name = (param["display_name"] or "").strip()
        if name:
            group_name, group_count = name, 1
        else:
            group_count += 1
            name = (
                f"{group_name} {group_count}"
                if group_name
                else f"Knob {param['value_offset']}"
            )
        import gen_effect_hostops

        if gen_effect_hostops.hidden(algorithm["index"], name):
            continue  # the library takes this knob's value from the host
        low, high = int(window["min"]), int(window["max"])
        shown = window.get("display")
        # An algorithm no factory preset carries has no default of its own: the OS keeps
        # the previous algorithm's bytes until a preset loads, and a multi-unit preset
        # does load this unit's array, so that is the default. Failing both, the window's
        # middle is this generator's own choice, and it keeps every path audible.
        default = (
            int(param["default"])
            if param["default"] is not None
            else preset_default(values, param, low, high)
        )
        if not low <= default <= high:
            # Keyed Expander's factory preset stores LowPass Fc 127 in a 0..29 window. The
            # program has no sentinel test: the OS reads its cutoff table past the end and
            # stages unrelated ROM bytes as the coefficient.
            print(
                f"gen_effect: {name}: the preset's default {default} lies outside the OS's "
                f"window {low}..{high}; clamping it"
            )
            default = min(max(default, low), high)
        records.append(
            Knob(
                name=name,
                field=snake_case(name),
                low=low,
                high=high,
                default=default,
                offset=int(param["value_offset"]),
                size=int(param["value_bytes"]),
                ops=ops,
                max_frames=delay_frames(
                    name, int(param["value_bytes"]), int(window["max"])
                ),
                record=int(param["record"], 16),
                unit=unit,
                printed=((int(shown["min"]), int(shown["max"])) if shown else None),
            )
        )
    # Two records can print the same name ("msLevel", "HzGain"); the raw struct's
    # fields still have to differ, so a repeat takes a numeric suffix.
    seen: dict[str, int] = {}
    for knob in records:
        base = knob.field or f"knob_{knob.offset}"
        if not base[0].isalpha():
            base = f"k_{base}"
        seen[base] = seen.get(base, 0) + 1
        knob.field = base if seen[base] == 1 else f"{base}_{seen[base]}"
    table = [knob for knob in records if knob.offset not in (VM_VOLUME, VM_MIX)]
    table += [knob for knob in records if knob.offset == VM_VOLUME]
    table += [knob for knob in records if knob.offset == VM_MIX]
    return records, table


# --- one knob program's steps ----------------------------------------------
#
# A record's program is a byte string of steps; the operand bytes after each op
# byte are exactly what the bank-9 handler reads, and dp4_param_ops1/2/3.h states
# each op's layout. Every op has a fixed operand length except $10/$11, which
# carry a second GPR byte only when it is not zero (a zero there ends the program)
# and $02/$2b, which leave the interpreter and are refused below.
OPERAND_BYTES = {
    0x04: 1,
    0x05: 1,
    0x06: 1,
    0x07: 1,
    0x08: 1,
    0x09: 2,
    0x0A: 2,
    0x0B: 2,
    0x0C: 2,
    0x0D: 2,
    0x0E: 2,
    0x0F: 2,
    0x10: 1,
    0x11: 1,
    0x12: 4,
    0x15: 3,
    0x17: 2,
    0x18: 2,
    0x19: 5,
    0x1A: 3,
    0x1C: 1,
    0x1D: 1,
    0x1E: 1,
    0x1F: 1,
    0x20: 1,
    0x21: 1,
    0x22: 1,
    0x23: 1,
    0x24: 1,
    0x25: 1,
    0x26: 1,
    0x27: 1,
    0x28: 1,
    0x29: 1,
    0x2A: 1,
    0x2E: 1,
    0x2F: 1,
    0x30: 15,
    0x31: 15,
    0x32: 3,
    0x33: 3,
    0x34: 1,
    0x35: 1,
    0x36: 1,
    0x37: 1,
    0x38: 1,
    0x39: 1,
    0x3A: 2,
    0x3B: 2,
    0x3C: 3,
}

# The steps whose handler returns dp4_param_ops1_step: helper name, the value bytes
# it reads relative to the record's value offset, and how many words it writes.
OPS1_STEPS = {
    0x04: ("dp4_param_ops1_signed_value", (0,), 1),
    0x05: ("dp4_param_ops1_doubled_value", (0,), 1),
    0x06: ("dp4_param_ops1_negated_doubled_value", (0,), 1),
    0x07: ("dp4_param_ops1_table_2002", (0,), 1),
    0x08: ("dp4_param_ops1_table_2366", (0,), 1),
    0x09: ("dp4_param_ops1_pair_2102", (0,), 2),
    0x0A: ("dp4_param_ops1_pair_2202", (0,), 2),
    0x0B: ("dp4_param_ops1_pair_2102_centred", (0,), 2),
    0x0C: ("dp4_param_ops1_scaled_pair", (0, 1), 2),
    0x0D: ("dp4_param_ops1_scaled_pair", (-1, 0), 2),
    0x0E: ("dp4_param_ops1_value_and_complement", (0,), 2),
    0x0F: ("dp4_param_ops1_negated_value_and_complement", (0,), 2),
}

# The steps a single helper call answers, as a format over the value bytes it
# reads: "v0"/"v1"/"vm1" are that byte of the record's own value, and the helper
# returns the 24-bit word the step writes.
OPS_SINGLE = {
    0x1C: ("dp4_param_table16_signed", ("dp4_param_tab_2302", "v0")),
    0x1D: ("dp4_param_negate", ("staged",)),
    0x1E: ("dp4_param_interp_246c", ("v0", "v1")),
    0x1F: ("dp4_param_interp_247b", ("v0", "v1")),
    0x20: ("dp4_param_curve_24f3", ("v0",)),
    0x21: ("dp4_param_curve_2302", ("v0",)),
    0x22: ("dp4_param_curve_2537", ("v0",)),
    0x23: ("dp4_param_curve_25fc", ("v0",)),
    0x24: ("dp4_param_curve_260b", ("v0",)),
    0x25: ("dp4_param_curve_25c3", ("v0",)),
    0x26: ("dp4_param_curve_26ad", ("v0",)),
    0x27: ("dp4_param_interp_276a", ("vm1", "v0")),
    0x28: ("dp4_param_interp_276a", ("v0", "v1")),
    0x29: ("dp4_param_interp_27b8", ("vm1", "v0")),
    0x2A: ("dp4_param_interp_27b8", ("v0", "v1")),
    0x2E: ("dp4_param_ops3_table16", ("dp4_param_ops3_tab_2537", "v0")),
    0x2F: ("dp4_param_ops3_table16_or_full", ("dp4_param_ops3_tab_2364", "v0")),
    0x34: ("dp4_param_ops3_interp", ("dp4_param_ops3_tab_2526", "v0", "v1", "5u")),
    0x35: ("dp4_param_ops3_interp", ("dp4_param_ops3_tab_2ec1", "v0", "v1", "0xffu")),
    0x36: ("dp4_param_ops3_rail", ("v0",)),
    0x37: ("dp4_param_ops3_table16_repeat", ("dp4_param_ops3_tab_2535", "v0")),
    0x38: ("dp4_param_ops3_table16_repeat", ("dp4_param_ops3_tab_257d", "v0")),
    0x39: ("dp4_param_ops3_table24_biased", ("dp4_param_ops3_tab_2f3c", "v0")),
}

# Which header a helper lives in, for the setup translation unit's includes.
HELPER_HEADERS = {
    "dp4_param_ops1_": "dp4_param_ops1.h",
    "dp4_param_ops3_": "dp4_param_ops3.h",
}


def value_byte(knob: Knob, delta: int = 0) -> str:
    offset = knob.offset + delta
    if not 0 <= offset < VM_VALUE_BYTES:
        raise SystemExit(
            f"gen_effect: {knob.name} reads value byte {offset}, outside the unit's value array"
        )
    return f"{knob.array}[{offset}]"


def op_gprs(op: Op) -> list[int]:
    """The GPR numbers one step writes, in the order its handler writes them."""
    operands = op.operands
    if op.number in (0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x17, 0x18, 0x3A, 0x3B):
        return [operands[0], operands[1]]
    if op.number in (0x10, 0x11):
        return [operands[0]] + (
            [operands[1]] if len(operands) > 1 and operands[1] else []
        )
    if op.number == 0x12:
        return [operands[2], operands[3]]
    if op.number in (0x30, 0x31):
        return [operands[0], operands[5], operands[10]]
    if op.number in (0x02, 0x2B):
        return []
    return [operands[0]]


def record_writes(op: Op, unit: int = 0) -> list[tuple[int, int]]:
    """The (unit, GPR) pairs one op writes, in the order its handler writes them.

    The window $EE the interpreter writes through is the record's own unit, and op
    byte bits 7..6 add that many $200 steps to it, so a knob sent on unit A stages
    the words of A+step."""
    if op.number == 0x02:
        import gen_effect_hostops

        return gen_effect_hostops.record_writes(op, unit)
    if op.number == 0x2B:
        return []  # op $2b loads a stream and stages no word of its own
    if op.number not in OPERAND_BYTES:
        raise Unsupported(f"${op.number:02x}")
    return [(unit + op.step, gpr) for gpr in op_gprs(op)]


def call_text(knob: Knob, form: str, args: tuple[str, ...]) -> str:
    """One helper call, its value-byte arguments resolved against the record."""
    resolved = []
    for arg in args:
        if arg.startswith("v"):
            delta = -1 if arg == "vm1" else -2 if arg == "vm2" else int(arg[1:])
            resolved.append(value_byte(knob, delta))
        else:
            resolved.append(arg)
    return f"{form}({', '.join(resolved)})"


def emit_op(
    knob: Knob,
    op: Op,
    names: dict[tuple[int, int], str],
    track: bool,
    note: str = "",
    mix_record: str = "k_mix_record",
) -> list[str]:
    """The C statements one program step takes, writing the config fields it reaches.

    `track` asks for the step's 24-bit word to be kept in `staged`, which is what
    op $1d negates."""
    if op.number == 0x2B:
        return []  # the stream it loads writes these words: gen_effect_variants.py
    if op.number == 0x02:
        import gen_effect_hostops

        return gen_effect_hostops.emit_op(knob, op, names)
    gprs = op_gprs(op)
    fields = [f"config->{names[(knob.unit + op.step, gpr)]}" for gpr in gprs]
    gpr_text = ", ".join(f"${gpr:02x}" for gpr in gprs)

    def comment(text: str) -> str:
        return f"  /* {text}{note} */"

    if op.number in OPS1_STEPS:
        form, deltas, count = OPS1_STEPS[op.number]
        call = call_text(
            knob, form, tuple(f"vm{-d}" if d < 0 else f"v{d}" for d in deltas)
        )
        lines = [
            comment(f"{knob.name}: op ${op.number:02x} into GPR {gpr_text}."),
            "  {",
            f"    dp4_param_ops1_step const step = {call};",
        ]
        for index, field in enumerate(fields):
            lines.append(f"    {field} = dp4_esp_sext24(step.word[{index}]);")
        if track:
            lines.append(f"    staged = step.word[{count - 1}];")
        lines.append("  }")
        return lines
    if op.number in OPS_SINGLE:
        form, args = OPS_SINGLE[op.number]
        call = call_text(knob, form, args)
        lines = [
            comment(f"{knob.name}: op ${op.number:02x} into GPR {gpr_text}."),
            "  {",
            f"    uint32_t const word = {call};",
            f"    {fields[0]} = dp4_esp_sext24(word);",
        ]
        if track:
            lines.append("    staged = word;")
        lines.append("  }")
        return lines
    if op.number in MIX_CURVES:
        low = -1 if op.number in MIX_FROM_PREVIOUS else 0
        curve = MIX_CURVES[op.number]
        lines = [
            comment(
                f"{knob.name}: op ${op.number:02x}, curve ${curve:04x},"
                f" into GPRs {gpr_text}."
            ),
            "  {",
            f"    dp4_param_mix const mix = dp4_param_mix_step(dp4_param_tab_{curve:04x},",
            f"        {mix_record}, {value_byte(knob, low)}, {value_byte(knob, low + 1)});",
            f"    {fields[0]} = dp4_esp_sext24(mix.word[0]);",
            f"    {fields[1]} = dp4_esp_sext24(mix.word[1]);",
        ]
        if track:
            lines.append("    staged = mix.word[1];")
        lines.append("  }")
        return lines
    if op.number in (0x10, 0x11):
        low = -1 if op.number == 0x11 else 0
        second = op.operands[1] if len(op.operands) > 1 else 0
        lines = [
            comment(f"{knob.name}: op ${op.number:02x} into GPR {gpr_text}."),
            "  {",
            "    dp4_param_ops1_step const step = dp4_param_ops1_value_and_delta(",
            f"        {value_byte(knob, low)}, {value_byte(knob, low + 1)}, 0x{second:02x}u);",
        ]
        for index, field in enumerate(fields):
            lines.append(f"    {field} = dp4_esp_sext24(step.word[{index}]);")
        if track:
            lines.append(f"    staged = step.word[{len(fields) - 1}];")
        lines.append("  }")
        return lines
    if op.number == 0x12:
        lines = [
            comment(f"{knob.name}: op $12 into GPRs {gpr_text}."),
            "  {",
            "    dp4_param_ops1_step const step = dp4_param_ops1_clamped_value(",
            f"        {value_byte(knob)}, 0x{op.operands[0]:02x}u, 0x{op.operands[1]:02x}u);",
            f"    {fields[0]} = dp4_esp_sext24(step.word[0]);",
            f"    {fields[1]} = dp4_esp_sext24(step.word[1]);",
        ]
        if track:
            lines.append("    staged = step.word[1];")
        lines.append("  }")
        return lines
    if op.number == 0x15:
        offset = be16(op.operands[1:3])
        lines = [
            comment(f"{knob.name}: op $15, offset ${offset:04x} into GPR {gpr_text}."),
            "  {",
            "    dp4_param_ops1_step const step = dp4_param_ops1_scaled_value(",
            (
                f"        (uint16_t)(({value_byte(knob)} << 8u) | {value_byte(knob, 1)}),"
                f" 0x{offset:04x}u);"
            ),
            f"    {fields[0]} = dp4_esp_sext24(step.word[0]);",
        ]
        if track:
            lines.append("    staged = step.word[0];")
        lines.append("  }")
        return lines
    if op.number == 0x19:
        term = (op.operands[1], op.operands[2], be16(op.operands[3:5]))
        lines = [
            comment(f"{knob.name}: op $19 into GPR {gpr_text}."),
            "  {",
            (
                f"    dp4_param_gain const term = {{0x{term[0]:02x}u, 0x{term[1]:02x}u,"
                f" 0x{term[2]:04x}u}};"
            ),
            "    dp4_param_ops1_step const step = dp4_param_ops1_doubled_gain(",
            f"        {value_byte(knob)}, term);",
            f"    {fields[0]} = dp4_esp_sext24(step.word[0]);",
        ]
        if track:
            lines.append("    staged = step.word[0];")
        lines.append("  }")
        return lines
    if op.number == 0x1A:
        scale = be16(op.operands[1:3])
        lines = [
            comment(f"{knob.name}: op $1a, scale ${scale:04x} into GPR {gpr_text}."),
            "  {",
            "    dp4_param_ops1_step const step =",
            f"        dp4_param_ops1_scaled_gain({value_byte(knob)}, 0x{scale:04x}u);",
            f"    {fields[0]} = dp4_esp_sext24(step.word[0]);",
        ]
        if track:
            lines.append("    staged = step.word[0];")
        lines.append("  }")
        return lines
    if op.number in (0x30, 0x31):
        low = -2 if op.number == 0x31 else 0
        terms = []
        for index in range(3):
            base = 5 * index
            terms.append(
                f"{{0x{op.operands[base + 1]:02x}u, 0x{op.operands[base + 2]:02x}u, "
                f"0x{be16(op.operands[base + 3 : base + 5]):04x}u}}"
            )
        lines = [
            comment(f"{knob.name}: op ${op.number:02x} into GPRs {gpr_text}."),
            "  {",
            f"    dp4_param_gain const term[3] = {{{', '.join(terms)}}};",
            "    uint32_t word[3];",
            "    dp4_param_gain_words(",
            f"        {value_byte(knob, low)}, {value_byte(knob, low + 2)}, term, word);",
        ]
        for index, field in enumerate(fields):
            lines.append(f"    {field} = dp4_esp_sext24(word[{index}]);")
        if track:
            lines.append("    staged = word[2];")
        lines.append("  }")
        return lines
    if op.number in (0x32, 0x33):
        low = -2 if op.number == 0x33 else 0
        offset = be16(op.operands[1:3])
        lines = [
            comment(
                f"{knob.name}: op ${op.number:02x}, offset ${offset:04x} into GPR"
                f" {gpr_text}."
            ),
            "  {",
            "    uint32_t const word = dp4_param_ops3_scaled_word(",
            f"        (uint16_t)(({value_byte(knob, low)} << 8u) | {value_byte(knob, low + 1)}),",
            f"        {value_byte(knob, low + 2)}, 0x{offset:04x}u);",
            f"    {fields[0]} = dp4_esp_sext24(word);",
        ]
        if track:
            lines.append("    staged = word;")
        lines.append("  }")
        return lines
    if op.number == 0x3C:
        table = be16(op.operands[1:3])
        lines = [
            comment(f"{knob.name}: op $3c, table ${table:04x} into GPR {gpr_text}."),
            "  {",
            "    uint32_t const word =",
            f"        dp4_param_table24(dp4_param_tab_{table:04x}, {value_byte(knob)});",
            f"    {fields[0]} = dp4_esp_sext24(word);",
        ]
        if track:
            lines.append("    staged = word;")
        lines.append("  }")
        return lines
    raise Unsupported(f"${op.number:02x}")


def config_words(records: list[Knob], units: int = 1) -> list[tuple[int, int]]:
    """Every (unit, GPR) the knob programs write, in first-write order."""
    words: list[tuple[int, int]] = []
    for knob in records:
        for op in knob.ops:
            for unit_gpr in record_writes(op, knob.unit):
                if unit_gpr[0] >= units:
                    raise SystemExit(
                        f"gen_effect: {knob.name}'s op ${op.number:02x} writes ESP unit "
                        f"{unit_gpr[0]}, past the {units} unit(s) the algorithm occupies"
                    )
                if unit_gpr not in words:
                    words.append(unit_gpr)
    return words


def field_names(
    algorithm: int,
    words: list[tuple[int, int]],
    records: list[Knob],
    prefixes: list[str] | None = None,
) -> dict[tuple[int, int], str]:
    """One C field per config word: the hand table first, then the knob that wrote it.

    The name comes from the record that wrote the word last, which is the one whose
    value it holds; a knob that stages several words, or a second knob that lands on
    an already named word, takes a numeric suffix so every name stays unique.

    `prefixes` names the units of an effect that keeps one value array per unit: a name
    that does not come from a knob (a hand name or the wet/dry pair) takes its unit's."""
    known = GPR_NAMES.get(algorithm, {})
    names = {}
    used: set[str] = set()
    for unit, gpr in words:
        # A hand name is either the bare GPR (the first unit's) or (unit, GPR) when the
        # algorithm's units stage the same GPR for different jobs.
        name = known.get((unit, gpr), known.get(gpr) if unit == 0 else None)
        name = name or GPR_DEFAULTS.get(gpr)
        if name is not None and prefixes is not None:
            name = f"{prefixes[unit]}_{name}"
        if name is None:
            writer = None
            for knob in records:
                for op in knob.ops:
                    if (unit, gpr) in record_writes(op, knob.unit):
                        writer = knob
            name = writer.field if writer is not None and writer.field else ""
            if not name:
                name = f"word_{gpr:02x}"
                if prefixes is not None:
                    name = f"{prefixes[unit]}_{name}"
            if not name[0].isalpha():
                name = f"w_{name}"
        if name in used:
            # Two GPRs of one knob, or a second knob of the same name: the GPR's own
            # number keeps the name stable and says which word it is.
            base, name, extra = name, f"{name}_{gpr:02x}", 2
            while name in used:
                name = f"{base}_{gpr:02x}_{extra}"
                extra += 1
        used.add(name)
        names[(unit, gpr)] = name
    return names


def needs_staged(op: Op) -> bool:
    """Whether an op reads the interpreter's $e7, the word the step before it staged."""
    if op.number == 0x1D:
        return True
    if op.number == 0x02:
        import gen_effect_hostops

        return gen_effect_hostops.reads_staged(op)
    return False


def helper_headers(stages: list[tuple[Knob, Op]]) -> list[str]:
    """The dp4_param headers the staged steps' helpers live in."""
    ops = {op.number for _, op in stages}
    headers = {"dp4_esp_math.h", "dp4_param.h"}
    if ops & (set(OPS1_STEPS) | {0x10, 0x11, 0x12, 0x15, 0x19, 0x1A}):
        headers.add("dp4_param_ops1.h")
    if ops & set(range(0x1D, 0x2B)):
        headers.add("dp4_param_ops2.h")
    if ops & {0x2E, 0x2F, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39}:
        headers.add("dp4_param_ops3.h")
    if 0x02 in ops:
        import gen_effect_hostops

        headers.update(gen_effect_hostops.helper_headers())
    return sorted(headers)


def word_writers(records: list[Knob]) -> dict[tuple[int, int], list[str]]:
    """Which knobs stage each word, for the config's comment."""
    written: dict[tuple[int, int], list[str]] = {}
    for knob in records:
        for op in knob.ops:
            for unit_gpr in record_writes(op, knob.unit):
                names = written.setdefault(unit_gpr, [])
                if knob.name not in names:
                    names.append(knob.name)
    return written


def unsupported_ops(records: list[Knob]) -> list[tuple[Knob, Op]]:
    """The knob programs this generator has no helper for, knob and op named."""
    missing = []
    for knob in records:
        for op in knob.ops:
            try:
                record_writes(op, knob.unit)
            except Unsupported:
                missing.append((knob, op))
    return missing


def analyse_pass(case) -> tuple[dict[str, tuple[str, str]], str]:
    """The lifter's per-register read/write table, and its delay-line note."""
    table: dict[str, tuple[str, str]] = {}
    delay = ""
    for line in esp2c.analysis(case):
        found = re.search(r"([A-Za-z0-9/]+)\s+read\s+(\S+)\s+write\s+(\S+)", line)
        if found is not None:
            table[found.group(1)] = (found.group(2), found.group(3))
        if "Delay RAM is" in line:
            delay = line.strip(" *")
    return table, delay


def preset_numbers(preset: dict) -> tuple[int, int, int]:
    """The preset number, its class and the units it occupies, from its ROM offset."""
    offset = int(preset["offset"], 0)
    number, klass, units = -1, -1, -1
    for start, stride, size in PRESET_STARTS:
        if offset >= start:
            number = PRESET_FIRST + (offset - start) // stride
            klass = size - 1
            units = size
    if not PRESET_FIRST <= number < PRESET_FIRST + 50:
        raise SystemExit(f"gen_effect: {preset['file']} is not one of the ROM presets")
    return number, klass, units


def format_files(files: dict[Path, str]) -> None:
    """clang-format the generated C with the repository's own style."""
    tool = os.environ.get("CLANG_FORMAT", "clang-format")
    try:
        subprocess.run(
            [tool, "-i"] + [str(path) for path in files],
            capture_output=True,
            check=True,
        )
    except (OSError, subprocess.CalledProcessError) as error:
        print(
            f"gen_effect: clang-format did not run ({error}); the files stay unformatted",
            file=sys.stderr,
        )


def find_rest_dump() -> Path | None:
    found = sorted(
        REPO_ROOT.glob("build/*/dp4_rest_dump"), key=lambda path: path.stat().st_mtime
    )
    return found[-1] if found else None


def canonical_image(firmware: Path, algorithm: int) -> Path:
    for path in sorted((firmware / "esp").glob(f"alg{algorithm:02d}_*.bin")):
        if ".stream." not in path.name:
            return path
    raise SystemExit(f"gen_effect: no canonical image for algorithm {algorithm}")


def load_rest(
    args,
    algorithm: int,
    knobs: list[Knob],
    preset: int,
    klass: int,
    override: dict[int, int] | None = None,
    units: int = 1,
    cached: bool = True,
) -> dict:
    """The unit's state after the OS sends every knob record; `override` sets one
    knob's value byte instead of its default.

    A multi-unit effect gets one entry per occupied unit under "units": the rest dump
    stages every knob on every occupied unit, so one invocation holds them all."""
    if cached and args.dump and not override:
        return json.loads(Path(args.dump).read_text())
    dump = Path(args.rest_dump) if args.rest_dump else find_rest_dump()
    if dump is None or not dump.is_file():
        raise SystemExit(
            "gen_effect: no dp4_rest_dump found; build it with\n"
            "    make -C reverse_engineering/harness OUT=../../build/harness-pilot pilot-rest-dump\n"
            "or pass --rest-dump, or a captured dump with --dump"
        )
    command = [
        str(dump),
        str(preset),
        # With DP4_EFFECT_SELECT the second argument is the algorithm, which is the
        # unit the OS's selector path reads it as.
        str(algorithm if preset == DP4_EFFECT_SELECT else klass),
        "--firmware",
        str(args.firmware),
        "--knobs",
        # One entry per distinct value offset: the rest dump writes every value into every
        # unit the class occupies, so a per-unit knob needs one entry, not one per unit.
        ",".join(
            f"{knob.offset}:{knob.size}:{(override or {}).get(knob.offset, knob.default)}"
            for knob in dedupe_offsets(knobs)
        ),
    ]
    if units == 1:
        command += ["--algorithm", str(algorithm)]
        if klass != 0:
            # "A one-unit effect that shares a multi-unit preset (Ducker & EQ): the class
            # chains two units, and the effect's algorithm sits on the first one."
            command += ["--unit", "0"]
    if not override:
        print("gen_effect: " + " ".join(command))
    done = subprocess.run(command, capture_output=True, text=True, check=False)
    if done.returncode != 0:
        raise SystemExit(f"gen_effect: the rest dump failed:\n{done.stderr.strip()}")
    dump_json = json.loads(done.stdout)
    if units > 1 and len(dump_json["units"]) != units:
        raise SystemExit(
            f"gen_effect: the rest dump reported {len(dump_json['units'])} units, not {units}"
        )
    return dump_json


def dedupe_offsets(knobs: list[Knob]) -> list[Knob]:
    """One knob per value offset, first seen; a multi-unit effect repeats them per unit."""
    seen: dict[int, Knob] = {}
    for knob in knobs:
        seen.setdefault(knob.offset, knob)
    return list(seen.values())


UNIT_LETTERS = "abcd"


def unit_letter(unit: int) -> str:
    return UNIT_LETTERS[unit]


def unit_name(unit: int) -> str:
    """The C member holding one unit's pass state: the ESP unit's own letter."""
    return f"unit_{unit_letter(unit)}"


def tail_window_of(firmware: Path, words: list[int], record: int) -> int | None:
    """Which tail library window the loaded program ends in.

    The record's own window is tried first: three of the fourteen windows are the same
    program, and the loader's record says which of them a unit claims to run. None when
    the program ends in serial-I/O code of its own instead."""
    if len(words) < TAIL_SLOT + TAIL_SLOTS:
        return None
    tail = tail_windows.read_tail(firmware)
    order = [record & 0x7F] + [
        window
        for window in range(tail_windows.WINDOW_COUNT)
        if window != (record & 0x7F)
    ]
    for window in order:
        if words[TAIL_SLOT : TAIL_SLOT + TAIL_SLOTS] == list(
            tail.windows[window % tail_windows.WINDOW_COUNT].instructions
        ):
            return window
    return None


def analysis_case(case):
    """The whole pass a fragment is half of, for the register table's checks."""
    if not case.fragment:
        return case
    words = case.words + case.tail_words
    full = esp2c.Case(case.name, words, [""] * len(words), case.source, case.kind)
    full.uid, full.state = case.uid, case.state
    return full


def loaded_case(args, algorithm: int, dump: dict, name: str, note: str):
    """The program the OS loads for one algorithm, as an esp2c case named `name`."""
    canonical = esp2c.load_image(canonical_image(Path(args.firmware), algorithm))
    loaded = [int(word, 16) for word in dump["instructions"]]
    if len(canonical) > len(loaded):
        raise SystemExit(
            f"gen_effect: the canonical image has {len(canonical)} slots, the loaded program "
            f"{len(loaded)}; they are not the same algorithm"
        )
    differ = [slot for slot in range(len(canonical)) if loaded[slot] != canonical[slot]]
    if differ and differ[0] < TAIL_SLOT:
        raise SystemExit(
            f"gen_effect: the loaded program differs from the canonical image at slot {differ[0]}, "
            f"before the serial-I/O tail window {TAIL_SLOT}..{len(loaded) - 1}"
        )
    if differ:
        print(
            f"gen_effect: {note}: slots {differ[0]}..{differ[-1]} are the OS's serial-I/O tail "
            "window; lifting the loaded program"
        )
    exe = esp2c.resolve_unidasm(args.unidasm or str(esp2c.DEFAULT_UNIDASM))
    firmware = Path(args.firmware)
    window = tail_window_of(
        firmware,
        loaded,
        int(dump["record"][0x22]) if dump.get("record") else 0,
    )
    if window is not None:
        if window not in tail_windows.KERNEL_WINDOWS:
            raise SystemExit(
                f"gen_effect: {name}: the loader installs window {window}, which"
                f" src/dp4_tail_slots.c does not carry ({tail_windows.KERNEL_WINDOWS})"
            )
        # The loader installs the window over the stream's own last words, and the
        # algorithm's own program ends before it.
        if any(((word >> 12) & 0xF) == esp2c.END_OP for word in loaded[:TAIL_SLOT]):
            raise SystemExit(
                f"gen_effect: {name}: the program ends before slot {TAIL_SLOT}, so the"
                " loader's tail window never runs"
            )
        words = loaded[:TAIL_SLOT]
        case = esp2c.Case(
            name,
            words,
            esp2c.disassemble(exe, [words])[0],
            f"{note}, whose last seven slots are window {window} of the serial-I/O"
            " tail library",
            "real",
            fragment=True,
        )
        case.tail_window = window
        case.tail_program = tail_windows.program(window, firmware)
        case.tail_words = loaded[TAIL_SLOT : TAIL_SLOT + TAIL_SLOTS]
    else:
        words = loaded[: esp2c.pass_length(loaded)]
        case = esp2c.Case(name, words, esp2c.disassemble(exe, [words])[0], note, "real")
        case.tail_window = None
        case.tail_words = []
    case.tail_record = int(dump["record"][0x22])
    case.uid = f"dp4_{name}"
    case.state = f"{case.uid}_pass_state"
    return case


def lifted_case(args, algorithm: int, dump: dict):
    """The program the OS loads, as an esp2c case: the canonical image's own slots
    with the loader's serial-I/O tail window over its last ones.

    An image shorter than the tail window ends inside it, so the loader's write of
    slots $TAIL_SLOT.. is what extends the program past the image's own length."""
    return loaded_case(
        args,
        algorithm,
        dump,
        args.name,
        f"the image the OS loads for algorithm {algorithm}",
    )


def c_comment(text: str, width: int = 93) -> list[str]:
    """`text` as one /* */ block, wrapped."""
    lines = []
    current = ""
    for word in text.split():
        if current and len(current) + 1 + len(word) > width:
            lines.append(current)
            current = word
        else:
            current = f"{current} {word}".strip()
    lines.append(current)
    if len(lines) == 1:
        return [f"/* {lines[0]} */"]
    return (
        [f"/* {lines[0]}"]
        + [f" * {line}" for line in lines[1:-1]]
        + [f" * {lines[-1]} */"]
    )


def header_text(
    args,
    display: str,
    algorithm: int,
    words: list,
    names: dict,
    writers: dict,
    delay: bool,
    variant=None,
) -> str:
    out = [
        "".join(
            line + "\n"
            for line in c_comment(
                f"{display} (algorithm {algorithm}): the words the OS stages for its knobs, and "
                "the state the kernel keeps between frames. One ESP unit runs one 86-slot pass "
                "per frame at the device rate: the input pair enters SER0L/SER0R and the output "
                "pair leaves SER3L/SER3R. Generated by reverse_engineering/gen_effect.py; "
                "do not edit."
            )
        ),
        f"#ifndef DP4_{args.name.upper()}_H\n#define DP4_{args.name.upper()}_H\n\n",
        "#include <stddef.h>\n#include <stdint.h>\n\n",
        '#include "dp4_base.h"\n',
        f'#include "dp4_{args.name}_pass.h"\n\n',
        "/* Setup words, one per GPR the OS writes for this algorithm, in first-write order. */\n",
        f"#define DP4_{args.name.upper()}_WORDS {len(words)}\n\n",
    ]
    if variant is not None:
        out.append(variant.defines() + "\n")
    if delay:
        out.append(
            "/* The delay line the kernel addresses, 1<<16 words: what MEMSIZ $0000ff reaches\n"
            " * and what its RAM cycles read and write. */\n"
            f"#define DP4_{args.name.upper()}_DELAY_WORDS (1u << 16)\n\n"
        )
    out.append("typedef struct {\n")
    for word in words:
        knobs = ", ".join(writers[word])
        out.append(f"  int32_t {names[word]}; /* GPR ${word[1]:02x}: {knobs} */\n")
    if variant is not None:
        out.append(variant.config_field())
    out.append(f"}} dp4_{args.name}_config;\n\n")
    out.append("typedef struct {\n")
    out.append(
        f"  dp4_{args.name}_pass_state esp; /* the ESP's own state between frames */\n"
    )
    if delay:
        out.append(f"  int16_t delay[DP4_{args.name.upper()}_DELAY_WORDS];\n")
    out.append(f"}} dp4_{args.name}_state;\n\n")
    align = (
        gen_align.declaration(args.name, algorithm)
        if gen_align.has(algorithm)
        else None
    )
    out += [line + "\n" for line in process_declarations(args.name, align)]
    out.append("\n")
    out.append(f"#endif /* DP4_{args.name.upper()}_H */\n")
    return "".join(out)


def process_declarations(name: str, align: str | None = None) -> list[str]:
    """The five entry points every effect declares, in the header's own order, then its
    align call when it has one, in an extern "C" block so a host may include this header
    on its own from C++."""
    out = [
        '#ifdef __cplusplus\nextern "C" {\n#endif',
        (
            f"void dp4_{name}_state_init(dp4_{name}_state *state,\n"
            f"                                const dp4_{name}_config *config);"
        ),
    ]
    for entry in ("split", "f32", "interleaved"):
        signature = {
            "split": "const int32_t *in_l, const int32_t *in_r, int32_t *out_l, int32_t *out_r",
            "f32": "const float *in_l, const float *in_r, float *out_l, float *out_r",
            "interleaved": "const int32_t *in, int32_t *out",
        }[entry]
        out.append(
            f"void dp4_{name}_process_{entry}(dp4_{name}_state *state,\n"
            f"    const dp4_{name}_config *config, {signature}, size_t frames);"
        )
    out.append(
        f"void dp4_{name}_process_frame(dp4_{name}_state *state,\n"
        f"    const dp4_{name}_config *config, const int32_t in[DP4_CHANNELS],\n"
        f"    int32_t out[DP4_CHANNELS]);"
    )
    if align is not None:
        out.append(align)
    out.append("#ifdef __cplusplus\n}\n#endif")
    return out


def rest_state_lines(
    gpr_table: str,
    delay_table: str,
    esp: str,
    delay: str,
    rest: dict,
    words: list,
    names: dict,
) -> list[str]:
    """The state_init's rest words for one ESP unit: the GPRs the loader left outside the
    config's own, the registers, the accumulator and the delay line's non-zero words."""
    out = [
        (
            f"  for (unsigned index = 0; index < sizeof {gpr_table} / sizeof {gpr_table}[0];\n"
            "       index++) {\n"
            f"    {esp}.gpr[{gpr_table}[index].gpr] = {gpr_table}[index].word;\n"
            "  }\n"
        )
    ]
    for word in words:
        out.append(f"  {esp}.gpr[0x{word[1]:02x}] = config->{names[word]};\n")
    out.append("\n")
    special = rest["special"]
    for field in ("dlength", "abase", "bbase", "dbase", "sigreg"):
        value = int(special[field]) & 0xFFFFFF
        if value:
            out.append(f"  {esp}.{field} = 0x{value:06x}u;\n")
    # The status register images carry their flags in bits 21..16 (the core's own
    # read of $FA/$FB); CMR keeps the inverted-skip bit along with the mask.
    for field, mask in (("ccr", 0x1F), ("cmr", 0x3F)):
        value = (int(special[field]) >> 16) & mask
        if value:
            out.append(f"  {esp}.{field} = 0x{value:02x}u;\n")
    out.append(f"  {esp}.memsiz = 0x{int(rest['memsiz']) & 0xFFFFFF:06x}u;\n")
    mac = (int(rest["mac"][1]) & 0xFFFFFF) << 24 | (int(rest["mac"][0]) & 0xFFFFFF)
    if mac:
        out.append(f"  {esp}.mac = INT64_C({mac});\n")
    for field, value in zip(
        ("ser0l", "ser0r", "ser1l", "ser1r", "ser2l", "ser2r", "ser3l", "ser3r"),
        rest["ser"],
    ):
        if int(value):
            out.append(f"  {esp}.{field} = {int(value)};\n")
    if int(rest["dil"]):
        out.append(f"  {esp}.dil = {int(rest['dil'])};\n")
    if rest.get("delay"):
        out.append(
            f"\n  for (unsigned index = 0; index < sizeof {delay_table} / sizeof {delay_table}[0];\n"
            "       index++) {\n"
            f"    {delay}[{delay_table}[index].address] = {delay_table}[index].word;\n"
            "  }\n"
        )
    return out


def source_text(
    args,
    words: list,
    names: dict,
    rest: dict,
    delay: bool,
    delay_runs: list,
    tail: int | None,
    variant=None,
) -> str:
    name = args.name
    esp = "state->esp"
    out = [
        f'#include "dp4_{name}.h"\n\n',
        "#include <string.h>\n\n",
        '#include "dp4_esp_math.h"\n',
        '#include "dp4_process.h"\n',
        f'#include "dp4_{name}_pass.h"\n',
    ]
    if tail is not None:
        out.append('#include "dp4_tail_slots.h"\n')
    align = gen_align.has(args.algorithm)
    if align:
        out.append('#include "dp4_lfo.h"\n')
    out.append("\n")
    out += [
        line + "\n"
        for line in c_comment(
            "The rest state the OS leaves on the unit, from "
            "reverse_engineering/harness/rest_dump.cpp: the words the loader left outside the "
            "config's own GPRs. No pass has "
            "run, so the pipeline, the accumulator and its overflow flag are at their reset values."
        )
    ]
    out.append(
        "\nstatic const struct {\n  uint8_t gpr;\n  int32_t word;\n} k_rest_gpr[] = {\n"
    )
    # GPR $7b is the pair amount, which no kernel stages: the presets that load one leave
    # it zero.
    owned = {gpr for _, gpr in words} | {0x7B}
    for gpr, word in enumerate(rest["gpr"]):
        if word and gpr not in owned:
            out.append(f"    {{0x{gpr:02x}u, 0x{int(word) & 0xFFFFFF:06x}}},\n")
    out.append("};\n\n")
    if align:
        out.append(gen_align.REST_WORD)
    if delay_runs:
        out.append("/* The delay line's non-zero words at rest. */\n")
        out.append(
            "static const struct {\n  uint16_t address;\n  int16_t word;\n} k_rest_delay[] = {\n"
        )
        for address, run in delay_runs:
            for index, word in enumerate(run):
                out.append(f"    {{{address + index}u, {word}}},\n")
        out.append("};\n\n")
    if variant is not None:
        out += variant.frame_lines()
    engine = "state->delay" if delay else "NULL"
    out += [
        line + "\n"
        for line in c_comment(
            "One device frame: the words the config owns, the algorithm's own slots and, "
            "where the loader installs one, the serial-I/O tail window that follows them."
            if tail is not None
            else "One device frame: the words the config owns, then the algorithm's own "
            "slots. This program ends in its own serial-I/O code, so it carries no window "
            "of the tail library."
        )
    ]
    out.append(
        f"static void dp4_{name}_run(dp4_{name}_state *state,\n"
        f"                            const dp4_{name}_config *config) {{\n"
        f"  dp4_{name}_pass_state *esp = &{esp};\n\n"
        "  /* The program never writes these GPRs, so the config owns them. */\n"
    )
    for word in words:
        out.append(f"  esp->gpr[0x{word[1]:02x}] = config->{names[word]};\n")
    out.append("\n")
    if variant is not None:
        out += variant.frame_call(engine)
    else:
        out.append(f"  dp4_{name}_pass(esp, {engine});\n")
    if tail is not None:
        out.append(f"  dp4_tail_slots_{tail}(esp, {engine});\n")
    out.append("}\n\n")
    out.append(
        f"static void dp4_{name}_frame(dp4_{name}_state *state,\n"
        f"                             const dp4_{name}_config *config,\n"
        "                             const int32_t in[DP4_CHANNELS],\n"
        "                             int32_t out[DP4_CHANNELS]) {\n"
        f"  dp4_{name}_pass_state *esp = &{esp};\n\n"
        "  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);\n"
        "  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);\n"
        f"  dp4_{name}_run(state, config);\n"
        "  out[0] = esp->ser3l;\n  out[1] = esp->ser3r;\n}\n\n"
    )

    out.append(
        f"void dp4_{name}_state_init(dp4_{name}_state *state, const dp4_{name}_config *config) {{\n"
        "  memset(state, 0, sizeof *state);\n"
    )
    out += rest_state_lines(
        "k_rest_gpr", "k_rest_delay", "state->esp", "state->delay", rest, words, names
    )
    out.append("}\n\n")
    if align:
        out.append(
            gen_align.definition(
                name,
                args.algorithm,
                {gpr: names[(unit, gpr)] for unit, gpr in words if unit == 0},
                {
                    **{gpr: int(word) for gpr, word in enumerate(rest["gpr"])},
                    "cmr": (int(rest["special"]["cmr"]) >> 16) & 0x3F,
                },
            )
        )
    out.append(f"DP4_PROCESS_DEFINE({name}, dp4_{name}_frame)\n")
    return "".join(out)


def knob_window_text(knob: Knob) -> str:
    """The knob's edit window, the range the OS prints when it differs, and the top the
    model stops short of."""
    text = f"{knob.low}..{knob.high}"
    if knob.printed is not None and knob.printed != (knob.low, knob.high):
        text += f", printed {knob.printed[0]}..{knob.printed[1]}"
    if knob.narrowed_from:
        text += (
            f"; the OS window runs to {knob.narrowed_from}, "
            "whose words come from the running program"
        )
    return text


def setup_header_text(args, knobs: list[Knob], display: str, algorithm: int) -> str:
    import gen_effect_hostops

    name = args.name
    upper = name.upper()
    out = [
        "".join(
            line + "\n"
            for line in c_comment(
                f"{display} (algorithm {algorithm}) setup: the knob values the OS keeps in the "
                "unit's value array, and the setup words its parameter VM stages from them. "
                "Generated by reverse_engineering/gen_effect.py; do not edit."
            )
        ),
        f"#ifndef DP4_{upper}_SETUP_H\n#define DP4_{upper}_SETUP_H\n\n",
        f'#include "dp4_{name}.h"\n\n',
    ]
    for knob in knobs:
        out.append(
            f"/* {knob.name}: {knob_window_text(knob)}, default {knob.default} */\n"
            f"#define DP4_{upper}_{knob.field.upper()}_MIN {knob.low}\n"
            f"#define DP4_{upper}_{knob.field.upper()}_MAX {knob.high}\n"
        )
    out.append(f"\n#define DP4_{upper}_SETUP_KNOBS(X)")
    for knob in knobs:
        window = f"DP4_{upper}_{knob.field.upper()}"
        row = f'{knob.field}, {knob.field}, "{knob.name}", {window}_MIN, {window}_MAX, {knob.default}'
        out.append(f" \\\n  X({row})")
    out.append("\n\ntypedef struct {\n")
    for knob in knobs:
        out.append(f"  int {knob.field}; /* {knob.name}, {knob.low}..{knob.high} */\n")
    # A raw value the host supplies in place of a knob comes last: it is not one of
    # the device's own.
    for kind, field, comment, _ in gen_effect_hostops.specs(algorithm):
        out.append(f"  {kind} {field}; /* {comment} */\n")
    out.append(f"}} dp4_{name}_setup_raw;\n\n")
    out.append(
        "/* Forces every raw value into the range its value byte holds and stages the\n"
        " * setup words: 0, or -1 for a NULL pointer or a context that carries no rate.\n"
        " * A knob's descriptor window is a knob edit's reach, not the value space: the\n"
        " * OS stages a preset's stored byte whether or not it lies inside the window. */\n"
        '#ifdef __cplusplus\nextern "C" {\n#endif\n'
        f"int dp4_{name}_setup_config(const dp4_context *context, const dp4_{name}_setup_raw *raw,\n"
        f"                            dp4_{name}_config *config);\n"
        "#ifdef __cplusplus\n}\n#endif\n\n"
    )
    out += gen_effect_hostops.tempo_report_header(algorithm, name)
    out.append(f"#endif /* DP4_{upper}_SETUP_H */\n")
    return "".join(out)


def setup_source_text(
    args,
    knobs: list[Knob],
    records: list[Knob],
    names: dict,
    rest: dict,
    algorithm: int,
    display: str,
    unsupported: list,
    variant=None,
    units: int = 1,
    algorithms: list[int] | None = None,
    rests: list[dict] | None = None,
) -> str:
    name = args.name
    import gen_effect_hostops

    algorithms = algorithms or [algorithm]
    rests = rests or [rest]
    stages = [(knob, op) for knob in records for op in knob.ops]
    out = [
        "".join(
            line + "\n"
            for line in c_comment(
                f"{display} (algorithm {algorithm}): the knob programs the OS's parameter VM "
                "runs, in the order the unit's record list holds them (firmware/algparams.json). "
                "Every record stages its 24-bit words, and a later record overwrites an earlier "
                "one at the same GPR. Generated by reverse_engineering/gen_effect.py; "
                "do not edit."
            )
        ),
        f'#include "dp4_{name}_setup.h"\n\n',
        *[f'#include "{header}"\n' for header in helper_headers(stages)],
        "\n",
        (
            "/* The unit's 34-byte value array: byte 0 the algorithm number, Volume at 32,\n"
            " * Mix at 33, two-byte knobs big-endian. */\n"
            "enum { k_values_bytes = 34 };\n\n"
        ),
    ]
    if units > 1:
        out.append(
            f"/* One value array per ESP unit the algorithm occupies. */\nenum {{ k_units = {units} }};\n\n"
        )
    if any(op.number in MIX_CURVES for knob in records for op in knob.ops):
        out += [
            line + "\n"
            for line in c_comment(
                "The unit record bytes the mix ops read: its flags, which suppress a write only "
                "while the OS holds the unit, and the +$32 taper shift the OS slews toward its "
                "target. Both as the OS holds them at rest."
            )
        ]
        if units == 1:
            out.append(
                f"static const dp4_param_mix_record k_mix_record = {{0x{int(rests[0]['record'][0]):02x}u, {int(rests[0]['record'][0x32])}u}};\n\n"
            )
        else:
            rows = ", ".join(
                f"{{0x{int(unit_rest['record'][0]):02x}u, {int(unit_rest['record'][0x32])}u}}"
                for unit_rest in rests
            )
            out.append(
                f"static const dp4_param_mix_record k_mix_record[k_units] = {{{rows}}};\n\n"
            )
    prologue = gen_effect_hostops.prologue(stages, names, f"dp4_{name}_config")
    if prologue:
        out += [line + "\n" for line in prologue]
        out.append("\n")
    out.append(
        f"int dp4_{name}_setup_config(const dp4_context *context, const dp4_{name}_setup_raw *raw,\n"
        f"                            dp4_{name}_config *config) {{\n"
        "  if ((context == NULL) || (raw == NULL) || (config == NULL) ||\n"
        "      (dp4_context_rate(context) == 0u)) {\n"
        "    return -1;\n"
        "  }\n"
        "\n"
    )
    if units == 1:
        out.append(
            f"  uint8_t values[k_values_bytes] = {{0}};\n"
            f"  values[{VM_ALGORITHM}] = {algorithm}u;\n"
        )
    else:
        out.append("  uint8_t values[k_units][k_values_bytes] = {{0}};\n")
        for unit, unit_algorithm in enumerate(algorithms):
            out.append(f"  values[{unit}][{VM_ALGORITHM}] = {unit_algorithm}u;\n")
    for knob in knobs:
        # The descriptor window is what a knob edit reaches; a preset's stored byte
        # reaches whatever the byte holds, and the OS stages it unclamped.
        if knob.size == 2:
            low, high = 0, 0xFFFF
        elif knob.low < 0:
            low, high = -0x80, 0x7F
        else:
            low, high = 0, 0xFF
        clamped = f"dp4_param_clamp(raw->{knob.field}, {low}, {high})"
        values = knob.array
        if knob.size == 2:
            out.append(
                f"  {values}[{knob.offset}] = (uint8_t)({clamped} >> 8u);\n"
                f"  {values}[{knob.offset + 1}] = (uint8_t){clamped};\n"
            )
        elif knob.low < 0:
            out.append(f"  {values}[{knob.offset}] = (uint8_t)(int8_t){clamped};\n")
        else:
            out.append(f"  {values}[{knob.offset}] = (uint8_t){clamped};\n")
    out.append("\n")
    if any(op.number == 0x1D for _, op in stages):
        out.append(
            "  /* The word the previous step staged: op $1d negates it, as the handler's\n"
            "   * $e5..$e7 carry it from step to step. */\n"
            "  uint32_t staged = 0;\n\n"
        )
    elif any(needs_staged(op) for _, op in stages):
        out.append(
            "  /* The word the previous step staged, which this record reads back through the\n"
            "   * handler's $e5..$e7. */\n"
            "  uint32_t staged = 0;\n\n"
        )

    transient = gen_effect_hostops.transient_fields(stages, names)
    if transient:
        out.append(
            "  /* A record that leaves a word it can write keeps it as the load left it, which\n"
            "   * is what the rest dump holds; every case that writes it stages it below. */\n"
        )
        for field, unit, gpr in transient:
            word = int(rests[unit]["gpr"][gpr]) & 0xFFFFFF
            out.append(f"  config->{field} = dp4_esp_sext24(0x{word:06x}u);\n")
        out.append("\n")
    if unsupported:
        for knob, op in unsupported:
            out.append(
                f"  /* TODO(gen_effect): {knob.name} runs op ${op.number:02x}, which has no\n"
                "   * dp4_param helper yet, so this setup refuses instead of staging words it\n"
                "   * cannot compute. */\n"
            )
        out.append("  (void)values;\n  return -1;\n}\n")
        return "".join(out)
    # A record whose words a later one stages again still runs: only the ROM's curve
    # bytes decide whether the two agree, and the last write wins regardless.
    body = []
    later = set()
    overwritten = {}
    for knob, op in reversed(stages):
        writes = record_writes(op, knob.unit)
        overwritten[(id(knob), op.number)] = bool(writes) and all(
            word in later for word in writes
        )
        later.update(writes)
    for index, (knob, op) in enumerate(stages):
        note = ""
        if overwritten[(id(knob), op.number)]:
            note = " A later record overwrites these."
        # Only the step right after this one can consume the carried word: op $1d
        # negates it and $3b3c takes it as its mode words' low byte.
        track = index + 1 < len(stages) and needs_staged(stages[index + 1][1])
        # The mix ops read the record one window step on whenever the op byte's bit 6 is
        # set (dp4_param_mix_record_step), which is the op's own step's low bit.
        mix_record = (
            "k_mix_record"
            if units == 1
            else f"k_mix_record[{knob.unit + (op.step & 1)}]"
        )
        body += emit_op(knob, op, names, track, note, mix_record)
    out += [line + "\n" for line in body]
    if variant is not None:
        out += [line + "\n" for line in variant.setup_lines(names)]
    out.append("\n  return 0;\n}\n")
    out += gen_effect_hostops.tempo_report_source(algorithm, name)
    return "".join(out)


def effect_text(
    args,
    knobs: list[Knob],
    words: list,
    names: dict,
    display: str,
    algorithm: int,
    preset: int,
    klass: int,
    units: int,
    algorithms: list[int] | None = None,
) -> str:
    name = args.name
    algorithms = algorithms or [algorithm]
    import gen_effect_hostops

    out = [
        "".join(
            line + "\n"
            for line in c_comment(
                f"{display} (algorithm {algorithm}) as the fixture framework describes it: the "
                "knob table the recorder and the checker share, the setup words the OS writes "
                "for a knob vector, and the native adapter. Generated by "
                "reverse_engineering/gen_effect.py; do not edit."
            )
        ),
        "#include <math.h>\n" if gen_effect_hostops.specs(algorithm) else "",
        '#include "dp4_effect.h"\n',
        f'#include "dp4_{name}.h"\n',
        f'#include "dp4_{name}_setup.h"\n\n',
        "static const dp4_knob k_knobs[] = {\n",
    ]
    for knob in knobs:
        out.append(
            f'    {{"{knob.name[:KNEE_NAME]}", {knob.low}, {knob.high}, {knob.default},'
            f" {knob.max_frames}u, {knob.offset}u, {knob.size}u}},\n"
        )
    out.append("};\n\n")
    per_unit = units > 1 and any(knob.unit for knob in knobs)
    if per_unit:
        out.append(
            "/* Which unit's 34-byte value array each knob's value lives in. */\n"
            "static const unsigned k_knob_unit[] = {\n"
        )
        for knob in knobs:
            out.append(f"    {knob.unit}u, /* {knob.name} */\n")
        out.append("};\n\n")
    out.append(
        "/* The setup words, in the order the config lists them: one entry per GPR. */\n"
        "static const dp4_word_ref k_words[] = {\n"
    )
    for unit, gpr in words:
        out.append(f"    {{{unit}u, 0x{gpr:02x}u}},\n")
    out.append("};\n\n")
    out.append(
        f"static void {name}_raw(const int32_t *values, dp4_{name}_setup_raw *raw) {{\n"
        f"  *raw = (dp4_{name}_setup_raw){{\n"
    )
    for index, knob in enumerate(knobs):
        out.append(f"      .{knob.field} = (int)values[{index}],\n")

    extra = gen_effect_hostops.specs(algorithm)
    if extra:
        # The fixture drives the OS, which has no such knob, so the host's own raw
        # values take the value that keeps the device the tempo source.
        for _, field, _, initial in extra:
            out.append(f"      .{field} = {initial},\n")
    out.append("  };\n}\n\n")
    out.append(
        f"static void {name}_words(const dp4_{name}_config *config, int32_t *words) {{\n"
    )
    for index, word in enumerate(words):
        out.append(f"  words[{index}] = config->{names[word]};\n")
    out.append("}\n\n")
    preset_text = "DP4_EFFECT_SELECT" if preset == DP4_EFFECT_SELECT else f"{preset}u"
    if preset == DP4_EFFECT_SELECT:
        klass = 0
        preset_note = "loaded through the OS's algorithm selector"
    else:
        preset_note = (
            f"factory preset {preset}, its {'1U' if units == 1 else f'{units}U'} class"
        )
    out += [
        line + "\n"
        for line in c_comment(
            f"Algorithm {algorithm}, {preset_note}, {units} ESP "
            f"unit{'' if units == 1 else 's'}, and the framework's own segment "
            "length (0: DP4_EFFECT_SEGMENT)."
        )
    ]
    if per_unit:
        out.append(
            f"DP4_EFFECT_DEFINE_UNITS({name}, {name}, k_knobs, k_knob_unit, {name}_raw,\n"
            f"                        {name}_words, DP4_{name.upper()}_WORDS, k_words, 0u,\n"
            f"                        {algorithm}u, {preset_text}, {klass}u, {units}u)\n"
        )
    else:
        out.append(
            f"DP4_EFFECT_DEFINE({name}, {name}, k_knobs, {name}_raw, {name}_words,\n"
            f"                  DP4_{name.upper()}_WORDS, k_words, 0u, {algorithm}u, "
            f"{preset_text}, {klass}u, {units}u)\n"
        )
    if units == 1 and gen_align.has(algorithm):
        out.append(gen_align.test_text(name, algorithm))
    return "".join(out)


def firmware_text(args, display: str, algorithm: int) -> str:
    name = args.name
    return "".join(
        [
            "".join(
                line + "\n"
                for line in c_comment(
                    f"{display} (algorithm {algorithm}): the generic firmware adapter drives "
                    f"the OS's own parameter code from tests/effect_{name}.c. Generated by "
                    "reverse_engineering/gen_effect.py; do not edit."
                )
            ),
            '#include "dp4_record.h"\n\n',
            f"DP4_FIRMWARE_GENERIC({name})\n",
        ]
    )


def commit_name(case) -> str | None:
    """The write-back the program's slot 0 applies: its own window's END slot."""
    program = getattr(case, "tail_program", None)
    return None if program is None else f"dp4_tail_slots_{program}_commit"


def pass_texts(
    args, display: str, algorithm: int, case, banner: str
) -> tuple[str, str]:
    """The lifted kernel's header and source, with the effect's own symbol names."""
    name = args.name
    case.uid = f"dp4_{name}"
    case.state = f"{case.uid}_pass_state"
    return effect_pass_texts(name, f"{display} (algorithm {algorithm})", [case], banner)


def effect_pass_texts(
    name: str, display: str, cases: list, banner: str
) -> tuple[str, str]:
    guard = f"DP4_{name.upper()}_PASS_H"
    states = dict.fromkeys(case.state for case in cases)
    header = "".join(
        [
            banner,
            "\n".join(
                c_comment(
                    f"{display}: one pass per distinct program. Zero the state before the "
                    "first pass. `delay` is the unit's 1<<16-word delay line. A program "
                    "whose last seven slots are a serial-I/O tail window stops at slot "
                    f"{TAIL_SLOT - 1} and leaves them to dp4_tail_slots.c; one that ends in "
                    "its own serial-I/O code runs all of its slots."
                )
            )
            + "\n",
            f"#ifndef {guard}\n#define {guard}\n\n",
            '#include "dp4_esp_state.h"\n\n',
            '#ifdef __cplusplus\nextern "C" {\n#endif\n\n',
            *(f"typedef dp4_esp_state {state};\n" for state in states),
            "\n",
            *(
                f"void {case.uid}_pass({case.state} *state, int16_t *delay);\n"
                for case in cases
            ),
            "\n#ifdef __cplusplus\n}\n#endif\n\n",
            f"#endif /* {guard} */\n",
        ]
    )
    # Each unrolled slot carries the pipeline registers the slot before it left, so a
    # seed from the state is legitimately overwritten later in the pass, a flag a slot
    # sets is read by that slot's own mid-instruction write-back, and the last slot's
    # flag write completes in the next pass: cppcheck is reading straight-line
    # pipeline code as scalar code.
    source = (
        "// cppcheck-suppress-file redundantInitialization\n"
        "// cppcheck-suppress-file redundantAssignment\n"
        "// cppcheck-suppress-file knownConditionTrueFalse\n"
        "// cppcheck-suppress-file unreadVariable\n"
        + banner
        + f'#include "dp4_{name}_pass.h"\n'
        + (
            '\n#include "dp4_tail_slots.h"\n'
            if any(case.fragment for case in cases)
            else ""
        )
        + '\n#include "dp4_esp_core.h"\n\n'
        + "\n".join(
            esp2c.Lifter(case).implementation(
                include_image=False,
                first_commit=not case.fragment,
                pending_commit=commit_name(case),
                trailing_commit=case.fragment,
            )
            for case in cases
        )
    )
    return header, source


# --- effects that span ESP units --------------------------------------------
#
# A group of N consecutive algorithm numbers is one effect when the OS loads them onto N
# units at once, which is what the 2U and 4U preset classes do. Every unit runs its own
# program, so the kernel is one pass per unit plus the board's serial links between them
# (reverse_engineering/EFFECTS.md, "Serial chain between units"): the converters drive
# every unit's SER0 pair, SER3 of a unit feeds its partner's SER2 pair one frame late,
# and the converters hear the SER1 and SER3 pairs of the last unit of each pair.


def band_prefixes(names: list[str]) -> tuple[list[str], list[str]]:
    """One prefix per unit, off the OS's own algorithm names, and the words they share:
    the Vocoder's four units read low, mid1, mid2 and high."""
    first = names[0].split()
    prefixes = []
    shared = 0
    while shared < len(first) and all(
        len(name.split()) > shared and name.split()[shared] == first[shared]
        for name in names
    ):
        shared += 1
    for index, name in enumerate(names):
        rest = "_".join(snake_case(word) for word in name.split()[shared:])
        prefixes.append(rest or f"band{index}")
    return prefixes, first[:shared]


def band_field(knob: Knob, prefixes: list[str], shared: list[str]) -> str:
    """`low_speech_gain`: the unit's own band name, then the knob's name without the words
    every algorithm of the group carries."""
    prefix = "_".join(snake_case(word) for word in shared)
    field = knob.field
    if prefix and field.startswith(prefix + "_"):
        field = field[len(prefix) + 1 :]
    return f"{prefixes[knob.unit]}_{field}"


def multi_pass_texts(
    args, display: str, algorithms: list[int], cases: list, banner: str
):
    return effect_pass_texts(
        args.name,
        f"{display} (algorithms {algorithms[0]}..{algorithms[-1]})",
        cases,
        banner,
    )


def multi_header_text(
    args,
    display: str,
    algorithms: list[int],
    words: list,
    names: dict,
    writers: dict,
    cases: list,
    unit_case: list[int],
    delays: list[bool],
) -> str:
    name = args.name
    upper = name.upper()
    units = len(algorithms)
    out = [
        "".join(
            line + "\n"
            for line in c_comment(
                f"{display} (algorithms {algorithms[0]}..{algorithms[-1]}): the words the OS stages "
                f"for the knobs of every ESP unit the effect occupies, and the state the kernel "
                f"keeps between frames. Its {units} units run one 86-slot pass per frame each at "
                "the device rate: every unit's SER0 pair is the input pair, SER3 of a unit feeds "
                "its partner's SER2 pair one frame late, and each pair's second unit's SER1 and "
                "SER3 pairs are what the host hears. Generated by "
                "reverse_engineering/gen_effect.py; do not edit."
            )
        ),
        f"#ifndef DP4_{upper}_H\n#define DP4_{upper}_H\n\n",
        "#include <stddef.h>\n#include <stdint.h>\n\n",
        '#include "dp4_base.h"\n',
        f'#include "dp4_{name}_pass.h"\n\n',
        (
            "/* Setup words, one per unit and GPR the OS writes for this effect, in first-write\n"
            " * order. */\n"
        ),
        f"#define DP4_{upper}_WORDS {len(words)}\n\n",
        "/* The ESP units the effect occupies. */\n",
        f"#define DP4_{upper}_UNITS {units}u\n\n",
        (
            "/* The delay line one unit addresses, 1<<16 words: what MEMSIZ $0000ff reaches and\n"
            " * what its RAM cycles read and write. */\n"
        ),
        f"#define DP4_{upper}_DELAY_WORDS (1u << 16)\n\n",
        "typedef struct {\n",
    ]
    for word in words:
        knobs = ", ".join(writers[word])
        out.append(
            f"  int32_t {names[word]}; /* unit {unit_letter(word[0]).upper()} GPR ${word[1]:02x}:"
            f" {knobs} */\n"
        )
    out.append(f"}} dp4_{name}_config;\n\n")
    out.append("typedef struct {\n")
    for unit in range(units):
        letter = unit_letter(unit)
        out.append(
            f"  {cases[unit_case[unit]].state} {unit_name(unit)}; /* unit {letter.upper()}'s own"
            " state between frames */\n"
        )
        if delays[unit]:
            out.append(
                f"  int16_t delay_{letter}[DP4_{upper}_DELAY_WORDS]; /* unit {letter.upper()}'s"
                " delay line */\n"
            )
    out.append(
        "  /* What each unit wrote to its SER3 pair on the frame before, which is what its\n"
        "   * partner reads. */\n"
        f"  int16_t link[DP4_{upper}_UNITS][2];\n"
    )
    out.append(f"}} dp4_{name}_state;\n\n")
    out += [line + "\n" for line in process_declarations(name)]
    out.append("\n")
    out.append(f"#endif /* DP4_{upper}_H */\n")
    return "".join(out)


def tail_program(case) -> int:
    """The program of the window a unit's loader installs, or None.

    The OS derives each unit's window from its pair's routing: 2 * mode for the pair's
    first unit and one more for its second. Two algorithms the loader installs a window
    of its own for (36 and 43 keep their stream's slots, 44 runs window 5 whatever the
    record says) have theirs from the record."""
    return getattr(case, "tail_program", None)


def multi_source_text(
    args,
    display: str,
    algorithms: list[int],
    words: list,
    names: dict,
    rests: list[dict],
    cases: list,
    unit_case: list[int],
    delays: list[bool],
) -> str:
    name = args.name
    units = len(algorithms)
    out = [
        f'#include "dp4_{name}.h"\n\n',
        "#include <string.h>\n\n",
        '#include "dp4_esp_math.h"\n',
        '#include "dp4_process.h"\n',
        f'#include "dp4_{name}_pass.h"\n',
    ]
    if any(tail_program(case) is not None for case in cases):
        out.append('#include "dp4_tail_slots.h"\n')
    out.append("\n")
    for unit in range(units):
        letter = unit_letter(unit)
        # GPR $7b is the pair amount, which no kernel stages: the presets that load one
        # leave it zero.
        owned = {gpr for owner, gpr in words if owner == unit} | {0x7B}
        out += [
            line + "\n"
            for line in c_comment(
                f"The rest state the OS leaves on unit {letter.upper()}, from "
                "reverse_engineering/harness/rest_dump.cpp: the words the loader left outside the "
                "config's own GPRs. No pass has run, so the pipeline, the accumulator and its "
                "overflow flag are at their reset values."
            )
        ]
        out.append(
            f"\nstatic const struct {{\n  uint8_t gpr;\n  int32_t word;\n"
            f"}} k_rest_gpr_{letter}[] = {{\n"
        )
        rows = [
            f"    {{0x{gpr:02x}u, 0x{int(word) & 0xFFFFFF:06x}}},\n"
            for gpr, word in enumerate(rests[unit]["gpr"])
            if word and gpr not in owned
        ]
        out += rows or ["    {0u, 0}, /* nothing outside the config's own words */\n"]
        out.append("};\n\n")
        runs = rests[unit].get("delay") or []
        if runs:
            out.append("/* The delay line's non-zero words at rest. */\n")
            out.append(
                "static const struct {\n  uint16_t address;\n  int16_t word;\n"
                f"}} k_rest_delay_{letter}[] = {{\n"
            )
            for address, run in runs:
                for index, word in enumerate(run):
                    out.append(f"    {{{address + index}u, {word}}},\n")
            out.append("};\n\n")
    out += [
        line + "\n"
        for line in c_comment(
            "One pass per unit per frame, in unit order. Every unit's HALT is latched on the same "
            "frame clock, so a unit's SER2 pair is its partner's SER3 pair from the previous pass. "
            "The programs never write the config's GPRs, so the config owns them."
        )
    ]
    out.append(
        f"static void dp4_{name}_chain(dp4_{name}_state *state,\n"
        f"                            const dp4_{name}_config *config) {{\n"
    )
    for unit in range(units):
        out.append(
            f"  {cases[unit_case[unit]].state} *{unit_name(unit)} = &state->{unit_name(unit)};\n"
        )
    out.append("\n")
    for unit in range(units):
        letter = unit_letter(unit)
        partner = unit ^ 1
        for word in words:
            if word[0] == unit:
                out.append(
                    f"  {unit_name(unit)}->gpr[0x{word[1]:02x}] = config->{names[word]};\n"
                )
        out.append(f"  {unit_name(unit)}->ser2l = state->link[{partner}][0];\n")
        out.append(f"  {unit_name(unit)}->ser2r = state->link[{partner}][1];\n")
        delay = f"state->delay_{letter}" if delays[unit] else "NULL"
        out.append(
            f"  {cases[unit_case[unit]].uid}_pass({unit_name(unit)}, {delay});\n"
        )
        program = tail_program(cases[unit_case[unit]])
        if program is not None:
            out.append(f"  dp4_tail_slots_{program}({unit_name(unit)}, {delay});\n")
        out.append("\n")
    for unit in range(units):
        out.append(f"  state->link[{unit}][0] = {unit_name(unit)}->ser3l;\n")
        out.append(f"  state->link[{unit}][1] = {unit_name(unit)}->ser3r;\n")
    out.append("}\n\n")
    heard = (
        [unit for unit in range(units) if ((unit + 1) % 2) == 0] if units > 1 else [0]
    )

    def sum_of(pair: int, channel: int) -> str:
        """The heard units' one serial pair channel, as the device sums them."""
        side = "lr"[channel]
        return " + ".join(
            f"(int32_t)state->{unit_name(unit)}.ser{pair}{side}" for unit in heard
        )

    out += [
        line + "\n"
        for line in c_comment(
            "What the converters hear: the SER1 and SER3 pairs of the last unit of each pair, "
            "which is the window of its own half of the pair, summed and saturated to Q15."
        )
    ]
    out.append(
        f"static int32_t dp4_{name}_clamp(int32_t sample) {{\n"
        "  return sample > 0x7fff ? 0x7fff : (sample < -0x8000 ? -0x8000 : sample);\n"
        "}\n\n"
    )
    out.append(
        f"static void dp4_{name}_frame(dp4_{name}_state *state,\n"
        f"                             const dp4_{name}_config *config,\n"
        "                             const int32_t in[DP4_CHANNELS],\n"
        "                             int32_t out[DP4_CHANNELS]) {\n"
    )
    for unit in range(units):
        out.append(
            f"  state->{unit_name(unit)}.ser0l = dp4_esp_sext16((uint32_t)in[0]);\n"
            f"  state->{unit_name(unit)}.ser0r = dp4_esp_sext16((uint32_t)in[1]);\n"
        )
    out.append(f"  dp4_{name}_chain(state, config);\n\n")
    for channel in (0, 1):
        out.append(
            f"  out[{channel}] = dp4_{name}_clamp({sum_of(1, channel)} + {sum_of(3, channel)});\n"
        )
    out.append("}\n\n")
    out.append(
        f"void dp4_{name}_state_init(dp4_{name}_state *state, const dp4_{name}_config *config) {{\n"
        "  memset(state, 0, sizeof *state);\n"
    )
    for unit in range(units):
        letter = unit_letter(unit)
        out += rest_state_lines(
            f"k_rest_gpr_{letter}",
            f"k_rest_delay_{letter}",
            f"state->{unit_name(unit)}",
            f"state->delay_{letter}",
            rests[unit],
            [word for word in words if word[0] == unit],
            names,
        )
    out.append("}\n\n")
    out.append(f"DP4_PROCESS_DEFINE({name}, dp4_{name}_frame)\n")
    return "".join(out)


VARIANT_OP = 0x2B


class MultiVariants:
    """The op $2b knob of every unit: the streams it loads write GPR constants only.

    The streams each unit loads are the same ones (the group's parameter lists share the
    record), so one table of constants serves every unit and the knob selects a row."""

    def __init__(
        self,
        knob,
        count: int,
        words: list[tuple[int, int]],
        variants: list[dict],
        unit_fields: dict[int, str],
    ):
        self.knob = knob
        self.count = count
        self.words = words  # (unit, GPR), unit then GPR ascending
        self.variants = variants  # one GPR -> word map per knob value
        self.unit_fields = unit_fields  # unit -> the field of that unit's knob

    def field(self, word: tuple[int, int]) -> str:
        """One stream word's config field: its unit's own knob name and the GPR."""
        return f"{self.unit_fields[word[0]]}_{word[1]:02x}"

    def summary(self) -> str:
        gprs = ", ".join(f"${gpr:02x}" for unit, gpr in self.words if unit == 0)
        units = len({unit for unit, _ in self.words})
        return (
            f"{self.knob.name} selects {self.count} ESP stream(s) that write {len(gprs.split())} "
            f"GPR(s) on each of {units} units ({gprs}) and leave every unit's program the same"
        )

    def writer_note(self) -> str:
        return f"{self.knob.name} variant stream"

    def setup_lines(self, names: dict) -> list[str]:
        gprs = [gpr for unit, gpr in self.words if unit == 0]
        lines = [
            "",
            "  /* The knob's op $2b has the OS load one of the effect's ESP streams into the unit",
            "   * that owns the record, and each stream writes these GPRs with the loader's own",
            "   * constants. Every unit of the group loads the same streams. */",
            f"  static const int32_t k_variant_words[{self.count}][{len(gprs)}] = {{",
            "      /* " + ", ".join(f"${gpr:02x}" for gpr in gprs) + " */",
        ]
        for variant in self.variants:
            values = ", ".join(f"0x{variant[gpr] & 0xFFFFFF:06x}" for gpr in gprs)
            lines.append(f"      {{{values}}},")
        lines.append("  };")
        # A stored value outside the knob's window picks the last stream: the table
        # holds one row per position the OS's own selector can reach.
        for unit in sorted({unit for unit, _ in self.words}):
            lines.append(
                f"  unsigned const variant_select_{unit} ="
                f" values[{unit}][{self.knob.offset}] < {self.count}u"
                f" ? values[{unit}][{self.knob.offset}] : {self.count - 1}u;"
            )
        for index, (unit, gpr) in enumerate(self.words):
            lines.append(
                f"  config->{self.field((unit, gpr))} = dp4_esp_sext24((uint32_t)"
                f"k_variant_words[variant_select_{unit}][{index % len(gprs)}]);"
            )
        return lines


def plan_multi_variants(
    args,
    algorithm: int,
    units: int,
    preset: int,
    klass: int,
    records: list[Knob],
    knobs: list[Knob],
    rest: dict,
):
    """The stream-swapping knob of a multi-unit effect, or None when it has none.

    Every unit's own record list carries the knob, and the group's lists share the record,
    so the streams are one list: each unit's stream writes the same GPR constants into
    that unit's window, and no stream touches an instruction or the delay memory."""
    selected = [
        knob for knob in records if [op.number for op in knob.ops] == [VARIANT_OP]
    ]
    if not selected:
        return None
    knob = selected[0]
    op = knob.ops[0]
    count = op.operands[0]
    if not count or len(op.operands) != 1 + 2 * count:
        raise SystemExit(
            f"gen_effect: {knob.name}'s op $2b carries {len(op.operands)} operand bytes for "
            f"{count} streams, {1 + 2 * count} expected"
        )
    for other in selected:
        if other.ops[0].operands != op.operands:
            raise SystemExit(
                f"gen_effect: {knob.name} and {other.name} load different streams; one effect "
                "cannot model that as one table"
            )
        if (other.low, other.high) != (knob.low, knob.high):
            raise SystemExit(
                f"gen_effect: {knob.name} and {other.name} have different windows"
            )
    if knob.low < 0 or knob.high + 1 != count:
        raise SystemExit(
            f"gen_effect: {knob.name} has the window {knob.low}..{knob.high} but its op $2b "
            f"lists {count} streams; a value that loads nothing keeps the previous stream, "
            "which a knob vector alone cannot decide"
        )

    staged_units = len({other.unit for other in selected})
    if staged_units != units:
        raise SystemExit(
            f"gen_effect: only {staged_units} of the effect's {units} units carry {knob.name}"
        )
    variant_rest = [
        rest
        if value == knob.default
        else load_rest(
            args, algorithm, knobs, preset, klass, {knob.offset: value}, units
        )
        for value in range(count)
    ]
    base = variant_rest[knob.default]
    per_unit = []
    for unit in range(units):
        base_unit = base["units"][unit]
        gprs = [
            gpr
            for gpr in range(len(base_unit["gpr"]))
            if any(
                dump["units"][unit]["gpr"][gpr] != base_unit["gpr"][gpr]
                for dump in variant_rest
            )
        ]
        per_unit.append(gprs)
    if not per_unit[0]:
        raise SystemExit(
            f"gen_effect: {knob.name} selects {count} streams that leave the units identical, so "
            "there is nothing for the config to hold"
        )
    if any(gprs != per_unit[0] for gprs in per_unit):
        raise SystemExit(
            f"gen_effect: {knob.name}'s streams write different GPRs on different units"
        )
    for dump in variant_rest:
        for unit in range(units):
            entry, base_unit = dump["units"][unit], base["units"][unit]
            for key in (
                "instructions",
                "delay",
                "special",
                "ser",
                "mac",
                "dil",
                "memsiz",
            ):
                if entry[key] != base_unit[key]:
                    raise SystemExit(
                        f"gen_effect: {knob.name} changes unit {unit_letter(unit)}'s {key}, which "
                        "this model holds once for every variant"
                    )
    words = [(unit, gpr) for unit in range(units) for gpr in per_unit[unit]]
    return MultiVariants(
        knob=knob,
        count=count,
        words=words,
        variants=[
            {
                gpr: dump["units"][unit]["gpr"][gpr]
                for unit in range(units)
                for gpr in per_unit[unit]
            }
            for dump in variant_rest
        ],
        unit_fields={other.unit: other.field for other in selected},
    )


def generate_multi(
    args, params: dict, os_rom: bytes, algorithm: int, units: int
) -> tuple[int, str]:
    """One multi-unit effect, end to end. Returns (exit status, one-line summary)."""
    import gen_effect_hostops

    group = [params["algorithms"][algorithm + index] for index in range(units)]
    # The OS names the Vocoder's units Low, Mid1, Mid2 and High; the effect is the words
    # they share.
    _, shared = band_prefixes([data["name"] for data in group])
    display = " ".join(shared) or group[0]["name"]
    args.algorithm = algorithm
    args.name = args.name or MODULE_NAMES[algorithm]
    for index in range(1, units):
        if group[index]["first_preset"] is not None:
            print(
                f"gen_effect: skipping algorithm {algorithm} ({display}): algorithm "
                f"{algorithm + index} ({group[index]['name']}) has a preset of its own, so it is "
                "not the next unit of one algorithm"
            )
            return 1, "refused: the next unit is another effect"
    blocked = refusal(algorithm, params, [], os_rom)
    if blocked is not None:
        print(f"gen_effect: skipping algorithm {algorithm} ({display}): {blocked}")
        return 1, f"refused: {blocked}"
    preset, klass, occupied = preset_numbers(group[0]["first_preset"])
    if occupied != units:
        raise SystemExit(
            f"gen_effect: {group[0]['first_preset']['name']} occupies {occupied} units, not {units}"
        )

    # A unit whose algorithm has no factory preset of its own takes its knobs' defaults
    # from the value array the multi-unit preset loads: one dump with nothing staged.
    unset = any(
        param["default"] is None and param["role"] == "knob"
        for data in group
        for param in data["parameters"]
    )
    defaulted: list[dict[int, int] | None] = [None] * units
    if unset:
        probe = load_rest(args, algorithm, [], preset, klass, units=units, cached=False)
        defaulted = [dict(enumerate(entry["values"])) for entry in probe["units"]]

    records: list[Knob] = []
    knobs: list[Knob] = []
    for unit, data in enumerate(group):
        unit_records, unit_table = build_knobs(data, unit, defaulted[unit])
        records += unit_records
        knobs += unit_table
    if not knobs:
        print(f"gen_effect: {display} has no knob that stages a word")
        return 1, "refused: no knob stages a word"
    staged_units = sorted({knob.unit for knob in knobs})
    prefixes, shared = band_prefixes([data["name"] for data in group])
    for knob in records:
        knob.array = f"values[{knob.unit}]"
        if len(staged_units) > 1:
            # Several units print the same knob names; the unit's own band name keeps the
            # raw struct's fields apart.
            knob.field = band_field(knob, prefixes, shared)
        # The firmware's longest delay is two memories in series, which takes more frames
        # to wrap than a single unit's.
        if knob.max_frames and algorithm in MULTI_DELAY_FRAMES:
            knob.max_frames = MULTI_DELAY_FRAMES[algorithm]

    gen_effect_hostops.prepare(records, os_rom)
    for knob in records:
        narrowed = gen_effect_hostops.narrow_window(knob)
        if narrowed is not None:
            print(
                f"gen_effect: {display}: {knob.name} stops at {narrowed}, the last mode whose "
                "words a knob vector decides"
            )
    missing = unsupported_ops(records)
    rest = load_rest(args, algorithm, knobs, preset, klass, units=units)
    for index, entry in enumerate(rest["units"]):
        if int(entry["algorithm"]) != algorithm + index:
            raise SystemExit(
                f"gen_effect: unit {index} holds algorithm {entry['algorithm']}, not "
                f"{algorithm + index}"
            )
    rests = list(rest["units"])
    cases: list = []
    images: list[list[str]] = []
    unit_case: list[int] = []
    for unit in range(units):
        instructions = rests[unit]["instructions"]
        if instructions in images:
            unit_case.append(images.index(instructions))
            continue
        letter = unit_letter(unit)
        name = args.name if not cases else f"{args.name}_{letter}"
        images.append(instructions)
        cases.append(
            loaded_case(
                args,
                algorithm + unit,
                rests[unit],
                name,
                f"the image the OS loads for algorithm {algorithm + unit}",
            )
        )
        unit_case.append(len(cases) - 1)
    tables = [
        analyse_pass(analysis_case(cases[unit_case[unit]])) for unit in range(units)
    ]
    for unit, (table, delay_note) in enumerate(tables):
        letter = unit_letter(unit).upper()
        written = [
            f"{pair}{side}"
            for pair in (0, 1, 2, 3)
            for side in ("L", "R")
            if table.get(f"SER{pair}{side}", ("-", "-"))[1] != "-"
        ]
        print(
            f"gen_effect: {display}: unit {letter}: {delay_note}; writes "
            + (", ".join(written) or "no serial pair")
        )
        # The converter drives SER0 and the frame drives SER2, so a program that wrote
        # either would fight the wiring. Its SER1 and SER3 pairs are its own: a unit that
        # carries a detection stream writes one of them and leaves the other at zero.
        for register in ("SER0L", "SER0R", "SER2L", "SER2R"):
            if table.get(register, ("-", "-"))[1] != "-":
                print(
                    f"gen_effect: {display}: unit {letter} writes {register}, which the frame "
                    "drives, so the serial wiring would be wrong"
                )
                return 1, f"failed: {register} wiring on unit {letter}"
    variant = plan_multi_variants(
        args, algorithm, units, preset, klass, records, knobs, rest
    )
    if variant is not None:
        print(f"gen_effect: {display}: {variant.summary()}")
    words = config_words(records, units) + (
        variant.words if variant is not None else []
    )
    staged = set(config_words(records, units))
    for word in variant.words if variant is not None else []:
        if word in staged:
            raise SystemExit(
                f"gen_effect: a variant stream writes unit {word[0]} GPR ${word[1]:02x}, which a "
                "knob record stages too; which write wins depends on the send order"
            )
    # A GPR the loaded program writes itself is the program's own state, not a word the
    # OS can stage: copying it in every frame would pin a counter the program owns.
    kept = []
    for word in words:
        written = tables[word[0]][0].get(f"r{word[1]:02x}", ("-", "-"))[1]
        if written == "-":
            kept.append(word)
            continue
        print(
            f"gen_effect: {display}: unit {unit_letter(word[0]).upper()} GPR ${word[1]:02x} is "
            f"written by the program itself at slots {written}, so the config leaves it to the "
            "program and its knob write is not reproduced"
        )
    words = kept
    names = field_names(
        algorithm,
        [word for word in words if word in staged],
        records,
        prefixes if len(staged_units) > 1 else None,
    )
    gen_effect_hostops.fix_names(algorithm, names, words)
    writers = word_writers(records)
    if variant is not None:
        for word in variant.words:
            if word in words:
                names[word] = variant.field(word)
                writers[word] = [variant.writer_note()]
    delays = [any(slot.access != esp2c.RAM_IO for slot in case.slots) for case in cases]
    delays = [delays[unit_case[unit]] for unit in range(units)]
    inline = [
        unit_letter(unit).upper()
        for unit in range(units)
        if tail_program(cases[unit_case[unit]]) is None
    ]
    if inline:
        print(
            f"gen_effect: {display}: unit(s) {', '.join(inline)} end in their own serial-I/O"
            " code, so their last slots stay inline and no tail window is installed"
        )
    delayed = [knob.name for knob in knobs if knob.max_frames]
    if delayed:
        print(f"gen_effect: {display}: long segments for {', '.join(delayed)}")

    banner = (
        "/* Generated by reverse_engineering/gen_effect.py through\n"
        " * reverse_engineering/esp2c.py. Do not edit: regenerate instead.\n"
        " *\n"
        " * The kernel's file-wide cppcheck suppressions cover the pipeline registers each\n"
        " * unrolled slot carries: a later slot legitimately overwrites a value an earlier\n"
        " * one left, which is the core's own model and not scalar code.\n"
        " */\n\n"
    )
    pass_header, pass_source = multi_pass_texts(
        args, display, [algorithm + unit for unit in range(units)], cases, banner
    )
    name = args.name
    root = Path(args.root)
    files = {
        root / "src" / f"dp4_{name}.h": multi_header_text(
            args,
            display,
            [algorithm + unit for unit in range(units)],
            words,
            names,
            writers,
            cases,
            unit_case,
            delays,
        ),
        root / "src" / f"dp4_{name}.c": multi_source_text(
            args,
            display,
            [algorithm + unit for unit in range(units)],
            words,
            names,
            rests,
            cases,
            unit_case,
            delays,
        ),
        root / "src" / f"dp4_{name}_setup.h": setup_header_text(
            args, knobs, display, algorithm
        ),
        root / "src" / f"dp4_{name}_setup.c": setup_source_text(
            args,
            knobs,
            records,
            names,
            rests[0],
            algorithm,
            display,
            missing,
            variant,
            units,
            [algorithm + unit for unit in range(units)],
            rests,
        ),
        root / "src" / f"dp4_{name}_pass.h": pass_header,
        root / "src" / f"dp4_{name}_pass.c": pass_source,
        root / "tests" / f"effect_{name}.c": effect_text(
            args,
            knobs,
            words,
            names,
            display,
            algorithm,
            preset,
            klass,
            units,
            [algorithm + unit for unit in range(units)],
        ),
        root / "tests" / f"firmware_{name}.c": firmware_text(args, display, algorithm),
    }
    for path, text in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    format_files(files)
    print(
        f"gen_effect: wrote {len(files)} files for {display} (algorithms {algorithm}.."
        f"{algorithm + units - 1}), {len(knobs)} knobs, {len(words)} words: X({name})"
    )
    if missing:
        for knob, op in missing:
            print(
                f"gen_effect: {display}, knob {knob.name}: op ${op.number:02x} has no dp4_param "
                "helper, so its setup refuses",
                file=sys.stderr,
            )
        return 1, "failed: an op has no helper"
    return 0, f"{len(knobs)} knobs, {len(words)} words, {len(delayed)} delay knob(s)"


def refusal(
    algorithm: int, params: dict, records: list[Knob], os_rom: bytes
) -> str | None:
    """Why this algorithm cannot be generated as one native effect, or None."""
    if algorithm in NOT_EFFECTS:
        return "it is not an effect: No Effect, an OS test program or a descriptor with no stream"
    if algorithm in MULTI_UNIT:
        return "it runs on more than one ESP unit, so it is not one lifted kernel"
    if algorithm not in MODULE_NAMES:
        return "it has no module name in this repository's table"
    for knob in records:
        for op in knob.ops:
            if op.number == 0x02:
                at = knob.record - 0x8000 + 8 + op.offset + 1
                target = be16(os_rom[at : at + 2])
                # gen_effect_hostops.py models the routines the records of the
                # ported algorithms name, and refuses any other target.
                import gen_effect_hostops

                if not gen_effect_hostops.handles(target):
                    return (
                        f"knob {knob.name!r} runs op $02, which jumps into bank-9 code at "
                        f"${target:04x}: a routine the interpreter hands the value pointer to, so "
                        "its words are not this generator's"
                    )
            # op $2b's streams are gen_effect_variants.py's: it refuses the knob whose
            # streams it cannot model.
    return None


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "algorithm", nargs="?", type=int, help="algorithm number, 0..61"
    )
    parser.add_argument(
        "--all",
        action="store_true",
        help="generate every algorithm in the module-name table and summarise",
    )
    parser.add_argument("--only", help="with --all: comma-separated algorithm numbers")
    parser.add_argument("--name", help="effect name: dp4_<name> (default: the table's)")
    parser.add_argument(
        "--firmware", default=str(DEFAULT_FIRMWARE), help="firmware directory"
    )
    parser.add_argument("--rest-dump", help="the dp4_rest_dump binary")
    parser.add_argument(
        "--dump", help="a captured rest dump instead of running the tool"
    )
    parser.add_argument(
        "--root", default=str(REPO_ROOT), help="where the files are written"
    )
    parser.add_argument("--unidasm", help="MAME unidasm, for the slot comments")
    parser.add_argument(
        "--jobs",
        type=int,
        default=1,
        help="with --all: how many algorithms to generate at once",
    )
    args = parser.parse_args(argv)
    if args.algorithm is None and not args.all:
        parser.error("give an algorithm number, or --all")
    return args


def generate(args, params: dict, os_rom: bytes, algorithm: int) -> tuple[int, str]:
    """One effect, end to end. Returns (exit status, one-line summary)."""
    data = params["algorithms"][algorithm]
    display = data["name"]
    args.algorithm = algorithm
    args.name = args.name or MODULE_NAMES[algorithm]
    # Imported here: the variant module reads this generator's knob and case helpers.
    import gen_effect_hostops
    import gen_effect_variants

    if data["first_preset"] is None:
        # No factory preset carries the algorithm, so nothing can recall it: the
        # recorder recalls a one-unit preset and then picks the algorithm through
        # the OS's own selector, which needs no preset at all.
        preset, klass, units = DP4_EFFECT_SELECT, 0, 1
        print(
            f"gen_effect: {display}: no factory preset carries it, so the recorder "
            "selects the algorithm through the OS's own selector"
        )
    else:
        preset, klass, units = preset_numbers(data["first_preset"])
    records, knobs = build_knobs(data)
    blocked = refusal(algorithm, params, records, os_rom)
    if blocked is not None:
        print(f"gen_effect: skipping algorithm {algorithm} ({display}): {blocked}")
        return 1, f"refused: {blocked}"
    if units != 1 and (algorithm + 1) in MULTI_UNIT:
        # The preset's class chains the algorithm's own units: one effect, one kernel.
        return generate_multi(args, params, os_rom, algorithm, units)
    if units != 1:
        # A preset whose class chains two different effects (Ducker & EQ): the algorithm is
        # one unit of it, and the recorder picks it with the OS's own selector.
        preset, klass, units = DP4_EFFECT_SELECT, 0, 1
        print(
            f"gen_effect: {display}: its preset chains another effect, so the recorder "
            "selects the algorithm through the OS's own selector"
        )
    if not knobs:
        print(f"gen_effect: {display} has no knob that stages a word")
        return 1, "refused: no knob stages a word"

    rest = load_rest(args, algorithm, knobs, preset, klass)
    if int(rest["algorithm"]) != algorithm:
        print(
            f"gen_effect: the rest dump is algorithm {rest['algorithm']}, not {algorithm}"
        )
        return 1, "failed: rest dump is another algorithm"
    variant = gen_effect_variants.plan(
        args, algorithm, records, knobs, rest, preset, klass
    )
    if variant is not None:
        print(f"gen_effect: {display}: {variant.summary()}")
    gen_effect_hostops.prepare(records, os_rom)
    knob_words = config_words(records)
    words = knob_words + (variant.words if variant is not None else [])
    names = field_names(algorithm, knob_words, records)
    gen_effect_hostops.fix_names(algorithm, names, words)
    writers = word_writers(records)
    if variant is not None:
        for word in variant.words:
            names[word] = variant.field(word)
            writers[word] = [variant.writer_note()]
    missing = unsupported_ops(records)
    case = variant.case if variant is not None else lifted_case(args, algorithm, rest)
    table, delay_note = analyse_pass(analysis_case(case))
    for gpr in (gpr for _, gpr in words):
        written = table.get(f"r{gpr:02x}", ("-", "-"))[1]
        if written != "-":
            print(
                f"gen_effect: {display}: the program writes GPR ${gpr:02x} at slots {written}, "
                "so the config must not own that word"
            )
            return 1, f"failed: GPR ${gpr:02x} is not a parameter word"
    for register, must_write in (
        ("SER3L", True),
        ("SER3R", True),
        ("SER0L", False),
        ("SER0R", False),
    ):
        written = table.get(register, ("-", "-"))[1] != "-"
        if written != must_write:
            print(
                f"gen_effect: {display}: the program "
                f"{'does not write' if must_write else 'writes'} {register}, so the frame's "
                "serial wiring would be wrong"
            )
            return 1, f"failed: {register} wiring"
    delay = any(slot.access != esp2c.RAM_IO for slot in case.slots)
    delayed = [knob.name for knob in knobs if knob.max_frames]
    print(f"gen_effect: {display} (algorithm {algorithm}): {delay_note}")
    if delayed:
        print(f"gen_effect: {display}: long segments for {', '.join(delayed)}")

    banner = (
        "/* Generated by reverse_engineering/gen_effect.py through\n"
        " * reverse_engineering/esp2c.py. Do not edit: regenerate instead.\n"
        " *\n"
        " * The kernel's file-wide cppcheck suppressions cover the pipeline registers each\n"
        " * unrolled slot carries: a later slot legitimately overwrites a value an earlier\n"
        " * one left, which is the core's own model and not scalar code.\n"
        " */\n\n"
    )
    pass_header, pass_source = (
        variant.pass_texts(args, display, algorithm, banner)
        if variant is not None
        else pass_texts(args, display, algorithm, case, banner)
    )

    name = args.name
    root = Path(args.root)
    files = {
        root / "src" / f"dp4_{name}.h": header_text(
            args, display, algorithm, words, names, writers, delay, variant
        ),
        root / "src" / f"dp4_{name}.c": source_text(
            args,
            words,
            names,
            rest,
            delay,
            rest.get("delay") or [],
            getattr(case, "tail_program", None),
            variant,
        ),
        root / "src" / f"dp4_{name}_setup.h": setup_header_text(
            args, knobs, display, algorithm
        ),
        root / "src" / f"dp4_{name}_setup.c": setup_source_text(
            args, knobs, records, names, rest, algorithm, display, missing, variant
        ),
        root / "src" / f"dp4_{name}_pass.h": pass_header,
        root / "src" / f"dp4_{name}_pass.c": pass_source,
        root / "tests" / f"effect_{name}.c": effect_text(
            args,
            knobs,
            words,
            names,
            display,
            algorithm,
            preset,
            klass,
            units,
        ),
        root / "tests" / f"firmware_{name}.c": firmware_text(args, display, algorithm),
    }
    for path, text in files.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    format_files(files)
    print(
        f"gen_effect: wrote {len(files)} files for {display} (algorithm {algorithm}), "
        f"{len(knobs)} knobs, {len(words)} words: X({name})"
    )
    if missing:
        for knob, op in missing:
            print(
                f"gen_effect: {display} (algorithm {algorithm}), knob {knob.name}: op "
                f"${op.number:02x} has no dp4_param helper, so its setup refuses",
                file=sys.stderr,
            )
        return 1, "failed: an op has no helper"
    return 0, f"{len(knobs)} knobs, {len(words)} words, {len(delayed)} delay knob(s)"


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    firmware = Path(args.firmware)
    params = json.loads((firmware / "algparams.json").read_text())
    os_rom = (firmware / params["firmware"]["os"]["file"]).read_bytes()
    if not args.all:
        status, _ = generate(args, params, os_rom, args.algorithm)
        return status

    wanted = sorted(MODULE_NAMES)
    if args.only:
        wanted = [int(part, 0) for part in args.only.split(",")]
    args.name = None
    failed = []
    # One copy per algorithm: generate() names the module it writes and the runs share
    # no other state.
    runs = [(copy.deepcopy(args), params, os_rom, item) for item in wanted]
    if args.jobs > 1:
        with multiprocessing.Pool(args.jobs) as pool:
            outcomes = pool.starmap(generate, runs)
    else:
        outcomes = [generate(*run) for run in runs]
    for algorithm, (status, summary) in zip(wanted, outcomes):
        print(
            f"gen_effect: {algorithm:2d} {MODULE_NAMES.get(algorithm, '?'):20s} {summary}"
        )
        if status != 0:
            failed.append(algorithm)
    print(
        f"gen_effect: {len(wanted) - len(failed)} of {len(wanted)} algorithms generated"
    )
    if failed:
        print(f"gen_effect: not generated: {failed}", file=sys.stderr)
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
