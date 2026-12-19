#!/usr/bin/env python3
"""Export the Eventide H3500's factory programs 150..999 as ReRack plugin presets.

The preset table is read from the ROMs: the effect pages are 16 KiB pages whose AA55
segment chains hold one record per program (tag, name, parameter bytes), and $9DCD
turns a record's tag into the program number (EFFECTS.md, "Programs"). A number can
carry two records; the OS finds the first one in $FF52's page walk, so that order
decides which one goes in the normal bank. Distinct second records go in ROM Alternates.

The knob values come from the firmware's own recall rather than from the record bytes:
a record holds its parameters in its page's own compact encoding, not as knob words, so
tests/h35k_presets_dump loads every program through the 6809 OS in the co-simulation
and reports the values the page then holds, in the library's own raw units. The same
run reports the algorithm the OS puts in $600A and the preset's name on the LCD, which
is what the records and their tags are checked against.

Usage: python3 reverse_engineering/export_presets.py [--catalog PATH] [--output PATH]
"""

import argparse
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from collections import OrderedDict
from pathlib import Path

import segments

REPO = Path(__file__).resolve().parent.parent
FIRMWARE = REPO / "reverse_engineering" / "firmware"
DUMP = REPO / "build" / "default" / "h35k_presets_dump"
OUTPUT = REPO / "build" / "factory_presets.json"
CATALOG = REPO.parent / "rerack-plugin" / "build" / "device-catalog.json"
FIXTURES = REPO / "tests" / "fixtures"

DEVICE = "H3500"
FIRMWARE_VERSION = "H3500 OS 2.17"

ROM_FILES = (
    "OPSYS_2.17_ROM1.U53",
    "H3500_1.0_ROM2.U252",
    "215031-A_5D00_ROM3-22.U253",
    "215033-A_A500_ROM4.U251",
)
# The 16-bit byte sums of EFFECTS.md's "ROM checksums".
ROM_SUMS = {
    "OPSYS_2.17_ROM1.U53": 0x8200,
    "H3500_1.0_ROM2.U252": 0x0C00,
    "215031-A_5D00_ROM3-22.U253": 0x5D00,
    "215033-A_A500_ROM4.U251": 0xA500,
}

# The bank register's bits 5..4 pick a socket and 3..0 a page in it, and $FF52 walks
# page by page, socket by socket. U250 is empty; sockets 1..3 are ROM2, ROM3, ROM4.
PAGE_ROM = (
    "",
    "H3500_1.0_ROM2.U252",
    "215031-A_5D00_ROM3-22.U253",
    "215033-A_A500_ROM4.U251",
)

# The manual's algorithm numbers, whose native modules are the plugin's effects. Every
# program's $600A is checked against this before its preset is written.
ALGORITHM_EFFECT = OrderedDict(
    [
        (100, "h35k_diatonicshift"),
        (101, "h35k_layeredshift"),
        (102, "h35k_dualshift"),
        (103, "h35k_stereoshift"),
        (104, "h35k_reverseshift"),
        (105, "h35k_sweptcombs"),
        (106, "h35k_sweptreverb"),
        (107, "h35k_reverbfactory"),
        (108, "h35k_ultratap"),
        (109, "h35k_longdigiplex"),
        (110, "h35k_dualdigiplex"),
        (111, "h35k_patchfactory"),
        (112, "h35k_stutter"),
        (114, "h35k_denseroom"),
        (115, "h35k_vocoder"),
        (116, "h35k_multishift"),
        (117, "h35k_banddelay"),
        (118, "h35k_stringmodeller"),
        (119, "h35k_phaser"),
        (122, "h35k_modfactory1"),
        (123, "h35k_modfactory2"),
    ]
)

# Programs the firmware keeps editing by itself: the OS rewrites Swept Combs' Image
# through a modulation source, so no knob vector reproduces their sound (tests/README.md).
MODULATED_PRESETS = {420: "Image", 632: "Image"}
# Records that carry a 6809 routine after their parameters, which no knob holds. 417
# (Ultra-Tap) is the only one; the OS does not copy it into RAM on a load.
CODE_RECORDS = {417}

