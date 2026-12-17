# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Export the Reverb 4000 factory presets as ReRack plugin chains."""

import argparse
import hashlib
import json
import re
import struct
from collections.abc import Iterator
from pathlib import Path

from build_workspace import preset_rows
from control_metadata import PANELS, labels
from extract_wiz import ALGORITHMS, ROM_BASE, ROOT, WIZ_PATH

DEVICE = "Reverb 4000"
FIRMWARE_VERSION = "Reverb 4000 v1.11"
CATALOG = ROOT.parent / "rerack-plugin" / "build" / "catalog.json"
OUTPUT = ROOT / "build" / "factory_presets.json"
RECORD_SIZE = 0x200
NAME_SIZE = 0x20
COMMENT_SIZE = 0x20
PARAMETER_OFFSET = 0x70
VALUES_OFFSET = 0x20
WORDS = 90
# The System Default record holds the rack switches every preset plays under.
SYSTEM_RECORD = 0x72524
KILL_DRY_WORD = 0x84
# DVR-2's legacy mode stores table indices in words 7..10 instead of its modern
# knob words (r4k_tables_dvr2_legacy_decay and its hi-decay sibling).
LEGACY_DECAY = (4, 6, 8, 10, 12, 15, 18, 20, 22, 25, 28, 30, 33, 36, 40, 45)
LEGACY_HI_DECAY = (25, 33, 50, 67)

# Every catalog knob's device word, in the value block at record+0x90. The H8
# load reads the block as signed 16-bit fields, and tests/r4k_check.c feeds the
# native replay from the same words.
KNOB_WORDS = {
    "ambiator": (
        ("size", 0),
        ("shade", 1),
        ("dry_level", 2),
        ("wet_level", 3),
        ("diffusion", 4),
        ("location", 5),
        ("material", 6),
        ("position", 7),
    ),
    "dvr2": (
        ("dry_level", 3),
        ("wet_level", 5),
        ("decay", 11),
        ("lo_decay", 12),
        ("hi_decay", 13),
        ("pre_delay", 14),
        ("mod_depth", 15),
        ("lo_res", 16),
        ("hi_cut", 31),
        ("q_scale", 32),
        ("input_trans", 33),
        ("trim_lo", 34),
    ),
    "nonlin2": (
        ("dry_level", 2),
        ("wet_level", 3),
        ("pre_delay", 4),
        ("attack", 5),
        ("hold", 6),
        ("release", 7),
        ("lo_cut", 8),
        ("hi_cut", 9),
        ("style", 10),
        ("diffuse", 11),
        ("twist_type", 12),
        ("twist_ratio", 13),
        ("width", 14),
    ),
    "reverb4": tuple(
        (name, index)
        for index, name in enumerate(
            (
                "decay",
                "pre_delay",
                "diffuse",
                "lo_color",
                "hi_color",
                "hi_factor",
                "tweak",
                "mod_type",
                "mod_rate",
                "mod_depth",
                "early_level",
                "reverb_level",
                "dry_level",
                "reverb_type",
            )
        )
    ),
    "vss3": (
        ("decay", 4),
        ("rev_delay", 5),
        ("lo_cut", 6),
        ("lo_damp", 7),
        ("hi_cut", 8),
        ("hi_soften", 9),
        ("lo_decay", 10),
        ("lo_mid_decay", 11),
        ("hi_mid_decay", 12),
        ("hi_decay", 13),
        ("lo_xover", 14),
        ("mid_xover", 15),
        ("hi_xover", 16),
        ("diffuse", 17),
        ("space_mod_type", 19),
        ("space_mod_depth", 20),
        ("space_mod_rate", 21),
        ("space_mod_width", 22),
        ("mod_type", 23),
        ("mod_rate", 24),
        ("mod_width", 25),
        ("hi_color", 26),
        ("early_level", 27),
        ("reverb_level", 28),
        ("early_balance", 29),
        ("balance", 30),
        ("early_type", 31),
        ("pre_delay", 32),
        ("reverb_type", 33),
        ("early_size", 36),
        ("early_position", 49),
        ("width", 50),
        ("dry_level", 51),
    ),
    "vss4": (
        ("decay", 0),
        ("df_size", 1),
        ("early_start", 2),
        ("pre_delay", 3),
        ("early_level", 4),
        ("df_level", 5),
        ("dry_level", 6),
        ("location", 9),
        ("position_a", 11),
        ("position_b", 12),
        ("early_stop", 13),
        ("diffuse", 14),
        ("mod_type", 15),
        ("mod_depth", 16),
        ("mod_rate", 17),
        ("early_lo_color", 18),
        ("early_hi_color", 19),
        ("early_reduction", 20),
        ("reverb_type", 21),
        ("lo_cut", 22),
        ("lo_damp", 23),
        ("hi_cut", 24),
        ("hi_soften", 25),
        ("lo_decay", 26),
        ("lo_mid_decay", 27),
        ("hi_mid_decay", 28),
        ("hi_decay", 29),
        ("lo_xover", 30),
        ("mid_xover", 31),
        ("hi_xover", 32),
        ("dry_pan", 33),
    ),
}

