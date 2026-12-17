"""The half of an effect whose knob programs tail-call bank 9 with op $02.

gen_effect.py calls this module at four points, all of them narrow:

  - `refusal()` asks `handles()` whether the routine an op $02 names is one this
    module models, so an unknown target is still refused;
  - `build_knobs()` asks `hidden()` whether the library exposes a knob at all;
  - `generate()` calls `prepare()` before it reads the knob programs' words: op
    $02's own program bytes are truncated by the record dump, so the target
    address is read off the OS ROM and the op's operands filled in;
  - `record_writes()`, `emit_op()`, `helper_headers()`, `specs()`, the two report
    builders and the two text builders ask what a step writes and what C the setup
    needs for it.

What op $02 does is in src/dp4_param_ops2.h and what each routine computes is in
src/dp4_param_ops4.h; this module maps the routines the records name onto those
helpers and onto the config words they stage.

Algorithms 11 (Tempo Delay) and 16 (Rotating Speaker) are the two one-unit
algorithms whose records run it, and 43 (3.3 sec DDL 2U) is the multi-unit one:
its two routines write both units' windows, so its words span units A and B. Tempo Delay's tempo knobs all reach the same computation, so its setup
reads the host's beat length -- a raw field the firmware has no knob for -- and the
Internal Clock Tempo knob is the fallback; the fourth record, Tempo Control, picks
between the device's own clocks, which a host supplies instead, so it is not
exposed. Rotating Speaker's Inertia knob is a motor level, its slow/fast knobs
park the selected speed in GPR $6c, and its Speed knob also loads five motor
words.
"""

from __future__ import annotations

import sys
from pathlib import Path

RE_ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(RE_ROOT))
import gen_effect

HOST_OP = 0x02

# The bank 9 routines op $02's operand can name, by the words each one stages.
MOTOR = "motor"
SPEED = "speed"
SPEED_STREAM = "speed_stream"
TEMPO = "tempo"
DELAY_TIME = "delay_time"
DELAY_MODE = "delay_mode"

# Target address -> (shape, the $fe offset the routine steps back by, so the first
# value byte it reads is `offset - steps`).
ROUTINES = {
    0x37E5: (MOTOR, 0),
    0x3833: (SPEED, 3),
    0x383D: (SPEED, 2),
    0x3847: (SPEED_STREAM, 1),
    0x3872: (TEMPO, 3),
    0x3879: (TEMPO, 2),
    0x387F: (TEMPO, 1),
    0x3884: (TEMPO, 0),
    0x3BF6: (DELAY_TIME, 0),
    0x3B3C: (DELAY_MODE, 0),
}

# The words the two 3.3 sec DDL 2U routines write, as (window step past the record's
# own unit, GPR), in the order the routine writes them: $3bf6 splits the knob between
# the two memories' address words, and $3b3c writes both units' mode words and, apart
# from Loop/Muted, the time words again.
TIME_WRITES = ((0, 0x1F), (1, 0x1F))
MODE_WRITES = (
    (0, 0x11),
    (1, 0x13),
    (0, 0x15),
    (0, 0x17),
    (0, 0x16),
    (0, 0x1F),
    (1, 0x1F),
)

# The window steps and GPRs $3b3c writes whichever mode it takes. The rest of MODE_WRITES
# ($1f, $16 and $17) one mode or another leaves alone, and a mode that leaves a word alone
# keeps whatever the send before it put there.
MODE_ALWAYS = ((0, 0x11), (1, 0x13), (0, 0x15))

# shortcut: the Delay Mode window stops at Loop/Record; Loop/Replay re-splits a count
# $3b3c reads back from GPR $39 of the unit's own running program, which a knob vector
# cannot carry. Upgrade if a host needs the Replay modes: they need the live GPR as input.
MODE_WINDOW_MAX = 2

# The value-array byte $3b3c takes the delay time from: the Delay Time knob's own
# 16-bit word, at the array's base, not next to the mode byte.
DELAY_TIME_BYTES = (1, 2)

# The GPR each shape stages, in the order the routine writes them. $3847 writes the
# speed byte first and then the five words of the stream at $382c (bank 9 $37fc for
# the slow speed, $3814 for the fast one), whose own order is this.
SPEED_GPR = 0x6C
SPEED_WORDS = (0x60, 0x62, 0x61, 0x6A, 0x69)
MOTOR_GPR = 0xB1
TEMPO_GPR = 0x1F

# Config field names this module supplies, by algorithm: the GPR's own number is all
# a stream word has, and Tempo Delay's staged word is the delay time whichever of
# its four tempo knobs wrote it last.
NAMES = {
    11: {(0, TEMPO_GPR): "delay_time"},
    16: {(0, gpr): f"motor_word_{gpr:02x}" for gpr in SPEED_WORDS},
}