SKIPPED_ALGORITHMS = {
    113: "algorithm 113 has no plugin effect and no factory program",
}
# The library holds these delays at MAX_DELAY_MS, below their knob window, so the catalog
# may stop there and a program's larger value is the same setting.
HELD_DELAYS = {
    "modfactory1": REPO / "src" / "h35k_modfactory1_setup.c",
    "modfactory2": REPO / "src" / "h35k_modfactory2_setup.c",
}
HELD_DELAY_KNOBS = ("delay_1", "delay_2")
LABELS = re.compile(rb"[\x20-\x7e]{24,}")


class ExportError(Exception):
    pass


def rom_bytes(name):
    path = FIRMWARE / name
    if not path.exists():
        raise ExportError(f"{path} is missing: run make firmware")
    return path.read_bytes()


def check_roms():
    for name in ROM_FILES:
        data = rom_bytes(name)
        total = sum(data) & 0xFFFF
        if total != ROM_SUMS[name]:
            raise ExportError(
                f"{name} sums to 0x{total:04X}, not 0x{ROM_SUMS[name]:04X}"
            )


def program_number(tag):
    """$9DCD: $NN00 is program NN; $C8xx..$CBxx is 200, 400, 600 or 800 plus its low byte."""
    high, low = tag >> 8, tag & 0xFF
    if high < 0xC8:
        return high if low == 0 else None
    if high <= 0xCB and low < 200:
        return 200 * (1 + (high & 3)) + low
    return None


def softkey_labels(payload):
    """The record's four 8-character soft key labels: its last printable run."""
    runs = [match.group() for match in LABELS.finditer(payload, 18)]
    if not runs:
        return []
    block = (runs[-1][:32] + b" " * 32)[:32]
    return [block[at : at + 8].decode("latin-1").strip() for at in range(0, 32, 8)]


def preset_records():
    """Every factory program record, resolved the way the OS finds one."""
    pages = {}
    for socket in range(1, 4):
        name = PAGE_ROM[socket]
        data = rom_bytes(name)
        pages[name] = {
            offset // segments.PAGE_SIZE: (
                offset,
                segments.parse_page(data[offset : offset + segments.PAGE_SIZE], name),
            )
            for offset in range(0, len(data), segments.PAGE_SIZE)
            if data[offset : offset + 2] == segments.PAGE_TAG.to_bytes(2, "big")
        }
    found = OrderedDict()
    doubles = []
    for page in range(16):
        for socket in range(1, 4):
            name = PAGE_ROM[socket]
            if page not in pages[name]:
                continue
            offset, chain = pages[name][page]
            for segment in chain:
                number = program_number(segment.tag)
                if number is None or not 150 <= number <= 999:
                    continue
                record = {
                    "number": number,
                    "tag": segment.tag,
                    # 15 bytes; the field's last byte is not part of the name the panel shows.
                    "name": segment.payload[2:17].decode("latin-1").rstrip("\x00 "),
                    "reserved": segment.payload[17],
                    "labels": softkey_labels(segment.payload),
                    "length": segment.length,
                    "rom": name,
                    "at": offset + segment.offset,
                    "code_tag": segment.payload[0],
                }
                if number in found:
                    doubles.append((number, found[number], record))
                    continue
                found[number] = record
    return found, doubles


def run_dump(*args, cwd=REPO):
    result = subprocess.run(
        [str(DUMP), *args], cwd=cwd, capture_output=True, text=True, check=False
    )
    if not result.stdout:
        raise ExportError(
            f"{DUMP} {' '.join(args[:2])} failed: {result.stderr.strip()}"
        )
    return result.stdout.splitlines()


def knob_tables():
    """The library's knob tables: fixture stem, then one row per knob in table order."""
    tables = OrderedDict()
    for line in run_dump("--table"):
        fields = line.split("\t")
        if fields[0] == "table":
            tables[fields[1]] = []
        elif fields[0] == "knob":
            tables[fields[1]].append(
                (int(fields[3]), int(fields[4]), int(fields[5]), fields[6])
            )
    return tables


