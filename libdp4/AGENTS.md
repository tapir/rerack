# Ensoniq DP/4 firmware reverse engineering and native effects

## Project goal

NO WORKAROUND FIXES! If an effect doesn't sound right, that means the emulation was wrongly designed! You can't just put bandaid fixes over it until the problem is solved. You have to fix the emulator to be faithful to the actual hardware until the problem is gone.

1. Reverse engineer DP/4 OS v1.15 and its ESP programs to recover every effect's
   algorithm, parameter setup, arithmetic and state behaviour.
2. Reimplement each effect as a reusable native C17 library, one algorithm at a
   time. Hardware emulation belongs only in the recorder and its harness, never
   in `src/`.

The oracle is the original firmware running on an HD6303 and four corrected
ES5510 cores. Native code is bit-exact against that oracle by default, including
coefficient generation, operation order, rounding, saturation, wrapping and
persistent state. The corrected core is not proof of silicon behaviour.

## Inputs and reference documents

The repository never tracks Ensoniq's firmware, manuals, schematics or derived
files carrying firmware bytes. `make ghidra-prepare` caches the DP/4 v1.15 ROM ZIP,
Musician's Manual v1.02, ESP Specification Rev. 2.4 and main-board schematics under
`reverse_engineering/downloads/` and verifies their SHA-256 hashes. It extracts
and verifies `firmware/os_8000.bin` (32 KiB HD6303 OS, `$8000..$FFFF`) and
`firmware/ucode.bin` (128 KiB factory presets, ESP microcode and tables) under
`reverse_engineering/` and builds the local analysis workspace. See
[`reverse_engineering/README.md`](reverse_engineering/README.md) for sources and
prerequisites. The manual's printed page N is PDF page N+16. Use `pdftotext -layout`
for search and check important OCR values against a page image. Do not treat the
manual as proof of firmware addresses or arithmetic.

MAME issue #16704 and PRs #16705, #15527 and #15537 are required context. Host
DADR accesses must use the MEMSIZ mapping and are legal only while the ESP is
halted (datasheet §5.1.3). Instruction N's skip condition must see instruction
N−1's CCR/CMR result (§3.3.3 and §4.3). DOL writes truncate toward negative
infinity, as the ES5510 rev 6 silicon test in PR #15527 showed; ESP2 magnitude
truncation does not apply. The SD-1 reverb-tail/MAC-preload dependency remains
open and may affect DP/4 reverbs.

Each harness departure from MAME is a small named patch documented with its evidence
in [`reverse_engineering/harness/README.md`](reverse_engineering/harness/README.md).
`reverse_engineering/EFFECTS.md` records which core behaviours the native kernels
need and whether the datasheet or silicon confirms them. Never claim silicon
exactness beyond those checks.

## Layout

| Path | Purpose |
|---|---|
| `src/` | Native C17 library only; no emulator or test-only code |
| `src/dp4_tail_slots.{h,c}` | The serial-I/O tail windows, generated from the ROM and shared by every effect |
| `src/dp4_lfo.{h,c}` | The LFO placement every effect's align call shares |
| `tests/` | Offline checker, firmware recorder, generated input and recorded fixtures |
| `reverse_engineering/` | Hash-checked workspace scripts and current technical notes |
| `reverse_engineering/harness/` | MAME-derived HD6303/ESP co-simulation and board shim |
| `reverse_engineering/EFFECTS.md` | Verified firmware map and reusable findings only |
| `Makefile` | Build, installation, checks, recording and analysis generation |

Generated firmware records, listings, call graphs, Ghidra projects and exports are
gitignored. Never overwrite or delete a Ghidra project that may contain user
annotations without permission.

## Native effect progress

**Complete** means a native setup path and audio kernel, all four process entry
points, and a firmware-recorded fixture passing `make check`. An address or a
partial translation is not an implementation. All 49 effects are complete, No
Effect (algorithm 0) among them. The three multi-unit ones run on the schematic's
board wiring, confirmed by behaviour (below).

