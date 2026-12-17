#!/usr/bin/env python3
"""Generate the `src/dp4_param_tables*.c` lookup tables from ROM bank 9.

The host CPU turns a knob into ESP GPR words with a bytecode VM whose handlers
live in ROM bank 9, so bank 9 is also where the tables they index live. File
offset `o` of the microcode ROM maps to CPU address `$2000 + (o & 0x1fff)` while
that bank is selected (see `EFFECTS.md`), which puts bank 9 at file `0x12000`.

A handler reads its table index out of one byte of the unit's value array, so it
can reach 256 entries whatever the author meant; a clamped handler stops at the
byte its clamp allows, and an interpolating one also reads the entry after the
one it selects. Each array is therefore the byte range one handler can reach,
not just the intended table, and the comment on it gives the ROM address,
the entry size and the extent of the table the author wrote. Sizes are fixed
here rather than derived, because the next table's start is what bounds them and
that is read from the same ROM.

The five outputs are written by default; name one or more of them to rewrite
only those. Standard library only.
"""

import argparse
import sys
import textwrap
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
ROOT = RE_ROOT.parent
UCODE = RE_ROOT / "firmware" / "ucode.bin"
OUTPUT_DIR = ROOT / "src"
GENERATOR = "reverse_engineering/gen_param_tables.py"

# Bank 9 of the microcode ROM: 8 KiB at file 0x12000, CPU $2000..$3FFF.
BANK_FILE = 0x12000
BANK_CPU = 0x2000
BANK_SIZE = 0x2000

COLUMN_LIMIT = 100
BYTES_PER_LINE = 16


class Table(NamedTuple):
    """One array: where its first byte sits in bank 9 and the entries it holds.

    `entries` is the reach at `stride`, `authored` the entries the author wrote
    (`None` when the routine walks exactly `entries`), and `overrun` the bytes an
    interpolating read adds past the reach.
    """

    name: str
    cpu: int
    stride: int
    entries: int
    authored: int | None
    what: str
    overrun: int = 0


class Group(NamedTuple):
    name: str
    output: str
    include: str
    banner: str
    pad_rows: bool
    tables: tuple[Table, ...]


# The parameter VM's own tables. A handler can reach 256 entries whatever the
# author meant: $2803 runs into $2883 at entry 128, $305F's curve ends at $30E3.
BASE = Group(
    "base",
    "dp4_param_tables.c",
    "dp4_param.h",
    """\
Each array is the slice of ROM bank 9 the parameter VM handlers can index
(CPU window $2000..$3FFF, file offset 0x12000). A handler takes its index
from one byte of the unit's value array, so it reaches 256 entries at the
op's stride whatever the author meant, and the following tables are part
of that range.""",
    False,
    (
        Table(
            "dp4_param_tab_2302",
            0x2302,
            2,
            256,
            0x32,
            "16-bit entries rising from $0080 to $7fff at entry $31, the next table "
            "starting at entry $32",
        ),
        Table(
            "dp4_param_tab_2803",
            0x2803,
            1,
            256,
            0x80,
            "8-bit mix curve, the compressed one: 8 steps to $80 by entry $10, then "
            "slower to $ff at entry $7f",
        ),
        Table(
            "dp4_param_tab_2883",
            0x2883,
            1,
            256,
            0x80,
            "8-bit mix curve, the linear one: about 8 steps per entry to $ff at entry "
            "$3f, held there after",
        ),
        Table(
            "dp4_param_tab_2903",
            0x2903,
            1,
            256,
            0x80,
            "8-bit knob taper: entry $00 to $7f maps to $00..$ff, fast at first",
        ),
        Table(
            "dp4_param_tab_2983",
            0x2983,
            2,
            256,
            256,
            "16-bit level table the mix and $3c-style ops convert an index through",
        ),
        Table(
            "dp4_param_tab_305f",
            0x305F,
            3,
            256,
            44,
            "24-bit curve rising to $758129 at entry 43; the parameters at $ec87 and "
            "$f4f0 read it with op $3c",
        ),
        Table(
            "dp4_param_tab_30e3",
            0x30E3,
            3,
            256,
            32,
            "24-bit curve falling from $7fe446 at entry 0; op $3c sites at $f89b and "
            "$f8e5 read it",
        ),
        Table(
            "dp4_param_tab_3143",
            0x3143,
            3,
            256,
            30,
            "24-bit curve rising to $699e54 at entry 29; the parameter at $ec9a reads "
            "it with op $3c",
        ),
    ),
)

