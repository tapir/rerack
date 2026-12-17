#!/usr/bin/env python3
"""Convert both DP/4 ROM sets to ReRack stereo graphs.

Decode stored unit values independently of the harness. --verify checks all
records against firmware recall, not the sound of the stereo adaptations.
"""

import argparse
import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import NamedTuple

import algparams

RE_ROOT = Path(__file__).resolve().parent
LIB_ROOT = RE_ROOT.parent
FIRMWARE = RE_ROOT / "firmware"
TESTS = LIB_ROOT / "tests"
SOURCES = LIB_ROOT / "src"
DEFAULT_CATALOG = LIB_ROOT.parent / "rerack-plugin" / "build" / "catalog.json"
DEFAULT_OUTPUT = LIB_ROOT / "build" / "factory_presets.json"
DEFAULT_DUMP = LIB_ROOT / "build" / "harness" / "factory_preset_dump"

DEVICE = "DP/4"
FIRMWARE_VERSION = "DP/4 OS 1.15"
EXTRACTOR = "reverse_engineering/export_presets.py"

# OS $CCAF: a pointer per class to a {ram base, rom base, bank, rom bank, stride,
# length} entry, and $5081 as the recall adds it to the bank.
PRESET_CLASS_TABLE = 0xCCAF
PRESET_CLASS_ENTRY = 9
# $8DB2 adds the byte at $5081 to the class's bank field. That byte is zero on a
# cold start (reset clears $5041..$50EC, and only $8F78's save path raises it, to
# $0B, which would move every class into the alternate set).
PRESET_ROM_BANK_VARIABLE = 0x5081
ALTERNATE_BANK_STEP = 0x0B
PRESET_FIRST = 50
PRESET_COUNT = 50
UNIT_OFFSETS = (17, 51, 87, 121)
UNIT_COUNT = (1, 2, 4, 4)
ALTERNATE_OFFSET = ALTERNATE_BANK_STEP * 0x2000
VALUE_BYTES = 34
VALUE_ALGORITHM = 0
VALUE_VOLUME = 32
VALUE_MIX = 33
MODULATOR_BASE = 24

# Bank 9 $2903, $2983 and the two balance curves: the wet and dry words the OS's
# mixer stages from a unit's Volume and Mix.
MIX_BANK = 9
MIX_TAPER = 0x2903
MIX_LEVELS = 0x2983
# The curve the last mix op of each algorithm's program reads: $2883 for the two
# reverse reverbs (op $18 only), $2803 (op $17) for every other effect.
MIX_CURVE_DEFAULT = 0x2803
MIX_RECORD_CODE = 0x7F
KNOB_PATTERN = re.compile(
    r'\{"([^"]*)",\s*(-?\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+)u,\s*(\d+)u,\s*(\d+)u\}'
)
ADAPTER_PATTERN = re.compile(r"\.(\w+) = \(int\)values\[(\d+)\],")
DEFINE_PATTERN = re.compile(r"DP4_EFFECT_DEFINE(?:_UNITS)?\((.*?)\)\n", re.DOTALL)


class PresetClass(NamedTuple):
    name: str
    offset: int
    stride: int


class Preset(NamedTuple):
    number: int
    name: str
    tag: int
    record: bytes


class Knob(NamedTuple):
    field: str
    offset: int
    size: int
    unit: int


class Effect(NamedTuple):
    key: str
    name: str
    module: str
    algorithm: int
    units: int
    knobs: tuple


def hex_number(value):
    return f"0x{value:x}"


def read_value(values, offset, size):
    return (
        int.from_bytes(values[offset : offset + size], "big")
        if size == 2
        else values[offset]
    )


