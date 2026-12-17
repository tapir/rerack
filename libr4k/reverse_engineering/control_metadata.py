# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Read v1.11 panel labels, control bounds and reference preset values as CSV."""

import argparse
import csv
import re
import struct
import sys
from pathlib import Path
from typing import NamedTuple

from build_workspace import preset_rows
from extract_wiz import WIZ_PATH


class Panel(NamedTuple):
    effect: str
    algorithm: int
    bounds: int
    pages: tuple[int, int]
    reference: int
    words: int


PANELS = (
    Panel("ambiator", 9, 0xD6C4C, (0xCEC80, 0xCEDD0), 0x0562D4, 9),
    Panel("dvr2", 7, 0xCC160, (0xC4200, 0xC43A0), 0x04EE94, 35),
    Panel("nonlin2", 8, 0xCEA6C, (0xC6A70, 0xC6CC0), 0x063754, 15),
    Panel("reverb4", 6, 0x210EA6, (0xC2550, 0xC2705), 0x04F094, 14),
    Panel("vss3", 4, 0xB3574, (0xAB590, 0xABC70), 0x04F294, 52),
    Panel("vss4", 2, 0x7355C, (0x6C720, 0x6CBB0), 0x0584D4, 34),
    Panel("vss4ts", 3, 0xB071C, (0xA8750, 0xA8CC8), 0x05FF14, 81),
)


def bounds_offset(address: int) -> int:
    if address < 0x21006A:
        return address - 0x8000
    return (0x5193C - 0x8000) + (address - 0x21006A)


def bounds(wiz: bytes, panel: Panel, word: int) -> tuple[int, int]:
    if panel.effect == "vss4ts":
        if word == 80:
            return 0, 1
        word %= 20
    return struct.unpack_from(">hh", wiz, bounds_offset(panel.bounds) + 4 * word)


def panel_bounds(wiz: bytes, panel: Panel, word: int) -> tuple[int, int]:
    if panel.effect == "nonlin2" and word in (10, 12):
        return 0, 19
    if panel.effect == "vss4ts" and word in (0, 20):
        return 0, 7
    return bounds(wiz, panel, word)


def labels(wiz: bytes, panel: Panel) -> dict[int, list[str]]:
    names: dict[int, list[str]] = {}
    for i in range(*panel.pages):
        algorithm, word = struct.unpack_from(">HH", wiz, i)
        if algorithm != panel.algorithm or word >= panel.words:
            continue
        label = wiz[i + 4 : i + 20].split(b"\0", 1)[0]
        if re.fullmatch(rb"[A-Za-z][A-Za-z0-9 /+_.-]{0,15}", label):
            value = label.decode("ascii")
            if value not in names.setdefault(word, []):
                names[word].append(value)
    return names


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    args = parser.parse_args()
    wiz = args.wiz.read_bytes()
    presets = {int(offset, 16): name for _, _, name, _, offset in preset_rows(wiz)}
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(
        ["effect", "word", "label", "min", "max", "reference_preset", "reference_word"]
    )
    for panel in PANELS:
        for word, names in sorted(labels(wiz, panel).items()):
            lo, hi = panel_bounds(wiz, panel, word)
            (value,) = struct.unpack_from(">h", wiz, panel.reference + 0x20 + 2 * word)
            writer.writerow(
                [
                    panel.effect,
                    word,
                    "/".join(names),
                    lo,
                    hi,
                    presets[panel.reference],
                    value,
                ]
            )


if __name__ == "__main__":
    main()