# Group 1 is ops $04..$12, $15, $19 and $1a: the value scalers, the table reads
# and the pair writes the reverbs, delays and modulation algorithms use, all at
# CPU $2000 + (file offset - 0x12000) in ROM bank 9.
OPS1 = Group(
    "ops1",
    "dp4_param_tables_ops1.c",
    "dp4_param_ops1.h",
    """\
Each array is the slice of ROM bank 9 the parameter VM handlers can index
(CPU window $2000..$3FFF, file offset 0x12000). A handler takes its index
from one byte of the unit's value array, so it reaches 256 entries at the
op's stride whatever the author meant, and the following tables are part
of that range.""",
    False,
    (
        Table(
            "dp4_param_ops1_tab_2002",
            0x2002,
            2,
            256,
            128,
            "16-bit entries rising from 0 to $7fff at entry 127, about 4% per entry",
        ),
        Table(
            "dp4_param_ops1_tab_2102",
            0x2102,
            2,
            256,
            128,
            "16-bit entries stepping by about $195 each to $7fff at entry 127; the "
            "pair ops read entry 254-index as the complement",
        ),
        Table(
            "dp4_param_ops1_tab_2202",
            0x2202,
            2,
            256,
            128,
            "16-bit entries rising from 0 to $7fff at entry 64 and held there through "
            "entry 127",
        ),
        Table(
            "dp4_param_ops1_tab_2366",
            0x2366,
            2,
            256,
            131,
            "16-bit entries rising from 5 to $fb7a at entry 130, the table at $246c "
            "following; op $08 reads it from the front below $82 and $66 entries in "
            "from $82 up",
        ),
    ),
)

# Group 2 is ops $1d..$2b. Its handlers live in bank 9 next to the tables they
# index, so one contiguous run of ROM is read as several overlapping curves: the
# clamp in the handler (`cmpb #imm` before the lookup) bounds most of them, and
# the interpolating ops also read the entry after the one they select.
OPS2 = Group(
    "ops2",
    "dp4_param_tables_ops2.c",
    "dp4_param_ops2.h",
    """\
The tables the parameter VM's second opcode group indexes, as bank 9 holds
them (CPU window $2000..$3FFF, file offset 0x12000). A handler clamps the
byte it reads out of the unit's value array, and the interpolating ops also
read the entry after the one they select, so each array is the byte range
that handler can reach and not the curve its author wrote.""",
    False,
    (
        Table(
            "dp4_param_ops2_tab_246c",
            0x246C,
            3,
            7,
            5,
            "24-bit curve falling from $7fff9c; op $1e clamps its knob at 5, so entry "
            "5 is the next table's first entry and entry 6 its second",
        ),
        Table(
            "dp4_param_ops2_tab_247b",
            0x247B,
            3,
            42,
            40,
            "24-bit curve rising from $800000 to $1796ea; op $1f clamps its knob at "
            "$28, one entry past the 40 it wrote",
        ),
        Table(
            "dp4_param_ops2_tab_24f3",
            0x24F3,
            3,
            17,
            16,
            "24-bit curve falling from $7fffff to $a446d7; op $20 clamps its knob at "
            "$10 and entry $11 is the next table's first entry",
        ),
        Table(
            "dp4_param_ops2_tab_2537",
            0x2537,
            2,
            36,
            35,
            "16-bit curve falling from $7fff to $0000; op $22 clamps its knob at $23 "
            "and entries $23 onward are the next table's",
        ),
        Table(
            "dp4_param_ops2_tab_25c3",
            0x25C3,
            3,
            29,
            19,
            "24-bit table of $200000, $040000 then a smooth rise to $7ff000; op $25 "
            "clamps its knob at $1c, so its last five entries are the $25fc curve",
        ),
        Table(
            "dp4_param_ops2_tab_25fc",
            0x25FC,
            3,
            256,
            5,
            "24-bit curve rising from $3896c0 into the $260b curve; op $23 does not "
            "clamp, so its knob reaches every entry",
        ),
        Table(
            "dp4_param_ops2_tab_260b",
            0x260B,
            3,
            256,
            12,
            "24-bit curve rising from $7c6df0 to $7fb3d4, the tail of the $25c3 one; "
            "op $24 does not clamp",
        ),
        Table(
            "dp4_param_ops2_tab_26ad",
            0x26AD,
            3,
            256,
            13,
            "24-bit curve falling from $03a83a to $000429; op $26 does not clamp",
        ),
        Table(
            "dp4_param_ops2_tab_276a",
            0x276A,
            3,
            26,
            26,
            "24-bit curve rising from $c00300 to $7fbe77; ops $27 and $28 clamp their "
            "index at $18 and read the entry after it, which ends exactly here",
        ),
        Table(
            "dp4_param_ops2_tab_27b8",
            0x27B8,
            3,
            26,
            25,
            "24-bit curve falling from $0008e1 through zero to $ffee43; ops $29 and "
            "$2a clamp their index at $18, so the entry after it is the $2803 curve",
        ),
    ),
)

