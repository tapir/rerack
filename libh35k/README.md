# Eventide H3500 effects

A C17 library that re-creates the algorithms of the Eventide H3500 Ultra-Harmonizer
for use as audio plugins. The offline checks match the firmware co-simulation
fixtures bit for bit; [hardware fidelity](reverse_engineering/FIDELITY.md) is
tracked separately from fixture agreement.

- 21 effects, each a standalone module with the same small API
- 32-bit float and 16-bit fixed-point (Q15, as in the hardware) entry points
- no allocation, no global state, any buffer size
- SIMD float conversion: AVX-512, AVX2, SSE2, NEON, RISC-V V, else scalar

| Algorithm | Effect | Status |
|---|---|---|
| 100 Diatonic Shift | `h35k_diatonicshift` | complete |
| 101 Layered Shift | `h35k_layeredshift` | complete |
| 102 Dual Shift | `h35k_dualshift` | complete |
| 103 Stereo Shift | `h35k_stereoshift` | complete |
| 104 Reverse Shift | `h35k_reverseshift` | complete |
| 105 Swept Combs | `h35k_sweptcombs` | complete |
| 106 Swept Reverb | `h35k_sweptreverb` | complete |
| 107 Reverb Factory | `h35k_reverbfactory` | complete |
| 108 Ultra-Tap | `h35k_ultratap` | complete |
| 109 Long Digiplex | `h35k_longdigiplex` | complete |
| 110 Dual Digiplex | `h35k_dualdigiplex` | complete |
| 111 Patch Factory | `h35k_patchfactory` | complete |
| 112 Stutter | `h35k_stutter` | complete |
| 114 Dense Room | `h35k_denseroom` | complete |
| 115 Vocoder | `h35k_vocoder` | complete |
| 116 Multi-Shift | `h35k_multishift` | complete |
| 117 Band Delay | `h35k_banddelay` | complete |
| 118 String Modeller | `h35k_stringmodeller` | complete, knobs only |
| 119 Phaser | `h35k_phaser` | complete |
| 122 mod factory\|one | `h35k_modfactory1` | complete |
| 123 mod factory\|two | `h35k_modfactory2` | complete |

`AGENTS.md` documents the porting and verification method.

## Where it differs from the hardware

The library targets the digital effect, not the entire board. The analog stages
are left out or replaced by ideal equivalents:

- **Delay memory.** The effects retain the base board's 64 K-word delay limits
  (123 mod factory|two: detuner delays 0..175 ms, delays 0..550 ms).
- **Levels.** The per-program Left In, Right In, Left Out and Right Out offsets
  (−48 to +48 dB) and the master attenuators are not ported. On the device,
  each master plus its program offset is clamped to −48…0 dB; a master set to
  Off stays Off.
- **Converter emphasis.** The analog pre-emphasis before the A/D converters and
  de-emphasis after the D/A converters are not ported.
- **Mix.** The device blends dry and wet signals in analog MDACs. The library
  applies the exact 8-bit codes the firmware computes as ideal gains (code / 256).
- **Analog feedback.** The Shift family and Stutter feed a D/A output back into
  the A/D input through an MDAC. The library multiplies the held D/A word by
  the code, rounds down after division by 256, then adds the input and saturates to Q15.
- **Variable-rate D/A converters.** The Shift family (100–104) and Stutter
  use frequency synthesizers to clock their D/A converters. The library reproduces
  the recorder's modeled words and conversion times, then resamples them to
  44.1 kHz instead of modeling the device's analog output stage.

## Using the library

Call `h35k_device()` from `h35k.h` for the immutable effect and parameter catalog.
Use `effects[i].knobs[j]` for the range, default and choices. The device's
`format` and `parse` callbacks convert between raw values and display text.
Pass the linked parameter's raw value when `link >= 0`, otherwise pass zero.
Pass the original raw values in knob order to `device->blend(i, values, &blend)`
for gains relative to the fixed controls and any routing differences.
When the routes include `RR_SPLIT_CHANNELS`, use `blend.channels[0]` and
`blend.channels[1]` instead of the averaged gains.

`device->channels(i, values, deviceRate)` reports the wet input layout, pin roles,
supported and default modes, and output. Pass engine values after applying fixed
controls, or `NULL` for defaults. Route by `layout`, not by the internal mix in `input`.

Use `deviceRate` to select the processing rate. Each effect supplies its own
`engine`: allocate `bytes` of zeroed storage before playback, configure it,
then reset and process. Reconfigure without resetting to preserve tails.
Use `copy` for snapshots and `align`, when available, for transport jumps.
`syncKind` identifies controls that can follow a note. `formatShort` supplies
compact labels without the extra raw rate index.

The five shifters and Stutter add 16 frames of output latency.
Phaser's Phase Mix controls notch depth. Mod factory divisions add multiples
of 1/24 of a beat to the manual time or rate; Ignore adds nothing.
Low Note depends on High Note and displays a frequency below C0.

```sh
make                 # build/default/libh35k.a
sudo make install    # libh35k.a, the headers and h35k.pc into /usr/local
cc plugin.c $(pkg-config --cflags --libs h35k)
```

`h35k.h` is the one header a host includes; it states the API every effect shares.

- Run the library at the device's own rate, `H35K_DEVICE_RATE` (44.1 kHz), and
  resample to and from the host's rate. The library takes no rate: every time in the
  firmware is a fixed number of samples.
- Mix is part of every effect, so the host adds no dry/wet blend of its own. Input
  and output levels belong to the host.
- The Shift family and Stutter add 16 frames of resampler latency. The other
  effects use no output resampler. To resample the D/A words yourself, use
  `process_conversions` instead of the four audio entry points on that instance;
  it returns raw wet words and their times, before resampling or Mix.
