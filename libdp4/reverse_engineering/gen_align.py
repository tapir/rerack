"""Which GPRs hold each effect's free-running modulation phases, and the C that places them.

gen_effect.py asks this module, per algorithm, for the dp4_<name>_align declaration, its
definition and the word tables the test adapter reads. Every entry here was read off the
loaded program's slots and checked word for word against the program's own frames, from
the rest state, over silence and noise (tests/test_align.c repeats the check against the
rule that places them).

A source is one of:

- Circles: pairs (x, y, k) running x += k*y, y -= k*x with 24-bit saturating adds and
  the multiplier's truncating product. `leapfrog` has y take the new x; `euler` the old
  x, which is what the program computes when the product shares a slot with the add.
- Rotor: an euler pair whose k is the product of a constant and the rotating speaker's
  motor speed, which glides toward the speed knob's word under the inertia knob.
- Ramps: (word, step) accumulators that wrap on 24 bits.
- Hold: a pair plus the sample-and-hold clock of the tremolo, panner, phaser, vibrato and
  EQ-Flanger programs (dp4_lfo.h).

The pair words, the held and smoothed words and the rotor's speed follow dp4_lfo.h's rule:
a deterministic placement on the pair's orbit, not the stepped pair itself. The ramps, the
hold clocks and the rotor's DIFF word are exact.

Every algorithm not listed has no source that moves on its own from the rest state: the
reverbs' and delays' other words either never leave the rest state under silence or only
follow the audio.
"""

from __future__ import annotations

from collections.abc import Callable
from dataclasses import dataclass

Ref = Callable[[int], str]

# DP4_ALIGN_* in tests/dp4_effect.h.
LEAPFROG, EULER, ROTOR = "DP4_ALIGN_LEAPFROG", "DP4_ALIGN_EULER", "DP4_ALIGN_ROTOR"

# The CMR byte the V-and-NOT skip test needs, which dp4_lfo_last_fire solves in closed form.
CMR_V_NOT = 0x24


def hex2(gpr: int) -> str:
    return f"0x{gpr:02x}"


@dataclass(frozen=True)
class Circles:
    kind: str
    pairs: tuple[tuple[int, int, int], ...]

    def pair_rows(self) -> list[tuple]:
        kind = LEAPFROG if self.kind == "leapfrog" else EULER
        return [(x, y, k, kind, 0, 0, 0, 0) for x, y, k in self.pairs]

    def exact_words(self) -> list[int]:
        return []

    def rule_words(self) -> list[int]:
        return []

    def lines(self, ref: Ref, esp: str, index: int, rest: dict) -> list[str]:
        name = f"{self.kind}{index}"
        out = [f"dp4_lfo_circle {name}[{len(self.pairs)}] = {{"]
        for x, y, k in self.pairs:
            out.append(f"    {{{ref(x)}, {ref(y)}, {ref(k)}}},")
        out.append("};")
        out.append(f"dp4_lfo_{self.kind}({name}, {len(self.pairs)}u, frames);")
        for position, (x, y, _) in enumerate(self.pairs):
            out.append(f"{esp}[{hex2(x)}] = {name}[{position}].x;")
            out.append(f"{esp}[{hex2(y)}] = {name}[{position}].y;")
        return out


@dataclass(frozen=True)
class Rotor:
    """The pair x, y with k and the motor speed word that k follows; `target` is the
    config word the motor speed glides toward after ASL8, `coefficients` the word the
    program keeps as DIFF of the inertia word and the inertia word, `scale` the word k is
    the product of with the speed."""

    x: int
    y: int
    k: int
    speed: int
    target: int
    coefficients: tuple[int, int]
    scale: int

    def pair_rows(self) -> list[tuple]:
        return [
            (
                self.x,
                self.y,
                self.k,
                ROTOR,
                self.speed,
                self.coefficients[1],
                self.target,
                self.scale,
            )
        ]

    def exact_words(self) -> list[int]:
        return [self.coefficients[0]]

    def rule_words(self) -> list[int]:
        return []

    def extra_words(self) -> list[int]:
        return [self.speed, self.k]

    def lines(self, ref: Ref, esp: str, index: int, rest: dict) -> list[str]:
        in_word, inertia = self.coefficients
        return [
            "dp4_lfo_rotor rotor = {",
            f"    .circle = {{{ref(self.x)}, {ref(self.y)}, {ref(self.k)}}},",
            f"    .speed = {ref(self.speed)},",
            f"    .target_in = dp4_lfo_diff({ref(inertia)}),",
            f"    .target = dp4_lfo_asl8({ref(self.target)}),",
            f"    .inertia = {ref(inertia)},",
            f"    .scale = {ref(self.scale)},",
            "};",
            "dp4_lfo_rotor_align(&rotor, frames);",
            f"{esp}[{hex2(self.x)}] = rotor.circle.x;",
            f"{esp}[{hex2(self.y)}] = rotor.circle.y;",
            f"{esp}[{hex2(self.speed)}] = rotor.speed;",
            f"{esp}[{hex2(self.k)}] = rotor.circle.k;",
            f"{esp}[{hex2(in_word)}] = frames > 0u ? rotor.target_in : {ref(in_word)};",
        ]