def scan(programs, cwd=REPO):
    """Per program: the algorithm in $600A, the LCD name, the words still written at rest."""
    found = {}
    for line in run_dump("--scan", *map(str, programs), cwd=cwd):
        fields = line.split("\t")
        if fields[0] == "scan":
            found[int(fields[1])] = {
                "algorithm": int(fields[2]),
                "lcd": fields[3],
                "rest_words": int(fields[4]),
            }
    return found


def knob_values(stem, programs, cwd=REPO):
    """One effect's programs through the firmware's own program recall."""
    values = {}
    for line in run_dump("--values", stem, *map(str, programs), cwd=cwd):
        fields = line.split("\t")
        if fields[0] == "values":
            values[int(fields[2])] = [int(value) for value in fields[4:]]
    return values


def held_maxima():
    """Each held delay knob's real top, read from the effect's setup."""
    held = {}
    for stem, path in HELD_DELAYS.items():
        match = re.search(r"MAX_DELAY_MS\s*=\s*(\d+)", path.read_text(encoding="utf-8"))
        if match is None:
            raise ExportError(f"{path}: no MAX_DELAY_MS")
        for field in HELD_DELAY_KNOBS:
            held[(stem, field)] = int(match.group(1))
    return held


def load_catalog(path):
    if not path.exists():
        raise ExportError(f"{path} is missing: run make catalog in rerack-plugin")
    with path.open(encoding="utf-8") as file:
        catalog = json.load(file)
    for unit in catalog["units"]:
        if unit["unit"] == "H3500":
            return OrderedDict((effect["key"], effect) for effect in unit["effects"])
    raise ExportError(f"{path} has no H3500 unit")


def knob_fields(effect):
    """A JSON key per catalog knob. The mod factory and Patch Factory catalogues name
    both an output routing choice and an analog trim left_out and right_out, so a field
    that repeats takes its position: the trim gets _level, the choice _choice."""
    fields = []
    seen = set()
    for index, knob in enumerate(effect["knobs"]):
        field = knob["field"]
        if field in seen:
            field = (
                f"{field}_level"
                if knob.get("plugin_side")
                else f"{field}_choice{index}"
            )
        seen.add(field)
        fields.append(field)
    return fields


def fixture_vectors(stem, knobs):
    """The knob vectors the recorder stored in one effect's fixture."""
    path = FIXTURES / f"{stem}.bin"
    if not path.exists():
        return None
    data = path.read_bytes()
    if data[:8] != b"H35KFIX1":
        raise ExportError(f"{path}: not a fixture")
    at = 16
    vectors = set()
    for _ in range(int.from_bytes(data[12:16], "little")):
        kind = int.from_bytes(data[at : at + 4], "little")
        size = int.from_bytes(data[at + 4 : at + 8], "little")
        count = int.from_bytes(data[at + 8 : at + 12], "little")
        at += 12
        # H35K_FIX_SETUP: the knob vector, then its 16-bit setup words.
        if kind == 2 and size >= 4 * knobs:
            for index in range(count):
                record = data[at + index * size : at + (index + 1) * size]
                vectors.add(
                    tuple(
                        int.from_bytes(record[4 * k : 4 * k + 4], "little", signed=True)
                        for k in range(knobs)
                    )
                )
        at += size * count
    return vectors


