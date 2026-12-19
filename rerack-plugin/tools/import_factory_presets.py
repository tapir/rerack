#!/usr/bin/env python3
# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Write the plugin's factory preset files from the linked libraries' exports.

`make factory-presets` converts the device exports to the plugin grid. `make stage-presets`
stages the checked-in banks. Both skip unavailable effects and upgrade the result.

Usage: python3 tools/import_factory_presets.py [--stage] [--catalog PATH] [--out DIR] INPUT...

Standard library only.
"""

import argparse
import json
import re
import sys
from collections import Counter
from pathlib import Path
from tempfile import TemporaryDirectory

FORMAT = "rerack-preset"
# The first format, without block strips; make factory-presets then runs build/tools/upgrade_presets,
# which brings each file to the current format, adding each block's strip from its level and mix knobs.
VERSION = 1

# The preset grid: In and Out on the main path, which is the only pair the grid has.
INPUT = "B1"
OUTPUT = "B10"
INPUT_JACK = "in"  # what an export names the device's input jack
JACK_CELL = {INPUT_JACK: INPUT, "out": OUTPUT}
HOST_CELLS = frozenset(JACK_CELL.values())
ROW_NAMES = "ABCD"
FIRST_BLOCK_COLUMN = 2
LAST_BLOCK_COLUMN = 9
# Row preference per path class: the main path on row B, stored blocks that reach no output on the
# rows it leaves free.
ROW_ORDER = {0: "BACD", 1: "ADCB"}


class PresetError(Exception):
    """An input or a preset the converter will not write."""


def fail(where, message):
    raise PresetError(f"{where}: {message}")


def trailing_number(text):
    match = re.search(r"(\d+)\s*$", text)
    return match.group(1) if match else None


def cell_column(cell):
    return int(cell[1:])


# --- catalog -----------------------------------------------------------------


def load_catalog(path):
    if not path.exists():
        fail(path, "no device catalog; run make catalog")
    data = json.loads(path.read_text())
    units = {}
    for unit in data["units"]:
        if any("plugin" not in effect for effect in unit["effects"]):
            fail(path, "expected the full device catalog (device-catalog.json)")
        units[unit["unit"]] = {effect["key"]: effect for effect in unit["effects"]}
    return units


def available(blocks, catalog, where, device=None):
    # Dropping individual blocks could change signal levels even for a No Effect block.
    supported = True
    for block in blocks:
        unit = device if device is not None else block["unit"]
        key = block["effect"]
        effect = catalog.get(unit, {}).get(key)
        if effect is None:
            fail(where, f"unknown {unit} effect {key!r}")
        if not effect["plugin"]:
            supported = False
    return supported


def factory_bytes(doc):
    # The Intellifex export attenuates a unity L+R sum. Mono already halves it.
    if (
        doc["source"]["device"] == "Intellifex LTD"
        and doc.get("settings", {}).get("master_input") == -6.02
        and any(cable.get("pins") == ["LL", "LR", "RL", "RR"] for cable in doc["cables"])
    ):
        del doc["settings"]["master_input"]
        if not doc["settings"]:
            del doc["settings"]
        doc["notes"] = [
            "Wet Input is Mono. The dry path stays stereo."
            if note == "Both direct and wet paths receive the mean of L and R."
            else note
            for note in doc.get("notes", [])
        ]
    return (json.dumps(doc, indent=2) + "\n").encode("utf-8")


def stage_presets(root, catalog, folder, names):
    files = []
    for path in sorted(root.glob("*.json")):
        doc = json.loads(path.read_bytes())
        if not available(doc["blocks"], catalog, path):
            continue
        if path.name.casefold() in names:
            fail(path, "duplicate factory preset filename")
        names.add(path.name.casefold())
        files.append((folder / path.name, factory_bytes(doc)))
    return files


def build_knobs(effect, values, where):
    """Every catalog knob of one block, the export's value or the catalog default."""
    key = effect["key"]
    if not isinstance(values, dict):
        fail(where, f"{key} has no knob map")

    knobs = {}
    missing = []
    for knob in effect["knobs"]:
        name = knob["field"]
        value = values.get(name)
        if value is None:
            value = knob["default"]
            missing.append(name)
        if isinstance(value, float) and value.is_integer():
            value = int(value)
        if not isinstance(value, int) or isinstance(value, bool):
            fail(where, f"{key}.{name} is {value!r}, not a raw integer")
        if value < knob["min"] or value > knob["max"]:
            fail(
                where,
                f"{key}.{name} is {value}, outside the catalog window "
                f"{knob['min']}..{knob['max']}",
            )
        knobs[name] = value

    unknown = sorted(set(values) - set(knobs))
    if unknown:
        fail(where, f"{key} has no knob {', '.join(unknown)}")
    return knobs, missing