| Algorithms (printed manual page) | Status |
|---|---|
| Small Room Rev, Large Room Rev, Hall Reverb (58) | Complete |
| Small Plate, Large Plate (61) | Complete |
| Reverse Reverb (63), Reverse Reverb 2 (65) | Complete |
| Gated Reverb (67), NonLin Reverb 1/2/3 (70) | Complete |
| MultiTap Delay (73), Dual Delay (77), Tempo Delay (79), EQ-DDL-with LFO (81) | Complete |
| 3.3 sec DDL 2U (75) | Complete; Delay Mode stops at Loop/Record |
| VCF-Distortion (83), Guitar Amp 1/2 (85), Guitar Amp 3 (87) | Complete |
| Speaker Cabinet (89), Tunable Speaker (90), Rotating Speaker (91) | Complete |
| EQ-Chorus-DDL (93), EQ-Vibrato-DDL (95), EQ-Panner-DDL (97) | Complete |
| EQ-Flanger-DDL (99), EQ-Tremolo-DDL (101), Phaser-DDL (103) | Complete |
| 8 Voice Chorus (105), Flanger (107) | Complete |
| Pitch Shifter (108), Pitch Shift-DDL (110), Fast Pitch Shift (112) | Complete |
| Pitch Shift 2U (108) | Complete |
| EQ-Compressor (114), Expander (116), Keyed Expander (118), Inverse Expander (120) | Complete |
| De-esser (122), Ducker/Gate (124), Rumble Filter (126) | Complete |
| Parametric EQ (127), Van der Pol Filter (128), Sine/Noise Gen (129) | Complete |
| Vocoder (131) | Complete |
| Ring Modulator, Octave Divider (not in the v1.02 manual) | Complete |
| No Effect (0) | Complete |

One algorithm is one effect, including a multi-chip algorithm as one ordered
kernel. The seven ESP test programs are harness checks, not library effects.
No Effect is an effect: a preset's unit can carry it, and the OS loads one of the
tail library's windows for it like any other algorithm, which is what a preset's
silenced unit plays. It is also the block the ROM's No Effect preset (1U-99) exports.
Inv.Compressor (algorithm 18) has no implementation in OS v1.15: its descriptor and
stream are No Effect's, so it is not an effect (49 effects, three of them multi-unit).

The four ESPs are wired as the main board's schematic shows (sheet 2, U32, U50, U57),
and that rule is the one out of 21 candidates that makes all three multi-unit
algorithms do what the manual says (`make -C reverse_engineering/harness multi-wiring`,
`reverse_engineering/EFFECTS.md`). Their fixtures prove the native kernels equal the
recorder's chain, not the board. The 3.3 sec DDL 2U's Delay Mode window stops at
Loop/Record: Loop/Replay re-splits a loop length the OS reads back from the running
program's own GPR `$39`, which a knob vector cannot carry.
Configs, routing, bypass/kill, presets, Song mode, storage, MIDI, modulators,
system parameters and device input/output level controls are not ported.

## Library API and samples

The public name is `libdp4`, with prefix `dp4_`. Every effect the OS implements
is in scope, including Ring Modulator and Octave Divider, which the v1.02 manual
lacks. Every loaded program is an 86-slot pass, one per sample, so all effects run
at one device rate, 35,720.96 Hz (`DP4_DEVICE_RATE_MHZ`, the rate the firmware's
own frequency tables are built for), and the host resamples; arbitrary-rate
operation is not the bit-exact path. Tempo Delay follows the host's beat length:
a beat that is NaN, zero, negative or infinite keeps the device's own clock with
the firmware's math bit for bit, and any other beat runs the note at its exact
length at the device rate, to the nearest sample the delay word holds and held at
the end of the delay memory instead of wrapping. No DP/4 or ES5510 silicon is
available for testing, so exactness claims stop at the corrected emulator.