def read_preset_class(fw, index, alternate):
    pointer = fw.word(PRESET_CLASS_TABLE + 2 * index)
    raw = fw.os_bytes(pointer, PRESET_CLASS_ENTRY) if pointer is not None else None
    if raw is None:
        raise SystemExit(f"missing preset class {index}")
    name = ("Alternate " if alternate else "") + f"{index + 1}U"
    offset = raw[4] * 0x2000 + algparams.be16(raw, 2) - algparams.WINDOW_BASE
    if alternate:
        offset += ALTERNATE_OFFSET
    stride = raw[6]
    if (
        algparams.be16(raw, 7) != stride * PRESET_COUNT
        or stride != (51, 87, 158, 163)[index]
    ):
        raise SystemExit(f"{name}: invalid ROM preset layout")
    return PresetClass(name, offset, stride)


def read_catalog(path):
    if not path.is_file():
        raise SystemExit(
            f"{path} is missing: the export needs the plugin's effect catalog"
        )
    catalog = json.loads(path.read_text(encoding="utf-8"))
    unit = next((item for item in catalog["units"] if item.get("unit") == DEVICE), None)
    if unit is None:
        raise SystemExit(f"{path} has no {DEVICE} unit")
    return {effect["key"]: effect for effect in unit["effects"]}


def read_adapters():
    """Per effect module: field, value offset and width, from the test adapter."""
    adapters = {}
    for path in sorted(TESTS.glob("effect_*.c")):
        text = path.read_text(encoding="utf-8")
        table = re.search(
            r"static const dp4_knob k_knobs\[\] = \{(.*?)\n\};", text, re.DOTALL
        )
        define = DEFINE_PATTERN.search(text)
        if table is None or define is None:
            continue
        args = [
            item.strip() for item in re.sub(r"\s+", " ", define.group(1)).split(",")
        ]
        module = args[1]
        if module == "selftest":
            continue
        knobs = [
            (int(m.group(6)), int(m.group(7)))
            for m in KNOB_PATTERN.finditer(table.group(1))
        ]
        fields = [m.group(1) for m in ADAPTER_PATTERN.finditer(text)]
        if len(fields) != len(knobs):
            raise SystemExit(
                f"{path.name}: {len(fields)} raw fields for {len(knobs)} knobs"
            )
        unit_table = re.search(
            r"static const unsigned k_knob_unit\[\] = \{(.*?)\n\};", text, re.DOTALL
        )
        adapters[module] = {
            "units": int(args[-1].rstrip("u")),
            "knob_units": (
                [int(n) for n in re.findall(r"(\d+)u,", unit_table.group(1))]
                if unit_table
                else [0] * len(knobs)
            ),
            "fields": fields,
            "offsets": [knob[0] for knob in knobs],
            "sizes": [knob[1] for knob in knobs],
            "algorithm": int(args[-4].rstrip("u")),
        }
    return adapters


def build_effects(catalog, adapters):
    """One Effect per catalog entry, its knob offsets checked against the adapter."""
    effects = {}
    for key, entry in catalog.items():
        module = key.removeprefix("dp4_")
        adapter = adapters.get(module)
        if adapter is None:
            raise SystemExit(f"the catalog's {key} has no tests/effect_{module}.c")
        fields = tuple(knob["field"] for knob in entry["knobs"])
        if fields != tuple(adapter["fields"]):
            raise SystemExit(
                f"{key}: the catalog's fields differ from tests/effect_{module}.c"
            )
        knobs = tuple(
            Knob(field, offset, size, unit)
            for field, offset, size, unit in zip(
                fields,
                adapter["offsets"],
                adapter["sizes"],
                adapter["knob_units"],
                strict=True,
            )
        )
        effects[key] = Effect(
            key=key,
            name=entry["name"],
            module=module,
            algorithm=adapter["algorithm"],
            units=adapter["units"],
            knobs=knobs,
        )
    return effects


def read_mix_curves(directory=None):
    """Per effect, the curve its last mix op reads (op $17 -> $2803, $18 -> $2883).

    The generated setup files list the program's steps in order, so the last mix step
    of a file is the one whose words the unit keeps.
    """
    pattern = re.compile(r"dp4_param_mix_step\(dp4_param_tab_(280|288)3,")
    curves = {}
    for path in sorted((directory or SOURCES).glob("dp4_*_setup.c")):
        found = pattern.findall(path.read_text(encoding="utf-8"))
        if not found:
            continue
        module = path.stem.removeprefix("dp4_").removesuffix("_setup")
        curves[module] = int("0x" + found[-1] + "3", 16)
    return curves