@dataclass(frozen=True)
class Ramps:
    words: tuple[tuple[int, int], ...]

    def pair_rows(self) -> list[tuple]:
        return []

    def exact_words(self) -> list[int]:
        return [gpr for gpr, _ in self.words]

    def rule_words(self) -> list[int]:
        return []

    def lines(self, ref: Ref, esp: str, index: int, rest: dict) -> list[str]:
        return [
            f"{esp}[{hex2(gpr)}] = dp4_lfo_ramp({ref(gpr)}, {ref(step)}, frames);"
            for gpr, step in self.words
        ]


@dataclass(frozen=True)
class Hold:
    """x, y, k; the clock's word and step; the held and smoothed words (two each for a
    pair that holds y as well, which is the vibrato's variant); the two smoothing
    coefficients; the word the OS moves to CMR before the clock's skip test. `follow` is
    (minuend, subtrahend, CMR word) of the CMP whose skip test routes x to the smoothed
    word directly. `cmr_state` sets the CMR a frame leaves behind, which the clock's first
    test of the next frame reads."""

    circle: tuple[int, int, int]
    clock: tuple[int, int]
    held: tuple[int, ...]
    smooth: tuple[int, ...]
    coefficients: tuple[int, int]
    cmr: int
    follow: tuple[int, int, int] | None = None
    cmr_state: bool = False
    leapfrog: bool = False

    def pair_rows(self) -> list[tuple]:
        x, y, k = self.circle
        return [(x, y, k, LEAPFROG if self.leapfrog else EULER, 0, 0, 0, 0)]

    def exact_words(self) -> list[int]:
        return [self.clock[0]]

    def rule_words(self) -> list[int]:
        return [*self.held, *self.smooth]

    def lines(self, ref: Ref, esp: str, index: int, rest: dict) -> list[str]:
        x, y, k = self.circle
        phase, step = self.clock
        both = len(self.held) == 2
        if (rest.get(self.cmr, 0) >> 16) & 0xFC != CMR_V_NOT:
            raise SystemExit(
                f"gen_align: CMR word ${self.cmr:02x} is not the V-and-NOT skip mask"
            )
        follow = (
            "false"
            if self.follow is None
            else f"dp4_lfo_runs_after_cmp({', '.join(ref(g) for g in self.follow)})"
        )
        first = f"0x{(rest.get('cmr', 0)):02x}u" if self.cmr_state else "cmr"
        out = [f"const uint8_t cmr = dp4_lfo_skip_mask({ref(self.cmr)});"]
        out += [
            "dp4_lfo_hold hold = {",
            f"    .circle = {{{ref(x)}, {ref(y)}, {ref(k)}}},",
            f"    .leapfrog = {str(self.leapfrog).lower()},",
            f"    .both = {str(both).lower()},",
            f"    .follow = {follow},",
            f"    .phase = {ref(phase)},",
            f"    .step = {ref(step)},",
            f"    .held = {ref(self.held[0])},",
            f"    .smooth = {ref(self.smooth[0])},",
        ]
        if both:
            out += [
                f"    .held_y = {ref(self.held[1])},",
                f"    .smooth_y = {ref(self.smooth[1])},",
            ]
        out += [
            f"    .smooth_in = {ref(self.coefficients[0])},",
            f"    .smooth_fb = {ref(self.coefficients[1])},",
            f"    .cmr_first = {first},",
            "    .cmr = cmr,",
            "};",
            "dp4_lfo_hold_align(&hold, frames);",
            f"{esp}[{hex2(x)}] = hold.circle.x;",
            f"{esp}[{hex2(y)}] = hold.circle.y;",
            f"{esp}[{hex2(phase)}] = hold.phase;",
            f"{esp}[{hex2(self.held[0])}] = hold.held;",
            f"{esp}[{hex2(self.smooth[0])}] = hold.smooth;",
        ]
        if both:
            out += [
                f"{esp}[{hex2(self.held[1])}] = hold.held_y;",
                f"{esp}[{hex2(self.smooth[1])}] = hold.smooth_y;",
            ]
        if self.cmr_state:
            out.append(f"state->esp.cmr = frames > 0u ? cmr : {first};")
        return out


