#!/usr/bin/env python3
"""Generate the variant half of an effect whose knob swaps ESP streams (op $2b).

    gen_effect_variants.py ALGORITHM [--name NAME] [--firmware DIR] [--rest-dump PATH]
                                     [--dump FILE] [--root DIR] [--unidasm PATH]

gen_effect.py calls plan() once per effect: it finds the knob whose program runs
op $2b, asks the OS for the unit's state at every value that knob can take
(reverse_engineering/harness/rest_dump.cpp), and groups the values by the
instruction image they load. Everything this module emits hangs off that plan:

  - the config's variant index and the setup word of every GPR any stream writes,
  - the setup's per-variant constants,
  - one lifted pass per distinct image, and the frame's dispatch to it.

Op $2b ($3787, bank 9) reads the knob's value byte and, while it is below the
program's count, clears $5020 and jumps into the OS loader at $C2CF with x on the
knob-th 16-bit stream address of the program. The loader then writes that
stream's GPR and instruction words into the running unit, which leaves the delay
memory, the other GPRs and the pipeline as they were. A knob value at or above
the count returns without a load, so a knob whose window could reach past the
count would keep the stream the send before applied; that state is not this
model's, so it refuses.

The recorder replays those writes between frames, so a knob change's stream is in
effect from the next frame: a config selects its variant's constants and pass,
and the state carries across the change.
"""

from __future__ import annotations

import argparse
import json
import sys
from dataclasses import dataclass
from pathlib import Path

RE_ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(RE_ROOT))
import gen_effect

VARIANT_OP = 0x2B

# The unit's state the model holds once, outside the config: a stream that moved
# any of these would need per-variant state, not per-variant constants.
SHARED_STATE = ("delay", "special", "ser", "mac", "dil", "memsiz")


@dataclass
class Variant:
    """One knob value: the GPR words the unit holds after its stream loaded."""

    value: int
    words: dict[int, int]  # GPR -> the 24-bit word