Every effect follows one API shape:

```c
int dp4_X_setup_config(const dp4_context *context, const dp4_X_setup_raw *raw,
                       dp4_X_config *config);
void dp4_X_state_init(dp4_X_state *state, const dp4_X_config *config);
void dp4_X_process_split(...);
void dp4_X_process_f32(...);
void dp4_X_process_interleaved(...);
void dp4_X_process_frame(...);
void dp4_X_align(dp4_X_state *state, const dp4_X_config *config, double seconds);
```

Each `dp4_X_setup.h` lists the configuration's raw knobs as `DP4_X_SETUP_KNOBS(X)`, one
`X(key, member, name, min, max, def)` row per knob field in struct order: the key a host names
the knob by, the member designator for `offsetof`, the label the firmware prints, the knob's
edit window (the `DP4_X_<FIELD>_MIN`/`_MAX` pair beside it) and the factory preset. Setup keeps
whatever the knob's value byte holds, which a preset's stored byte may carry past the window.
A value the host supplies in place of a knob, Tempo Delay's `beat_ms`, has no row.

`dp4_X_align` exists for an effect with a free-running modulation source (an LFO pair, a
wrapping accumulator). It sets every modulation phase to what the rest state holds after
`round(seconds * device rate)` frames under this config and touches nothing else, so a host
can lock the LFOs to a song position from the audio thread: every call runs in bounded time
(under 15 microseconds, asserted at 50), is a pure function of the config and the position
and uses no libm. A word with a closed form (accumulators, hold clocks) is exact; the LFO
pairs, which have none, are placed on their orbit by the rule in `src/dp4_lfo.h`, near the
stepped pair but not equal to it, and so are the held and smoothed words beside them. A
time that is negative or not finite aligns to 0. An effect whose sources are not modelled
(Pitch Shifter, Fast Pitch Shift, Pitch Shift 2U, Sine/Noise Gen) has no call and says so in
README.md.

A tempo effect also has a report: `dp4_X_tempo(context, raw, out)` fills one
`dp4_tempo_result` (`src/dp4_base.h`) per tempo-driven quantity, in the order its setup
header documents and `DP4_X_TEMPO_COUNT` counts. `value` is the time in milliseconds or the
rate in hertz the effect really runs, from the words its setup stages at the device rate, and
`limited` says the note was held at an effect's own end. It takes the setup's inputs and
returns the number of entries written.

Audio words are the converters' and inter-unit links' signed 16-bit Q15 samples,
held in `int32_t`. Float conversion scales by 2^15, rounds nearest even, maps NaN
to 0 and saturates to `[-0x8000, 0x7FFF]`; Q15 to float is exact. Keep compile-
time AVX-512/AVX2/SSE2/NEON/RVV/scalar paths with no runtime dispatch.

A host includes one umbrella header, valid C and C++17, with every effect header
inside `extern "C"`. `make build` produces a static `-fPIC`, hidden-visibility
library; `make install` installs it, all public headers and a `.pc` file.

## Code conventions

An effect's pass and its tail window are one kernel: the pass stops at slot 78, the
window's own function in `dp4_tail_slots.c` continues the same pipeline state there,
and its END slot's write-back happens in the next frame's slot 0, which the pass calls
directly. A window is fixed per unit: every single-unit effect runs window 0, the
Vocoder's pairs windows 2 and 3, the 3.3 sec DDL 2U's second unit window 5 and the
Pitch Shift 2U's second unit window 13. Algorithms 36 and 43 end in serial-I/O code of
their own instead, so their passes run all 86 slots.

- Effect X is `dp4_X.{h,c}` and `dp4_X_setup.{h,c}`. A shared audio routine is
  `dp4_<family>_core.{h,c}`; shared setup math is
  `dp4_<family>_design.{h,c}`.
