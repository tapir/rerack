# Reverb 4000 effects

A C17 library that re-creates the seven effects of the TC Electronic Reverb 4000
for use as audio plugins. The library produces the same samples as the firmware
for the inputs and knob settings covered by the emulator tests.

- Seven effects with the same small API
- 32-bit float and 24-bit fixed-point (Q23) entry points
- No allocation, no global state, any buffer size
- Eight frames of latency, with in-place stereo processing
- Align the modulation of Reverb 4, VSS3 and VSS4 to a song position
- SIMD float conversion: AVX-512, AVX2, SSE2, NEON and RISC-V V, with a scalar fallback

Build `libr4k` as a standalone static library or use it through the [ReRack plugin](../rerack-plugin/).
The library needs neither firmware nor an emulator at runtime.

The float/Q23 converter is adapted from `libgmajor2` under [GPL-3.0-only](LICENSES/GPL-3.0-only.txt).

## Effects

| Family | Effects |
|---|---|
| Reverb | Ambiator, DVR2, NonLin2, Reverb4, VSS3, VSS4, VSS4TS |

## Using the library

Call `r4k_device()` from `r4k.h` for the immutable effect and parameter catalog.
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

The wet render centres Ambiator's Position and VSS-4's Dry Pan.
VSS-4 TS retains a separate Reverb Level for each engine. A host adding
its own dry signal bypasses the device's input DC filter.

```sh
make                 # build/default/libr4k.a
sudo make install    # libr4k.a, the headers and r4k.pc into /usr/local
cc plugin.c $(pkg-config --cflags --libs r4k)
```

Include `r4k.h` from C or C++. Build the effect config off the audio thread, then
pass it to each process call. A new same-rate config applies as an edit and
keeps the delay tail, even when it came from a different preset. The host
application handles preset recall, including any mute and release. Reinitialize
state to discard the tail or change sample rate. Allocate large state objects
off the stack.

Each setup header also lists its raw knobs as `R4K_X_SETUP_KNOBS(X)`, one
`X(key, member, name, min, max, def)` row per knob field in struct order, for a
host that builds its own parameter table: the key it names the knob by, the
member designator, the panel's label, the inclusive window setup clamps the knob
to, and the effect's reference preset value. Bool fields (`dry_enabled`,
`dry_pan`, `legacy_mode`, `link`) have no row.

To lock the modulation to a song position, call `r4k_reverb4_align`, `r4k_vss3_align` or
`r4k_vss4_align` with the state, its config and the position in seconds when playback starts
and after a jump. The modulation moves to where a rest state holds it after that long and the
delay lines and filters keep their contents. Reverb 4 moves its two phase accumulators. VSS3
moves each slot's ramp, counter and gain; the slot visits follow the delay cursor, so they
keep its position in their 32-call cycle, and the tap coefficients a slot rewrites keep their
values until its next visit. VSS4 moves its fourteen reflection phases and their update clock;
the fractional offsets that smooth the steps settle onto the new phases within 1792 tank
calls. Each call takes a bounded time that does not depend on the position: under 1.5 µs measured
with a cold cache, and the `align` diagnostic holds it under 50 µs at 0, 1 h and the 2^40-frame
cap. Ambiator, NonLin2 and VSS4TS run no modulation that shapes their sound. DVR2 has no align
call: its three modulated taps follow a random walk that an LCG draw steers every 4801 tank
calls, and the taps never forget a draw. One different draw left them up to 59 samples apart
throughout the seven minutes tested, so no bounded rule gives the stepped state, and resetting
the taps would click.

The default x86-64 build uses SSE2. Use `CFLAGS='-O2 -march=x86-64-v3'` for AVX2
or `CFLAGS='-O2 -march=x86-64-v4'` for AVX-512. On ARM and RISC-V, the converter
uses vector instructions when the compiler target enables them.

All effects support 44.1, 48, 88.2 and 96 kHz, and every other rate is refused.