def build_preset(record, effect, info, fields, table, values, answer, held):
    stem = effect[len("h35k_") :]
    if len(values) != len(table):
        raise ExportError(
            f"{record['number']}: {stem} reports {len(values)} knobs, not {len(table)}"
        )
    knobs = OrderedDict()
    device = {}
    gaps = []
    plain = [
        (field, knob)
        for field, knob in zip(fields, info["knobs"], strict=True)
        if not knob.get("plugin_side")
    ]
    for (field, knob), value in zip(plain, values, strict=True):
        clamped = min(max(value, knob["min"]), knob["max"])
        knobs[field] = clamped
        if clamped != value:
            device[field] = value
            if knob["max"] == held.get((stem, field)) and clamped == knob["max"]:
                continue
            gaps.append(
                (
                    "value outside the catalog window",
                    (
                        f"{field} {value} is outside the catalog window"
                        f" {knob['min']}..{knob['max']} and is exported clamped"
                    ),
                )
            )
    for field, knob in zip(fields, info["knobs"], strict=True):
        if knob.get("plugin_side"):
            knobs[field] = knob["default"]
    notes = [
        (
            f"record 0x{record['tag']:04X} at {record['rom']} 0x{record['at']:05X}, "
            f"{record['length']} bytes, code tag {record['code_tag']}; "
            f"$600A reports algorithm {answer['algorithm']}"
        ),
        f"knobs from the firmware's own recall; the vector is in tests/fixtures/{stem}.bin",
    ]
    if record["number"] in MODULATED_PRESETS:
        notes.append(
            "the OS keeps writing parameter words at rest, so the parameter moves on its own"
        )
    if record["number"] in MODULATED_PRESETS:
        gaps.append(
            (
                "modulated parameter",
                (
                    f"{MODULATED_PRESETS[record['number']]} is swept by a modulation source"
                    f" that no knob carries"
                ),
            )
        )
    if record["number"] in CODE_RECORDS:
        gaps.append(
            (
                "code in the record",
                (
                    "the record carries a 6809 routine after its parameters,"
                    " which the plugin cannot express"
                ),
            )
        )
    if answer["algorithm"] == 118:
        gaps.append(
            (
                "MIDI notes",
                "MIDI notes pluck and retune the strings; the plugin has the knobs only",
            )
        )
    if record["reserved"] not in (0, 0x20):
        notes.append(
            f"the name field's last byte is 0x{record['reserved']:02X};"
            f" the panel does not show it"
        )
    preset = {
        "id": str(record["number"]),
        "bank": f"Bank {record['number'] // 100}",
        "name": record["name"],
        "blocks": [
            {
                "id": stem,
                "effect": effect,
                "active": True,
                "knobs": dict(knobs),
                "device_values": dict(device),
            }
        ],
        "edges": [{"from": "in", "to": stem}, {"from": stem, "to": "out"}],
        "globals": {"softkeys": record["labels"]} if record["labels"] else {},
        "grid_gaps": [text for _, text in gaps],
        "preset_notes": [text for _, text in gaps],
        "notes": notes,
    }
    return preset, [kind for kind, _ in gaps]


def alternates(doubles, presets, catalog, tables, held):
    originals = {int(preset["id"]): preset for preset in presets}
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work) / "reverse_engineering" / "firmware"
        folder.mkdir(parents=True)
        images = {name: bytearray(rom_bytes(name)) for name in ROM_FILES}
        # Move only the first matching tags outside the program range in a private copy.
        for _, first, _ in doubles:
            image = images[first["rom"]]
            at = first["at"]
            image[at : at + 2] = b"\x00\x01"
        for name, image in images.items():
            (folder / name).write_bytes(image)
        for prom in FIRMWARE.glob("boot_pel*.bin"):
            (folder / prom.name).write_bytes(prom.read_bytes())

        answers = scan([n for n, _, _ in doubles], cwd=work)
        values = {}
        for algorithm, effect in ALGORITHM_EFFECT.items():
            numbers = [n for n, _, r in doubles if r["code_tag"] == algorithm]
            if numbers:
                values.update(
                    knob_values(effect.removeprefix("h35k_"), numbers, cwd=work)
                )
        for number, _, record in doubles:
            answer = answers[number]
            if (
                answer["algorithm"] != record["code_tag"]
                or f"[{number}] {record['name']}" not in answer["lcd"]
            ):
                raise ExportError(f"{number}: alternate recall did not match the ROM")
            effect = ALGORITHM_EFFECT[answer["algorithm"]]
            info = catalog[effect]
            preset, _ = build_preset(
                record,
                effect,
                info,
                knob_fields(info),
                tables[effect.removeprefix("h35k_")],
                values[number],
                answer,
                held,
            )
            original = originals[number]
            same = preset["blocks"] == original["blocks"]
            if same and preset["name"] == original["name"]:
                continue
            preset["bank"] = "ROM Alternates"
            note = f"Second ROM entry for {number}. Normal recall selects {original['name']}."
            if same:
                note += " Both names recall the same settings."
            preset["notes"][1] = note
            preset["preset_notes"].append(note)
            yield preset