class Plan:
    """One effect's stream-swapping knob: its streams, their images and the C they need."""

    def __init__(self, name, knob, entries, variants, words, cases, image_of, case):
        self.name = name
        self.knob = knob
        self.entries = entries  # the stream addresses the program lists
        self.variants = variants
        self.words = words  # (unit, GPR) the config owns, ascending GPR
        self.cases = cases  # one esp2c.Case per distinct image, in knob-value order
        self.image_of = image_of  # knob value -> index into cases
        self.case = case  # the image the default variant loads

    @property
    def count(self) -> int:
        return len(self.variants)

    @property
    def images(self) -> int:
        return len(self.cases)

    def field(self, word: tuple[int, int]) -> str:
        """The config field of a stream-written word: the knob's name and the GPR."""
        return f"{self.knob.field}_{word[1]:02x}"

    def summary(self) -> str:
        addresses = ", ".join(f"${entry:04x}" for entry in self.entries)
        words = ", ".join(f"${gpr:02x}" for _, gpr in self.words)
        return (
            f"{self.knob.name} selects {self.count} ESP stream(s) ({addresses}); they write "
            f"{len(self.words)} GPR(s) ({words}) and leave {self.images} distinct program(s)"
        )

    # --- the C gen_effect.py writes from the plan -----------------------------

    def defines(self) -> str:
        return f"#define DP4_{self.name.upper()}_VARIANTS {self.count}u\n"

    def config_field(self) -> str:
        return (
            f"  int32_t variant; /* {self.knob.name}: which of its {self.count} ESP streams,"
            f" 0..{self.count - 1} */\n"
        )

    def writer_note(self) -> str:
        return f"{self.knob.name} variant stream"

    def setup_lines(self, names: dict) -> list[str]:
        """The per-variant stream constants, selected by the knob's own value byte."""
        value = f"values[{self.knob.offset}]"
        columns = ", ".join(f"${gpr:02x}" for _, gpr in self.words)
        lines = [
            "",
            "  /* The knob's op $2b has the OS load one of the effect's ESP streams, and each",
            "   * stream writes these GPRs with the loader's own constants. */",
            f"  static const int32_t k_variant_words[{self.count}][{len(self.words)}] = {{",
            f"      /* {columns} */",
        ]
        for variant in self.variants:
            values = ", ".join(
                f"0x{variant.words[gpr] & 0xFFFFFF:06x}" for _, gpr in self.words
            )
            lines.append(f"      {{{values}}},")
        lines.append("  };")
        lines.append(f"  config->variant = {value};")
        # A stored value outside the knob's window picks the last stream: the table
        # holds one row per position the OS's own selector can reach.
        selected = "variant_select"
        lines.append(
            f"  unsigned const {selected} = {value} < {self.count}u ? {value} : {self.count - 1}u;"
        )
        for index, word in enumerate(self.words):
            lines.append(
                f"  config->{names[word]} = dp4_esp_sext24((uint32_t)k_variant_words[{selected}][{index}]);"
            )
        return lines

    def frame_lines(self) -> list[str]:
        """The dispatch table the frame calls its variant's pass through: none while every
        position loads the same program."""
        if self.images == 1:
            return []
        calls = ", ".join(
            f"dp4_{self.name}_pass" if group == 0 else f"dp4_{self.name}_v{group}_pass"
            for group in self.image_of
        )
        return [
            (
                f"/* The streams leave {self.images} distinct program(s): the pass each of the\n"
                f" * {self.count} {self.knob.name} positions runs. */\n"
            ),
            (
                f"static void (*const k_variant_pass[DP4_{self.name.upper()}_VARIANTS])(\n"
                f"    dp4_{self.name}_pass_state *, int16_t *) = {{{calls}}};\n\n"
            ),
        ]

    def frame_call(self, delay: str) -> list[str]:
        """The frame's call into the pass its stream loaded."""
        if self.images == 1:
            return [f"  dp4_{self.name}_pass(esp, {delay});\n"]
        upper = self.name.upper()
        return [
            (
                f"  unsigned const variant = (unsigned)config->variant < DP4_{upper}_VARIANTS\n"
                "                                ? (unsigned)config->variant\n"
                "                                : 0u;\n"
            ),
            f"  k_variant_pass[variant](esp, {delay});\n",
        ]

    def pass_texts(
        self, args, display: str, algorithm: int, banner: str
    ) -> tuple[str, str]:
        """The lifted kernel's header and source: one pass per distinct image."""
        if self.images == 1:
            return gen_effect.pass_texts(
                args, display, algorithm, self.cases[0], banner
            )
        for case in self.cases:
            case.state = f"dp4_{self.name}_pass_state"
        return gen_effect.effect_pass_texts(
            self.name, f"{display} (algorithm {algorithm})", self.cases, banner
        )


def select(records: list) -> tuple[gen_effect.Knob, gen_effect.Op] | None:
    """The knob whose program runs op $2b, and that op."""
    for knob in records:
        for op in knob.ops:
            if op.number == VARIANT_OP:
                return knob, op
    return None


def case_of(args, algorithm: int, uid: str, dump: dict, note: str):
    """One dumped image as an esp2c case, checked against the canonical image."""
    case = gen_effect.loaded_case(args, algorithm, dump, uid, note)
    case.uid = uid
    return case