# A raw value the host supplies in place of a knob: algorithm -> (type, name, the
# comment the setup header carries, what the fixture adapter passes for it). The
# fixture drives the OS, which has no such knob, so its raw value is the one that
# keeps the device itself the source; `(double)` keeps NAN, a float, from being a
# floating-point promotion.
EXTRA_RAW = {
    11: (
        (
            "double",
            "beat_ms",
            (
                "the host's beat length in milliseconds, used exactly; NAN, zero, negative "
                "or infinite keeps the Internal Clock Tempo knob's"
            ),
            "(double)NAN",
        ),
    ),
}

# The knobs the library does not expose, by the name the OS prints for them: the
# host is the tempo source, so the record that picks the device's own clock has no
# raw value. Its value byte stays 0, the Internal Clock, which is the path the
# recorder records and the fallback the host's NaN means.
HIDDEN = {11: ("Tempo Control=",)}


def handles(target: int) -> bool:
    """Whether this module models the routine an op $02 names."""
    return target in ROUTINES


def hidden(algorithm: int, name: str) -> bool:
    """Whether the library leaves this knob out."""
    return name in HIDDEN.get(algorithm, ())


def target_of(op) -> int:
    """The bank 9 address an op $02 jumps to, as `prepare` filled it in."""
    return gen_effect.be16(op.operands[0:2])


def prepare(records: list, os_rom: bytes) -> None:
    """Give every op $02 the two operand bytes it carries but the dump drops.

    firmware/algparams.py stops a record's program at op $02 because control does
    not return to the interpreter, so the address its two bytes hold is read off
    the OS ROM here, at the same place `refusal` looks at it.
    """
    for knob in records:
        for op in knob.ops:
            if op.number != HOST_OP:
                continue
            at = knob.record - 0x8000 + 8 + op.offset + 1
            op.operands = bytes(os_rom[at : at + 2])
            if not handles(target_of(op)):
                raise SystemExit(
                    f"gen_effect_hostops: {knob.name} runs op $02 at ${target_of(op):04x}, "
                    "which no dp4_param_ops4 helper models"
                )


def record_writes(op, unit: int = 0) -> list[tuple[int, int]]:
    """The (unit, GPR) pairs an op $02 writes, in the order the routine writes them."""
    base = unit + op.step
    shape, _ = ROUTINES[target_of(op)]
    if shape == MOTOR:
        return [(base, MOTOR_GPR)]
    if shape == SPEED:
        return [(base, SPEED_GPR)]
    if shape == SPEED_STREAM:
        return [(base, SPEED_GPR)] + [(base, gpr) for gpr in SPEED_WORDS]
    if shape == DELAY_TIME:
        return [(base + window, gpr) for window, gpr in TIME_WRITES]
    if shape == DELAY_MODE:
        return [(base + window, gpr) for window, gpr in MODE_WRITES]
    return [(base, TEMPO_GPR)]


def reads_staged(op) -> bool:
    """Whether the routine an op $02 names reads the interpreter's $e7."""
    return ROUTINES[target_of(op)][0] == DELAY_MODE


def narrow_window(knob) -> int | None:
    """The window the knob's own routine cannot be modelled across, or None.

    $3b3c's Loop/Replay position comes back off the unit's running program, so a knob
    vector alone cannot decide it: the window stops before it."""
    for op in knob.ops:
        if op.number != HOST_OP:
            continue
        if ROUTINES[target_of(op)][0] == DELAY_MODE and knob.high > MODE_WINDOW_MAX:
            knob.narrowed_from = knob.high
            knob.high = MODE_WINDOW_MAX
            return MODE_WINDOW_MAX
    return None


def absolute_byte(knob, offset: int) -> str:
    """A value byte at an offset the routine reads from the array's base, not from the
    record's own value pointer."""
    return f"{knob.array}[{offset}]"


def transient_fields(stages: list, names: dict) -> list[tuple[str, int, int]]:
    """The (config field, unit, GPR) words a routine writes only in some of its cases."""
    out = []
    for knob, op in stages:
        if op.number != HOST_OP:
            continue
        shape, _ = ROUTINES[target_of(op)]
        if shape == DELAY_MODE:
            for window, gpr in MODE_WRITES:
                name = names.get((knob.unit + window, gpr))
                if name is not None and (window, gpr) not in MODE_ALWAYS:
                    out.append((name, knob.unit + window, gpr))
        elif shape == SPEED_STREAM:
            # $3859 loads the stream only for selectors 0 and 1 and writes nothing
            # otherwise, so the five words keep what the load left.
            for gpr in SPEED_WORDS:
                name = names.get((knob.unit + op.step, gpr))
                if name is not None:
                    out.append((name, knob.unit + op.step, gpr))
    return out


