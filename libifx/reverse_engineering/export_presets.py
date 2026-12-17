#!/usr/bin/env python3
"""Export the Intellifex LTD's 80 factory presets as the plugin's effect blocks.

Decodes presets 81..160 from the 27C256 EPROM through the firmware's own tables
(the record's configuration byte, the per-configuration parameter list C:0D6A
walks, and the parameter windows). Each parameter reaches the plugin catalog
through the fixture knob tables in `tests/`, which pair a raw setup member with
the MCU parameter the recorder turns.

Every preset is then recalled in the two-CPU harness: the bytes the 80C32 holds
and sends, the analog direct latches, the bypass flag, the DSP's own flag word
and the panel's title must agree with the decode, or nothing is written.

Standard library only.
"""

import argparse
import json
import re
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

from build_workspace import CONFIG_NAMES, EPROM_SHA256, EPROM_SIZE, find_input

RE_ROOT = Path(__file__).resolve().parent
PROJECT_ROOT = RE_ROOT.parent
SRC = PROJECT_ROOT / "src"
TESTS = PROJECT_ROOT / "tests"
DEFAULT_CATALOG = PROJECT_ROOT.parent / "rerack-plugin" / "build" / "catalog.json"
DEFAULT_BRINGUP = PROJECT_ROOT / "build" / "tools" / "ifx_mcu_bringup"
DEFAULT_OUTPUT = PROJECT_ROOT / "build" / "factory_presets.json"

DEVICE = "Intellifex LTD"
FIRMWARE_VERSION = "Intellifex LTD v1.0"
EXTRACTOR = "reverse_engineering/export_presets.py"

FACTORY_FIRST = 81
FACTORY_LAST = 160
FACTORY_RECORDS = 0x2084
RECORD_BYTES = 55
PRESET_NAMES = 0x1C54
NAME_BYTES = 13
PARAMETER_COUNT = 108
PARAMETER_LISTS = 0x320F
PARAMETER_LIST_STRIDE = 64
PARAMETER_WINDOWS = 0x12C8
DIRECT_CURVE = 0x31CE
DIRECT_CURVE_WORDS = 59
CONFIGURATIONS = 6

# The parameter each configuration stages as the mixer's wet level (IFX_*_COEF_WET).
PARAM_WET = {0: 2, 1: 2, 2: 50, 3: 51, 4: 52, 5: 53}
PARAM_DIRECT_LEFT = 3
PARAM_DIRECT_RIGHT = 4
PARAM_DIRECT_HUSH = 5

# Configuration index to the plugin's effect: the image switch at C:0F2F and
# each image's parameter list name its sections.
EFFECTS = {
    0: "ifx_chorus_reverb",
    1: "ifx_pitch_reverb",
    2: "ifx_reverb",
    3: "ifx_delay",
    4: "ifx_chorus8",
    5: "ifx_pitch",
}

# The factory preset each configuration's catalog defaults come from.
CONFIGURATION_DEFAULTS = {0: 81, 1: 86, 2: 83, 3: 84, 4: 88, 5: 82}

NOTE_ANALOG = (
    "analog_direct 1 and output_level 100 are the modelled analog stages: the "
    "firmware stores no byte for either, so both keep the catalog defaults; the input "
    "pot and the converters are analog stages the library leaves to the host"
)

KNOB_ROW = re.compile(
    r'\{"([^"]+)",\s*(\d+),\s*(\d+),\s*(\d+),\s*[^,]+,\s*-?\d+,\s*\d+,\s*(\d+)\}'
)
RAW_ASSIGN = re.compile(r"\.(\w+) = \(int\)values\[(\d+)\]")
STRUCT_MEMBER = re.compile(r"^\s+int (\w+);", re.MULTILINE)
RECALL = re.compile(r"  recall (\d+): ok")
PAIR = re.compile(r"  frame \d+ -> \d+ index (\d+) value (\d+)")
DISPLAY = re.compile(r'  display "(.*)"')
STATE = re.compile(
    r"  state preset=(\d+) image=([0-9a-f]{2}) bypass=(\d) latch=([0-9a-f]{2}),"
    r"([0-9a-f]{2}) dsp=([0-9a-f]+)"
)
PARAMETER_ROW = re.compile(r"  ([0-9a-f]{2}):((?: +\d+)+)")


