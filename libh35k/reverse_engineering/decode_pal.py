#!/usr/bin/env python3
"""Decode a PAL16L8 JEDEC fuse map into PALASM-like equations.

The fuse array is the standard 2048-fuse PAL16L8 map: 64 rows of 32 columns,
one group of eight rows per output pin 19..12. A group's first row is the
output-enable product term, the seven after it are the sum-of-products terms.
Outputs are active low, so each equation is written as `/P19 = ...`.
"""

import argparse
import sys
from dataclasses import dataclass
from pathlib import Path

# The pin each pair of fuse columns reads, true then complement; the array is not
# in pin order (MAME's jedutil, pal16l8pinfusecolumns).
COLUMN_PINS = (2, 1, 3, 18, 4, 17, 5, 16, 6, 15, 7, 14, 8, 13, 9, 11)
OUTPUT_PINS = (19, 18, 17, 16, 15, 14, 13, 12)
ROWS = 64
COLUMNS = 32
FUSES = ROWS * COLUMNS


@dataclass(frozen=True)
class Output:
    pin: int
    enable: list[str] | None
    terms: list[list[str]]


def read_fuses(path: Path) -> list[str]:
    fuses: dict[int, str] = {}
    for raw in path.read_text().splitlines():
        line = raw.strip()
        if not line.startswith("L"):
            continue
        address, bits = line[1:].split(None, 1)
        bits = bits.rstrip("*")
        if len(bits) != COLUMNS:
            raise SystemExit(f"{path}: row 0x{int(address):04X} has {len(bits)} bits")
        fuses[int(address)] = bits
    expected = list(range(0, FUSES, COLUMNS))
    if sorted(fuses) != expected:
        missing = sorted(set(expected) - set(fuses))
        raise SystemExit(f"{path}: fuse rows missing at {missing[:4]}")
    return [fuses[address] for address in expected]


def product(row: str) -> list[str] | None:
    """The literals of one product term; None when both polarities are fused."""
    literals = []
    for index, pin in sorted(enumerate(COLUMN_PINS), key=lambda column: column[1]):
        true_bit, complement_bit = row[2 * index], row[2 * index + 1]
        if true_bit == "0" and complement_bit == "0":
            return None
        if true_bit == "0":
            literals.append(f"P{pin}")
        elif complement_bit == "0":
            literals.append(f"/P{pin}")
    return literals


def decode_rows(rows: list[str]) -> list[Output]:
    if len(rows) != ROWS or any(len(row) != COLUMNS for row in rows):
        raise SystemExit("not a 2048-fuse PAL16L8 map")
    outputs = []
    for index, pin in enumerate(OUTPUT_PINS):
        group = rows[index * 8 : (index + 1) * 8]
        terms = [
            term for term in (product(row) for row in group[1:]) if term is not None
        ]
        outputs.append(Output(pin, product(group[0]), terms))
    return outputs


def _term_text(term: list[str]) -> str:
    return " * ".join(term) if term else "VCC"


def _sum_text(terms: list[list[str]]) -> str:
    return " + ".join(_term_text(term) for term in terms) if terms else "GND"


def format_output(output: Output) -> str:
    enable = (
        "VCC"
        if output.enable == []
        else _sum_text([output.enable])
        if output.enable
        else "GND"
    )
    lines = [
        f"P{output.pin}.OE = {enable}",
        f"/P{output.pin} = {_sum_text(output.terms)}",
    ]
    if output.enable is None:
        lines.append(f"; P{output.pin} is used as an input only")
    return "\n".join(lines)


def decode_file(path: Path) -> str:
    _self_check()
    outputs = decode_rows(read_fuses(path))
    lines = [
        f"; {path.name}, PAL16L8 (JEDEC from PG4UW)",
        "; Active-low outputs; product terms use pin names P1..P19.",
        "",
    ]
    for output in outputs:
        lines.extend((format_output(output), ""))
    return "\n".join(lines).rstrip() + "\n"


def _row_with(literals: tuple[int, ...], *, default: str = "1") -> str:
    row = [default] * COLUMNS
    for pin, inverted in literals:
        index = COLUMN_PINS.index(pin) * 2 + (1 if inverted else 0)
        row[index] = "0"
    return "".join(row)


def _self_check() -> None:
    rows = ["0" * COLUMNS] * ROWS
    rows[0] = "1" * COLUMNS
    rows[1] = _row_with(((1, False), (2, True)))
    rows[9] = "".join("0" if column in (2, 7) else "1" for column in range(COLUMNS))
    outputs = decode_rows(rows)
    if format_output(outputs[0]) != "P19.OE = VCC\n/P19 = P1 * /P2":
        raise SystemExit("PAL16L8 decoder self-check failed for P19")
    if outputs[1].terms != [["P1", "/P18"]]:
        raise SystemExit("PAL16L8 decoder self-check failed for the fuse columns")
    if (
        format_output(outputs[7])
        != "P12.OE = GND\n/P12 = GND\n; P12 is used as an input only"
    ):
        raise SystemExit("PAL16L8 decoder self-check failed for P12")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("jed", type=Path)
    parser.add_argument("--output", type=Path)
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    text = decode_file(args.jed)
    if args.output is None:
        print(text, end="")
    else:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