For DVR-2, migrate 0.1 raw values to the named controls: old `hi_decay` is
`lo_decay`, old `trim_lo` is `hi_decay`, `lo_band` is `input_trans`, `hi_band`
is `trim_lo`, and `high_resolution` is `lo_res` (1 reduces resolution).
Old `input_trans` selected the preset mode, not the transformer. Use
`legacy_mode` for the legacy preset mode. A live switch keeps the delay history
and the first tank filter. Initializing a new state clears the history and sets
the new filter.

DVR-2's Lo Res, which `legacy_mode` forces on, adds the vintage noise the manual
describes, so the output never returns to zero, even from silence: about
-90 dBFS of noise over a few hundred Q23 LSB of negative DC.

## Testing and Benchmarks

```sh
git clone https://github.com/tapir/rerack.git
cd rerack/libr4k
make check           # compare every effect with recorded firmware output
```

| Target | What it does |
|---|---|
| `make check` | Replay all fixtures and run offline diagnostics and rejection tests |
| `make check-fixture FIXTURE=vss4-preset-48` | Replay one audio fixture through all four entry points |
| `make benchmark` | Time all seven effects at 48 kHz in nanoseconds per stereo frame |
| `make check-install` | Build and run C and C++ programs against an installed copy |
| `make check-convert` | Test the float/Q23 conversion paths |
| `make format` | Apply `clang-format` and `ruff format` |
| `make static-check` | Run the format check, cppcheck with style checks, the GCC and Clang strict warnings and analyzers on every conversion path, and `ruff`. Pass `H8_ROOT` to include the recorder |
| `make sanitize` | Run the checks and the quick converter tests under ASan and UBSan with GCC and Clang |
| `make coverage` | Print gcov line and branch coverage of `src/` |
| `make clean` | Remove `build/` |
| `make check-internals` | Replay lower-level DSP and parameter fixtures |
| `make check-live` | Re-record the preset, edit and stage captures and re-run firmware reference checks |
| `make verify-all-presets` | Compare 173 factory presets at four rates with fresh emulator captures |
| `make verify-setup` | Compare individual and joint knob settings against firmware setup |
| `make verify-panel-bounds` | Compare the knob windows with the firmware's front-panel bounds |
| `make record-panel-bounds` | Regenerate the knob window table from the firmware |
| `make record-audio-coverage` | Compare long deterministic audio, impulse and silence runs at all four rates |
| `make verify-automation` | Re-record and compare mid-stream firmware edit fixtures |
| `make verify-recall` | Probe same-effect firmware recall for tail retention after mute release |
| `make ghidra-prepare` | Fetch the firmware and manual, then prepare the Ghidra imports |

The benchmark uses a fixed factory preset for each effect and deterministic
stereo noise. It times the split Q23 API in 128-frame buffers, with setup and
signal generation outside the timer. Results are the median of seven runs of
two seconds of audio after one second of audio warm-up. Use
`make benchmark BENCH_RATE=96` to test the double-rate path or
`make benchmark FIXTURE=vss4-preset-96` to time one preset. Use the same CPU
and compiler flags when comparing builds.

`make check` needs neither firmware nor an emulator. The repository does not
contain the firmware or manual. Recording fixtures and `make ghidra-prepare`
fetch reference inputs from the Internet Archive. See
[`reverse_engineering/README.md`](reverse_engineering/README.md) for recording
commands and the limits of the edit fixtures, and
[`tests/README.md`](tests/README.md) for how the fixtures and diagnostics work.

## Dependencies

- `make` and a C17 compiler: build the library; a C++17 compiler and `pkg-config`: install checks
- `clang-format`, `cppcheck`, GCC, Clang and `ruff`: static checks; `gcov`: coverage
- `aarch64-linux-gnu-gcc` and `qemu-aarch64`: NEON conversion checks on x86-64
- `riscv64-linux-gnu-gcc` and `qemu-riscv64`: RISC-V vector conversion checks on x86-64
- GNU GDB's H8/300 simulator, the patched [xemu DSP56300 toolkit](https://github.com/xemu-project/dsp56300), zlib and zstd: record fixtures
- `python3`: offline fixture rejection tests; `curl` and `dsp56300-disasm`: prepare the firmware workspace; Ghidra with a DSP56300 extension: inspect the imports