def read_presets(fw, klass):
    """Every record of the class, in preset number order."""
    presets = []
    for index in range(PRESET_COUNT):
        start = klass.offset + index * klass.stride
        record = fw.ucode[start : start + klass.stride]
        if len(record) != klass.stride:
            raise SystemExit(f"class {klass.name} record {index} runs past the ROM")
        presets.append(
            Preset(
                number=PRESET_FIRST + index,
                name=record[1:17].decode("ascii").rstrip(),
                tag=record[0],
                record=record,
            )
        )
    return presets


class Decoder:
    """The firmware and plugin facts one preset's decode needs."""

    def __init__(self, fw, catalog, adapters):
        self.fw = fw
        self.effects = build_effects(catalog, adapters)
        self.by_algorithm = {
            effect.algorithm: effect for effect in self.effects.values()
        }
        self.catalog = catalog
        self.descriptors = algparams.read_descriptors(fw)
        self.names = algparams.read_names(fw)
        self.parameters = self.read_parameters()
        self.curves = read_mix_curves()

    def read_parameters(self):
        """Per algorithm: value offset -> the parameter record that stores there."""
        parameters = {}
        for descriptor in self.descriptors:
            pointers = algparams.read_record_pointers(self.fw, descriptor)
            ordered = sorted(pointers)
            extent = {
                address: (ordered[index + 1] if index + 1 < len(ordered) else 0x10000)
                for index, address in enumerate(ordered)
            }
            offsets = {}
            for entry, address in enumerate(pointers):
                decoded, _ = algparams.decode_record(
                    self.fw, address, min(extent[address], address + 64), entry == 0
                )
                if decoded is None or decoded["value_offset"] is None:
                    continue
                offsets.setdefault(decoded["value_offset"], decoded)
            parameters[descriptor.index] = offsets
        return parameters

    def knob_value(self, algorithm, values, knob):
        raw = read_value(values, knob.offset, knob.size)
        record = self.parameters.get(algorithm, {}).get(knob.offset)
        if (
            knob.size == 1
            and record is not None
            and record["window"]
            and record["window"]["signed"]
        ):
            raw = algparams.signed_byte(raw)
        return raw

    def modulation(self, algorithm, values):
        """A unit's two modulator assignments, as the value array stores them."""
        params = self.parameters.get(algorithm, {})
        assignments = []
        for index in range(2):
            base = MODULATOR_BASE + 4 * index
            assignment = {
                "modulator": index + 1,
                "source": values[base],
                "destination": values[base + 1],
                "range_min_percent": values[base + 2],
                "range_max_percent": values[base + 3],
            }
            window = (params.get(base) or {}).get("window")
            if window and window.get("value_text"):
                choices = window["value_text"]["entries"]
                if assignment["source"] < len(choices):
                    assignment["source_name"] = choices[assignment["source"]]
            assignment["destination_name"] = self.parameter_name(
                algorithm, values[base + 1]
            )
            assignments.append(assignment)
        return assignments

    def parameter_name(self, algorithm, entry):
        pointers = algparams.read_record_pointers(self.fw, self.descriptors[algorithm])
        if entry >= len(pointers):
            return None
        ordered = sorted(pointers)
        address = pointers[entry]
        following = [item for item in ordered if item > address]
        extent = following[0] if following else 0x10000
        decoded, _ = algparams.decode_record(
            self.fw, address, min(extent, address + 64), entry == 0
        )
        return None if decoded is None else decoded["display_name"]

    def mixer(self, preset):
        """The wet and dry words the OS's mixer stages for the preset's unit.

        `$17`/`$18` build them from the unit's Volume and Mix: the taper at $2903 of
        each, one of the curves at $2803/$2883 and the level table at $2983. The last
        mix op of the algorithm's program decides which curve, and the record's code
        byte reads $7f (the library's k_mix_record).
        """
        values = unit_values(preset)
        effect = self.by_algorithm.get(values[VALUE_ALGORITHM])
        curve = self.curves.get(effect.module if effect else "", MIX_CURVE_DEFAULT)
        return mix_words(self.fw, curve, values[VALUE_VOLUME], values[VALUE_MIX])