# Several soft keys drive multiple levels or rates that recall at zero.
# Keep the patch graph and give those controls a usable starting position.
PANEL_SETTINGS = {
    190: {"mix_3a": 100},
    641: {"scale_1": 650, "scale_2": 300},
    675: {"scale_1": 150},
    812: {
        "mix_1a": 70,
        "mix_1b": 50,
        "mix_2a": 70,
        "mix_2b": 50,
        "lfo_freq": 380,
        "am_2_offset": 100,
    },
    814: {"mix_1a": 70, "mix_1b": 50, "mix_2a": 70, "mix_2b": 50, "lfo_freq": 65},
    821: {"lfo_1_freq": 40, "lfo_2_freq": 61},
    826: {"lfo_freq": 420},
    828: {"mix_1a": 100, "mix_2a": 100},
    830: {"mix_1a": 80, "mix_1b": 40, "mix_2a": 80, "mix_2b": 40},
    834: {"lfo_freq": 235},
    835: {"lfo_freq": 35},
    836: {"lfo_freq": 420},
    839: {"lfo_1_freq": 61, "lfo_2_freq": 42},
    840: {"lfo_freq": 700},
    842: {"mix_1a": 75, "mix_1b": 35, "mix_2a": 75, "mix_2b": 35},
    843: {"mix_1a": 70, "mix_1b": 55, "mix_2a": 70, "mix_2b": 55},
    846: {"lfo_1_freq": 425},
    856: {"mix_2a": 70, "mix_2b": 45, "mix_4a": 70, "mix_4b": 45},
    859: {"mix_3a": 70, "mix_3b": 45, "mix_4a": 70, "mix_4b": 45},
    860: {"mix_3a": 70, "mix_3b": 45, "mix_4a": 70, "mix_4b": 45},
    862: {"lfo_1_freq": 46, "lfo_2_freq": 27},
    863: {"lfo_1_freq": 30, "lfo_2_freq": 40},
    865: {"lfo_1_freq": 42},
    866: {"lfo_1_freq": 45},
    867: {"lfo_1_freq": 55},
    875: {"mix_1a": 75, "mix_1b": 40, "mix_2a": 75, "mix_2b": 40, "am_2_offset": 100},
    879: {"mix_3a": 90, "mix_3b": 75, "mix_4a": 90, "mix_4b": -75},
    881: {"mix_3a": 80, "mix_3b": 100, "mix_4a": 80, "mix_4b": -100},
    883: {"lfo_1_freq": 90},
    884: {"lfo_freq": 85},
    885: {"lfo_freq": 65, "env_threshold": -25},
    888: {"lfo_freq": 140},
    890: {"lfo_1_freq": 110},
    891: {"lfo_1_freq": 75},
    895: {"lfo_1_freq": 55, "lfo_2_freq": 43},
    897: {"lfo_1_freq": 450},
}


def adapt_preset(preset):
    number = int(preset["id"])
    block = preset["blocks"][0]
    knobs = block["knobs"]
    notes = preset["preset_notes"]
    if knobs.get("mix") == 0 or knobs.get("left_mix") == knobs.get("right_mix") == 0:
        block["strip"] = {"mix": 50}
        notes.append(
            "The stored mix is dry. The strip starts at 50% to hear the effect."
        )

    changes = PANEL_SETTINGS.get(number)
    if changes:
        notes.append("Approximate panel settings for " + ", ".join(changes) + ".")
    elif number in (751, 759, 760, 764, 773):
        notes.append("Audio input excites the patch instead of a front-panel trigger.")
        if number == 759:
            changes = {"scale_2_in": 0, "scale_2": 250, "scale_1": 300}
        elif number == 760:
            changes = {"scale_1_in": 0, "scale_1": 330, "scale_2": 300}
        else:
            changes = {"scale_1_in": 0, "scale_1": 350}
    elif block["id"] == "stringmodeller" and knobs["gate_mode"] != 2:
        notes.append(
            "Open strings use the audio input instead of a one-shot or MIDI pluck."
        )
        changes = {
            "gate_mode": 2,
            "in_amount": 25,
            "high_amount": 0,
            "low_amount": 0,
            "band_amount": 0,
        }
    if changes:
        for field, value in changes.items():
            block["device_values"].setdefault(field, knobs[field])
            knobs[field] = value