# Group 3 is ops $2e, $2f, $32..$39: the curve reads, the on/off word and the
# Dual Delay time the sample-and-hold, filter, expander and delay algorithms use.
# The two interpolating reads ($3626) also read one entry past the index they
# were given, so those arrays carry the extra three bytes. A reach that is not a
# whole line is padded with the bytes that follow it in ROM, so every array is a
# whole number of 16-byte lines and the formatter's packing is unambiguous.
OPS3 = Group(
    "ops3",
    "dp4_param_tables_ops3.c",
    "dp4_param_ops3.h",
    """\
Each array is the slice of ROM bank 9 the parameter VM handlers can index
(CPU window $2000..$3FFF, file offset 0x12000). An unclamped handler takes
its index from one byte of the unit's value array, so it reaches 256
entries whatever the author meant, and the following tables are part of
that range; the interpolating reads also look one entry past the index.""",
    True,
    (
        Table(
            "dp4_param_ops3_tab_2364",
            0x2364,
            2,
            256,
            133,
            "$7fff at entry 0, then a curve rising from 5 to $fb7a at entry 131 and "
            "$7fff at entry 132, the table at $246c following",
        ),
        Table(
            "dp4_param_ops3_tab_2526",
            0x2526,
            3,
            6,
            6,
            "24-bit entries falling from $7fdfe3 to $4e147b at entry 4, entry 5 "
            "being the head of $2535's table",
            overrun=3,
        ),
        Table(
            "dp4_param_ops3_tab_2535",
            0x2535,
            2,
            36,
            36,
            "$7fff at entries 0 and 1, then a curve falling to $0333 at entry 34 "
            "and $0000 at entry 35",
        ),
        Table(
            "dp4_param_ops3_tab_2537",
            0x2537,
            2,
            256,
            35,
            "$2535's curve without its second $7fff, from $7fff at entry 0 down to "
            "$0000 at entry 34, the table at $257d following",
        ),
        Table(
            "dp4_param_ops3_tab_257d",
            0x257D,
            2,
            36,
            35,
            "16-bit entries rising from $0100 to $7fff at entry 34, the table at "
            "$25c3 following",
        ),
        Table(
            "dp4_param_ops3_tab_2ec1",
            0x2EC1,
            3,
            256,
            41,
            "24-bit entries rising from 0 to $724dd1 at entry 40, $2f3c's curve "
            "following at entry 41",
            overrun=3,
        ),
        Table(
            "dp4_param_ops3_tab_2f3c",
            0x2F3C,
            3,
            256,
            96,
            "24-bit entries falling from $7b3be1 to $80 at entry 95, the curve at "
            "$305c following",
        ),
    ),
)