def unit_values(preset, unit=0):
    offset = UNIT_OFFSETS[unit]
    return preset.record[offset : offset + VALUE_BYTES]


def mix_subtract(base, addend):
    """The handlers' 8-bit add: the sum's low byte is kept only when the add carried."""
    total = base + addend
    return total & 0xFF if total > 0xFF else 0


def mix_words(fw, curve_address, volume, mix):
    """The wet and dry words one mix step stages, from the ROM's own tables."""
    taper = fw.bank_bytes(MIX_BANK, MIX_TAPER, 256)
    levels = fw.bank_bytes(MIX_BANK, MIX_LEVELS, 512)
    curve = fw.bank_bytes(MIX_BANK, curve_address, 128)
    if taper is None or levels is None or curve is None:
        raise SystemExit(
            f"bank {MIX_BANK} {hex_number(MIX_TAPER)} is outside the ucode ROM"
        )
    base = mix_subtract(taper[volume], taper[MIX_RECORD_CODE])
    first = mix_subtract(base, curve[mix])
    second = mix_subtract(base, curve[(0x7F - mix) & 0xFF])
    return (
        algparams.be16(levels, 2 * first) << 8,
        algparams.be16(levels, 2 * second) << 8,
    )


def modulation_gaps(assignments, letter):
    """The modulator assignments that move a parameter, which no plugin knob applies.

    A source of Off (0) does nothing, so it is not a gap; the others rest at the
    controller's own value, which is why the preset sounds as its knobs say until a
    controller moves.
    """
    live = [item for item in assignments if item["source"] != 0]
    if not live:
        return []
    parts = []
    for assignment in live:
        parts.append(
            f"Mod{assignment['modulator']} "
            f"{assignment.get('source_name', assignment['source'])}"
            f" to {assignment.get('destination_name', assignment['destination'])}"
            f" {assignment['range_min_percent']}..{assignment['range_max_percent']} %"
        )
    return [
        f"grid_no_modulators: unit {letter}'s "
        + ", ".join(parts)
        + "; at rest the controller sits at its own value and the knobs play as stored"
    ]


CONFIG_GAP = (
    "source_config: a 1U record carries no config type, so the OS plays it with the"
    " config in force, which a cold start leaves at 1 Source with its AB/CD byte clear:"
    " that feeds the CD pair from the AB pair and mutes output jacks 1/2. The export"
    " pins the parallel 1 Source config, where the unit hears input jacks 1/2 and its"
    " own window reaches jacks 1/2"
)


def decode_block(decoder, effect, preset, unit):
    """Every catalog knob of the block, with the device's value where it differs."""
    knobs = {}
    device_values = {}
    gaps = []
    for knob, spec in zip(
        effect.knobs, decoder.catalog[effect.key]["knobs"], strict=True
    ):
        values = unit_values(preset, unit + knob.unit)
        raw = decoder.knob_value(values[VALUE_ALGORITHM], values, knob)
        knobs[knob.field] = min(max(raw, spec["min"]), spec["max"])
        if knobs[knob.field] != raw:
            device_values[knob.field] = raw
            gaps.append(
                f"catalog_window: {effect.key}.{knob.field} stores {raw}, the catalog allows"
                f" {spec['min']}..{spec['max']}, so the block is clamped"
            )
    return knobs, device_values, gaps


def db(gain):
    return round(20 * math.log10(gain), 2) if gain > 0 else -60