- Public names start with their module name. Only `dp4_base.h` declares
  library-wide names. Static C functions omit `dp4_`; file-local constants use
  `k_<name>` and enum windows use `<FIELD>_MIN`/`MAX`.
- A config holds the words the HD6303 writes, in firmware order. A state holds
  only words the kernel itself needs. Never keep scratch, duplicate staged/live
  words, or invariant data merely because firmware stores them.
- ESP arithmetic, firmware tables, LFOs, smoothing and conversions are shared
  helpers, never per-effect copies. The HD6303's integer setup math and tables
  are translated with their original widths and operation order.
- Headers declare state_init, process_split, process_f32, process_interleaved
  and process_frame in that order. A `.c` file orders its own include, other
  includes alphabetically, constants, static helpers, frame function,
  state_init and `DP4_PROCESS_DEFINE`.
- Comments explain only non-obvious constraints or evidence. Firmware addresses
  belong on frame/setup map comments where useful; narrative and change history
  do not.

Effects are independent plugins. They share only common helpers and their
family's core/design. A multi-chip algorithm is one per-frame kernel in the order
imposed by the device's own 16-bit links.

## Arithmetic and host integration

Shared ESP helpers reproduce 24-bit GPRs and CCR flags, the 24×24→48-bit MAC and
product shift, overflow limits, corrected skip timing, 16-bit left-justified
DIL/DOL, floor-truncated DOL stores, and modulo delay and TABLE A/B addresses on
the MEMSIZ address field. Verify every instruction used against the datasheet, especially
pipeline timing, MAC preload/overflow, the address generator and data widths.

Mix (parameter 01) and Volume (02) belong to each effect; the host adds no second
blend. Asynchronous device work gets a fixed schedule shared by native code and
recorder: HD6303 timer tick, glides/sweeps and host-port update pacing. Arithmetic
comes from firmware; only this timing is fixed by the port. Knob turns jump,
glide or ramp exactly as the HD6303 edit path moves them.

A multi-unit effect is one kernel: each frame runs every occupied unit once, in unit
order, and the links between them are the main board's: SER2 of a unit repeats its
pair partner's SER3 pair from the frame before. The pair's second unit's SER1 and
SER3 pairs are what the host hears, summed and saturated to Q15, so a unit that
carries only a detector stream leaves the other half at zero. The state is one pass
state and one 1<<16-word delay line per unit plus the previous frame's SER3 pairs;
`DP4_<X>_UNITS` names the count.

Effects start at rest: delay memory and detectors empty, smoothed words on their
targets. Do not expose parameters absent from the algorithm's page or add device
features without a user request.

## Testing

`make export-presets` converts the 400 standard and alternate ROM records to stereo
presets. `make check-export-presets` checks the stored values against OS recall, not
audio equivalence. Extra sources share the stereo input and feedback returns use
one extra pass. Two opt-in targets render the 50 standard 1U presets:
`make check-preset-audio` plays a fixed script through the emulator and compares it with
the same script through libdp4 (`reverse_engineering/harness/preset_audio_dump.cpp`,
`tests/dp4_preset_audio.c`), and `make check-preset-wiring` builds each one from
`build/factory_presets.json` alone (`tests/dp4_preset_json.c`), which proves the block
and the cables the export names. All 50 pass both. Neither is a prerequisite of
`make check` or of the export.

The emulator records; `make check` runs offline. `tests/fixtures/<name>.bin`
contains only firmware answers and generated-script metadata. The checker uses
the public API alone, and expected values never come from native code.

`make check` also regenerates every effect module from the ROM decode into
`build/generated` and fails on any difference with `src/` and `tests/`, so a committed
module cannot drift from the firmware.

Describe an effect once: knob table and native adapter in `tests/effect_<name>.c`,
`DP4_FIRMWARE_GENERIC(<name>)` in `tests/firmware_<name>.c` and one entry in
`tests/dp4_effects.h`; `tests/README.md` has the details. A fixture covers each knob
alone, four multi-knob walks and one long generated-audio script with jumps, sweeps
and overlapping fast turns. Delay maxima run long enough to wrap memory. Record
every output sample.