def prologue(stages: list, names: dict, config_type: str) -> list[str]:
    """The static helper the steps need, before the setup function."""
    slots: dict[int, str] = {}
    for knob, op in stages:
        if op.number != HOST_OP:
            continue
        shape, _ = ROUTINES[target_of(op)]
        if shape != DELAY_MODE:
            continue
        for window, gpr in MODE_WRITES:
            # A word the config leaves out (the program owns it) gets no slot.
            name = names.get((knob.unit + window, gpr))
            if name is not None:
                slots.setdefault((window << 8) | gpr, name)
    if not slots:
        return []
    lines = [
        "/* The config field one entry of $3b3c's write list lands in: the window step past the",
        " * record's own unit, and the GPR it names. */",
        f"static int32_t *ddl_word_slot({config_type} *config, uint8_t window, uint8_t gpr) {{",
        "  switch (((unsigned)window << 8u) | (unsigned)gpr) {",
    ]
    for key, field in sorted(slots.items()):
        lines.append(f"  case 0x{key:03x}u:")
        lines.append(f"    return &config->{field};")
    lines += ["  default:", "    return NULL;", "  }", "}"]
    return lines


def helper_headers() -> list[str]:
    """The header the setup's op $02 calls live in."""
    return ["dp4_param_ops4.h"]


def specs(algorithm: int) -> list[tuple[str, str, str, str]]:
    """The raw values the host supplies for this algorithm, in the struct's order."""
    return list(EXTRA_RAW.get(algorithm, ()))


def fix_names(algorithm: int, names: dict, words: list) -> None:
    """Name the words this module stages, where a knob's own name would say less."""
    for word, name in NAMES.get(algorithm, {}).items():
        if word in names and word in words:
            names[word] = name


def emit_op(knob, op, names: dict) -> list[str]:
    """The C statements one op $02 step takes, writing the config fields it reaches."""
    target = target_of(op)
    shape, steps = ROUTINES[target]

    def byte(delta: int) -> str:
        return gen_effect.value_byte(knob, delta)

    def field(gpr: int) -> str:
        return f"config->{names[(0, gpr)]}"

    note = f"  /* {knob.name}: op $02 to ${target:04x}"
    if shape == MOTOR:
        return [
            note + f", the motor level into GPR ${MOTOR_GPR:02x}. */",
            "  {",
            f"    uint32_t const word = dp4_param_ops4_motor({byte(0)});",
            f"    {field(MOTOR_GPR)} = dp4_esp_sext24(word);",
            "  }",
        ]
    if shape == SPEED:
        return [
            note + f", the selected speed into GPR ${SPEED_GPR:02x}. */",
            "  {",
            (
                f"    uint32_t const word = dp4_param_ops4_speed("
                f"{byte(1 - steps)}, {byte(2 - steps)}, {byte(3 - steps)});"
            ),
            f"    {field(SPEED_GPR)} = dp4_esp_sext24(word);",
            "  }",
        ]
    if shape == SPEED_STREAM:
        lines = [
            note + f", the selected speed into GPR ${SPEED_GPR:02x} and the five",
            "   * words the stream at $37fc or $3814 loads into GPRs "
            + ", ".join(f"${gpr:02x}" for gpr in SPEED_WORDS)
            + ". */",
            "  {",
            "    dp4_param_ops4_write writes[5];",
            (
                f"    uint32_t const word = dp4_param_ops4_speed("
                f"{byte(1 - steps)}, {byte(2 - steps)}, {byte(3 - steps)});"
            ),
            f"    unsigned const count = dp4_param_ops4_speed_stream({byte(0)}, writes);",
            f"    {field(SPEED_GPR)} = dp4_esp_sext24(word);",
            "    if (count != 0u) {",
        ]
        for index, gpr in enumerate(SPEED_WORDS):
            lines.append(f"      {field(gpr)} = dp4_esp_sext24(writes[{index}].word);")
        lines.append("    }")
        lines.append("  }")
        return lines
    if shape == DELAY_TIME:
        return (
            [
                note + f", the milliseconds split between the two memories, into GPR"
                f" ${TIME_WRITES[0][1]:02x} of unit A and of unit B. */",
                "  {",
                "    dp4_param_ops4_ddl_pair const words =",
                f"        dp4_param_ops4_ddl_time((uint16_t)(({byte(0)} << 8u) | {byte(1)}));",
            ]
            + [
                f"    config->{names[(knob.unit + window, gpr)]} = dp4_esp_sext24(words.{half});"
                for (window, gpr), half in zip(TIME_WRITES, ("own", "next"))
            ]
            + [
                "  }",
            ]
        )
    if shape == DELAY_MODE:
        return [
            note + ", the two units' mode words and, apart from Loop/Muted, the delay",
            "   * time they run at. */",
            "  {",
            "    dp4_param_ops4_ddl_state state = {",
            f"        {byte(0)}, (uint16_t)(({absolute_byte(knob, DELAY_TIME_BYTES[0])} << 8u) |",
            f"                          {absolute_byte(knob, DELAY_TIME_BYTES[1])})}};",
            "    dp4_param_ops4_ddl_write writes[8];",
            "    unsigned const count =",
            "        dp4_param_ops4_ddl_mode(&state, (uint8_t)staged, 0u, writes);",
            "    for (unsigned index = 0; index < count; index++) {",
            "      int32_t *const slot =",
            "          ddl_word_slot(config, writes[index].window, writes[index].gpr);",
            "      if (slot != NULL) {",
            "        *slot = dp4_esp_sext24(writes[index].word);",
            "      }",
            "    }",
            "  }",
        ]
    return [
        note + f", the delay time into GPR ${TEMPO_GPR:02x}. */",
        "  {",
        (
            f"    uint32_t const word = dp4_param_ops4_tempo_host(raw->beat_ms, "
            f"{byte(-steps)}, {byte(1 - steps)}, (int8_t){byte(3 - steps)});"
        ),
        f"    {field(TEMPO_GPR)} = dp4_esp_sext24(word);",
        "  }",
    ]