# VSS-4 TS holds two engines twenty words apart; words 16 and 17 carry nothing.
VSS4TS_ENGINE_WORDS = (
    "reverb_type",
    "build",
    "decay",
    "pre_delay",
    "diffuse",
    "lo_cut",
    "lo_damp",
    "hi_cut",
    "hi_soften",
    "lo_decay",
    "lo_mid_decay",
    "hi_mid_decay",
    "hi_decay",
    "lo_xover",
    "mid_xover",
    "hi_xover",
    None,
    None,
    "wet_level",
    "dry_level",
)
KNOB_WORDS["vss4ts"] = tuple(
    (f"engine[{engine}].{name}", 20 * engine + index)
    for engine in range(2)
    for index, name in enumerate(VSS4TS_ENGINE_WORDS)
    if name is not None
)
VSS4TS_LINK = 80
VSS4TS_NOTES = (
    "The record also carries two idle engine blocks at words 40..79 (Reverb Type 4 and 6); "
    "the H8 wet output ignores them, so the block holds words 0..39 and Link stays a global"
)

# Words the page table does not label and words it labels without a knob: DVR-2's
# word 0 selects modern or legacy mode, VSS-3's word 35 changed no setup word or
# audio when swept in v1.11, and VSS-4 TS's word 80 is the Link switch, which the
# catalog has no knob for and the export keeps as a preset global.
UNLABELLED = {"dvr2": {0}}
UNMAPPED = {"vss3": {35}, "vss4ts": {80}}

# The record's display text names the decay the preset plays.
DISPLAYED_DECAY = re.compile(r"Dec(?:ay)?: ([\d.]+) ?s")


# Decay is packed as hundredths of a second up to one second, then ten a second.
def unpack_decay(word: int) -> int:
    return word * 10 if word <= 100 else word * 100 - 9000


def decode(words: tuple[int, ...], effect: str) -> dict[str, int]:
    knobs = {field: words[index] for field, index in KNOB_WORDS[effect]}
    if effect == "dvr2":
        knobs["mode"] = int(words[0] != 0)
        if not knobs["mode"]:
            knobs["decay"] = LEGACY_DECAY[min(max(words[7], 0), 15)]
            knobs["lo_decay"] = 5 * (1 + min(max(words[8], 0), 3))
            knobs["hi_decay"] = LEGACY_HI_DECAY[min(max(words[9], 0), 3)]
            knobs["pre_delay"] = 20 * min(max(words[10], 0), 3)
    elif effect == "vss4":
        knobs["decay"] = unpack_decay(words[0])
        knobs["dry_pan"] = int(words[33] != 0)
    elif effect == "vss4ts":
        for engine in range(2):
            knobs[f"engine[{engine}].decay"] = unpack_decay(words[20 * engine + 2])
    return knobs


def knobs_of(catalog: dict, effect: str) -> dict[str, dict]:
    return {knob["field"]: knob for knob in catalog[effect]["knobs"]}


def confine(knobs: dict[str, int], specs: dict[str, dict]) -> dict[str, int]:
    device = {}
    for field, spec in specs.items():
        if not spec["min"] <= knobs[field] <= spec["max"]:
            device[field] = knobs[field]
            knobs[field] = min(max(knobs[field], spec["min"]), spec["max"])
    return device


