# Reverse-engineering workspace

The repository contains no Ensoniq firmware or documentation and no generated
artifact carrying firmware bytes. `make ghidra-prepare` builds the workspace
locally in gitignored paths.

## Downloaded inputs

`make ghidra-prepare` fetches and verifies these files into `downloads/`. The
firmware ZIP and manual use the Wayback captures first, with the original URLs
as fallbacks. `make firmware` runs only the download and ROM extraction step.

| File | Source | SHA-256 |
|---|---|---|
| `dp4_v115.zip` | [DP/4 v1.15 ROMs (Wayback)](https://web.archive.org/web/20240922074854id_/https://dbwbp.com/synthbin/Ensoniq%20DP4%20EPROM%20Firmware%20%28v1.15%29.zip) | `c5b41b43ca0b77615b48f8108ffd699ac557b5c23865d9aa96a0bc2ac6da5f94` |
| `dp4_manual.pdf` | [Musician's Manual v1.02 (Wayback)](https://web.archive.org/web/20240710085405id_/https://umlsrt.com/StudioDocuments/Ensoniq%20DP4%20Manual%20.pdf) | `667e3520412d9fca0f6e93396f1b286e8f9fbdfeaa60687d4ac9b20913c31240` |
| `es5510.pdf` | [ESP Specification Rev. 2.4](https://ccrma.stanford.edu/~dattorro/es5510searchable.pdf) | `0d3a8628a7604c65aa9cc1d6feb0b1f629cb3d0c980cc47f778aa79ec79080b7` |
| `dp4_schematics.pdf` | [DP/4 main-board schematics](https://audiopro.r-massive.com/Ensoniq/Schematics/Ensoniq%20DP4%20Schematics.pdf) | `a21e112216dad73204ecc239f2793efb3a780a07039bca629f8549efdbb0d9ae` |

If a download fails, put a matching file under any name in `downloads/` and
rerun the target. Verified files are cached under the names above.

The ZIP's two members are checked again as they are staged:

| ZIP member | Staged ROM | SHA-256 |
|---|---|---|
| `DP4_V115_os.bin` | `firmware/os_8000.bin` | `664c7c0f89ca9a4055bc5d19b84e5f561065dd44ee8dd3282f87ac2e1d7c2465` |
| `DP4_V115_ucode.bin` | `firmware/ucode.bin` | `392f689ef2b9b2fcdfe0ce021fc8b5ea04d609fe5ce1d4928f47a321d7311302` |

The OS is a 32 KiB HD6303 image at CPU addresses `$8000..$FFFF`; the other ROM
is 128 KiB of presets, ESP microcode and tables. The manual has an OCR text layer;
printed page N is PDF page N+16. Verify important OCR with `pdftoppm` page images.

## Generated layout

| Path | Content |
|---|---|
| `firmware/` | Hash-checked OS/ROM views and, once mapped, individual records plus `manifest.csv` |
| `asm/` | Address-correct HD6303 and per-algorithm ESP listings |
| `memory_map.csv` | Record source, processor, address, size and role |
| `entrypoints.csv` | Reset/vector/program entries and their evidence |
| `callgraph/` | Candidate direct host calls and unresolved/indirect-call limits |
| `seeds.csv` | Ghidra disassembly/function seeds |
| `ghidra/DP4.gpr` | PyGhidra-built HD6303 project, preserved on later runs |
| `ghidra_analysis/` | Exports written only when the project is built |
| `../build/ghidra/` | Raw-binary import guide and files |

`make ghidra-clean` removes generated records, listings, call graphs, CSV seeds
and `build/ghidra/`. It keeps downloads and the Ghidra project/exports. Never
delete an existing project to force a rebuild without explicit permission.

## Current workspace baseline

The workspace identifies 400 preset records and the 62-entry algorithm
descriptor table at OS `$CECB`; each descriptor names the algorithm's ESP load
stream (57 distinct streams), parameter list and table block. Each algorithm has
a canonical instruction image, an ESP listing and its raw typed stream
(`firmware/esp/`, `asm/esp/`), `firmware/algorithms.csv` lists the descriptors,
and the serial-I/O tail library every normal load copies into slots 79..85 is
extracted as `tail_library`. `algparams.py` decodes every parameter record (name,
window, value offset, program) into `firmware/algparams.json` and `.txt`; those
files and the ROM-bank-9 host listing `asm/ucode_bank9.asm` are generated
locally. With `pdftotext`, the manual cross-check is written to
`firmware/algparams_manual.txt`. MAME and Capstone agree on all 1,065 candidate
direct host-call edges; 97 mnemonic differences are valid HD6303 forms Capstone
leaves as data, with no conflicting decodes. The direct graph has 361 candidate functions and 2,413
seeds, including data misidentified by the linear sweep, so it is not a proven
function set.

The Ghidra `DP4.gpr` baseline has 10,391 instructions and 359 functions. Its
`os` block is exactly `$8000..$FFFF`; the HD6301 extension adds an internal-
register block. `build_ghidra.py` rejects a wrong base or an implausibly small
analysis result, and `make ghidra-prepare` preserves the project on later runs.

## Tools

- GNU Make, C17 and C++23 compilers, and Python 3.10+ with Capstone's Python
  bindings (`python3-capstone` on Debian/Ubuntu, `python-capstone` on Arch).
  Capstone's M680X 6301 mode provides the independent host cross-check.
- Poppler's `pdftotext` for the manual cross-check; `pdftoppm` for page images.
- The standalone disassembler builds automatically at `build/harness/unidasm`
  from the vendored MAME decoders. No MAME installation is needed. It accepts
  `-arch hd6301 -basepc 0x8000` for the OS and `-arch es5510 -basepc 0x0` for
  six-byte ESP words. Override `UNIDASM=` to use a full MAME `unidasm` instead.
- To also generate the Ghidra project, install Ghidra 12.2 with Ghidra-Rare's
  HC11 extension (`HD6301:BE:16:default`) and PyGhidra. `GHIDRA=` defaults to
  `/opt/ghidra`; `PYGHIDRA=` defaults to `~/.local/share/gmajor2/pyghidra/bin/python`.
  Without those tools, preparation still generates everything the harness needs
  and writes GUI import files in `build/ghidra/`.

## Emulator evidence and limits

Use MAME's BSD-3-Clause HD6303 (`m6801.cpp`, `m6800.cpp`, `6800ops.hxx`) and
ES5510 cores behind a minimal board shim. Keep licence headers. Apply the host
DADR/MEMSIZ correction from PR #16705 if the selected revision predates it and
the skip-timing correction from issue #16704, citing datasheet §5.1.3 and §3.3.3.
Host delay-memory access is allowed only while halted. Keep DOL truncation toward
negative infinity, confirmed on ES5510 rev 6 silicon in PR #15527 and restored by
PR #15537.

The open MAC-preload dependency behind the long SD-1 reverb tail is unresolved.
Bit-exactness is against the corrected core, not unverified silicon. Firmware ESP
test programs are harness checks and are not native effects.

Direct host call graphs omit indirect/computed calls, jump tables and embedded
data. Candidate call targets are not proven function boundaries. The ESP core,
algorithm extraction and all first-look addresses must be verified against the
ROMs and datasheet before native code relies on them.