- Each setup header also lists its raw knobs as `H35K_X_SETUP_KNOBS(X)`, one
  `X(key, member, name, min, max, def)` row per raw field in struct order, for a host that
  builds its own parameter table: the key it names the knob by, the member designator, the
  firmware's label, the inclusive window setup clamps the knob to, and the factory preset.
- A knob change is a new config: rerun the effect's setup and pass the result to the
  next process call. It applies at once on the next frame, and the effect's own glides
  and ramps smooth it where the device smooths it.
- Tempo-driven knobs (mod factory|one and |two) take the host's beat in `beat_ms`,
  milliseconds per beat. A positive, finite beat runs the note exactly, to the nearest
  word the device can hold, and holds at the effect's limit; NaN, zero, negative or
  infinite keeps the device's own BPM knob and its math. `h35k_modfactory1_tempo` and
  `h35k_modfactory2_tempo` report the ms or Hz each tempo-driven quantity really runs,
  with a flag when a limit held it.
- The device's modulation runs free from power-up. To put it at a song position, call
  `h35k_X_align(state, config, seconds)` when playback starts and after a jump; it exists
  for Phaser, mod factory|one and |two, String Modeller, Patch Factory (its noise), Swept
  Combs and Swept Reverb. It sets every free-running modulation phase (and the sub-block
  position with it) to where it stands `seconds` of device time after the rest state, and
  touches nothing else. The same position always gives the same state, and a call takes
  microseconds (checked under 50 us at every position up to 2^32 frames), so it is safe on
  an audio thread.
- Align is exact for any time except the random glide sweeps of Swept Combs and Swept
  Reverb. A line there draws its next target when it reaches the last, so the draws form a
  chain no closed form or period shortens. Align steps the sweeps from the rest state,
  jumping between retargets, and is exact as far as that reaches within its step budget:
  always up to 300 frames, much further for slow sweeps. For a later position it starts the
  lines from a canonical state (at rest on their base delay) before the position and steps
  on, so the lines are on a position and target they can reach, a function of the time and
  config alone. Swept Reverb's random words stay exact; Swept Combs's follow that rule.
- A modulation input patched into mod factory's LFO or detuner moves its phase by the
  signal, which align does not replay; a one-shot or up-and-down LFO ramps once from the
  rest state and holds. The other effects have no such source: the pitch shifters splice on
  the signal and Stutter's sequencer fires stutters.
- Some turns step or crackle the output while the knob moves, because the device
  does; the library reproduces that.

`make ghidra-prepare` and fixture recording download the firmware and manuals to
`reverse_engineering/downloads/`. See the [preparation guide](reverse_engineering/README.md).

## Make targets

| Target | What it does |
|---|---|
| `make build` | the static library, `build/default/libh35k.a` (the default) |
| `make install` | `libh35k.a`, the headers and `h35k.pc` under `PREFIX` (`/usr/local`), `DESTDIR`-aware |
| `make uninstall` | remove what `make install` installed |
| `make check-install` | build a C and a C++ host against a staged install |
| `make check` | every fixture, the align calls and the shared DSP checks, offline |
| `make check-fixture FIXTURE=<name>` | one fixture, or several names in quotes |
| `make check-firmware-trace` | live-ROM trace comparisons; requires verified firmware |
| `make windows` | rewrite `tests/h35k_windows.h`, each knob's window in the firmware's own descriptor, from the ROM splits |
| `make check-windows` | re-derive that table and fail if it drifted |
| `make benchmark-all-fx` | processing time in ns per frame for the knob-driven effects |
| `make benchmark-fx FX=<name>` | one effect, or several names in quotes |
| `make check-convert` | every conversion path; NEON and RVV under qemu when the cross tools exist |
| `make harness` | build the co-simulation, `build/harness/libh35k_cosim.a` |
| `make record-all-fixtures` | rewrite `tests/fixtures/` from the emulator |
| `make record-fixture FIXTURE=<name>` | rewrite one fixture |
| `make export-presets` | write `build/factory_presets.json`, the factory programs as the ReRack plugin's effects and knob values |
| `make firmware` | download the firmware set and both manuals into `reverse_engineering/downloads/`, extract the chips and split the ROMs into `reverse_engineering/firmware/` |
| `make dasm-tools` | build the standalone DSP and 6809 disassemblers |
| `make ghidra-prepare` | prepare firmware and disassemblers, build the workspace and create the Ghidra project if absent |
| `make ghidra-clean` | remove what `ghidra-prepare` generates, keeping the downloads and the Ghidra project |
| `make format` | apply clang-format |
| `make static-check` | format check, cppcheck, clang and gcc warnings and analyzers |
| `make sanitize` | every check and the quick converter test under ASan and UBSan, with gcc and clang |
| `make coverage` | gcov line and branch coverage of `src/` |
| `make clean` | remove every build artifact |

## Dependencies

- `make`, `gcc` or `clang`, `clang-format` and `cppcheck` for the library and its checks
- `python`, `ruff` and `uv`; `python-capstone` for the 6809 disassembly
- Ghidra 12.2 with PyGhidra, and the TMS320C1x SLEIGH module from
  [coleleavitt/unlace](https://github.com/coleleavitt/unlace)
- `g++` for the tools built from MAME sources, the harness and the recorder
- `poppler` (`pdfimages`) to read the scanned manuals
- `aarch64-linux-gnu-gcc` and `qemu-aarch64`, `riscv64-linux-gnu-gcc` and
  `qemu-riscv64` for the cross conversion paths; `make check-convert` skips them
  when absent