class Knob(NamedTuple):
    minimum: int
    maximum: int
    default: int
    param: int


class Preset(NamedTuple):
    number: int
    record: int
    byte: int
    config: int
    name: str
    values: dict[int, int]


class Recalled(NamedTuple):
    image: int
    bypass: int
    latch: tuple[int, int]
    dsp: int
    display: str
    values: dict[int, int]
    pairs: list[tuple[int, int]]


def relative(path: Path) -> str:
    try:
        return str(path.resolve().relative_to(PROJECT_ROOT))
    except ValueError:
        return str(path)


def read_eprom() -> tuple[Path, bytes]:
    path = find_input(EPROM_SHA256)
    if path is None:
        raise SystemExit(
            f"EPROM not found: put the {EPROM_SIZE}-byte image with SHA-256 "
            f"{EPROM_SHA256} in the project root or reverse_engineering/inputs "
            "(make inputs fetches it)"
        )
    data = path.read_bytes()
    return path, data


def parameter_list(eprom: bytes, config: int) -> list[int]:
    base = PARAMETER_LISTS + PARAMETER_LIST_STRIDE * config
    listed = []
    for byte in eprom[base : base + PARAMETER_LIST_STRIDE]:
        if byte == 0:
            break
        listed.append(byte)
    return listed


def fixture_knobs(key: str) -> dict[str, Knob]:
    """The raw setup member to the MCU parameter it comes from, as `tests/` has it."""
    stem = key.removeprefix("ifx_")
    path = TESTS / f"effect_{stem}.c"
    text = path.read_text()
    rows = [
        Knob(int(m.group(2)), int(m.group(3)), int(m.group(4)), int(m.group(5)))
        for m in KNOB_ROW.finditer(text)
    ]
    used = [(m.group(1), int(m.group(2))) for m in RAW_ASSIGN.finditer(text)]
    if len(used) != len(rows) or sorted(index for _, index in used) != list(
        range(len(rows))
    ):
        raise SystemExit(f"{path}: the knob table and the raw adapter disagree")
    return {field: rows[index] for field, index in used}


def setup_members(key: str) -> set[str]:
    stem = key.removeprefix("ifx_")
    path = SRC / f"ifx_{stem}_setup.h"
    text = path.read_text()
    body = text.split(f"}} ifx_{stem}_setup_raw;")[0].rsplit("typedef struct {", 1)[-1]
    return set(STRUCT_MEMBER.findall(body))


def catalog_effects(path: Path) -> dict[str, dict]:
    try:
        catalog = json.loads(path.read_text())
    except (OSError, ValueError) as error:
        raise SystemExit(f"{path}: {error} (CATALOG= names it)") from None
    for unit in catalog["units"]:
        if unit["unit"] == DEVICE:
            return {effect["key"]: effect for effect in unit["effects"]}
    raise SystemExit(f"{path}: no unit named {DEVICE}")


def check_configuration(
    config: int, knobs: dict[str, Knob], listed: list[int], effect: dict, windows: bytes
) -> list[str]:
    key = effect["key"]
    catalog = {knob["field"]: knob for knob in effect["knobs"]}
    modelled = sorted(set(catalog) - set(knobs))
    if modelled != ["analog_direct", "output_level"]:
        raise SystemExit(f"{key}: knobs without a firmware parameter: {modelled}")
    if sorted(knob.param for knob in knobs.values()) != sorted(listed):
        raise SystemExit(
            f"configuration {config}: the parameter list and {key} disagree"
        )
    if setup_members(key) != set(catalog):
        raise SystemExit(f"{key}: the setup struct and the catalog disagree")
    findings = []
    for field, knob in knobs.items():
        window = windows[knob.param]
        if (catalog[field]["min"], catalog[field]["max"]) != (0, window - 1):
            findings.append(
                f"{key}.{field}: the catalog holds {catalog[field]['min']}.."
                f"{catalog[field]['max']}, the window at 0x{PARAMETER_WINDOWS:04X} "
                f"parameter {knob.param} allows 0..{window - 1}"
            )
        if (knob.minimum, knob.maximum) != (
            catalog[field]["min"],
            catalog[field]["max"],
        ):
            findings.append(
                f"{key}.{field}: the fixture turns {knob.minimum}..{knob.maximum}, "
                f"the catalog {catalog[field]['min']}..{catalog[field]['max']}"
            )
    return findings