def verify_catalog(catalog, tables, problems, warnings, held):
    """The catalog's windows and order against the library's own knob table. A knob the
    library holds below its window may stop at that value; every other knob matches."""
    for effect, info in catalog.items():
        stem = effect[len("h35k_") :]
        if stem not in tables:
            continue
        table = tables[stem]
        plain = [knob for knob in info["knobs"] if not knob.get("plugin_side")]
        if len(plain) != len(table):
            problems.append(
                f"{effect}: the catalog has {len(plain)} knobs, the library {len(table)}"
            )
            continue
        for knob, row in zip(plain, table, strict=True):
            window = (knob["min"], knob["max"], knob["default"])
            held_top = held.get((stem, knob["field"]))
            if window != row[:3] and (window != (row[0], held_top, row[2])):
                problems.append(
                    f"{effect}: {knob['field']} is {knob['min']}..{knob['max']}"
                    f"/{knob['default']} in the catalog, {row[0]}..{row[1]}/{row[2]} in the library"
                )
        names = [knob["field"] for knob in info["knobs"]]
        repeated = sorted({name for name in names if names.count(name) > 1})
        if repeated:
            warnings.append(
                f"{effect}: the catalog names two knobs {', '.join(repeated)};"
                f" the trim is exported as <field>_level"
            )


def verify_presets(presets, records, answers, catalog, problems):
    """Each preset's knob vector against the fixture recorder's own factory vectors."""
    cache = {}
    for preset in presets:
        number = int(preset["id"])
        block = preset["blocks"][0]
        stem = block["id"]
        record = records[number]
        answer = answers[number]
        if f"[{number}] {record['name']}" not in answer["lcd"]:
            problems.append(
                f"{number}: the LCD {answer['lcd']!r} does not show the record's name"
            )
        if answer["algorithm"] != algorithm_of(block["effect"]):
            problems.append(
                f"{number}: $600A reports {answer['algorithm']} for {block['effect']}"
            )
        if number in MODULATED_PRESETS and answer["rest_words"] == 0:
            problems.append(f"{number}: the OS no longer moves a parameter at rest")
        if stem not in cache:
            info = catalog[block["effect"]]
            fields = knob_fields(info)
            plain = [
                field
                for field, knob in zip(fields, info["knobs"], strict=True)
                if not knob.get("plugin_side")
            ]
            cache[stem] = (fixture_vectors(stem, len(plain)), plain)
        stored, plain = cache[stem]
        if stored is None:
            problems.append(f"{number}: tests/fixtures/{stem}.bin is missing")
            continue
        vector = tuple(
            block["device_values"].get(field, block["knobs"][field]) for field in plain
        )
        if vector not in stored:
            problems.append(f"{number}: {stem} has no recorded vector {vector}")


def algorithm_of(effect):
    for algorithm, key in ALGORITHM_EFFECT.items():
        if key == effect:
            return algorithm
    raise ExportError(f"{effect} has no algorithm")


def report(records, presets, skipped, doubles, problems, output, kinds, gap_kinds):
    groups = {}
    for kind, number in gap_kinds:
        groups.setdefault(kind, []).append(number)
    print(
        f"records {len(records)} programs in 150..999, {len(presets)} presets, {len(skipped)} skipped"
    )
    print(
        f"{len(doubles)} numbers carry two records; the walk takes "
        + ", ".join(
            f"{number} at 0x{taken['at']:05X} over 0x{other['at']:05X}"
            for number, taken, other in doubles
        )
    )
    print(
        f"{len(kinds)} algorithms: " + ", ".join(f"{algorithm}" for algorithm in kinds)
    )
    print(f"{len(gap_kinds)} grid gaps:")
    for kind, numbers in sorted(groups.items(), key=lambda item: -len(item[1])):
        print(
            f"  {len(numbers):3d} {kind}: {', '.join(numbers[:6])}"
            + (" ..." if len(numbers) > 6 else "")
        )
    for problem in problems:
        print(f"problem: {problem}", file=sys.stderr)
    print(f"wrote {output}")


