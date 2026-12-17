# Eventide H3500 Firmware Reverse Engineering and Native Effects

## Project goal

NO WORKAROUND FIXES! If an effect doesn't sound right, that means the emulation was wrongly designed! You can't just put bandaid fixes over it until the problem is solved. You have to fix the emulator to be faithful to the actual hardware until the problem is gone.

This project has two connected goals:

1. Reverse engineer the Eventide H3500 Ultra-Harmonizer firmware to recover its effect algorithms, parameter setup, arithmetic and state behaviour.
2. Reimplement every algorithm as a reusable native C17 library, one effect at a time, rather than emulating the whole device.

The original firmware is the reference. The co-simulation and recorder define the regression model, not proof of hardware timing; see `reverse_engineering/FIDELITY.md`. Native code targets bit-exact coefficient generation, arithmetic order, rounding, saturation, wrapping and persistent state. Static analysis and emulation support the library; they are not the deliverable.

`../libgmajor2` (the TC Electronic G-Major 2) is the finished template for method, layout, conventions and generic code. Treat it as read-only, and never carry its device findings over: its addresses, rate words, job lists, software float, block levels and 24-bit arithmetic are the G-Major's.

## Verified facts

- The firmware set in `reverse_engineering/downloads/H3500_DFX.zip`, extracted into `reverse_engineering/firmware/`, and the manual `reverse_engineering/downloads/h3500.pdf` match the SHA-256 values `reverse_engineering/prepare_firmware.py` checks (table in `reverse_engineering/README.md`).
- The host is a 6809. ROM1 `0x0000..0x7FFF` is its fixed view at `$8000..$FFFF`; the reset code at `$8400` clears RAM `$6000..$7FFF` and sets S to `$6500`.
- Effect ROM pages are 16 KiB and banked into `$0000..$3FFF`: the OS writes the bank byte to `$8052` (shadow `$600B`, helpers `$FA20`/`$FA3A`) and finds pages by walking the `{bank, high address byte}` list at `$FF52`, checking the `AA55` signature at the window (`$88D6`).

Everything else in `reverse_engineering/EFFECTS.md` is verified; anything not there is not.

## Reference documentation

- **User's manual** `reverse_engineering/downloads/h3500.pdf` (185 scanned pages, images only, so `pdftotext` returns nothing). Printed page N is PDF page N+4. Read the table of contents (`pdfimages -f 3 -l 4 -png reverse_engineering/downloads/h3500.pdf scan`), then extract and read only the pages needed. The algorithms start on printed page 44, one section per algorithm with its block diagram and parameters; `reverse_engineering/MANUAL.md` summarises what each section says.
- **H3000 service manual** (October 1989, 62 scanned pages with schematics), which `make ghidra-prepare` downloads into `reverse_engineering/downloads/H3000-Service.pdf`. It describes the board the H3500 is built on; check each point against the H3500's own firmware before relying on it. An OCR text is at `https://archive.org/stream/H3000SvcMan/H3000%20Svc%20Man_djvu.txt`, garbled in places.
- Treat both manuals as behavioural references, not proof of firmware layout or instruction semantics.

## Layout

| Path | Purpose |
|---|---|
| `reverse_engineering/` | The reverse-engineering scripts and docs; `make ghidra-prepare` downloads the firmware set and both manuals into `downloads/`, extracts the chips and writes the firmware splits, disassembly, call graph, seeds, PAL equations and the Ghidra project under it, all untracked (`reverse_engineering/README.md`) |
| `reverse_engineering/prepare_firmware.py` | Download and verify the firmware set and both manuals, extract the chips, split the ROMs into records with `manifest.csv` |
| `reverse_engineering/segments.py` | The page segment format the scripts share: parse and classify a page's segment chain |
| `reverse_engineering/build_workspace.py` | Disassemble the records and write the portable analysis artifacts |
| `reverse_engineering/build_ghidra.py` | Build the Ghidra project using PyGhidra only |
| `reverse_engineering/knob_table.py` | Read every algorithm's knob windows out of the firmware's descriptors and write the C table `tests/h35k_windows.h` (`make windows`, drift checked by `make check-windows`) |
| `reverse_engineering/export_presets.py` | Write `build/factory_presets.json`: every factory program 150..999 as a ReRack plugin preset, number, name and algorithm from its record and knob values from the firmware's own recall (`make export-presets`) |
| `reverse_engineering/tools/` | Small portable tools built from MAME sources, such as the TMS320C1x disassembler CLI |
| `reverse_engineering/harness/` | The co-simulation: MAME's 6809 and TMS32010 cores behind one shim, and the H3500 board model the recorder drives |
| `src/` | Native C17 implementations of every effect, their setup, shared family cores and designs, the TMS32010 arithmetic, the firmware tables and float <-> Q15 conversion; `h35k.h` is the one header a host includes |
| `tools/` | Generators for the library's own tables (`h35k_resample_table.py`: the resampler's band-limited step) |
| `tests/` | Fixtures hold the firmware's answers in `tests/fixtures/<name>.bin`; `make check` checks the library against them offline |
| `Makefile` | Builds the library and test programs into `build/` and runs every check and tool |
| `README.md` | The project's front page |
| `reverse_engineering/EFFECTS.md` | Verified firmware map and reusable findings for native effects |
| `reverse_engineering/MANUAL.md` | What the user's manual says about each algorithm: parameters, ranges, block diagram, channel use |
| `reverse_engineering/HARDWARE.md` | What the H3000 service manual says about the board, for the co-simulation; unconfirmed until `EFFECTS.md` confirms it |

