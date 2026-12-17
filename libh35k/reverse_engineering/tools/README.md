# Reverse-engineering tools

## Disassembler CLIs

Both CLIs compile MAME's own disassembler sources unchanged against a small
header shim in `shim/`.

### `tms32010-dasm`

```
tms32010-dasm [--le] [--start WORDADDR] [--count N] [--origin WORDADDR] FILE
```

Reads 16-bit instruction words, big-endian by default (`--le` for low byte
first). `--origin` is the word address of the first word in the file
(default 0), `--start` is the first word address to print (default
`--origin`), and `--count` is the number of words to process. Output is
`AAAA: WWWW  mnemonic operands`; a two-word instruction prints both words.

### `m6809-dasm`

```
m6809-dasm [--origin ADDR] [--start OFFSET] [--count BYTES] FILE
```

`--origin` is the CPU address of file offset 0 (default 0), `--start` is a
byte offset into the file, and `--count` is a byte count. Output is
`AAAA: bytes  mnemonic operands`.  The MAME build includes the
`M6809_UNDOCUMENTED` level, so undocumented opcode aliases are decoded (for
example `NEGA` at `0x41`); capstone reports those as `FCB`.

## Building and checking

```sh
make -C reverse_engineering/tools
make -C reverse_engineering/tools check
```

Binaries go to `build/tools/`. The build uses
`g++ -std=c++17 -O2 -Wall -Wextra -Werror`. Two warnings in MAME's own
sources are suppressed per file: `-Wno-unused-parameter` on
`tms320c1x_dasm.cpp` (its `params` argument is unused) and
`-Wno-sign-compare` on `6x09dasm.cpp` (`int` loop against `size_t`).

`check_dasm.sh` generates small inputs and diffs the CLIs' output against
expected text, including the `NOP`/`ZAC`/`SOVM`/`B`/`LDPK`/`LAC`/`SACL`/
`SACH`/`LACK`/`MPYK` encodings and a 6809 sequence.

## Ghidra TMS320C1x language

```sh
reverse_engineering/tools/install_tms320c1x.sh
```

The script clones the pinned `coleleavitt/unlace` commit into
`~/.cache/h35k/unlace` (override with `UNLACE_CACHE`), copies
`specs/Ghidra/Processors/TMS320C1x` to
`/opt/ghidra/Ghidra/Processors/TMS320C1x` (override with `GHIDRA_DIR`),
adds the empty `Module.manifest` that makes Ghidra treat the directory as a
module, compiles both `.slaspec` files with `/opt/ghidra/support/sleigh`, and
runs a PyGhidra smoke test. The test loads `TMS320C1x:BE:16:default` and the
built-in `6809:BE:16:default`, disassembles the MAME test words and a short
6809 sequence, and prints the result. The script is idempotent.

The Python used is `~/.local/share/gmajor2/pyghidra/bin/python`
(PyGhidra 3.2.0); override with `PYGHIDRA_PYTHON`.

## Pinned upstream commits

| Project | Commit |
|---|---|
| MAME | `ecbaa509ee94411c1ff5cc392df3d783c8b445c3` |
| unlace | `09580b708393a8ed72c3807e4a43001f4d7cf943` |

## Vendored MAME files

See `../third_party/mame/README.md`. `jedutil` is not built: its
`ioprocs.h`/`plaparse.h` dependencies pull in the OSD file backend.