def plan(
    args,
    algorithm: int,
    records: list,
    knobs: list,
    rest: dict,
    preset: int,
    klass: int,
) -> Plan | None:
    """The variant mechanism of this effect, or None when no knob swaps a stream."""
    found = select(records)
    if found is None:
        return None
    knob, op = found
    if len(knob.ops) != 1:
        raise SystemExit(
            f"gen_effect_variants: {knob.name} runs op $2b and then more steps: the load never "
            "returns to the interpreter, so those steps cannot run"
        )
    count = op.operands[0]
    if not count or len(op.operands) != 1 + 2 * count:
        raise SystemExit(
            f"gen_effect_variants: {knob.name}'s op $2b carries {len(op.operands)} operand "
            f"bytes for {count} streams, {1 + 2 * count} expected"
        )
    entries = [
        gen_effect.be16(op.operands[1 + 2 * i : 3 + 2 * i]) for i in range(count)
    ]
    if knob.low < 0 or knob.high + 1 != count:
        raise SystemExit(
            f"gen_effect_variants: {knob.name} has the window {knob.low}..{knob.high} but its "
            f"op $2b lists {count} streams; a value that loads nothing keeps the previous "
            "stream, which a knob vector alone cannot decide"
        )

    dumps = [
        rest
        if value == knob.default
        else gen_effect.load_rest(
            args, algorithm, knobs, preset, klass, {knob.offset: value}
        )
        for value in range(count)
    ]
    base = dumps[knob.default]
    words = [
        (0, gpr)
        for gpr in range(len(base["gpr"]))
        if any(dump["gpr"][gpr] != base["gpr"][gpr] for dump in dumps)
    ]
    if not words:
        raise SystemExit(
            f"gen_effect_variants: {knob.name} selects {count} streams that leave the unit "
            "identical, so there is nothing for the config to hold"
        )
    staged = set(gen_effect.config_words(records))
    for word in words:
        if word in staged:
            raise SystemExit(
                f"gen_effect_variants: {knob.name}'s stream writes GPR ${word[1]:02x}, which a "
                "knob record stages too; which write wins depends on the send order"
            )
    for value, dump in enumerate(dumps):
        for key in SHARED_STATE:
            if dump[key] != base[key]:
                raise SystemExit(
                    f"gen_effect_variants: {knob.name} = {value} changes the state's {key}, "
                    "which this model holds once for every variant"
                )

    cases: list = []
    images: list[list[str]] = []
    image_of: list[int] = []
    for value, dump in enumerate(dumps):
        if dump["instructions"] not in images:
            images.append(dump["instructions"])
            uid = f"dp4_{args.name}" if not cases else f"dp4_{args.name}_v{len(cases)}"
            cases.append(
                case_of(
                    args,
                    algorithm,
                    uid,
                    dump,
                    f"the image the OS loads for algorithm {algorithm} with {knob.name} = {value}",
                )
            )
        image_of.append(images.index(dump["instructions"]))

    return Plan(
        name=args.name,
        knob=knob,
        entries=entries,
        variants=[
            Variant(value=value, words={gpr: dump["gpr"][gpr] for _, gpr in words})
            for value, dump in enumerate(dumps)
        ],
        words=words,
        cases=cases,
        image_of=image_of,
        case=cases[image_of[knob.default]],
    )


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("algorithm", type=int)
    parser.add_argument("--name")
    parser.add_argument("--firmware", default=str(gen_effect.DEFAULT_FIRMWARE))
    parser.add_argument("--rest-dump")
    parser.add_argument("--dump")
    parser.add_argument("--root", default=str(gen_effect.REPO_ROOT))
    parser.add_argument("--unidasm")
    args = parser.parse_args(argv)
    params = json.loads((Path(args.firmware) / "algparams.json").read_text())
    algorithm = args.algorithm
    args.name = args.name or gen_effect.MODULE_NAMES[algorithm]
    records, knobs = gen_effect.build_knobs(params["algorithms"][algorithm])
    preset, klass, _ = gen_effect.preset_numbers(
        params["algorithms"][algorithm]["first_preset"]
    )
    rest = gen_effect.load_rest(args, algorithm, knobs, preset, klass)
    found = plan(args, algorithm, records, knobs, rest, preset, klass)
    if found is None:
        print(f"gen_effect_variants: algorithm {algorithm} has no stream-swapping knob")
        return 0
    print(f"gen_effect_variants: {found.summary()}")
    for variant, group in zip(found.variants, found.image_of):
        words = ", ".join(
            f"${gpr:02x}={variant.words[gpr] & 0xFFFFFF:06x}" for _, gpr in found.words
        )
        print(f"  {found.knob.name} = {variant.value}: image {group}, {words}")
    for index, case in enumerate(found.cases):
        print(f"  image {index}: {len(case.words)} slots, sha256 {case.digest}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