## Native effect progress

The checklist follows the manual's algorithms, with each one's printed page. **Complete** needs a native setup path, an audio kernel, all four process entry points and a recorded fixture that passes `make check`. Identified addresses or partly understood code do not count.

| Algorithm (printed page) | Native status |
|---|---|
| 100 Diatonic Shift (45) | Complete: `h35k_diatonicshift` on `h35k_shift_core`/`_design` with `h35k_deglitch` and `h35k_da` |
| 101 Layered Shift (48) | Complete: `h35k_layeredshift` on `h35k_shift_core`/`_design` with `h35k_deglitch` and `h35k_da` |
| 102 Dual Shift (50) | Complete: `h35k_dualshift` on `h35k_shift_core`/`_design` with `h35k_deglitch` and `h35k_da` |
| 103 Stereo Shift (52) | Complete: `h35k_stereoshift` on `h35k_shift_core`/`_design` with `h35k_deglitch` and `h35k_da` |
| 104 Reverse Shift (54) | Complete: `h35k_reverseshift` on `h35k_shift_core`/`_design` with `h35k_da` |
| 105 Swept Combs (56) | Complete: `h35k_sweptcombs` on `h35k_digiplex_core`/`_design` |
| 106 Swept Reverb (60) | Complete: `h35k_sweptreverb` on `h35k_digiplex_core`/`_design` |
| 107 Reverb Factory (63) | Complete: `h35k_reverbfactory` |
| 108 Ultra-Tap (66) | Complete: `h35k_ultratap` |
| 109 Long Digiplex (71) | Complete: `h35k_longdigiplex` on `h35k_digiplex_core`/`_design` |
| 110 Dual Digiplex (73) | Complete: `h35k_dualdigiplex` on `h35k_digiplex_core`/`_design` |
| 111 Patch Factory (75) | Complete: `h35k_patchfactory` with `h35k_deglitch` |
| 112 Stutter (78) | Complete: `h35k_stutter` with `h35k_deglitch` and `h35k_da` |
| 114 Dense Room (82) | Complete: `h35k_denseroom` |
| 115 Vocoder (84) | Complete: `h35k_vocoder` |
| 116 Multi-Shift (86) | Complete: `h35k_multishift` |
| 117 Band Delay (89) | Complete: `h35k_banddelay` |
| 118 String Modeller (92) | Complete, knobs only: `h35k_stringmodeller` |
| 119 Phaser (96) | Complete: `h35k_phaser` |
| 122 mod factory\|one (105) | Complete: `h35k_modfactory1` on `h35k_modfactory_core`/`_design` |
| 123 mod factory\|two (113) | Complete: `h35k_modfactory2` on `h35k_modfactory_core`/`_design` |

Levels Mode, Soft Functions, the Function Generator and Parameter Modulation, MIDI, program storage and bypass are supporting areas, not algorithms in this checklist. An algorithm's own sweeps and glides belong to its effect, wherever the firmware computes them.

## Plan

All 21 effects are complete.

## Decisions

The user's decisions; each section below applies them.