def decode_presets(
    eprom: bytes, lists: dict[int, list[int]]
) -> tuple[dict[int, Preset], list[dict]]:
    presets = {}
    skipped = []
    for number in range(FACTORY_FIRST, FACTORY_LAST + 1):
        record = FACTORY_RECORDS + RECORD_BYTES * (number - FACTORY_FIRST)
        raw = eprom[record : record + RECORD_BYTES]
        byte = raw[0]
        image = byte & 0x07
        if image > CONFIGURATIONS:
            skipped.append(
                {
                    "id": str(number),
                    "reason": f"record 0x{record:04X} byte 0 is 0x{byte:02X}, whose image "
                    f"{image} the firmware's switch rejects (NOT A CONFIG)",
                }
            )
            continue
        config = image if image < CONFIGURATIONS else 0
        listed = lists[config]
        trailing = sum(1 for byte in raw[1 + len(listed) :] if byte)
        if trailing:
            skipped.append(
                {
                    "id": str(number),
                    "reason": f"record 0x{record:04X} carries {trailing} byte(s) past "
                    f"configuration {config}'s {len(listed)} parameters",
                }
            )
            continue
        name_at = PRESET_NAMES + NAME_BYTES * (number - FACTORY_FIRST)
        name = eprom[name_at : name_at + NAME_BYTES].decode("ascii")
        # In list order, which is the order C:0D6A sends the pairs in.
        values = {param: raw[1 + position] for position, param in enumerate(listed)}
        presets[number] = Preset(number, record, byte, config, name, values)
    return presets, skipped


def check_defaults(
    presets: dict[int, Preset],
    effects: dict[str, dict],
    knobs: dict[int, dict[str, Knob]],
) -> list[str]:
    findings = []
    for config, number in CONFIGURATION_DEFAULTS.items():
        key = EFFECTS[config]
        catalog = {knob["field"]: knob for knob in effects[key]["knobs"]}
        preset = presets.get(number)
        if preset is None:
            findings.append(
                f"preset {number} is missing, so {key} has no factory check"
            )
            continue
        for field, knob in knobs[config].items():
            stored = preset.values[knob.param]
            for source, expected in (
                ("catalog", catalog[field]["default"]),
                ("fixture", knob.default),
            ):
                if stored != expected:
                    findings.append(
                        f"preset {number} {key}.{field} is {stored}, the "
                        f"{source} default {expected}"
                    )
    return findings


def recall(bringup: Path, presets: dict[int, Preset]) -> dict[int, Recalled]:
    if not bringup.is_file():
        raise SystemExit(f"{bringup} is missing: run make tools")
    command = [str(bringup)]
    for number in presets:
        command += ["clear", f"recall:{number}", "messages", "dump"]
    result = subprocess.run(
        command, cwd=PROJECT_ROOT, capture_output=True, text=True, check=False
    )
    if result.returncode != 0:
        raise SystemExit(f"{bringup} failed ({result.returncode}):\n{result.stderr}")
    entries: dict[int, dict] = {}
    current = None
    for line in result.stdout.splitlines():
        if (match := RECALL.fullmatch(line)) is not None:
            current = {
                "image": 0,
                "bypass": 0,
                "latch": (0, 0),
                "dsp": 0,
                "display": "",
                "values": {},
                "pairs": [],
            }
            entries[int(match.group(1))] = current
        elif current is None:
            continue
        elif (match := STATE.fullmatch(line)) is not None:
            current.update(
                image=int(match.group(2), 16),
                bypass=int(match.group(3)),
                latch=(int(match.group(4), 16), int(match.group(5), 16)),
                dsp=int(match.group(6), 16),
            )
        elif (match := DISPLAY.fullmatch(line)) is not None:
            current["display"] = match.group(1)
        elif (match := PAIR.fullmatch(line)) is not None:
            current["pairs"].append((int(match.group(1)), int(match.group(2))))
        elif (match := PARAMETER_ROW.fullmatch(line)) is not None:
            base = int(match.group(1), 16)
            for offset, value in enumerate(match.group(2).split()):
                current["values"][base + offset] = int(value)
    return {number: Recalled(**entry) for number, entry in entries.items()}