def knob_entry(effect, field):
    for knob in effect["knobs"]:
        if knob["field"] == field:
            return field, knob
    return None, None


# --- graph and layout --------------------------------------------------------


def graph_edges(preset, where):
    ids = [block["id"] for block in preset["blocks"]]
    if len(set(ids)) != len(ids):
        fail(where, "two blocks share an id")

    known = set(ids) | set(JACK_CELL)
    for index, edge in enumerate(preset["edges"], start=1):
        if not isinstance(edge, dict) or edge.keys() - {"from", "to", "pins"}:
            fail(where, f"edge {index} must name only from, to and optional pins")
        if "pins" in edge:
            pins = edge["pins"]
            if (
                not isinstance(pins, list)
                or not pins
                or any(pin not in ("LL", "LR", "RL", "RR") for pin in pins)
                or len(set(pins)) != len(pins)
            ):
                fail(where, f"edge {index} has invalid channel pins")
        for end in ("from", "to"):
            node = edge.get(end)
            if node not in known:
                fail(where, f"edge {index} names {node!r}, which is no block or jack")
    return ids, preset["edges"]


def reachable(edges, roots):
    seen = set(roots)
    for _ in range(len(edges) + 1):
        grown = False
        for edge in edges:
            if edge["from"] in seen and edge["to"] not in seen:
                seen.add(edge["to"])
                grown = True
        if not grown:
            break
    return seen


def block_columns(ids, edges, where):
    """One plus the longest path from the input."""
    blocks = set(ids)
    depth = {INPUT_JACK: 0}
    for _ in range(len(ids) + 1):
        changed = False
        for edge in edges:
            if edge["to"] not in blocks:
                continue
            start = depth.get(edge["from"])
            if start is not None and depth.get(edge["to"], -1) < start + 1:
                depth[edge["to"]] = start + 1
                changed = True
        if not changed:
            break
    else:
        fail(where, "the edges do not settle into columns")

    last = max((depth[i] for i in ids if i in depth), default=1) + 1
    columns = {}
    for index in ids:
        if index in depth:
            columns[index] = depth[index] + 1
        else:
            # A block no cable feeds has no path to count, so it waits at the end.
            columns[index] = max(last, FIRST_BLOCK_COLUMN)
    return columns


def place_blocks(preset, where):
    ids, edges = graph_edges(preset, where)
    columns = block_columns(ids, edges, where)

    main = reachable(edges, (INPUT_JACK,))
    rank = {index: 0 if index in main else 1 for index in ids}

    cells = {}
    for column in sorted(set(columns.values())):
        if column > LAST_BLOCK_COLUMN:
            deepest = max(ids, key=lambda index: columns[index])
            fail(
                where,
                f"{deepest} lands in column {column}: blocks have columns "
                f"{FIRST_BLOCK_COLUMN}..{LAST_BLOCK_COLUMN} only",
            )
        group = [index for index in ids if columns[index] == column]
        group.sort(key=lambda index: rank[index])  # stable, so file order breaks ties
        free = list(ROW_NAMES)
        for block in group:
            row = next((name for name in ROW_ORDER[rank[block]] if name in free), None)
            if row is None:
                fail(
                    where,
                    f"column {column} needs {len(group)} rows, the grid has {len(ROW_NAMES)}",
                )
            free.remove(row)
            cells[block] = f"{row}{column}"
    return cells


def build_cables(preset, cells):
    names = cells | JACK_CELL
    return [
        {**edge, "from": names[edge["from"]], "to": names[edge["to"]]}
        for edge in preset["edges"]
    ]


# --- notes -------------------------------------------------------------------