The recorder runs the OS on the HD6303 only to compute what it writes to the ESPs:
a factory preset recall, then every knob through the OS's own parameter code. It
replays those writes into fresh ESP cores and records the audio they produce, so an
effect starts at rest and a knob turn is applied between frames. It never copies
staged words onto live words or reads a value from the library. The checker replays
all four entry points with random buffer sizes, checks out-of-range clamping, holds
each effect's knob list to its knob table row for row, and pre-fills configs with
junk. Internal state is not compared. A tables fixture preserves every native lookup
table as the ROMs hold it.

## Adding an effect

1. `make ghidra-prepare` (once): images, listings, parameter records.
2. `python3 reverse_engineering/gen_effect.py <algorithm> --name <name>` writes
   `src/dp4_<name>*.{h,c}` (the setup from the parameter programs, the config and
   state, and the kernel lifted from the loaded program by `esp2c.py` into
   `src/dp4_<name>_pass.{h,c}`) and the two test files, and prints the
   `tests/dp4_effects.h` line. `python3 reverse_engineering/gen_tail.py` writes the
   shared tail windows, `src/dp4_tail_slots.{h,c}`; its `--check-inline` proves them
   against a fresh lift of the library. It refuses an algorithm whose knob programs use an op
   without a helper in `src/dp4_param*.h`. A multi-unit algorithm is named by its
   first algorithm number and gets one module (`gen_effect.py 43 --name ddl_2u`).
3. `make record-fixture FIXTURE=<name>` and `make check-fixture FIXTURE=<name>`; then
   break one constant and confirm the check fails.
4. Name the config words and knobs, document anything the generator cannot know
   (delay-time knobs need `max_frames`, tempo, modulators), update the progress
   table here and `reverse_engineering/EFFECTS.md`.
5. If the program has a free-running modulation source, describe its words in
   `reverse_engineering/gen_align.py`, regenerate and add the effect to `DP4_ALIGNS`
   (`tests/dp4_effects.h`); `make check-align` then proves it against the process path.

Re-record only when an effect description, generated input or fixture format
changes, never because `src/` changed. After adding an effect run coverage and
prove that a deliberately broken constant makes `make check` fail.

Required targets are `build`, `install`, `check-install`, `check`, `check-fixture`,
`record-fixture`, `record-all-fixtures`, `export-presets`, `check-export-presets`,
`check-preset-audio`, `check-preset-wiring`, `coverage`, `benchmark-all-fx`,
`benchmark-fx`, `check-convert`, `check-align`, `check-generated`, `format`,
`static-check`, `sanitize`, `clean`, `ghidra-prepare` and `ghidra-clean`; the two preset
audio checks are opt-in and never a prerequisite of the export or of `make check`. All C
uses one strict warning set with warnings as errors; outputs go under `build/`. Before
every commit, `make format`, `make static-check`, `make sanitize`, `make check` and
`make check-install` must pass without findings.

## Reverse-engineering tools

The harness builds a standalone `unidasm` from MAME's `6800dasm.cpp` and
`es5510d.cpp` for HD6303 and ESP listings. Cross-check HD6303 listings with
Capstone's M680X 6301 mode. Ghidra 12.2 is at `/opt/ghidra`; automation is
PyGhidra only, using `~/.local/share/gmajor2/pyghidra`. Use Ghidra-Rare's HC11
extension with `HD6301:BE:16:default`; there is no ESP Ghidra language, so plain
listings suffice.

`manifest.csv` identifies every extracted record's source, processor, address,
size and SHA-256. Direct call graphs omit indirect calls, jump tables and data;
candidate targets are not proven function boundaries. Derived listings and
Ghidra files stay gitignored because they carry firmware bytes.
