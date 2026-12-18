# G-Major 2 effects

A C17 library that re-creates every guitar effect of the TC Electronic G-Major 2
for use as audio plugins. Each effect is bit-exact: for the same input and knob
settings it produces the same output samples as the original hardware.

- 36 effects, each a standalone module with the same small API
- 32-bit float and 24-bit fixed-point (Q23 as in original hardware) entry points
- no allocation, no global state, any buffer size
- tempo sync to the host's exact beat, with a report of what each tempo effect really runs, and LFO alignment to the song position
- SIMD float conversion: AVX-512, AVX2, SSE2, NEON, RISC-V V, fallsback to scalar

Build `libgmajor2` as a standalone static library or use it through the [ReRack plugin](../rerack-plugin/).
The library runs at 44.1 or 48 kHz. Hosts at other rates must resample.

## Effects

| Family | Effects |
|---|---|
| Gate & EQ | Three-band EQ, Noise Gate |
| Filter | WahWah, TouchWah, Auto Wah, Resonance Filter, Touch Resonance Filter, Tremolo, Panner |
| Compressor | Compressor |
| Pitch | Detune, Whammy, Octaver, Pitch Shifter, Intelligent Pitch Shifter |
| Modulation | Classic and Advanced Chorus, Tri-Chorus (normal, asymmetric), Classic and Advanced Flanger, Through-Zero Flanger (negative, positive), Vibrato, Vintage and Smooth Phaser, Vintage and Modern Univibe |
| Delay | Ping Pong, Dynamic, Dual, Reverse |
| Reverb | Spring, Hall, Room, Plate |

## Using the library

Call `gm2_device()` from `gm2.h` for the immutable effect and parameter catalog.
Use `effects[i].knobs[j]` for the range, default and choices. The device's
`format` and `parse` callbacks convert between raw values and display text.
Pass the linked parameter's raw value when `link >= 0`, otherwise pass zero.
Pass the original raw values in knob order to `device->blend(i, values, &blend)`
for gains relative to the fixed controls and any routing differences.

`device->channels(i, values, deviceRate)` reports the wet input layout, pin roles,
supported and default modes, and output. Pass engine values after applying fixed
controls, or `NULL` for defaults. Route by `layout`, not by the internal mix in `input`.

Use `deviceRate` to select the processing rate. Each effect supplies its own
`engine`: allocate `bytes` of zeroed storage before playback, configure it,
then reset and process. Reconfigure without resetting to preserve tails.
Use `copy` for snapshots and `align`, when available, for transport jumps.
`syncKind` identifies controls that can follow a note. `formatShort` supplies
compact labels without the extra raw rate index.

The four delays apply Mix twice to the wet path. On the Univibes,
Phase Mix controls notch depth and remains an effect parameter.
Tempo-synced modulation follows beats; Ignore leaves the LFO free-running.

```sh
make                 # build/default/libgm2.a
sudo make install    # libgm2.a, the headers and gm2.pc into /usr/local
cc plugin.c $(pkg-config --cflags --libs gm2)
```

Default build uses SSE2, `CFLAGS='-O2 -march=x86-64-v3'` builds the AVX2 converter and `CFLAGS='-O2 -march=x86-64-v4'` builds it against AVX512. ARM and RISC-V uses vector extensions by default if your CPU supports it.

Sample rates other than 44.1 kHz and 48 kHz are refused. Plugins should resample in that case.

Each setup header also lists its raw knobs as `GM2_X_SETUP_KNOBS(X)`, one `X(key, member, name, min, max, def)` row per raw field in struct order, for a plugin that builds its own parameter table: the key it names the knob by, the member designator, the firmware's label, the inclusive window setup clamps the knob to, and the factory preset. The host's `beat_ms` has no row. The Reverb's list gives the Spring bank's presets and `GM2_REVERB_SETUP_BANKS` gives the Hall, Room and Plate banks'.

## Tempo

A tempo effect takes the host's beat as `beat_ms` and a Tempo value that picks the note length it plays.

- A beat that is positive and finite is exact: the effect plays the note's true length at its sample rate, held only at its own limit. For a delay that is the nearest sample of the length, at most 1800 ms; for the Reverse Delay it is its click-free grain, 42 to 858 ms at 48 kHz and 46 to 934 ms at 44.1 kHz; for an LFO it is the exact rate, held between 0.0501 and 19.95 Hz.
- A beat that is NaN, zero, negative or infinite runs the device's own math at its factory Tap Time of 500 ms, bit-exactly. Pass a NaN when the host has no tempo.

`gm2_<effect>_tempo(context, raw, out)` reports what each tempo-driven quantity really runs at: the delay in ms or the rate in Hz, a flag for a value held at a limit, and a NaN while Tempo is at Ignore. Each setup header states the order of its entries.

## Testing and Benchmarks

```sh
git clone https://github.com/tapir/rerack.git
cd rerack/libgmajor2
make check                # test every effect against its recorded hardware output, then measure the tempo path
make benchmark-all-fx     # ns per stereo frame for each effect
```

| Target | What it does |
|---|---|
| `make check` | replays every effect's recorded firmware output through the library, compares every knob with the firmware's descriptor window, then measures the tempo path |
| `make check-fixture FIXTURE=<name>` | one effect |
| `make check-descriptors` | read the knob windows from the firmware and fail when `tests/descriptor_windows.h` is out of date |
| `make check-install` | build a C and a C++ program against an installed copy |
| `make benchmark-fx FX=<name>` | time one or more effects |
| `make check-convert` | every float on every conversion path |
| `make static-check` | clang-format, cppcheck, gcc and clang warnings and analyzers |
| `make sanitize` | the checks under ASan and UBSan, with gcc and clang |
| `make coverage` | gcov line and branch coverage |
| `make record-fixture FIXTURE=<name>` | re-record an effect's fixture from the firmware |
| `make record-descriptors` | rewrite `tests/descriptor_windows.h` from the firmware |
| `make ghidra-prepare` | fetch the firmware and manual, build the disassembly and Ghidra project |
| `make ghidra-clean` | remove what `ghidra-prepare` generates, keeping the downloads and the Ghidra project |
| `make export-presets` | decode the 100 factory presets into `build/factory_presets.json` and verify them |

The repository holds neither the firmware nor the manual. The record targets, `make check-descriptors` and `make ghidra-prepare` download TC's firmware updater and manual from the Internet Archive and extract the firmware locally ([`reverse_engineering/README.md`](reverse_engineering/README.md)).

## Dependencies

- `make`, `gcc` and `clang` (C17)
- `clang-format` and `cppcheck`: static checks
- `aarch64-linux-gnu-gcc` and `qemu-aarch64`: the NEON conversion check
- `riscv64-linux-gnu-gcc`, `riscv64-linux-gnu-glibc` and `qemu-riscv64`: the RISC-V vector conversion check
- xemu DSP56300 toolkit ([xemu-project/dsp56300](https://github.com/xemu-project/dsp56300)): the emulator library for recording fixtures and descriptor windows, and `dsp56300-disasm`
- `python`, `ruff` and `uv`: the workspace and Ghidra scripts
- Ghidra 12.2 with the Ghidra-Rare DSP56300 extension ([aleph-void/ghidra-dsp56300](https://github.com/aleph-void/ghidra-dsp56300)) and PyGhidra
- `perf`: optional, for profiling