def verify(
    presets: dict[int, Preset], recalled: dict[int, Recalled], curve: bytes
) -> list[str]:
    findings = []
    for number, preset in presets.items():
        state = recalled.get(number)
        if state is None:
            findings.append(f"preset {number}: the harness did not recall it")
            continue
        if state.image not in (preset.byte, preset.byte | 0x80):
            findings.append(
                f"preset {number}: the MCU holds image 0x{state.image:02X}, "
                f"the record says 0x{preset.byte:02X}"
            )
        if state.bypass:
            findings.append(f"preset {number}: the recall set the panel's bypass flag")
        direct_hush = preset.values[PARAM_DIRECT_HUSH]
        latches = (
            (0, 0)
            if direct_hush
            else (
                curve[preset.values[PARAM_DIRECT_LEFT]],
                curve[preset.values[PARAM_DIRECT_RIGHT]],
            )
        )
        if state.latch != latches:
            findings.append(
                f"preset {number}: the direct latches are 0x{state.latch[0]:02X},"
                f"0x{state.latch[1]:02X}, the curve gives 0x{latches[0]:02X},0x{latches[1]:02X}"
            )
        if state.dsp & (1 << 5):
            findings.append(f"preset {number}: the DSP is left muted")
        if not state.dsp & (1 << 10):
            findings.append(f"preset {number}: the DSP is not running")
        if bool(state.dsp & (1 << 6)) != (direct_hush == 1):
            findings.append(
                f"preset {number}: DIRECT HUSH is {direct_hush}, the DSP's flag disagrees"
            )
        if state.pairs != list(preset.values.items()):
            sent = list(preset.values.items())
            first = next(
                (
                    i
                    for i, (a, b) in enumerate(zip(state.pairs, sent, strict=False))
                    if a != b
                ),
                min(len(state.pairs), len(sent)),
            )
            findings.append(
                f"preset {number}: parameter message {first} is "
                f"{state.pairs[first : first + 1]} where the record holds "
                f"{sent[first : first + 1]}"
            )
        for param, value in preset.values.items():
            if state.values.get(param) != value:
                findings.append(
                    f"preset {number}: parameter {param} is {state.values.get(param)}, "
                    f"the record holds {value}"
                )
        if state.display != f"{number:3d}{preset.name}":
            findings.append(
                f'preset {number}: the panel shows "{state.display}", the name table '
                f'"{number:3d}{preset.name}"'
            )
    return findings


def notes_for(preset: Preset, curve: bytes) -> list[str]:
    notes = [NOTE_ANALOG]
    image = preset.byte & 0x07
    note = (
        f"factory record 0x{preset.record:04X}: byte 0 0x{preset.byte:02X} is the factory "
        f"marker 0x08 and image {image}"
    )
    notes.append(
        note + (", which recall decodes as configuration 0" if image >= 6 else "")
    )
    silent = preset.values[PARAM_WET[preset.config]] == 0
    direct_hush = preset.values[PARAM_DIRECT_HUSH]
    if direct_hush:
        notes.append(
            "DIRECT HUSH POST: the dry runs through the DSP's Hush block at the direct "
            "level and both analog latches are 0"
        )
        if silent:
            notes.append(
                "the wet level is 0, which is -inf dB, so only the hush-gated direct path "
                "is audible and the block has to stay active"
            )
    else:
        left = curve[preset.values[PARAM_DIRECT_LEFT]]
        right = curve[preset.values[PARAM_DIRECT_RIGHT]]
        notes.append(
            f"DIRECT HUSH PRE: the DSP's own direct is off and the dry leaves through the "
            f"analog path at latches 0x{left:02X},0x{right:02X} (curve at "
            f"0x{DIRECT_CURVE:04X}, latch/256 per channel)"
        )
        if silent:
            notes.append(
                "the wet level is 0, which is -inf dB, so this is the sound the panel's "
                "BYPASS button makes: no flag is involved, the values alone leave the "
                "dry path at 0x80 per channel"
            )
    return notes