def route_preset(decoder, config, blocks, gaps):
    edges = []
    settings = {}
    sources = config[158] + 1
    amounts = decoder.fw.bank_bytes(MIX_BANK, 0x2002, 256)

    def connect(inputs, target, pins=None):
        for start in inputs:
            edge = {"from": start, "to": target}
            if pins:
                edge["pins"] = pins
            edges.append(edge)

    def dry(inputs, name, gain, pins):
        # A dry-only No Effect strip can carry the parallel path's gain without
        # changing the levels that drive the effects.
        blocks[name] = {
            "id": name,
            "effect": "dp4_no_effect",
            "active": True,
            "knobs": {"volume": 127, "mix": 0},
            "strip": {"mix": 0, "output": db(gain)},
        }
        connect(inputs, name, pins)
        return name

    def gains(letter):
        block = blocks[letter]
        knobs = block["knobs"]
        curve = decoder.curves.get(block["effect"][4:], MIX_CURVE_DEFAULT)
        wet, direct = mix_words(decoder.fw, curve, knobs["volume"], knobs["mix"])
        return wet / 0x7FFF00, direct / 0x800000

    def pair(letters, inputs, pins=None):
        first, second = letters
        offset = 85 if first == "A" else 155
        mode, amount = config[offset : offset + 2]
        gain = algparams.be16(amounts, 2 * amount) / 32768
        if second not in blocks:
            connect(inputs, first, pins)
            return [first]
        if mode == 1:
            connect(inputs, first, pins)
            connect(inputs, second, pins)
            return [first, second]
        if mode not in (0, 2, 3):
            raise SystemExit(f"unexpected {letters} routing {mode}")

        outputs = [second]
        if mode == 0 and gain:
            outputs.append(dry(inputs, letters + " dry", gain, pins))
        if mode in (2, 3) and gain:
            # The return is the second unit's wet signal before its mixer.
            # Approximate one trip around the loop with an acyclic pre-pass.
            a, b = first + " send", second + " send"
            blocks[a] = dict(blocks[first], id=a)
            blocks[b] = dict(
                blocks[second], id=b, strip={"mix": 100, "output": db(gain)}
            )
            connect(inputs, a, pins)
            connect([a], b)
            connect([b], first)
            gaps.append(
                f"{letters} feedback {mode - 1}: one extra pass at {db(gain):g} dB replaces the repeating return."
            )
        if mode == 2:
            # Feedback 1 mixes the original pair input, not the first unit's output.
            wet, direct = gains(second)
            blocks[second]["strip"] = {"mix": 100, "output": db(wet)}
            if direct:
                outputs.append(dry(inputs, letters + " dry", direct, pins))
        connect(inputs, first, pins)
        connect([first], second)
        return outputs

    left = ["LL", "LR"]
    right = ["RL", "RR"]
    if len(blocks) == 1:
        connect(["in"], "A")
        connect(["A"], "out")
        if blocks["A"]["effect"] == "dp4_vocoder":
            gaps.append("Vocoder: feed speech to L and the carrier to R.")
    elif sources <= 2:
        if sources == 2:
            gaps.append(
                "Two sources: mono AB uses L, mono CD uses R. Stereo pairs share the host inputs. Both returns feed stereo out."
            )
            settings["master_output"] = db(0.5)
        ab = pair("AB", ["in"], left if config[159] else None)
        if "C" in blocks and config[157] == 0:
            connect(pair("CD", ab), "out")
        else:
            connect(ab, "out")
            if "C" in blocks:
                pins = right if sources == 2 and config[160] else None
                if sources == 1 and config[159]:
                    pins = left
                connect(pair("CD", ["in"], pins), "out")
    elif not blocks["B"]["active"]:
        # These are four alternatives, not four copies of the direct input.
        connect(["in"], "A")
        connect(["A"], "B")
        connect(["B"], "C")
        connect(["C"], "D")
        connect(["D"], "out")
        gaps.append(
            "A plays in stereo. To audition another unit, bypass A and enable B, C or D."
        )
    else:
        gaps.append(
            f"{sources} sources: A and B use L and R. The second pair reuses the host inputs instead of jacks 3 and 4."
        )
        settings["master_output"] = db(0.5)
        for i, letter in enumerate("ABCD" if sources == 4 else "AB"):
            connect(["in"], letter, right if i % 2 else left)
            if config[155 if i >= 2 else 85]:
                connect([letter], "out")
            else:
                # Dual mono combines both wet outputs but adds the dry input once.
                wet, direct = gains(letter)
                blocks[letter]["strip"] = {
                    "mix": 200 * math.atan2(wet, direct / 2) / math.pi,
                    "output": db(math.hypot(wet, direct / 2)),
                }
                connect([letter], "out", ["LR", "RR"] if i % 2 else ["LL", "RL"])
        if sources == 3:
            inputs = ["in"]
            if config[160]:
                inputs = [dry(inputs, "CD mono", 0.5, ["LL", "LR", "RL", "RR"])]
            connect(pair("CD", inputs), "out")
    return edges, settings