1. **Name.** `libh35k`, prefix `h35k_`/`H35K_`; samples are Q15 in an `int16_t`.
2. **The unit of an effect.** One effect per algorithm; Patch Factory and mod factory|one/two are each one effect, their patching knobs of it. The native effects retain the base board's 64 K-word delay limits, including mod factory's delays. String Modeller (118) is ported with its knobs only: MIDI notes, which pluck and retune its strings through the OS's voice allocation, are not. Its Note and Start knobs tune and pluck the strings as the panel does, so the Open-mode resonator programs work in full.
3. **Analog paths.** The kernel is bit-exact up to the D/A word. Mix is applied after it as ideal gains from the exact 8-bit MDAC codes the 6809 computes for the knob, which the fixtures check. The per-program Levels are not ported, nor the converters' analog pre- and de-emphasis. The analog feedback loop (the feedback MDAC summing a D/A's output into the A/D input, which Stutter and the shift family use) is an ideal loop, the same in the co-simulation and the library: the A/D word is saturate(input + (converter word * code) >> 8), the word the channel's converter holds when the DSP reads.
4. **Variable D/A rate.** Diatonic, Layered, Dual and Reverse Shift and Stutter (mode 2) and Stereo Shift (mode 1) convert at their synthesizers' rates. The kernel reproduces the recorder's modeled stream of D/A words and conversion times. A defined band-limited resampler, tested on its own, turns it into 44.1 kHz.
5. **Sample rate.** As in libifx: the library takes no rate. It runs at the device's rate, `H35K_DEVICE_RATE` 44,100 Hz, every time being a fixed sample count, and a host at another rate resamples to it.

## Samples

Samples are the device's 16-bit words, Q15 in an `int16_t`. `src/h35k_convert.h` converts: f32 to Q15 scales by 2^15, rounds to nearest even, maps NaN to 0 and saturates to `[-0x8000, 0x7FFF]`; Q15 to f32 scales by 2^-15, which is exact. The path is fixed at compile time, without runtime dispatch or global state: AVX-512, AVX2, SSE2, AArch64 NEON, the RISC-V vector extension (V or Zve32f), else scalar; `-DH35K_NO_SIMD` forces scalar. Adapted from libgmajor2's `gm2_convert`, with its exhaustive test.

## Library API

Every effect has libgmajor2's interface with the prefix renamed; `src/h35k.h` states the contract once:

```c
int  h35k_X_setup_config(const h35k_X_setup_raw *raw, h35k_X_config *config);
void h35k_X_state_init(h35k_X_state *state, const h35k_X_config *config);
void h35k_X_process_split(h35k_X_state *state, const h35k_X_config *config, const int16_t *in_l,
                          const int16_t *in_r, int16_t *out_l, int16_t *out_r, size_t frames);
void h35k_X_process_f32(h35k_X_state *state, const h35k_X_config *config, const float *in_l,
                        const float *in_r, float *out_l, float *out_r, size_t frames);
void h35k_X_process_interleaved(h35k_X_state *state, const h35k_X_config *config, const int16_t *in,
                                int16_t *out, size_t frames);
void h35k_X_process_frame(h35k_X_state *state, const h35k_X_config *config, const int16_t in[2],
                          int16_t out[2]);
void h35k_X_align(h35k_X_state *state, const h35k_X_config *config, double seconds);
```

`h35k_X_align` exists only for an effect with a free-running modulation source (Phaser, mod factory|one and |two, String Modeller, Patch Factory's noise, Swept Combs, Swept Reverb). It sets every such phase, and the sub-block position with it, to the value it holds `round(seconds * H35K_DEVICE_RATE)` frames after the rest state of `config`, touching nothing else; a negative or non-finite time aligns to 0, a time beyond 2^32 frames is held there (`src/h35k_align.h`). The host calls it when playback starts and after a jump, on the audio thread, so a call is deterministic (a function of time and config) and takes bounded time, under 50 microseconds at any position. Closed forms (LFO accumulators, matrix powers for the Fibonacci noise words) and jumps over the stretches between turns (String Modeller's chorus sweep in six-frame blocks, mod factory|two's detuner splices) make it exact. The random glide sweeps of Swept Combs and Swept Reverb have no bounded exact method: a retarget draws a word at a time the arrival of the line before decides, so a call steps them from the rest state for a fixed number of jumps and cycles (exact for every position up to `3 * H35K_DIGIPLEX_CORE_SWEEP_STEPS` frames, further for slow sweeps) and for a later position from a canonical state before it (`h35k_digiplex_core_sweep`, header comment). An effect gets an align call for a source the device runs from power-up (a noise generator, an LFO, a sweep, a detuner's read position); the pitch shifters' splices and the sequencers' triggers follow the signal, and get none.