def build_notes(preset, cells, knobs, effects, where):
    notes = []
    preset_notes = preset.get("preset_notes") or []
    if not isinstance(preset_notes, list):
        fail(where, "the preset notes are not a list")
    for line in preset_notes:
        if not isinstance(line, str):
            fail(where, "a preset note is not a line of text")
        if line not in notes:
            notes.append(line)

    for block in preset["blocks"]:
        stored = block.get("device_values") or {}
        for field, device_value in stored.items():
            if any(field in note for note in notes):
                continue
            name, knob = knob_entry(effects[block["effect"]], field)
            if knob is None:
                fail(
                    where, f"{block['effect']}.{field} holds a device value but no knob"
                )
            if knob["min"] <= device_value <= knob["max"]:
                continue
            notes.append(
                f"{cells[block['id']]} {block['effect']}.{field} stores {device_value}, "
                f"the catalog allows {knob['min']}..{knob['max']}, so the knob holds "
                f"{knobs[block['id']][name]}"
            )
    return notes


# --- one preset file ---------------------------------------------------------


def factory_name(export, preset, where):
    bank = export["device"]
    if prefix := export.get("bank_prefix"):
        bank = f"{prefix} {preset['bank']}"
    number = trailing_number(preset["id"])
    if not number:
        fail(where, "missing factory program number")
    name = preset["name"]
    title = export.get("titles", {}).get(name)
    if not title:
        title = name.title() if name.isupper() or name.islower() else name
    for part in (bank, title):
        if (
            not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9 .'-]*", part)
            or " ".join(part.split()) != part
        ):
            fail(where, f"invalid factory name component {part!r}")
    return f"{bank} - {number.zfill(3)} - {title}"


def convert(preset, name, unit_name, firmware, knobs, cells, cables, notes):
    doc = {
        "format": FORMAT,
        "version": VERSION,
        "name": name,
    }
    source = {"device": unit_name}
    if preset.get("bank"):
        source["bank"] = preset["bank"]
    if preset.get("id"):
        source["number"] = preset["id"]
    source["firmware"] = firmware
    doc["source"] = source
    settings = preset.get("settings")
    if settings is not None:
        doc["settings"] = settings
    doc["blocks"] = [
        {
            "cell": cells[block["id"]],
            "unit": unit_name,
            "effect": block["effect"],
            "bypass": not block.get("active", True),
            **({"strip": block["strip"]} if "strip" in block else {}),
            "knobs": knobs[block["id"]],
        }
        for block in preset["blocks"]
    ]
    doc["cables"] = cables
    if notes:
        doc["notes"] = notes
    return doc


# --- validation --------------------------------------------------------------


def check_cell(name, where):
    if not isinstance(name, str) or len(name) < 2 or len(name) > 3:
        fail(where, f"{name!r} is not a cell name")
    if name[0] not in ROW_NAMES:
        fail(where, f"{name!r} is not a cell name")
    column = name[1:]
    if not column.isdigit() or not 1 <= int(column) <= 10:
        fail(where, f"{name!r} is not a cell name")
    return int(column)