def seconds(effect: str, knobs: dict[str, int]) -> float | None:
    if effect == "dvr2":
        return knobs["decay"] / 10
    if effect == "vss4":
        return knobs["decay"] / 1000
    if effect == "vss4ts":
        return knobs["engine[0].decay"] / 1000
    if effect in {"vss3", "reverb4"}:
        return unpack_decay(knobs["decay"]) / 1000
    return None


class Preset:
    def __init__(self, wiz: bytes, bank: str, number: int, parameters: int) -> None:
        self.bank = bank
        self.number = number
        record = wiz[
            parameters - PARAMETER_OFFSET : parameters - PARAMETER_OFFSET + RECORD_SIZE
        ]
        self.name = record[:NAME_SIZE].split(b"\0", 1)[0].decode("latin-1")
        self.comment = record[NAME_SIZE : NAME_SIZE + COMMENT_SIZE].decode("latin-1")
        self.effect = ALGORITHMS[
            int.from_bytes(record[PARAMETER_OFFSET : PARAMETER_OFFSET + 2], "big")
        ]
        self.words = struct.unpack_from(
            f">{WORDS}h", record, PARAMETER_OFFSET + VALUES_OFFSET
        )
        self.knobs = decode(self.words, self.effect)


def presets(wiz: bytes) -> Iterator[Preset]:
    for bank, number, _, _, offset in preset_rows(wiz):
        yield Preset(wiz, bank, number, int(offset, 16))


def chain(catalog: dict, preset: Preset, killed: bool) -> dict:
    specs = knobs_of(catalog, preset.effect)
    knobs = dict(preset.knobs)
    device = confine(knobs, specs)
    # The rack's Kill Dry switch mutes every effect's dry path, so a block that
    # reproduces the device needs its own dry level off too.
    if killed:
        for field in [field for field in specs if field.endswith("dry_level")]:
            if knobs[field] > -100:
                device[field] = knobs[field]
                knobs[field] = -100
    gaps = []
    dry = {
        field: value for field, value in device.items() if field.endswith("dry_level")
    }
    if dry:
        stored = ", ".join(f"{field} {value} dB" for field, value in dry.items())
        gaps.append(
            "Dry Level -100: the System Default record's Kill Dry word is on, so the H8 load "
            f"gets dry level -100 and the dry mixer words are 0x000000; the record stores {stored}"
        )
    clamped = {field: value for field, value in device.items() if field not in dry}
    if clamped:
        gaps.append(f"Clamped into the catalog window: {clamped}")
    return {
        "id": f"{preset.bank} {preset.number}",
        "bank": preset.bank,
        "name": preset.name,
        "blocks": [
            {
                "id": "A",
                "effect": f"r4k_{preset.effect}",
                "active": True,
                "knobs": knobs,
                "device_values": device,
            }
        ],
        "edges": [{"from": "in", "to": "A"}, {"from": "A", "to": "out"}],
        "globals": {"link": int(preset.words[VSS4TS_LINK] != 0)}
        if preset.effect == "vss4ts"
        else {},
        "grid_gaps": gaps,
        "preset_notes": list(gaps),
        "notes": [VSS4TS_NOTES] if preset.effect == "vss4ts" else [],
    }


def document(wiz: bytes, catalog: dict, wiz_path: Path) -> dict:
    kill_dry = SYSTEM_RECORD - ROM_BASE + KILL_DRY_WORD
    killed = int.from_bytes(wiz[kill_dry : kill_dry + 2], "big") != 0
    source = wiz_path.resolve().relative_to(ROOT).as_posix()
    return {
        "device": DEVICE,
        "bank_prefix": DEVICE,
        "titles": json.loads(
            Path(__file__).with_name("preset_titles.json").read_text()
        ),
        "firmware": FIRMWARE_VERSION,
        "source": {
            "firmware": [source],
            "sha256": {source: hashlib.sha256(wiz).hexdigest()},
            "extractor": "reverse_engineering/export_presets.py",
        },
        "presets": [chain(catalog, preset, killed) for preset in presets(wiz)],
        "skipped": [],
    }