def build_preset(
    preset: Preset, effect: dict, knobs: dict[str, Knob], curve: bytes
) -> dict:
    gaps = []
    preset_notes = []
    values = {}
    device_values = {}
    for knob in effect["knobs"]:
        field = knob["field"]
        value = preset.values[knobs[field].param] if field in knobs else knob["default"]
        if not knob["min"] <= value <= knob["max"]:
            device_values[field] = value
            value = min(max(value, knob["min"]), knob["max"])
            gap = (
                f"{field} {device_values[field]} lies outside the catalog's "
                f"{knob['min']}..{knob['max']}: knobs holds the clip"
            )
            gaps.append(gap)
            preset_notes.append(gap)
        values[field] = value
    feed = {"from": "in", "to": "A"}
    settings = {}
    strip = {}
    if preset.number == 159:
        # The strip's dry path skips Hush. Its zero-time delay voice taps the
        # gated signal; compensate the center pan's equal-power attenuation.
        values.update(delay_level=58, level3=58, pan3=50)
        strip = {"strip": {"mix": 100, "output": 3.01}}
        preset_notes.append(
            "Hush uses the centered zero-time delay voice instead of the ungated strip dry path."
        )
    elif values["direct_left"] or values["direct_right"]:
        # The direct latches hear the same mono input as the wet engine.
        feed["pins"] = ["LL", "LR", "RL", "RR"]
        settings["master_input"] = -6.02
        preset_notes.append("Both direct and wet paths receive the mean of L and R.")
    return {
        "id": str(preset.number),
        "bank": CONFIG_NAMES[preset.config],
        "name": preset.name.strip(),
        "blocks": [
            {
                "id": "A",
                "effect": effect["key"],
                "active": True,
                "knobs": values,
                "device_values": device_values,
                **strip,
            }
        ],
        "edges": [feed, {"from": "A", "to": "out"}],
        "settings": settings,
        "globals": {},
        "grid_gaps": gaps,
        "preset_notes": preset_notes,
        "notes": notes_for(preset, curve),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--bringup", type=Path, default=DEFAULT_BRINGUP)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    args = parser.parse_args()

    eprom_path, eprom = read_eprom()
    windows = eprom[PARAMETER_WINDOWS : PARAMETER_WINDOWS + PARAMETER_COUNT]
    curve = eprom[DIRECT_CURVE : DIRECT_CURVE + DIRECT_CURVE_WORDS]
    effects = catalog_effects(args.catalog)

    findings = []
    knobs = {}
    lists = {}
    for config in range(CONFIGURATIONS):
        knobs[config] = fixture_knobs(EFFECTS[config])
        lists[config] = parameter_list(eprom, config)
        findings += check_configuration(
            config, knobs[config], lists[config], effects[EFFECTS[config]], windows
        )

    presets, skipped = decode_presets(eprom, lists)
    findings += check_defaults(presets, effects, knobs)
    recalled = recall(args.bringup, presets)
    findings += verify(presets, recalled, curve)

    if findings:
        for finding in findings:
            print(f"  {finding}", file=sys.stderr)
        raise SystemExit(f"{len(findings)} findings: nothing written")

    entries = [
        build_preset(
            preset, effects[EFFECTS[preset.config]], knobs[preset.config], curve
        )
        for preset in presets.values()
    ]
    document = {
        "device": DEVICE,
        "titles": json.loads(
            Path(__file__).with_name("preset_titles.json").read_text()
        ),
        "firmware": FIRMWARE_VERSION,
        "source": {
            "firmware": [relative(eprom_path)],
            "sha256": {relative(eprom_path): EPROM_SHA256},
            "extractor": EXTRACTOR,
        },
        "presets": entries,
        "skipped": skipped,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(document, indent=2) + "\n")

    firmware_knobs = sum(len(knobs[config]) for config in knobs)
    parameters = sum(len(preset.values) for preset in presets.values())
    print(f"presets: {len(entries)} decoded, {len(skipped)} skipped")
    print(
        f"windows: {firmware_knobs} firmware knobs over {CONFIGURATIONS} configurations, "
        "the EPROM's windows and the catalog agree"
    )
    print(
        f"defaults: presets {sorted(CONFIGURATION_DEFAULTS.values())} equal the catalog's "
        "defaults for all six effects"
    )
    print(
        f"recall: {len(recalled)} recalls, {parameters} bytes held and sent, "
        f"{len(recalled)} titles, latch pairs and flag words agree"
    )
    print(f"wrote: {relative(args.output)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