def validate(doc, catalog, unit_name, path):
    """Hold one written file to the catalog and to the preset format's cable rules."""
    where = str(path)
    if doc.get("format") != FORMAT or doc.get("version") != VERSION:
        fail(where, "the format or the version is not the preset format's")
    if not isinstance(doc.get("name"), str) or not doc["name"]:
        fail(where, "the name is missing")

    source = doc.get("source")
    if not isinstance(source, dict) or source.get("device") != unit_name:
        fail(where, "the source names no device")
    if list(source) != [
        key for key in ("device", "bank", "number", "firmware") if key in source
    ]:
        fail(where, "the source keys are out of order")

    settings = doc.get("settings")
    if settings is not None:
        if not isinstance(settings, dict):
            fail(where, "the settings are not an object")
        if settings.keys() - {
            "bpm_source",
            "manual_bpm",
            "master_input",
            "master_output",
        }:
            fail(where, "unknown preset setting")
        if "bpm_source" in settings and settings["bpm_source"] not in ("Manual", "DAW"):
            fail(where, "the bpm source is neither Manual nor DAW")
        for key, low, high in (
            ("manual_bpm", 20, 300),
            ("master_input", -24, 24),
            ("master_output", -60, 24),
        ):
            if key not in settings:
                continue
            value = settings[key]
            if type(value) not in (int, float) or not low <= value <= high:
                fail(where, f"{key} must be a number in {low}..{high}")

    if list(doc) != [
        key
        for key in (
            "format",
            "version",
            "name",
            "source",
            "settings",
            "blocks",
            "cables",
            "notes",
        )
        if key in doc
    ]:
        fail(where, "the file keys are out of order")

    cells = {}
    for block in doc["blocks"]:
        keys = ["cell", "unit", "effect", "bypass"]
        if "strip" in block:
            keys.append("strip")
        if list(block) != [*keys, "knobs"]:
            fail(where, "a block's keys are out of order")
        column = check_cell(block["cell"], where)
        if block["cell"] in HOST_CELLS:
            fail(where, f"{block['cell']} is a fixed cell")
        if not FIRST_BLOCK_COLUMN <= column <= LAST_BLOCK_COLUMN:
            fail(where, f"{block['cell']} is not a block column")
        if block["cell"] in cells:
            fail(where, f"{block['cell']} holds two blocks")
        if block["unit"] != unit_name:
            fail(where, f"a block names the unit {block['unit']!r}")
        if not isinstance(block["bypass"], bool):
            fail(where, f"{block['cell']} has no bypass flag")
        effect = catalog[unit_name].get(block["effect"])
        if effect is None:
            fail(where, f"{block['cell']} names the unknown effect {block['effect']!r}")
        if list(block["knobs"]) != [knob["field"] for knob in effect["knobs"]]:
            fail(
                where,
                f"{block['cell']} ({block['effect']}) does not hold every catalog knob",
            )
        for knob in effect["knobs"]:
            name = knob["field"]
            value = block["knobs"][name]
            if isinstance(value, bool) or not isinstance(value, int):
                fail(where, f"{block['cell']} {name} is not a raw integer")
            if not knob["min"] <= value <= knob["max"]:
                fail(
                    where,
                    f"{block['cell']} {block['effect']}.{name} is {value}, "
                    f"outside {knob['min']}..{knob['max']}",
                )
        cells[block["cell"]] = block

    seen = set()
    for cable in doc["cables"]:
        if cable.keys() - {"from", "to", "pins"}:
            fail(where, "a cable may name only from, to and pins")
        start, end = cable["from"], cable["to"]
        check_cell(start, where)
        check_cell(end, where)
        if start == end:
            fail(where, f"a cable runs {start} to itself")
        if end == INPUT:
            fail(where, f"a cable feeds {end}")
        if start == OUTPUT:
            fail(where, f"{start} feeds a cable")
        for cell in (start, end):
            if cell not in HOST_CELLS and cell not in cells:
                fail(where, f"the cable {start} -> {end} names the empty cell {cell}")

        if (start, end) in seen:
            fail(where, f"duplicate cable {start} -> {end}")
        seen.add((start, end))
        if cell_column(end) <= cell_column(start):
            fail(where, f"cable {start} -> {end} must go to a later column")


# --- one export --------------------------------------------------------------


def import_export(export, path, catalog, folder, names):
    unit_name = export.get("device")
    if not isinstance(unit_name, str) or not unit_name:
        fail(path, "the export names no device")
    if unit_name not in catalog:
        fail(path, f"the catalog holds no {unit_name} unit")
    firmware = export.get("firmware")
    if not isinstance(firmware, str) or not firmware:
        fail(path, "the export names no firmware")

    presets = export.get("presets") or []
    if not presets:
        fail(path, "no presets in export")
    for preset in export.get("skipped") or []:
        print(f"{path}: the export skipped {preset['id']}: {preset['reason']}")

    stats = Counter()
    stats["max_column"] = FIRST_BLOCK_COLUMN
    files = []

    for preset in presets:
        where = f"{path} preset {preset['id']!r} ({preset['name']})"

        if not available(preset["blocks"], catalog, where, unit_name):
            stats["unavailable"] += 1
            continue
        knobs = {}
        for block in preset["blocks"]:
            effect = catalog[unit_name][block["effect"]]
            knobs[block["id"]], missing = build_knobs(
                effect, block.get("knobs") or {}, where
            )
            stats["knobs_missing"] += len(missing)

        cells = place_blocks(preset, where)
        cables = build_cables(preset, cells)
        notes = build_notes(preset, cells, knobs, catalog[unit_name], where)
        name = factory_name(export, preset, where)
        doc = convert(preset, name, unit_name, firmware, knobs, cells, cables, notes)
        file = folder / f"{name}.json"
        if file.name.casefold() in names:
            fail(where, f"{file.name} is written twice")
        names.add(file.name.casefold())

        data = factory_bytes(doc)
        validate(json.loads(data), catalog, unit_name, file)
        files.append((file, data))

        stats["presets"] += 1
        stats["blocks"] += len(preset["blocks"])
        stats["cables"] += len(cables)
        stats["notes"] += len(notes)
        stats["bpm"] += "manual_bpm" in doc.get("settings", {})
        for row in ROW_NAMES:
            if any(cell.startswith(row) for cell in cells.values()):
                stats[f"row_{row}"] += 1
        if not any(cable["to"] == OUTPUT for cable in cables):
            stats["presets_without_out"] += 1

        fed = {cable["to"] for cable in cables}
        heard = sinks_reached(cables)
        idle = [
            block["id"] for block in preset["blocks"] if cells[block["id"]] not in heard
        ]
        if idle:
            stats["presets_with_idle_blocks"] += 1
            stats["idle_blocks"] += len(idle)
            if stats["idle_blocks"] <= 4:
                print(f"  {where}: stored blocks that reach no output: {idle}")
        silent = [
            block["id"] for block in preset["blocks"] if cells[block["id"]] not in fed
        ]
        if silent:
            stats["presets_with_silent_blocks"] += 1
            stats["silent_blocks"] += len(silent)
        for cell in cells.values():
            stats["max_column"] = max(stats["max_column"], cell_column(cell))

    print_summary(unit_name, folder, stats)
    return files