def main():
    global DUMP
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path, default=CATALOG)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    parser.add_argument("--dump", type=Path, default=DUMP)
    args = parser.parse_args()
    DUMP = args.dump.resolve()
    if not DUMP.exists():
        raise ExportError(f"{DUMP} is missing: make it first")

    check_roms()
    records, doubles = preset_records()
    catalog = load_catalog(args.catalog)
    tables = knob_tables()
    held = held_maxima()
    problems = []
    warnings = []

    numbers = sorted(records)
    answers = scan(numbers)
    if len(answers) != len(numbers):
        missing = sorted(set(numbers) - set(answers))
        raise ExportError(f"the firmware reported nothing for {missing[:8]}")
    print(f"scanned {len(answers)} programs", file=sys.stderr)
    values = {}
    for algorithm, effect in ALGORITHM_EFFECT.items():
        stem = effect[len("h35k_") :]
        programs = [
            number for number in numbers if answers[number]["algorithm"] == algorithm
        ]
        if programs and stem in tables:
            print(f"loading {len(programs)} {stem} programs", file=sys.stderr)
            values[effect] = knob_values(stem, programs)

    presets = []
    skipped = []
    mismatched = []
    gaps = []
    for number in numbers:
        record = records[number]
        answer = answers[number]
        algorithm = answer["algorithm"]
        effect = ALGORITHM_EFFECT.get(algorithm)
        if effect is None:
            skipped.append(
                {
                    "id": str(number),
                    "reason": SKIPPED_ALGORITHMS.get(algorithm, "no plugin effect"),
                }
            )
            continue
        if record["code_tag"] != algorithm:
            mismatched.append(
                f"{number} carries {record['code_tag']} and loads {algorithm}"
            )
        if effect not in values or number not in values[effect]:
            skipped.append(
                {
                    "id": str(number),
                    "reason": f"the firmware reported no {effect} values",
                }
            )
            continue
        info = catalog.get(effect)
        if info is None:
            raise ExportError(
                f"{effect} is not in the catalog: algorithm {algorithm} has no effect"
            )
        fields = knob_fields(info)
        preset, kinds = build_preset(
            record,
            effect,
            info,
            fields,
            tables[effect[len("h35k_") :]],
            values[effect][number],
            answer,
            held,
        )
        presets.append(preset)
        gaps.extend((kind, preset["id"]) for kind in kinds)

    verify_catalog(catalog, tables, problems, warnings, held)
    verify_presets(presets, records, answers, catalog, problems)
    presets.extend(alternates(doubles, presets, catalog, tables, held))
    for preset in presets:
        adapt_preset(preset)
    document = {
        "bank_prefix": "H3500",
        "device": DEVICE,
        "titles": json.loads(
            Path(__file__).with_name("preset_titles.json").read_text()
        ),
        "firmware": FIRMWARE_VERSION,
        "source": {
            "firmware": list(ROM_FILES),
            "sha256": {
                name: hashlib.sha256(rom_bytes(name)).hexdigest() for name in ROM_FILES
            },
            "extractor": "reverse_engineering/export_presets.py",
        },
        "presets": presets,
        "skipped": skipped,
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8") as file:
        json.dump(document, file, indent=1)
        file.write("\n")

    if mismatched:
        print(
            f"{len(mismatched)} records carry a code tag the OS does not follow: "
            + "; ".join(mismatched),
            file=sys.stderr,
        )
    for warning in warnings:
        print(f"warning: {warning}")
    report(
        records,
        presets,
        skipped,
        doubles,
        problems,
        args.output,
        sorted({algorithm_of(preset["blocks"][0]["effect"]) for preset in presets}),
        gaps,
    )
    return 1 if problems else 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except ExportError as error:
        print(f"export-presets: {error}", file=sys.stderr)
        sys.exit(1)
