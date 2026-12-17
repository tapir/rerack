# /// script
# requires-python = ">=3.11"
# dependencies = []
# ///

"""Write or check the firmware's front-panel window for every knob word.

The table is the one `make check` compares the library's own windows with, so
it is kept in git while the WIZ is not. Run without `--check` to regenerate it
after a firmware or metadata change.
"""

import argparse
import struct
from pathlib import Path

from control_metadata import PANELS, labels, panel_bounds
from extract_wiz import ROOT, WIZ_PATH

MAGIC = b"R4KPB001"
RECORD = 16
OUT_PATH = ROOT / "tests" / "fixtures" / "panel-bounds.be32"


def rows(wiz: bytes) -> list[tuple[int, int, int, int]]:
    return [
        (index, word, *panel_bounds(wiz, panel, word))
        for index, panel in enumerate(PANELS)
        for word in sorted(labels(wiz, panel))
    ]


def encode(wiz: bytes) -> bytes:
    table = rows(wiz)
    data = bytearray(MAGIC) + struct.pack(">I", len(table))
    for index, word, low, high in table:
        data += struct.pack(">IIii", index, word, low, high)
    return bytes(data)


def decode(data: bytes) -> list[tuple[int, int, int, int]]:
    if data[: len(MAGIC)] != MAGIC or len(data) < len(MAGIC) + 4:
        raise ValueError("not a panel bounds table")
    (count,) = struct.unpack_from(">I", data, len(MAGIC))
    if len(data) != len(MAGIC) + 4 + count * RECORD:
        raise ValueError("the record count does not match the file size")
    start = len(MAGIC) + 4
    return [
        struct.unpack_from(">IIii", data, start + index * RECORD)
        for index in range(count)
    ]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wiz", type=Path, default=WIZ_PATH)
    parser.add_argument("--out", type=Path, default=OUT_PATH)
    parser.add_argument(
        "--check", action="store_true", help="compare the saved table with the WIZ"
    )
    args = parser.parse_args()
    wiz = args.wiz.read_bytes()
    current = rows(wiz)
    if not args.check:
        args.out.write_bytes(encode(wiz))
        print(f"{len(current)} knob windows written to {args.out}")
        return
    saved = decode(args.out.read_bytes())
    stale = 0
    for saved_row, candidate in zip(saved, current, strict=False):
        if saved_row != candidate:
            stale += 1
            print(
                f"{PANELS[candidate[0]].effect} word {candidate[1]}: "
                f"saved {saved_row[2]}..{saved_row[3]}, "
                f"the WIZ has {candidate[2]}..{candidate[3]}"
            )
    if stale or len(saved) != len(current):
        raise SystemExit(
            f"{args.out} holds {len(saved)} rows and the WIZ {len(current)}: "
            "run make record-panel-bounds"
        )
    print(f"{len(current)} knob windows match the WIZ: {args.out}")


if __name__ == "__main__":
    main()