Each `h35k_X_setup.h` lists its configuration's raw knobs as `H35K_X_SETUP_KNOBS(X)`, one `X(key, member, name, min, max, def)` row per raw field in struct order: the key a host names the knob by, the member designator for `offsetof`, the label the firmware prints, the inclusive window setup clamps the knob to, and the factory preset. The mod factories' `beat_ms` is the host's beat and has no row. `make check` holds every row to the effect's fixture knob table.

Setup forces every raw knob into the firmware's own window and returns 0, or -1 for a NULL pointer. A knob change means the host reruns setup and passes the new config, which applies from the next frame. All four entry points come from one frame function through `H35K_PROCESS_DEFINE`. The shift family and Stutter, which convert at their synthesizers' rates, also export `h35k_X_process_conversions`: one frame's D/A words and their times (`h35k_da.h`), for a host that resamples them itself. No allocation, no global state, any buffer size, processing in place allowed. `make build` writes `build/default/libh35k.a` with `-fPIC` and hidden visibility; `make install` installs it, the headers under `include/h35k/` and `h35k.pc`. One header, `h35k.h`, includes every effect inside `extern "C"`; headers stay valid C++17 (`restrict` and `_Static_assert` stay out of what C++ reads).

An effect whose knobs follow a tempo (mod factory|one and |two) takes the host's beat in `beat_ms`, milliseconds per beat. A beat that is positive and finite runs the note exactly: the true note at `H35K_DEVICE_RATE`, to the nearest word the setup can produce, held at the effect's own limit and never wrapped. Any other beat (NaN, zero, negative, infinite) keeps the effect's own tempo knob and the firmware's math, so the recorded fixtures are the firmware path. Such an effect also has `h35k_X_tempo(raw, out)`: one result per tempo-driven quantity, in the order its header documents and behind a count macro, giving the delay in ms or the rate in Hz the setup's words really run and whether a limit held it, NaN while its BPM index is 0. `src/h35k_tempo.h` holds the rule and the result type.

## Code conventions

libgmajor2's `AGENTS.md` "Code conventions" apply with `gm2_`/`GM2_` renamed to `h35k_`/`H35K_`. In short:

- **Pure C17 algorithms only — zero hardware simulation in `src/`.** Never simulate the 6809 host MCU, host-to-DSP bus queues, DSP host registers, FIRQ/mailbox handshakes, raw DSP data RAM arrays (`data[3][0x90]`), TMS32010 CPU registers (`acc`/`p`/`t`/`ar0`/`ar1`/`arp`), auto-decrement delay-address registers or delay-bus contention, TMS32010 cycle counting, `BIOZ` sync, clock parity, sub-cycle D/A pin polling, 6809 RAM mirrors, NRPN replay loops, idle-loop LFSR pass counting, or boot-PROM leftovers. Every effect is plain, readable C17 DSP code with named state and parameter structs.
- An effect X is four files: `h35k_X.h`, `h35k_X.c`, `h35k_X_setup.h`, `h35k_X_setup.c`. A shared audio routine is `h35k_<family>_core`, shared setup math `h35k_<family>_design`. Every declared name starts with its module's name.
- A config holds named DSP parameters directly computed by `h35k_X_setup_config`. A state holds named DSP state variables. Nothing is kept because the firmware keeps it: a scratch word is a local, a constant word is a constant, a word no output depends on is not computed.
- Fixed-point DSP arithmetic, firmware tables, sweeps, parameter smoothing and conversions live in shared helpers (`h35k_dsp_math.h`, `h35k_fixed_math.{c,h}`), never in an effect.
- Raw fields are named after the knob, keep the device's knob order, and their comment gives range and meaning, never a default.
- Setup starts with the refusal, then clamps each raw value exactly once, in the function that converts it, to the window its knob list row names. A setup file generates its windows from that list; a shared conversion helper keeps its own.
- File order in a `.c`: includes (own header first, others alphabetical), constants, static helpers, frame function, state_init, `H35K_PROCESS_DEFINE`. A header declares state_init, then the four process entry points.
- Comments carry only a *why* (see the global comment rules); a header's file comment says what the module is and which firmware routines it ports.

## Fixed-point DSP arithmetic

Shared helpers in `src/h35k_dsp_math.h` reproduce the exact 16-bit Q15 and 32-bit saturating/wrapping fixed-point arithmetic of the firmware's DSP kernels: 32-bit saturating and wrapping add/sub, 16x16->32 multiply (including `0x8000 * 0x8000 -> 0xC0000000`), high-half saturating add/sub, Q15 scaling shifts, saturating abs, and restoring division step. The `tms32010` fixture verifies these primitives against MAME's TMS32010 core. Ghidra's TMS320C1x p-code wraps instead of saturating under OVM: never trust its decompiled arithmetic on overflow.