# Group 4 is what the bank 9 host routines op $02 tail-calls read, the tables the
# parameter records of algorithms 11 and 16 name.
OPS4 = Group(
    "ops4",
    "dp4_param_tables_ops4.c",
    "dp4_param_ops4.h",
    """\
The tables the bank 9 host routines op $02 tail-calls read, as bank 9 holds
them (CPU window $2000..$3FFF, file offset 0x12000). A stream's tag byte,
count and terminator are not here, only the entries the loader walks.""",
    False,
    (
        Table(
            "dp4_param_ops4_tab_2b7f",
            0x2B7F,
            2,
            201,
            None,
            "the beat period in milliseconds, 60000/bpm truncated to a whole one, for "
            "the Internal Clock Tempo knob's 201 positions, bpm 50..250",
        ),
        Table(
            "dp4_param_ops4_tab_2d11",
            0x2D11,
            1,
            12,
            None,
            "the TempoDelayTime note index as a multiplier, 8 for a 1/32 note to 128 "
            "for a whole one",
        ),
        Table(
            "dp4_param_ops4_stream_37fc",
            0x37FF,
            1,
            20,
            None,
            "the five select-plus-24-bit-value entries of the stream at $37fc, the "
            "slow speed's motor words",
        ),
        Table(
            "dp4_param_ops4_stream_3814",
            0x3817,
            1,
            20,
            None,
            "the same for the stream at $3814, the fast speed's",
        ),
    ),
)

GROUPS = {group.name: group for group in (BASE, OPS1, OPS2, OPS3, OPS4)}


def read_bank9(ucode: Path) -> bytes:
    data = ucode.read_bytes()
    if len(data) != 0x20000:
        sys.exit(f"{ucode}: {len(data)} bytes, expected the 128 KiB microcode ROM")
    return data[BANK_FILE : BANK_FILE + BANK_SIZE]


def table_bytes(bank: bytes, table: Table, pad_rows: bool) -> bytes:
    count = table.stride * table.entries + table.overrun
    if pad_rows:
        count = -(-count // BYTES_PER_LINE) * BYTES_PER_LINE
    start = table.cpu - BANK_CPU
    if start + count > len(bank):
        sys.exit(f"{table.name}: ${table.cpu:04x} plus {count} bytes leaves bank 9")
    return bank[start : start + count]


def bytes_per_line(count: int) -> int:
    """The widest even split of `count` items that fits the column limit.

    clang-format balances a braced list that does not fit on one line instead of
    filling each line, so a fixed 16 per line only survives `make format` while the
    last line is not much shorter than the others.
    """
    lines = -(-count // BYTES_PER_LINE)
    return -(-count // lines)


def table_note(table: Table) -> list[str]:
    """The comment on one array: its ROM address, authored extent and contents."""
    authored = table.entries if table.authored is None else table.authored
    plural = "" if table.stride == 1 else "s"
    note = (
        f"/* ${table.cpu:04x}, {authored} entries of "
        f"{table.stride} byte{plural}: {table.what}. */"
    )
    return textwrap.wrap(note, width=COLUMN_LIMIT, subsequent_indent=" * ")


def render(group: Group, bank: bytes) -> str:
    lines = [
        f"/* Generated by {GENERATOR} from",
        " * reverse_engineering/firmware/ucode.bin; do not edit.",
        " *",
        *(f" * {text}" for text in group.banner.splitlines()),
        " */",
        "",
        "#include <stdint.h>",
        "",
        f'#include "{group.include}"',
        "",
    ]
    for table in group.tables:
        data = table_bytes(bank, table, group.pad_rows)
        lines.extend(table_note(table))
        lines.append(f"const uint8_t {table.name}[{len(data)}] = {{")
        width = bytes_per_line(len(data))
        for offset in range(0, len(data), width):
            chunk = " ".join(f"0x{byte:02x}," for byte in data[offset : offset + width])
            lines.append(f"    {chunk}")
        lines.append("};")
        lines.append("")
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "group",
        nargs="*",
        choices=tuple(GROUPS),
        metavar="GROUP",
        help=f"the tables to write, from {', '.join(GROUPS)} (default: all of them)",
    )
    parser.add_argument("--ucode", type=Path, default=UCODE, help="the microcode ROM")
    parser.add_argument(
        "--output-dir", type=Path, default=OUTPUT_DIR, help="where the C files go"
    )
    args = parser.parse_args()

    bank = read_bank9(args.ucode)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    for name in args.group or GROUPS:
        path = args.output_dir / GROUPS[name].output
        path.write_text(render(GROUPS[name], bank))


if __name__ == "__main__":
    main()