def preset_entry(decoder, preset, klass, index):
    count = UNIT_COUNT[index]
    config = preset.record.ljust(163, b"\0")
    blocks = {}
    gaps = [CONFIG_GAP] if index == 0 else []
    unit = 0
    while unit < count:
        letter = "ABCD"[unit]
        algo = unit_values(preset, unit)[0]
        effect = decoder.by_algorithm[algo]
        span = range(unit, unit + effect.units)
        if unit + effect.units > count or any(
            unit_values(preset, i)[0] != algo + i - unit for i in span
        ):
            raise SystemExit(
                f"{klass.name} {preset.number}: invalid {effect.name} span"
            )
        knobs, device_values, losses = decode_block(decoder, effect, preset, unit)
        gaps.extend(losses)
        for i in span:
            values = unit_values(preset, i)
            gaps.extend(
                modulation_gaps(decoder.modulation(values[0], values), "ABCD"[i])
            )
        if effect.key == "dp4_tempo_delay":
            gaps.append(
                "Tempo Delay takes its beat length from the host when the host has one and"
                " falls back to the stored internal clock otherwise"
            )
        if effect.key == "dp4_ddl_2u" and knobs["mode"] == 1:
            knobs["mode"] = 0
            gaps.append(
                "Footswitch loop starts muted. Continuous delay uses its stored time and regeneration instead."
            )
        blocks[letter] = {
            "id": letter,
            "effect": effect.key,
            "active": not (config[161] & (1 << (unit * 2))),
            "knobs": knobs,
            "device_values": device_values,
        }
        unit += effect.units
    if preset.tag != len(preset.record):
        gaps.append(
            f"The record's tag byte is {hex_number(preset.tag)}, not the length"
            f" {hex_number(len(preset.record))} its class stride gives it"
        )
    edges, settings = route_preset(decoder, config, blocks, gaps)
    return {
        "id": str(preset.number),
        "bank": klass.name,
        "name": preset.name,
        "blocks": list(blocks.values()),
        "edges": edges,
        **({"settings": settings} if settings else {}),
        "grid_gaps": sorted(set(gaps)),
        "preset_notes": sorted(set(gaps)),
    }


def document(entries):
    return {
        "device": DEVICE,
        "titles": json.loads(
            Path(__file__).with_name("preset_titles.json").read_text()
        ),
        "bank_prefix": "DP4",
        "firmware": FIRMWARE_VERSION,
        "source": {
            "firmware": [
                "reverse_engineering/firmware/os_8000.bin",
                "reverse_engineering/firmware/ucode.bin",
            ],
            "sha256": {
                "os_8000.bin": algparams.OS_SHA256,
                "ucode.bin": algparams.UCODE_SHA256,
            },
            "extractor": EXTRACTOR,
        },
        "presets": entries,
    }