## Effect independence

Every effect becomes its own plugin, so each is a standalone module. Effects share only the common helpers and their family's core and design. Each effect's audio path is one clean per-frame C17 algorithm.

## Host integration

- Do not port the converters, the analog levels (Levels Mode), bypass, programs, MIDI, Soft Functions, the Function Generator or Parameter Modulation.
- Parameters the device applies in analog (Mix through the MDACs) remain knobs of the effect; the host adds no blend of its own (decision 3).
- **Atomic parameter updates and fixed timekeeper rate.** Calling `h35k_X_setup_config` computes the complete parameter set cleanly; passing the new config to `process_*` applies it atomically on the next frame (with each effect's own glides, ramps, or timers smoothing transitions). Effects with host control logic step every 64 frames starting from phase 0. Random generators step once per random draw.
- **Async background analysis (Vocoder, Multi-Shift, Patch Factory, Stutter, Shifts).** Background analyzers (LPC, splice lag finder, pitch tracker) run on clean uncorrupted delay audio with a simple algorithmic cadence — no TMS32010 cycle counting and no delay-bus contention. Their math is verified bit-exact independently against DSP3 in the harness, while the main audio path is verified bit-exact against DSP1+DSP2.
- Effects start cleanly at rest: delay memory and detectors zeroed, clocks at phase 0, smoothed values on their targets. Do not port a parameter no page of the algorithm shows, and drop front-panel/MIDI UI side-effect bugs.

## Testing

The emulator only records; every check runs offline. `tests/README.md` explains the method; this section holds the rules.

**Test code never enters `src/`.** No coverage counters, test-only functions or macros, or mentions of tests, fixtures or the emulator in `src/`. Tests reach the library through its public API alone; coverage comes from gcov.

- `tests/h35k_record.c` runs the firmware in the co-simulation and writes `tests/fixtures/<name>.bin`. `tests/h35k_check.c` replays every fixture through the library. Expected values come only from the firmware. Everything runs at 44.1 kHz.
- An effect is described once: its knob table and native adapter in `tests/effect_<name>.c`, its firmware adapter in `tests/firmware_<family>.c`, and one line in the effects list (`tests/h35k_effects.h`).
- A fixture holds:
  - **Setup words** for each knob on its own: every position for a knob with 32 or fewer, otherwise 32 evenly spread positions plus the default; four multi-knob presets (every knob at 33 %, at 66 %, at minimum, at maximum, each built one knob at a time); and every factory program built on the algorithm.
  - **Audio:** one long run on the generated input (`tests/h35k_signal.c`, copied from `gm2_signal.c`: noise, held notes, bursts, quiet noise, a sweep, clicks and a 110 -> 300 Hz note change). It moves each knob through min, 33 %, 66 %, max and default, sweeps every knob, and gives each knob ten fast turns 64 frames apart that land while the previous glide still moves. Segment lengths are offset so the turns land on every phase of the host's update cycle. Delay-time knobs hold their maximum long enough for the 64 K-word delay memory to wrap. Every output sample is stored.
- **Keep the reference independent.** Expected DSP arithmetic must come from the firmware or an independent derivation. The fixture adapters' substitutions are not hardware evidence; compare unmodified traces separately.
- **Align:** `tests/h35k_align_check.c` (`make check`) runs every effect with an `h35k_X_align` against a stepped run from the rest state and checks determinism, exactness, the time bound (50 microseconds, relaxed to 1 ms in instrumented builds), that a swept line is in a reachable state and that the effect runs on from the aligned state. Method and settings in `tests/README.md`.
- **The checker** replays every run through all four entry points with random buffer sizes, checks that setup at min-1 and max+1 equals setup at min and max, compares each knob's declared window with the firmware's own from `tests/h35k_windows.h`, holds each knob list to the fixture knob table row for row, and fills configs with junk before setup. Internal state is not compared, except the modulation words the align check reads; inputs are generated, never stored.

```sh
make build                          # build/default/libh35k.a; also what plain make does
make install                        # libh35k.a, the headers and h35k.pc under PREFIX
make check-install                  # a C and a C++ host built against a staged install
make check                          # offline: every fixture, the align calls and the shared DSP checks
make check-fixture FIXTURE=<name>   # one fixture
make windows                        # rewrite tests/h35k_windows.h from the ROM splits
make check-windows                  # re-derive it and fail on drift; needs the firmware
make benchmark-all-fx               # every effect's ns per stereo frame
make benchmark-fx FX=<name>         # one effect, or several names in quotes
make check-convert                  # all 2^32 floats on every conversion path, NEON and RVV under qemu
make record-fixture FIXTURE=<name>  # re-record one fixture; record-all-fixtures does all
make export-presets                 # build/factory_presets.json: every factory program as a
                                    # ReRack plugin preset (reverse_engineering/export_presets.py)
make coverage                       # gcov line and branch coverage of src/
make format                         # apply clang-format
make static-check                   # format check, cppcheck, clang and gcc warnings and analyzers
make sanitize                       # the checks under ASan and UBSan, gcc and clang
make clean                          # remove every build artifact
make ghidra-prepare                 # verify the inputs, fetch the service manual, build the workspace and Ghidra project
make ghidra-clean                   # remove what ghidra-prepare generates, keeping downloads and the Ghidra project
```

Every C file compiles with one warning set (libgmajor2's `STRICT`), warnings are errors, and all output goes to `build/`. Re-record only when an effect's description, the input or the fixture format changes, never because `src/` changed. After adding an effect, run `coverage` and confirm that a deliberately broken constant makes `check` fail.

**Before every commit**, `make format`, `make static-check`, `make sanitize`, `make check` and `make check-install` must pass with no findings. Changes to the harness, recorder or native DSP also require `make check-firmware-trace`; it needs the verified ROMs. Python changes must pass `ruff check` and `ruff format --check`.

## Tooling

- **6809 disassembly:** `capstone` (M680X, 6809 mode; `python-capstone`), cross-checked against MAME's `6x09dasm.cpp` (BSD-3-Clause). The OS calls routines that take inline arguments after the call (for example `lbsr $C289` at `$8451`), so a linear sweep decodes data as code there.
- **TMS32010 disassembly:** a small CLI in `reverse_engineering/tools/` built from MAME's `tms320c1x_dasm.cpp` (BSD-3-Clause).
- **Ghidra 12.2** at `/opt/ghidra`, driven by **PyGhidra only** (no Java scripts, no `analyzeHeadless` wrappers), from the env at `~/.local/share/gmajor2/pyghidra`. The 6809 is built in (`6809:BE:16:default`). The DSPs use the TMS320C1x SLEIGH spec from `coleleavitt/unlace` (`specs/Ghidra/Processors/TMS320C1x`, Apache-2.0), installed as `/opt/ghidra/Ghidra/Processors/TMS320C1x` and compiled with `/opt/ghidra/support/sleigh`; language `TMS320C1x:BE:16:default`. One Ghidra program per 6809 bank layout and one per DSP program; never two images that load at the same address in one program.
- **Emulator cores:** MAME's `src/devices/cpu/m6809` and `src/devices/cpu/tms320c1x` (BSD-3-Clause), extracted into `reverse_engineering/harness/` behind one minimal shim that gives all four cores one clock model, keeping their licence headers. `m6809make.py` generates the 6809 instruction code from `m6809.lst` in the harness build. C++ is fine in the harness, the tools and the recorder, never in `src/`.
- `python3`, `ruff` and `uv` for the workspace scripts; `make`, `gcc`, `clang`, `clang-format`, `cppcheck` for C; the cross compilers and qemu of libgmajor2 for `check-convert`.

## Co-simulation

The harness steps the three DSPs in cycle lockstep, 104 cycles per 44.1 kHz sample, and the 6809 beside them on the same clock. It models the global bus: the A/D, whose channel depends on when in the sample period the read happens; the D/As and the frequency synthesizers; the delay memory with its two-tick cycle and auto-increment; the mailboxes, the status port and `BIO`; and the host interface with its one host access per sample. The DSPs boot from their own PROMs, mapped into program space through the wiring the schematic shows. The unmodified trace path loads and edits through the 6809. The regression adapters may bypass delivery or seed DSP state as described in `tests/README.md`.

## Boundaries and safeguards

- Never commit Eventide's files or anything that carries the firmware's bytes: the ROMs, PROMs, PAL maps, the manuals, the splits, the disassembly, PAL equations and the Ghidra project stay in their gitignored paths, and the scripts check the inputs by SHA-256.
- Never overwrite or delete a Ghidra project that may hold the user's annotations without asking. `make ghidra-clean` keeps the project and the downloads.
- Direct call graphs omit indirect and computed calls, jump tables and inline-argument data; candidate function targets are not proven function boundaries.