# Algorithm number -> (what the header says it aligns, the sources).
ALIGN = {
    1: ("the reverb's LFO pair", (Circles("leapfrog", ((0x07, 0x10, 0x6A),)),)),
    2: ("the reverb's LFO pair", (Circles("leapfrog", ((0x0C, 0x0E, 0x6A),)),)),
    3: ("the reverb's LFO pair", (Circles("leapfrog", ((0x0C, 0x0E, 0x6A),)),)),
    16: (
        "the rotor's pair and its speed",
        (Rotor(0x04, 0x05, 0x42, 0x09, 0x6C, (0x07, 0xB1), 0x21),),
    ),
    21: (
        "the eight chorus pairs",
        (
            Circles(
                "leapfrog",
                (
                    (0x01, 0x02, 0x90),
                    (0x03, 0x04, 0x91),
                    (0x05, 0x06, 0x92),
                    (0x09, 0x0A, 0x94),
                    (0x0B, 0x0C, 0x95),
                    (0x0D, 0x16, 0x96),
                ),
            ),
            Circles("euler", ((0x07, 0x08, 0x93), (0x27, 0x28, 0x97))),
        ),
    ),
    22: ("the chorus LFO pair", (Circles("leapfrog", ((0x01, 0x02, 0x90),)),)),
    23: (
        "the flanger's three LFO pairs",
        (
            Circles(
                "leapfrog",
                ((0x0C, 0x0E, 0x04), (0x0F, 0x10, 0x05), (0x11, 0x12, 0x06)),
            ),
        ),
    ),
    24: (
        "the phaser LFO pair and its sample-and-hold clock",
        (
            Hold(
                (0x00, 0x01, 0x8E),
                (0x26, 0x99),
                (0x27,),
                (0x28,),
                (0x04, 0x05),
                0x09,
                None,
                True,
            ),
        ),
    ),
    25: ("the two pitch ramps", (Ramps(((0x02, 0x90), (0x04, 0x91))),)),
    38: (
        "the tremolo LFO pair and its sample-and-hold clock",
        (
            Hold(
                (0x01, 0x02, 0x90),
                (0x2A, 0x99),
                (0x29,),
                (0x28,),
                (0x0C, 0x0D),
                0x0B,
                (0x99, 0x0E, 0x0F),
            ),
        ),
    ),
    39: (
        "the vibrato LFO pair and its sample-and-hold clock",
        (
            Hold(
                (0x01, 0x02, 0x90),
                (0x2E, 0x98),
                (0x2B, 0x2A),
                (0x2C, 0x2D),
                (0x0D, 0x0E),
                0x0A,
                leapfrog=True,
            ),
        ),
    ),
    40: (
        "the panner LFO pair and its sample-and-hold clock",
        (
            Hold(
                (0x01, 0x02, 0x90),
                (0x21, 0x9A),
                (0x1F,),
                (0x20,),
                (0x07, 0x08),
                0x06,
            ),
        ),
    ),
    47: (
        "the flanger LFO pair and its sample-and-hold clock",
        (
            Hold(
                (0x01, 0x02, 0x90),
                (0x32, 0x98),
                (0x35,),
                (0x33,),
                (0x0A, 0x0B),
                0x09,
            ),
        ),
    ),
    53: ("the LFO pair", (Circles("leapfrog", ((0x01, 0x02, 0x90),)),)),
}


def has(algorithm: int) -> bool:
    return algorithm in ALIGN


def sources(algorithm: int):
    return ALIGN[algorithm][1]


def exact_words(algorithm: int) -> list[int]:
    return [gpr for source in sources(algorithm) for gpr in source.exact_words()]


def pair_rows(algorithm: int) -> list[tuple]:
    return [row for source in sources(algorithm) for row in source.pair_rows()]


def rule_words(algorithm: int) -> list[int]:
    return [gpr for source in sources(algorithm) for gpr in source.rule_words()]


def phase_words(algorithm: int) -> list[int]:
    """Every word the call moves."""
    words = list(exact_words(algorithm))
    for x, y, *_ in pair_rows(algorithm):
        words += [x, y]
    words += rule_words(algorithm)
    for source in sources(algorithm):
        if hasattr(source, "extra_words"):
            words += source.extra_words()
    return words


