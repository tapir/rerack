# Reverse-engineering workspace

The repository holds neither Eventide's firmware nor the manuals nor any analysis
output that carries the firmware's bytes. `make ghidra-prepare` downloads the
firmware set's zip, the user's manual and the H3000 service manual into
`downloads/`, and builds this workspace locally into gitignored paths:

1. `prepare_firmware.py` downloads the firmware set and both manuals into
   `downloads/`, verifies each by size and SHA-256, extracts the twelve chip images
   into `firmware/`, checks the ROM3/ROM4 label checksums, prints every ROM and
   16 KiB page byte sum, and splits the ROMs into page files, page segments and
   decoded boot PROMs under `firmware/`, with `manifest.csv` and `checksums.csv`.
2. `make dasm-tools` builds the disassemblers. `build_workspace.py` recursively
   disassembles the 6809 records and DSP programs,
   writes every 6809 byte it cannot reach as `fcb` data, and writes the memory map,
   entry points, segment table, direct call graph, Ghidra seeds and PAL16L8
   equations.
3. `build_ghidra.py` builds the analysed Ghidra project once with PyGhidra. An
   existing project is kept, since it may hold your own analysis.

| Path | Content |
|---|---|
| `downloads/` | `H3500_DFX.zip` (the firmware set), `h3500.pdf` (user's manual), `H3000-Service.pdf` (service manual) |
| `firmware/` | the twelve extracted chip images, page files, DSP program files, decoded boot PROMs, `manifest.csv`, `checksums.csv` |
| `asm/<record>.asm` | 6809 disassembly at CPU address; `asm/dsp_*.asm` and `asm/boot_pel*.asm` for TMS32010 |
| `segments.csv` | one row per page segment: ROM, page offset, segment offset, tag, length, kind |
| `memory_map.csv` | one row per page, segment, DSP program and boot PROM |
| `entrypoints.csv` | vector, known-routine and 6809 code-segment entries with evidence |
| `seeds.csv` | vector, code-segment and linear-sweep seeds for Ghidra |
| `callgraph/direct_calls.csv` | direct 6809 `jsr`/`bsr`/`lbsr`/`jmp` and DSP `call`/branch sites |
| `callgraph/functions.csv` | candidate targets with their incoming direct-call count |
| `callgraph/direct_calls.dot` | the same graph as Graphviz source (not rendered) |
| `pal/<chip>.eqn` | decoded PAL16L8 output-enable and sum-of-products equations |
| `ghidra/H3500.gpr` | the Ghidra project |
| `ghidra_analysis/` | functions, calls, memory blocks and key instructions exported from it |

`make ghidra-clean` removes `firmware/`, `asm/`, `callgraph/`, `pal/`, `segments.csv`,
and the other generated CSVs; it keeps `downloads/`, the Ghidra project and
`ghidra_analysis/`. The next `make ghidra-prepare` rebuilds the removed files from
`downloads/` without the network. To rebuild the project, delete `ghidra/` and
`ghidra_analysis/` yourself.

## Inputs and checksums

`prepare_firmware.py` downloads these three files; the SHA-256 values are in the
script.

| Download | Size | Role |
|---|---:|---|
| `H3500_DFX.zip` | 204 715 | the firmware set; its twelve members are below |
| `h3500.pdf` | 46 595 033 | user's manual |
| `H3000-Service.pdf` | 7 209 891 | H3000 service manual |

The zip's twelve members, extracted into `firmware/`:

| Member | Size | Role |
|---|---:|---|
| `OPSYS_2.17_ROM1.U53` | 65 536 | 6809 OS 2.17 |
| `H3500_1.0_ROM2.U252` | 262 144 | effect ROM, 1.0 |
| `215031-A_5D00_ROM3-22.U253` | 262 144 | effect ROM, label checksum `0x5D00` |
| `215033-A_A500_ROM4.U251` | 131 072 | effect ROM, label checksum `0xA500` |
| `PROMSL{1,2,3}{A,B}.U*` | 32 each | boot PROMs for the three DSPs |
| `PALS{1-4.U56,2-6.U103}.jed` | 2 909 each | PAL16L8B fuse maps |

The whole-ROM 16-bit byte sums are ROM1 `0x8200`, ROM2 `0x0C00`, ROM3 `0x5D00`
and ROM4 `0xA500`; ROM3 and ROM4 match the checksums printed on their labels. Every
page sum is in `firmware/checksums.csv`.

If any of the three downloads fails, the script lists the missing file with its
size and SHA-256. Put it into `downloads/` under any name; a file counts when its
SHA-256 matches. In a terminal the script waits for Enter, otherwise run the make
target again.

## Page segments

Every 16 KiB page with an `AA55` signature is a chain of tagged segments. A segment
starts with an 8-byte header: tag (u16 BE), length (u16 BE, including the header),
then four bytes. The chain starts with tag `0xAA55`, length 8, and ends with tag
`0xFFFF`, length 8; the next segment starts at this segment's offset plus length.
Segments never cross a page boundary in this set.

Segment kinds:

- `dsp-program`: tag low byte `0x10..0x1F`, payload starts with big-endian start
  word `0x0800` followed by TMS32010 instruction words. Tags include `7210..7212`,
  `0110..0112`, `0410`, `1410..1412`, `1E10..1E12`, `2810..2812`, `7A10..7A15`,
  `7810..7812`, plus `FE1E`, `0812` and `0012`. Ultra-Tap loads tags `0110..0112`
  from ROM4 page 0x00000, not from its own page, so the programs are a shared
  library looked up by tag.
- `code`: `0xNN01` and other `0xNN0k` with `k < 0x10` for `NN = 0x64..0x7B` (for
  example `6902`, `6502`, `7001..7005`, `7701..7702`, `7801..7806`).
- `descriptor`: `0xNN00` for the same `NN` range.
- `program-record`: tags `0xC8xx..0xCBxx`; payload starts with the algorithm code
  tag and a 16-byte name.
- `record`: `0x96xx..0xC7xx` tags in ROM3 0x30000..0x3FFFF, kind unknown.
- `header` (`0xAA55`), `end` (`0xFFFF`) and `unknown` for the ROM1 `F806`, `FFF0`
  and `FFF1` segments.

`segments.csv` has 935 rows (39 page headers, 39 ends, 72 DSP programs, 52 code,
35 descriptors, 645 program records, 50 records and 3 unknown segments). The OS
finds a segment by tag with `$885D` across the pages in the `$FF52` walk order,
first match wins; `$893A` can continue a segment into the next page in that walk
order, which is why the parser fails loudly if a segment ever crosses a page.

## Boot PROMs

The A and B PROM bytes are decoded into `boot_pel1.bin` .. `boot_pel3.bin` as 32
big-endian words. For program word `w`, the chip address is
`sum(((w >> perm[i]) & 1) << i)` with `perm = [2, 1, 3, 0, 4]`. A bits 0..7 drive
D11, D12, D0, D9, D13, D10, D1, D8; B bits 0..7 drive D6, D14, D2, D15, D3, D7,
D4, D5. The script asserts the fill pair `0xBB`/`0x22` is `0x7F80`, words 0..1 are
`F900 0004`, words 0x16..0x17 are `F900 0800`, and word 4 is `0x7E01`, `0x7E02`
or `0x7E03` for the three DSPs.

## Firmware records

Page records are named `<rom>_<offset>_t<type>_s<sub>.bin`; `t` and `s` are the
first real segment's tag bytes. Fill and empty pages are listed but not written.
`bank` is empty: the split reads the ROM files alone, and the bank bytes are in
the OS's page list at `$FF52` (`EFFECTS.md`). DSP
program files are named `dsp_<tag>_<rom>_<absolute offset>.bin` and contain the
instruction words after the start word.

| File | Source | Offset | CPU | Kind | Type | Sub |
|---|---|---|---:|---|---|---:|---:|
| `rom1_00000_os.bin` | OPSYS_2.17_ROM1.U53 | 0x00000 | 0x8000 | os | 0xfe | 0x1e |
| `rom1_08000_tf8_s03.bin` | OPSYS_2.17_ROM1.U53 | 0x08000 | 0x0000 | code | 0xf8 | 0x03 |
| `rom1_0c000_fill.bin` | OPSYS_2.17_ROM1.U53 | 0x0c000 | – | fill (not written) | – | – |
| `rom2_00000_t72_s00.bin` | H3500_1.0_ROM2.U252 | 0x00000 | 0x0000 | code | 0x72 | 0x00 |
| `rom2_04000_t74_s00.bin` | H3500_1.0_ROM2.U252 | 0x04000 | 0x0000 | code | 0x74 | 0x00 |
| `rom2_08000_t75_s00.bin` | H3500_1.0_ROM2.U252 | 0x08000 | 0x0000 | code | 0x75 | 0x00 |
| `rom2_0c000_t76_s00.bin` | H3500_1.0_ROM2.U252 | 0x0c000 | 0x0000 | code | 0x76 | 0x00 |
| `rom2_10000_tc9_s64.bin` | H3500_1.0_ROM2.U252 | 0x10000 | 0x0000 | presets | 0xc9 | 0x64 |
| `rom2_14000_tc9_saf.bin` | H3500_1.0_ROM2.U252 | 0x14000 | 0x0000 | presets | 0xc9 | 0xaf |
| `rom2_18000_tca_s1e.bin` | H3500_1.0_ROM2.U252 | 0x18000 | 0x0000 | presets | 0xca | 0x1e |
| `rom2_1c000_fill.bin` | H3500_1.0_ROM2.U252 | 0x1c000 | – | fill (not written) | – | – |
| `rom2_20000_t6b_s00.bin` | H3500_1.0_ROM2.U252 | 0x20000 | 0x0000 | code | 0x6b | 0x00 |
| `rom2_24000_t69_s02.bin` | H3500_1.0_ROM2.U252 | 0x24000 | 0x0000 | code | 0x69 | 0x02 |
| `rom2_28000_t65_s02.bin` | H3500_1.0_ROM2.U252 | 0x28000 | 0x0000 | code | 0x65 | 0x02 |
| `rom2_2c000_t6c_s00.bin` | H3500_1.0_ROM2.U252 | 0x2c000 | 0x0000 | code | 0x6c | 0x00 |
| `rom2_30000_t70_s00.bin` | H3500_1.0_ROM2.U252 | 0x30000 | 0x0000 | code | 0x70 | 0x00 |
| `rom2_34000_t6f_s00.bin` | H3500_1.0_ROM2.U252 | 0x34000 | 0x0000 | code | 0x6f | 0x00 |
| `rom2_38000_t77_s00.bin` | H3500_1.0_ROM2.U252 | 0x38000 | 0x0000 | code | 0x77 | 0x00 |
| `rom2_3c000_t73_s00.bin` | H3500_1.0_ROM2.U252 | 0x3c000 | 0x0000 | code | 0x73 | 0x00 |
| `rom3_00000_t7a_s01.bin` | 215031-A_5D00_ROM3-22.U253 | 0x00000 | 0x0000 | code | 0x7a | 0x01 |
| `rom3_04000_t7a_s00.bin` | 215031-A_5D00_ROM3-22.U253 | 0x04000 | 0x0000 | code | 0x7a | 0x00 |
| `rom3_08000_t7b_s01.bin` | 215031-A_5D00_ROM3-22.U253 | 0x08000 | 0x0000 | code | 0x7b | 0x01 |
| `rom3_0c000_t7b_s00.bin` | 215031-A_5D00_ROM3-22.U253 | 0x0c000 | 0x0000 | code | 0x7b | 0x00 |
| `rom3_10000_tcb_s00.bin` | 215031-A_5D00_ROM3-22.U253 | 0x10000 | 0x0000 | presets | 0xcb | 0x00 |
| `rom3_14000_tcb_s21.bin` | 215031-A_5D00_ROM3-22.U253 | 0x14000 | 0x0000 | presets | 0xcb | 0x21 |
| `rom3_18000_tcb_s42.bin` | 215031-A_5D00_ROM3-22.U253 | 0x18000 | 0x0000 | presets | 0xcb | 0x42 |
| `rom3_1c000_tc9_s19.bin` | 215031-A_5D00_ROM3-22.U253 | 0x1c000 | 0x0000 | presets | 0xc9 | 0x19 |
| `rom3_20000_tca_s96.bin` | 215031-A_5D00_ROM3-22.U253 | 0x20000 | 0x0000 | presets | 0xca | 0x96 |
| `rom3_24000_t78_s01.bin` | 215031-A_5D00_ROM3-22.U253 | 0x24000 | 0x0000 | code | 0x78 | 0x01 |
| `rom3_28000_t78_s10.bin` | 215031-A_5D00_ROM3-22.U253 | 0x28000 | 0x0000 | code | 0x78 | 0x10 |
| `rom3_2c000_t78_s06.bin` | 215031-A_5D00_ROM3-22.U253 | 0x2c000 | 0x0000 | code | 0x78 | 0x06 |
| `rom3_30000_tc8_s47.bin` | 215031-A_5D00_ROM3-22.U253 | 0x30000 | 0x0000 | presets | 0xc8 | 0x47 |
| `rom3_34000_tc8_s51.bin` | 215031-A_5D00_ROM3-22.U253 | 0x34000 | 0x0000 | presets | 0xc8 | 0x51 |
| `rom3_38000_tc8_sc2.bin` | 215031-A_5D00_ROM3-22.U253 | 0x38000 | 0x0000 | presets | 0xc8 | 0xc2 |
| `rom3_3c000_tc8_sa6.bin` | 215031-A_5D00_ROM3-22.U253 | 0x3c000 | 0x0000 | presets | 0xc8 | 0xa6 |
| `rom4_00000_t6b_s00.bin` | 215033-A_A500_ROM4.U251 | 0x00000 | 0x0000 | code | 0x6b | 0x00 |
| `rom4_04000_t69_s02.bin` | 215033-A_A500_ROM4.U251 | 0x04000 | 0x0000 | code | 0x69 | 0x02 |
| `rom4_08000_t65_s02.bin` | 215033-A_A500_ROM4.U251 | 0x08000 | 0x0000 | code | 0x65 | 0x02 |
| `rom4_0c000_t6c_s00.bin` | 215033-A_A500_ROM4.U251 | 0x0c000 | 0x0000 | code | 0x6c | 0x00 |
| `rom4_10000_tca_s64.bin` | 215033-A_A500_ROM4.U251 | 0x10000 | 0x0000 | presets | 0xca | 0x64 |
| `rom4_14000_tc8_s00.bin` | 215033-A_A500_ROM4.U251 | 0x14000 | 0x0000 | presets | 0xc8 | 0x00 |
| `rom4_18000_empty.bin` | 215033-A_A500_ROM4.U251 | 0x18000 | – | empty (not written) | – | – |
| `rom4_1c000_empty.bin` | 215033-A_A500_ROM4.U251 | 0x1c000 | – | empty (not written) | – | – |
| `boot_pel1.bin` | PROMSL1B.U114 | – | 0x0000 | boot-prom | – | – |
| `boot_pel2.bin` | PROMSL2B.U124 | – | 0x0000 | boot-prom | – | – |
| `boot_pel3.bin` | PROMSL3B.U134 | – | 0x0000 | boot-prom | – | – |

ROM2 `0x20000..0x2FFFF` repeats ROM4 `0x00000..0x0FFFF`: page and matching segment
records carry `duplicate_of` naming the ROM4 record. The `0x69`/2 page differs at
`0x2422A` and `0x24230` (ROM2 values `F6` and `0A`, ROM4 values `F5` and `0B`); the
other three pages are byte-identical.

## Addresses

- ROM1 `0x0000..0x7FFF` is the fixed CPU view at `$8000..$FFFF`; its vectors are at
  `$FFF2..$FFFF`. SWI, SWI2 and SWI3 point to `$6700`, `$6780` and `$67C0` in RAM,
  so reset, IRQ, NMI and FIRQ seed OS disassembly. The service table at
  `$FC00..$FED1` is verified: every word `$FC00..$FED0` points into `$8400..$FFFF`,
  `$FED2` starts `PSHS A,B,X,Y`, and every slot seeds its target as a `service`
  entry with the slot address as evidence. `$88D6` is also a known routine.
- ROM1 `0x8000..0xBFFF` is the banked OS page; `0xA000..0xBFFF` is fill.
- Effect ROM pages are 16 KiB and appear at CPU `$0000..$3FFF`. A 6809 code segment
  is disassembled with the whole page mapped at `$0000`, seeded at the segment's
  payload address (segment offset plus the 8-byte header). A `jsr [$FCxx]` resolves
  through the service table, and inline argument bytes are skipped by the same rules
  as in the OS.
- `asm/<record>.asm` prints reached instructions; unreached bytes are `fcb` lines of
  16 bytes. A page with no known code segment gets a whole-page linear sweep marked
  `; linear sweep, unverified`.
- `INLINE_ARGS` in `build_workspace.py` is the audited table of inline formats:
  fixed byte counts, `$FFFF`-terminated tables, the `$0000/$FFFF` dispatcher, and
  count-prefixed cases. The first field of each rule is its format string; calls
  through `lbsr`, `bsr`, `jsr` and `jsr [$FCxx]` use it.

## Disassembly coverage

`build_workspace.py` prints every 6809 record's instruction count and the share of
its bytes decoded as code. The OS listing reaches 6,466 instructions; the rows
below are the current portable listings.

| Record | Instructions | Code bytes | Code share |
|---|---:|---:|---:|
| `rom1_00000_os` | 6466 | 15107 | 46.1% |
| `rom1_08000_tf8_s03` | 32 | 91 | 0.6% |
| `rom2_00000_t72_s00` | 875 | 2527 | 15.4% |
| `rom2_04000_t74_s00` | 1088 | 3176 | 19.4% |
| `rom2_08000_t75_s00` | 850 | 2498 | 15.2% |
| `rom2_0c000_t76_s00` | 969 | 2645 | 16.1% |
| `rom2_20000_t6b_s00` | 639 | 1913 | 11.7% |
| `rom2_24000_t69_s02` | 1565 | 4512 | 27.5% |
| `rom2_28000_t65_s02` | 1204 | 3395 | 20.7% |
| `rom2_2c000_t6c_s00` | 579 | 1648 | 10.1% |
| `rom2_30000_t70_s00` | 1017 | 2722 | 16.6% |
| `rom2_34000_t6f_s00` | 840 | 2412 | 14.7% |
| `rom2_38000_t77_s00` | 630 | 1800 | 11.0% |
| `rom2_3c000_t73_s00` | 313 | 881 | 5.4% |
| `rom3_00000_t7a_s01` | 1698 | 4727 | 28.9% |
| `rom3_04000_t7a_s00` | 6303 | 15792 | 96.4% |
| `rom3_08000_t7b_s01` | 1812 | 4920 | 30.0% |
| `rom3_0c000_t7b_s00` | 6303 | 15622 | 95.3% |
| `rom3_24000_t78_s01` | 1080 | 3344 | 20.4% |
| `rom3_28000_t78_s10` | 6444 | 15325 | 93.5% |
| `rom3_2c000_t78_s06` | 11 | 29 | 0.2% |
| `rom4_00000_t6b_s00` | 639 | 1913 | 11.7% |
| `rom4_04000_t69_s02` | 1565 | 4512 | 27.5% |
| `rom4_08000_t65_s02` | 1204 | 3395 | 20.7% |
| `rom4_0c000_t6c_s00` | 579 | 1648 | 10.1% |

`rom3_04000_t7a_s00`, `rom3_0c000_t7b_s00` and `rom3_28000_t78_s10` are whole-page
linear sweeps and unverified; the other rows are recursive descent. Four
instruction-boundary disagreements (two in the OS, two in banked pages) are kept
first and logged in the listing's `; conflicts` section.

## Call graph limits

`callgraph/` is a candidate call graph, not a proven one:

- 6809 calls are `jsr`, `bsr` and `lbsr` with an explicit address operand; a
  `jsr [$addr]` or `jmp [$addr]` whose pointer is in ROM resolves through the word
  stored there (`jsr-indirect`/`jmp-indirect`). Other register and indexed targets
  are logged as indirect and not followed. Direct `jmp` is recorded as a tail
  transfer but does not create a function entry.
- DSP `call` and direct branch instructions with a target word are recorded with
  `processor=tms32010`; conditional branches are kept as branch edges, and only
  `call` targets enter `functions.csv`.
- code inside data, jump tables and inline argument bytes are not analysed;
- function boundaries are unknown: `caller_function` is the nearest preceding seed
  or call target, a hint rather than a confirmed entry point;
- pages without code segments are linearly swept, so their listings are unverified
  and contribute no call edges until `page_entry_points` finds code;
- `$EC1C` (service slot `$FE02`) parses an inline record whose field widths vary
  with its control bytes, so its length is not in `INLINE_ARGS`; callers fall
  through into that record and the two banked-page conflicts above come from it.

## The Ghidra project

`ghidra/H3500.gpr` holds 80 programs: `os`, one program per 6809 code page, one
program per distinct DSP program (52) and one per boot PROM (3). The OS program has
the fixed view at `$8000..$FFFF` and an uninitialized RAM block `$6000..$7FFF`.
Every 6809 page program holds its page at `$0000..$3FFF`, the same OS view at `$8000`
and RAM; its 6809 code segments are disassembled over their payload ranges. DSP
programs are loaded at word address `0x0800` (boot PROMs at 0); the TMS320C1x
language addresses program space in 16-bit words, so the block starts at word
address times the address-unit size. The table below is from the current project.

| Program | Instructions | Functions |
|---|---:|---:|
| `os` | 5917 | 450 |
| `rom1_08000_tf8_s03` | 3944 | 136 |
| `rom2_00000_t72_s00` | 5942 | 189 |
| `rom2_04000_t74_s00` | 7007 | 307 |
| `rom2_08000_t75_s00` | 7912 | 242 |
| `rom2_0c000_t76_s00` | 6993 | 238 |
| `rom2_20000_t6b_s00` | 4616 | 157 |
| `rom2_24000_t69_s02` | 7236 | 258 |
| `rom2_28000_t65_s02` | 7693 | 215 |
| `rom2_2c000_t6c_s00` | 6041 | 225 |
| `rom2_30000_t70_s00` | 8437 | 263 |
| `rom2_34000_t6f_s00` | 6414 | 215 |
| `rom2_38000_t77_s00` | 5241 | 165 |
| `rom2_3c000_t73_s00` | 3375 | 131 |
| `rom3_00000_t7a_s01` | 9078 | 277 |
| `rom3_04000_t7a_s00` | 6711 | 24 |
| `rom3_08000_t7b_s01` | 9186 | 266 |
| `rom3_0c000_t7b_s00` | 6708 | 25 |
| `rom3_24000_t78_s01` | 7631 | 238 |
| `rom3_28000_t78_s10` | 6471 | 11 |
| `rom3_2c000_t78_s06` | 4067 | 78 |
| `rom4_00000_t6b_s00` | 4616 | 157 |
| `rom4_04000_t69_s02` | 7236 | 258 |
| `rom4_08000_t65_s02` | 7693 | 215 |
| `rom4_0c000_t6c_s00` | 6041 | 225 |
| `boot_pel1` | 26 | 2 |
| `boot_pel2` | 26 | 2 |
| `boot_pel3` | 26 | 2 |

| DSP program | Instructions | Functions |
|---|---:|---:|
| `dsp_0012_rom2_22ffc` | 865 | 10 |
| `dsp_0110_rom2_22ae6` | 205 | 0 |
| `dsp_0111_rom2_22ca8` | 208 | 0 |
| `dsp_0112_rom2_22e70` | 178 | 0 |
| `dsp_0212_rom2_237c6` | 157 | 2 |
| `dsp_0312_rom2_2395e` | 87 | 0 |
| `dsp_0410_rom2_2baaf` | 485 | 0 |
| `dsp_0411_rom2_2ed66` | 487 | 0 |
| `dsp_0412_rom2_2f1aa` | 86 | 0 |
| `dsp_1410_rom2_23a5a` | 312 | 0 |
| `dsp_1411_rom2_23d02` | 334 | 0 |
| `dsp_1412_rom2_2e956` | 476 | 0 |
| `dsp_1e10_rom2_22214` | 371 | 0 |
| `dsp_1e11_rom2_2251e` | 206 | 0 |
| `dsp_1e12_rom2_226e2` | 463 | 0 |
| `dsp_2810_rom2_21a52` | 293 | 0 |
| `dsp_2811_rom2_21cc8` | 404 | 0 |
| `dsp_2812_rom2_22028` | 224 | 0 |
| `dsp_6f10_rom2_36a0f` | 184 | 1 |
| `dsp_6f11_rom2_36ba9` | 1193 | 1 |
| `dsp_6f12_rom2_376b7` | 84 | 0 |
| `dsp_7010_rom2_377a3` | 408 | 1 |
| `dsp_7011_rom2_37b41` | 415 | 1 |
| `dsp_7012_rom2_37ef3` | 84 | 0 |
| `dsp_7210_rom2_02679` | 161 | 0 |
| `dsp_7211_rom2_027e1` | 166 | 0 |
| `dsp_7212_rom2_02953` | 160 | 0 |
| `dsp_7310_rom2_3cda8` | 767 | 0 |
| `dsp_7311_rom2_3d3d2` | 440 | 0 |
| `dsp_7312_rom2_3d774` | 1173 | 16 |
| `dsp_7410_rom2_06fac` | 337 | 0 |
| `dsp_7411_rom2_07280` | 334 | 0 |
| `dsp_7412_rom2_0754e` | 1015 | 25 |
| `dsp_7510_rom2_0b729` | 206 | 1 |
| `dsp_7511_rom2_0b8e7` | 219 | 1 |
| `dsp_7512_rom2_0babf` | 198 | 1 |
| `dsp_7610_rom2_0efbe` | 677 | 1 |
| `dsp_7611_rom2_0f536` | 650 | 1 |
| `dsp_7612_rom2_0fa78` | 629 | 1 |
| `dsp_7710_rom2_39d89` | 166 | 0 |
| `dsp_7711_rom2_39eeb` | 165 | 0 |
| `dsp_7712_rom2_3a04b` | 247 | 0 |
| `dsp_7810_rom3_28008` | 1653 | 1 |
| `dsp_7811_rom3_28e82` | 1513 | 1 |
| `dsp_7812_rom3_29bc2` | 1078 | 19 |
| `dsp_7a10_rom3_0415c` | 660 | 0 |
| `dsp_7a11_rom3_046be` | 884 | 0 |
| `dsp_7a12_rom3_05074` | 1180 | 0 |
| `dsp_7a13_rom3_0c15f` | 758 | 0 |
| `dsp_7a14_rom3_0c793` | 977 | 0 |
| `dsp_7a15_rom3_0d20d` | 1090 | 0 |
| `dsp_fe1e_rom1_00008` | 1 | 0 |

Page counts describe the code segment ranges that are seeded; DSP counts come from
the TMS32010 linear disassembly and Ghidra analysis. No DSP program is built twice:
duplicate files with the same SHA-256 share one Ghidra program.

## Tools

- `python3` and `capstone` 5.0.7 (M680X, `CS_MODE_M680X_6809`): steps 1-2.
- `build/tools/tms32010-dasm` from `reverse_engineering/tools` (built by
  `make dasm-tools`): DSP disassembly in step 2.
- Ghidra 12.2 at `/opt/ghidra` and a Python with PyGhidra 3.2.0 (`PYGHIDRA=`,
  default `~/.local/share/gmajor2/pyghidra/bin/python`): step 3, skipped when either
  is missing. uv installs PyGhidra from Ghidra's bundled offline package:

```sh
uv venv ~/.local/share/gmajor2/pyghidra
uv pip install --python ~/.local/share/gmajor2/pyghidra/bin/python --no-index \
  -f /opt/ghidra/Ghidra/Features/PyGhidra/pypkg/dist pyghidra
```

To build another project beside the kept one, run `build_ghidra.py` with a new name
from that Python: `~/.local/share/gmajor2/pyghidra/bin/python
reverse_engineering/build_ghidra.py H3500-fresh`.

`export_presets.py` writes `build/factory_presets.json` through `make
export-presets`: every factory program 150..999 as one ReRack plugin preset, its
number, name and algorithm from the record and its knob values from the firmware's
own recall in the co-simulation (`tests/h35k_presets_dump.c`). ROM Alternates
contains second records with a different name or settings. The export needs
the ROMs and the harness library.

`decode_pal.py` decodes the standard 2048-fuse PAL16L8 map (32 input columns by 64
rows, eight outputs on pins 19..12, one OE row and seven product rows each). The
columns come in pairs, true then complement, in the device's own pin order (2, 1,
3, 18, 4, 17, ...), taken from MAME's `jedutil`; the script checks itself against a
hand-built fuse map. `HARDWARE.md` reads U56's equations as the address decode.