# The report an algorithm with tempo knobs carries, keyed by algorithm: the quantity
# each entry of the setup header's documented order names.
TEMPO_REPORT = {11: ("the delay time in milliseconds",)}

# The tempo knobs that decide the delay length, and the config word the setup stages for
# them.
TEMPO_KNOBS = {11: ("tempo_delay_time", "tempo_delay_fine_tune", "delay_time")}


def tempo_report_header(algorithm: int, name: str) -> list[str]:
    """The report's declaration and count macro, for the setup header."""
    entries = TEMPO_REPORT.get(algorithm)
    if not entries:
        return []
    upper = name.upper()
    return [
        "".join(
            line + "\n"
            for line in gen_effect.c_comment(
                f"The entries dp4_{name}_tempo() writes, in the order it fills them: "
                + ", ".join(entries)
                + "."
            )
        ),
        f"#define DP4_{upper}_TEMPO_COUNT {len(entries)}u\n",
        "\n",
        "".join(
            line + "\n"
            for line in gen_effect.c_comment(
                "What the tempo knobs really run, computed from the words the setup above "
                "stages at the device rate, so it holds whether the beat came from the host "
                "or from the Internal Clock Tempo knob; `limited` is nonzero when a note "
                "asked for more than the effect reaches and the value is held at its end. "
                "Returns the entries written, or 0 for a NULL pointer or a context that "
                "carries no rate."
            )
        ),
        '#ifdef __cplusplus\nextern "C" {\n#endif\n',
        f"unsigned dp4_{name}_tempo(const dp4_context *context, const dp4_{name}_setup_raw *raw,\n",
        "                               dp4_tempo_result *out);\n",
        "#ifdef __cplusplus\n}\n#endif\n",
        "\n",
    ]


def tempo_report_source(algorithm: int, name: str) -> list[str]:
    """The report's definition, for the setup source."""
    if algorithm not in TEMPO_REPORT:
        return []
    note, fine, word = TEMPO_KNOBS[algorithm]
    upper = name.upper()
    return [
        "\n",
        f"unsigned dp4_{name}_tempo(const dp4_context *context, const dp4_{name}_setup_raw *raw,\n",
        "                               dp4_tempo_result *out) {\n",
        f"  dp4_{name}_config config;\n",
        "\n",
        f"  if ((out == NULL) || (dp4_{name}_setup_config(context, raw, &config) != 0)) {{\n",
        "    return 0u;\n",
        "  }\n",
        f"  out[0].value = dp4_param_ops4_tempo_ms((uint32_t)config.{word});\n",
        "  out[0].limited = dp4_param_ops4_tempo_limited(\n",
        f"      raw->beat_ms, (uint8_t)dp4_param_clamp(raw->{note}, 0, 255),\n",
        f"      (int8_t)dp4_param_clamp(raw->{fine}, -128, 127));\n",
        f"  return DP4_{upper}_TEMPO_COUNT;\n",
        "}\n",
    ]