def verify(decoder, presets, dump, firmware, class_index=0):
    """Compare the decode against what the OS holds after its own recall."""
    if not dump.is_file():
        raise SystemExit(
            f"{dump} is missing: run make -C reverse_engineering/harness factory-preset-dump"
        )
    problems = []
    compared = 0
    result = subprocess.run(
        [str(dump), str(class_index), "0", str(firmware)],
        capture_output=True,
        text=True,
        check=True,
    )
    for preset, line in zip(presets, result.stdout.splitlines(), strict=True):
        state = json.loads(line)
        if state["preset"] != preset.number:
            raise SystemExit(f"unexpected recall order at {preset.number}")
        compared += 1
        if class_index == 0:
            problems.extend(check_preset(decoder, preset, state))
            continue
        for i in range(UNIT_COUNT[class_index]):
            if state[f"unit{i}"]["values"] != unit_values(preset, i).hex():
                problems.append(f"{preset.number}: unit {i} differs")
        config = bytes.fromhex(state["config"]["values"])
        for offset in (85, 86, 155, 156, 157, 158, 159, 160, 161):
            if offset < len(preset.record) and config[offset] != preset.record[offset]:
                problems.append(f"{preset.number}: config byte {offset} differs")
    for problem in problems[:40]:
        print(f"verify: {problem}")
    if problems:
        raise SystemExit(
            f"verify: {len(problems)} mismatches over {compared} preset recalls"
        )
    print(f"verify: {compared} preset recalls match the decode")


def check_preset(decoder, preset, state):
    problems = []
    where = f"preset {preset.number} 1U"
    record = state["unit0"]
    if record["values"] != unit_values(preset).hex():
        problems.append(f"{where}: the unit's value array differs from the record")
    if record["index"] != 0:
        problems.append(f"{where}: the unit's record index is {record['index']}")
    # The unit's tail byte names the window its loader installed, and the library
    # carries window 0 alone: $C247 masks the record's flag off, so this byte is the
    # index the tail library is read at.
    if record["tail"] & 0x7F:
        problems.append(
            f"{where}: the unit runs tail byte ${record['tail']:02x}, not window 0"
        )
    if int(state["latch"]) >> 4 != 0:
        problems.append(
            f"{where}: the recall leaves latch ${int(state['latch']):02x}, with units"
            " halted"
        )
    wet, dry = decoder.mixer(preset)
    staged = record["mix"]
    if (int(staged[4:8], 16) << 8, int(staged[12:16], 16) << 8) != (dry, wet):
        problems.append(
            f"{where}: the mixer stages ${int(staged[4:8], 16):04x}/${int(staged[12:16], 16):04x},"
            f" the decode gives ${dry >> 8:04x}/${wet >> 8:04x}"
        )
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--catalog", type=Path, default=DEFAULT_CATALOG)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument(
        "--dump",
        type=Path,
        default=DEFAULT_DUMP,
        help="the harness factory_preset_dump to verify against",
    )
    parser.add_argument(
        "--verify",
        action="store_true",
        help="recall every preset in the harness and compare",
    )
    args = parser.parse_args(argv)

    fw = algparams.read_images(args.firmware)
    decoder = Decoder(fw, read_catalog(args.catalog), read_adapters())
    entries = []
    for alternate in (False, True):
        for index in range(4):
            klass = read_preset_class(fw, index, alternate)
            presets = read_presets(fw, klass)
            entries.extend(preset_entry(decoder, p, klass, index) for p in presets)
            if args.verify:
                if not alternate:
                    verify(decoder, presets, args.dump, args.firmware, index)
                    continue
                # A cold recall reads the primary addresses. Substitute only this
                # class's table in a private image, never the source ROM.
                with tempfile.TemporaryDirectory() as work:
                    firmware = Path(work)
                    image = bytearray(fw.ucode)
                    start = klass.offset - ALTERNATE_OFFSET
                    size = klass.stride * PRESET_COUNT
                    image[start : start + size] = image[
                        klass.offset : klass.offset + size
                    ]
                    (firmware / "ucode.bin").write_bytes(image)
                    (firmware / "os_8000.bin").write_bytes(
                        (args.firmware / "os_8000.bin").read_bytes()
                    )
                    verify(decoder, presets, args.dump, firmware, index)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(
        json.dumps(document(entries), indent=1) + "\n", encoding="utf-8"
    )
    print(f"{args.output}: {len(entries)} DP/4 presets")
    return 0


if __name__ == "__main__":
    sys.exit(main())