def declaration(name: str, algorithm: int) -> str:
    what, _ = ALIGN[algorithm]
    exact = exact_words(algorithm)
    placed = [w for w in phase_words(algorithm) if w not in exact]

    def words(gprs: list[int]) -> str:
        return " ".join(f"${gpr:02x}" for gpr in gprs)

    sentences = []
    if exact:
        sentences.append(f"Exact: {words(exact)}.")
    if placed:
        sentences.append(
            f"Placed by the deterministic rule of dp4_lfo.h, not stepped: {words(placed)}."
        )
    how = " ".join(sentences)
    return (
        f"/* Moves {what} to where `seconds` of device time from the rest state leave it,\n"
        " * with the config unchanged, and nothing else in the state. Runs in bounded time\n"
        f" * whatever the position. {how} A time that is negative or not finite aligns to 0,\n"
        " * and one past 4 hours to 4 hours. */\n"
        f"void dp4_{name}_align(dp4_{name}_state *state, const dp4_{name}_config *config,\n"
        "                      double seconds);"
    )


def definition(
    name: str,
    algorithm: int,
    config_words: dict[int, str],
    rest: dict,
) -> str:
    """The C of dp4_<name>_align. A GPR the config owns reads `config->field`; any other is
    the rest table's word, which is zero where the table has none. `rest` maps the rest
    table's GPRs to their words and 'cmr' to the CMR the rest state holds."""

    def ref(gpr: int) -> str:
        if gpr in config_words:
            return f"config->{config_words[gpr]}"
        return f"rest_word({hex2(gpr)}u)"

    body: list[str] = []
    for index, source in enumerate(sources(algorithm)):
        body += source.lines(ref, "esp->gpr", index, rest)
    uses_config = any("config->" in line for line in body)
    out = [
        (
            f"void dp4_{name}_align(dp4_{name}_state *state, const dp4_{name}_config *config,\n"
            "                      double seconds) {\n"
            f"  dp4_{name}_pass_state *esp = &state->esp;\n"
            "  const uint64_t frames = dp4_lfo_frames(seconds);\n\n"
        )
    ]
    if not uses_config:
        out.append("  (void)config;\n")
    for line in body:
        out.append(f"  {line}\n")
    out.append("}\n\n")
    return "".join(out)


REST_WORD = (
    "static int32_t rest_word(unsigned gpr) {\n"
    "  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {\n"
    "    if (k_rest_gpr[index].gpr == gpr) {\n"
    "      return k_rest_gpr[index].word;\n"
    "    }\n"
    "  }\n"
    "  return 0;\n"
    "}\n\n"
)


def owns_cmr(algorithm: int) -> bool:
    return any(
        isinstance(source, Hold) and source.cmr_state for source in sources(algorithm)
    )


def test_text(name: str, algorithm: int) -> str:
    def table(words: list[int]) -> str:
        return ", ".join(f"{hex2(gpr)}u" for gpr in words)

    out = [
        (
            "\n/* The words the effect's align call moves, and how the test reads them: the phase\n"
            " * accumulators it computes exactly, the LFO pairs it places on their orbit, and the\n"
            " * held and smoothed words it places with them. */\n"
        ),
        f"static const unsigned k_phase_words[] = {{{table(phase_words(algorithm))}}};\n",
    ]
    exact = exact_words(algorithm)
    rule = rule_words(algorithm)
    rows = pair_rows(algorithm)
    out.append(
        f"static const unsigned k_exact_words[] = {{{table(exact) if exact else '0u'}}};\n"
    )
    out.append(
        f"static const unsigned k_rule_words[] = {{{table(rule) if rule else '0u'}}};\n"
    )
    out.append("static const dp4_align_pair k_pairs[] = {\n")
    for x, y, k, kind, speed, inertia, target, scale in rows or [
        (0,) * 3 + ("0",) + (0,) * 4
    ]:
        out.append(
            f"    {{{hex2(x)}u, {hex2(y)}u, {hex2(k)}u, {kind}, {hex2(speed)}u, "
            f"{hex2(inertia)}u, {hex2(target)}u, {hex2(scale)}u}},\n"
        )
    out.append("};\n")
    out.append(
        f"DP4_EFFECT_ALIGN({name}, {name}, k_phase_words, k_exact_words, {len(exact)}u,\n"
        f"                 k_rule_words, {len(rule)}u, k_pairs, {len(rows)}u,\n"
        f"                 {int(owns_cmr(algorithm))})\n"
    )
    return "".join(out)
