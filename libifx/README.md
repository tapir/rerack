# Intellifex LTD effects

A C17 library, `libifx`, that re-creates the six effect configurations of the Rocktron Intellifex
LTD (1995) for use as audio plugins, bit-exact against the original firmware: for the same input
and knob settings, the same output samples as the hardware's DSP.

| Configuration | Effect | Status |
|---|---|---|
| Hush; Reverb | `ifx_reverb` | complete |
| Hush; Delay; Ducker | `ifx_delay` | complete |
| Hush; 8 Voice Chorus; Delay | `ifx_chorus8` | complete |
| Hush; Pitch Shift; Delay | `ifx_pitch` | complete |
| Hush; Chorus; Delay; Reverb | `ifx_chorus_reverb` | complete |
| Hush; Pitch Shift; Delay; Reverb | `ifx_pitch_reverb` | complete |

## Using it in a plugin

Call `ifx_device()` from `ifx.h` for the immutable effect and parameter catalog.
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
All six effects take one mono buffer. A stereo host defaults to `(L+R)/2`.

Use `deviceRate` to select the processing rate. Each effect supplies its own
`engine`: allocate `bytes` of zeroed storage before playback, configure it,
then reset and process. Reconfigure without resetting to preserve tails.
Use `copy` for snapshots and `align`, when available, for transport jumps.
`syncKind` identifies controls that can follow a note. `formatShort` supplies
compact labels without the extra raw rate index.

The DSP receives one mono input and adds 32 frames of latency.
The native direct path has inverted polarity. Factory presets with an analog
direct path feed the same mono input to both the dry and wet paths.

- Run the library at the device's own sample rate, `IFX_DEVICE_RATE` (39 kHz), and resample to and
  from the host's rate. The library takes no rate: every time in the firmware is a fixed number of
  samples, so audio fed at another rate plays as if the device's clock ran at that rate.
- Feed the float entry point one mono input buffer and take its stereo output, one 32-frame block
  later. The integer entry points take that same one word, as the A/D delivers it. A host with
  stereo input combines its two channels before the call. `src/ifx.h` states the contract every
  effect follows.
- Direct Post, the dry signal after the digital Hush, is part of each effect, bit-exact. Direct Pre
  is the device's analog dry path and is modelled, not bit-exact: with the raw `analog_direct` on
  and DIRECT HUSH at PRE, the effect adds its input at L/R DIR LVL through the MCU's latch curve.
  With it off, the effect outputs only what the DSP does, and at PRE a host mixes in its own dry.
- On a playback start or position jump, the chorus and pitch effects take `ifx_X_align(state, config, seconds)`, which puts their LFOs, sweeps and pitch grains where the device would hold them `seconds` after state_init, so a looped section starts from the same phase on every pass. It moves nothing else and takes constant time (under a microsecond, checked below 50 microseconds at any position), so the audio thread can call it. The pitch grains are exact. A chorus voice's LFO is exact and its sweep within half a word of the stepped run, until the sweep reaches the resync window, which a large DEPTH at a slow RATE does (some factory presets have such a voice): the firmware resets the LFO there and a constant-time call cannot replay that, so such a voice takes the closed form, which ignores the reset. A position past 12 hours aligns to 0. `ifx_reverb` and `ifx_delay` have no modulation and no align call.
- The raw `output_level` is the panel's OUTPUT LEVEL pot, also modelled: 0..100 %, linear. A change
  of it, of the direct path's levels or of `analog_direct` glides over 26 ms, so none of them
  clicks. At 100 % and with `analog_direct` off, the output is the DSP's, bit-exact.
- Each setup header also lists the configuration's raw knobs as `IFX_X_SETUP_KNOBS(X)`, one
  `X(key, member, name, min, max, def)` row per raw field in struct order, for a host that builds
  its own parameter table: the key it names the knob by, the member designator, the firmware's
  label, the inclusive window setup clamps the knob to, and the configuration's factory preset.

## Make targets

| Target | What it does |
|---|---|
| `make build` | `build/default/libifx.a` (the default) |
| `make install`, `make uninstall` | the library, its headers under `include/ifx/` and `ifx.pc`, under `PREFIX` |
| `make check` | every fixture and the host checks, offline ([`tests/README.md`](tests/README.md)) |
| `make check-fixture FIXTURE=<name>`, `make check-tables`, `make check-host` | one part of `make check` |
| `make check-install` | build a C and a C++ host against a staged install |
| `make check-convert` | the float converter on every float, every SIMD path |
| `make record-fixture FIXTURE=<name>`, `make record-all-fixtures` | record fixtures from the firmware harness (fetches the EPROM) |
| `make export-presets` | the 80 factory presets as `build/factory_presets.json`, checked against the firmware's own recall in the harness (`CATALOG=` names the plugin's catalog) |
| `make inputs` | download the EPROM and the manual into `reverse_engineering/inputs/` unless present |
| `make sanitize`, `make coverage` | the checks under ASan and UBSan; gcov coverage of `src/` |
| `make benchmark-all-fx`, `make benchmark-fx FX=<name>` | processing time per frame |
| `make ghidra-prepare` | fetch and verify the EPROM, split it, disassemble both processors and build the Ghidra project |
| `make ghidra-clean` | remove what `ghidra-prepare` generates, keeping the Ghidra project |
| `make harness`, `make tools`, `make dsp-core-check` | the firmware harness, its programs and the DSP core's memory-map check (`reverse_engineering/README.md`) |
| `make format` | apply clang-format |
| `make static-check` | clang-format check, cppcheck, gcc and clang warnings and analyzers, ruff |
| `make clean` | remove `build/` |

The targets that need the EPROM download it, and the manual, from the Internet Archive into
`reverse_engineering/inputs/`. A copy of either in the project root or `reverse_engineering/inputs/`,
under any name, is found by SHA-256 and used instead ([`reverse_engineering/README.md`](reverse_engineering/README.md)).

## Dependencies

- `make`, `gcc` and `clang` (C17), `clang-format`, `cppcheck`
- `check-convert`: `aarch64-linux-gnu-gcc`, `riscv64-linux-gnu-gcc`, `qemu-aarch64`, `qemu-riscv64`; `coverage`: `gcov`
- `python3`, `ruff`: the workspace scripts
- `export-presets`: `../rerack-plugin/build/catalog.json`, the plugin's effect catalog
- Ghidra 12.2 with Ghidra-Rare's DSP56000 module ([aleph-void/Ghidra-Rare](https://github.com/aleph-void/Ghidra-Rare)) and PyGhidra