def check(wiz: bytes, catalog: dict, exported: dict) -> list[str]:
    problems = []
    expected = {f"{bank} {number}" for bank, number, _, _, _ in preset_rows(wiz)}
    listed = {preset["id"] for preset in exported["presets"]}
    problems.extend(f"{name}: not exported" for name in sorted(expected - listed))
    problems.extend(
        f"{name}: exported but not in the firmware"
        for name in sorted(listed - expected)
    )
    # The catalog defaults are an effect's reference preset as the plugin's own
    # author decoded it, so they check the words, the windows and the units. The
    # only field the plugin narrows is the dry the rack's Kill Dry switch mutes.
    for panel in PANELS:
        reference = Preset(wiz, panel.effect, 0, panel.reference)
        if reference.effect != panel.effect:
            problems.append(
                f"{panel.effect}: reference preset holds {reference.effect}"
            )
        for field, spec in knobs_of(catalog, panel.effect).items():
            value = -100 if field.endswith("dry_level") else reference.knobs[field]
            if value != spec["default"]:
                problems.append(
                    f"{panel.effect} {field}: decoded {reference.knobs[field]}, "
                    f"catalog default {spec['default']}"
                )
    # The page table names every knob's word, so it checks the mapping itself:
    # each word the export reads must be a panel control, and each panel control
    # must be a knob.
    for panel in PANELS:
        named = labels(wiz, panel)
        mapped = {word for _, word in KNOB_WORDS[panel.effect]}
        for word in sorted(mapped - set(named) - UNLABELLED.get(panel.effect, set())):
            problems.append(f"{panel.effect} word {word}: no panel control")
        for word in sorted(set(named) - mapped - UNMAPPED.get(panel.effect, set())):
            problems.append(
                f"{panel.effect} word {word}: {named[word]} labelled but not a knob"
            )
    # The record's own display text names the decay it plays.
    for preset in presets(wiz):
        match = DISPLAYED_DECAY.search(preset.comment)
        played = seconds(preset.effect, preset.knobs)
        if match and played is not None and abs(float(match[1]) - played) > 1e-9:
            problems.append(
                f"{preset.bank} {preset.number} {preset.name}: display {match[1]} s, "
                f"words {played} s"
            )
    for preset in exported["presets"]:
        for block in preset["blocks"]:
            specs = knobs_of(catalog, block["effect"].removeprefix("r4k_"))
            if set(block["knobs"]) != set(specs):
                problems.append(f"{preset['id']}: knob set differs from the catalog")
            for field, value in block["knobs"].items():
                spec = specs.get(field)
                if spec is None or not spec["min"] <= value <= spec["max"]:
                    problems.append(
                        f"{preset['id']} {field}: {value} outside the catalog"
                    )
            for field in block["device_values"]:
                if field not in specs:
                    problems.append(
                        f"{preset['id']} {field}: device value without a knob"
                    )
    return problems


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--catalog", type=Path, default=CATALOG)
    parser.add_argument("--out", type=Path, default=OUTPUT)
    parser.add_argument("--check", action="store_true", help="verify the export")
    args = parser.parse_args()
    try:
        units = {
            unit["unit"]: unit
            for unit in json.loads(args.catalog.read_bytes())["units"]
        }
        catalog = {
            effect["key"].removeprefix("r4k_"): effect
            for effect in units[DEVICE]["effects"]
        }
        wiz = args.wiz.read_bytes()
        exported = document(wiz, catalog, args.wiz)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(json.dumps(exported, indent=1) + "\n", encoding="utf-8")
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    blocks = sum(len(preset["blocks"]) for preset in exported["presets"])
    skipped = len(exported["skipped"])
    print(
        f"{len(exported['presets'])} presets, {blocks} blocks, {skipped} skipped: {args.out}"
    )
    if not args.check:
        return
    problems = check(wiz, catalog, exported)
    for problem in problems:
        print(problem)
    if problems:
        parser.exit(1, f"{len(problems)} problems\n")
    print("checked against the catalog defaults and the records' displayed decay")


if __name__ == "__main__":
    main()