def sinks_reached(cables):
    """The cells with a path to Out."""
    reached = {OUTPUT}
    for _ in range(len(cables) + 1):
        grown = False
        for cable in cables:
            if cable["to"] in reached and cable["from"] not in reached:
                reached.add(cable["from"])
                grown = True
        if not grown:
            break
    return reached


def print_summary(unit_name, folder, stats):
    line = ", ".join(
        [
            f"{stats['presets']} presets",
            f"{stats['blocks']} blocks",
            f"{stats['cables']} cables",
            f"columns {FIRST_BLOCK_COLUMN}..{stats['max_column']}",
            (
                f"rows A/B/C/D {stats['row_A']}/{stats['row_B']}/"
                f"{stats['row_C']}/{stats['row_D']}"
            ),
            f"{stats['notes']} notes",
            f"{stats['bpm']} with a preset tempo",
        ]
    )
    print(f"{unit_name}: {line} -> {folder}")
    for count, what in (
        (stats["unavailable"], "presets omitted for unavailable effects"),
        (stats["silent_blocks"], "blocks no cable feeds"),
        (stats["idle_blocks"], "blocks that reach no output"),
        (stats["knobs_missing"], "knobs taken from the catalog default"),
        (stats["presets_without_out"], "presets with no cable to Out"),
    ):
        if count:
            print(f"  {count} {what}")


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Write the plugin's factory preset files from the libraries' exports."
    )
    parser.add_argument(
        "inputs", nargs="+", type=Path, help="device exports or, with --stage, preset folders"
    )
    parser.add_argument("--stage", action="store_true", help="copy checked-in presets")
    parser.add_argument(
        "--catalog",
        type=Path,
        default=Path("build/device-catalog.json"),
        help="full device catalog (default: build/device-catalog.json)",
    )
    parser.add_argument(
        "--out",
        type=Path,
        default=Path("presets"),
        help="the preset folder to write (default: presets)",
    )
    args = parser.parse_args(argv)

    files = []
    names = set()
    try:
        catalog = load_catalog(args.catalog)
        for path in args.inputs:
            if args.stage:
                files.extend(stage_presets(path, catalog, args.out, names))
            else:
                export = json.loads(path.read_text())
                files.extend(import_export(export, path, catalog, args.out, names))

        expected = {file for file, _ in files}
        stale = sorted(set(args.out.glob("*.json")) - expected)
        if stale:
            fail(stale[0], "not in these exports; use a separate output folder")

        args.out.mkdir(parents=True, exist_ok=True)
        with TemporaryDirectory(dir=args.out) as temp:
            for file, data in files:
                (Path(temp) / file.name).write_bytes(data)
            for file, _ in files:
                (Path(temp) / file.name).replace(file)
    except (PresetError, OSError, json.JSONDecodeError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1

    print(f"{len(files)} preset files under {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
