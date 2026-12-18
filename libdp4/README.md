# Ensoniq DP/4 effects

`libdp4` is a project to recover the Ensoniq DP/4 v1.15 effect algorithms and
reimplement them as independent native C17 modules. The original HD6303 firmware
and ESP microcode, run in a corrected co-simulation harness, are the reference
oracle. Hardware emulation is test tooling, not part of the library.

The workspace has 400 preset records, the 62-algorithm descriptor table with
its 57 distinct ESP load streams and a 10,391-instruction Ghidra baseline,
generated locally. Every algorithm's parameter records decode, and the recorder
replays what the OS writes into fresh ESP cores. All 49 effects are complete
(native setup, kernel and a firmware-recorded fixture). Exactness is claimed only
against the corrected emulator; the wiring between ESP units, which the three
multi-unit effects depend on, comes from the main board's schematic and only the
behaviour of those effects can confirm it. A device preset that chains units is
outside the library: each effect is one stereo pair in and one stereo pair out.

## Reverse-engineering workspace

From a fresh checkout, install the [workspace prerequisites](reverse_engineering/README.md#tools),
then run:

```sh
make ghidra-prepare   # download and verify firmware and PDFs, build local analysis
make ghidra-clean     # remove generated analysis, keep downloads and Ghidra project
```

Downloads and extracted ROMs stay outside version control. Once prepared, the
[harness targets](reverse_engineering/harness/README.md#build-and-checks) run
without copying ROMs or installing MAME.

See [`reverse_engineering/README.md`](reverse_engineering/README.md) for inputs,
tools and generated paths, and [`AGENTS.md`](AGENTS.md) for the implementation and
testing contract. [`reverse_engineering/EFFECTS.md`](reverse_engineering/EFFECTS.md)
holds verified reusable findings.

## Library

Each in-scope algorithm is one standalone effect, with multi-chip algorithms kept
as one kernel. The public API provides Q15 split, interleaved
and per-frame entry points plus planar float buffers, without allocation or
global state. Mix and Volume remain device knobs. The scope is every effect the
OS implements (49), including Ring Modulator and Octave Divider, which the v1.02
manual lacks, and No Effect. The 3.3 sec DDL 2U supports Loop/Record but not Loop/Replay, which
requires loop state from the running unit. All effects run at 35,720.96 Hz; the
host resamples. Tempo Delay takes the host's beat length in milliseconds. A beat that is
NaN, zero, negative or infinite keeps the device's own Internal Clock Tempo knob with the
firmware's math; any other beat runs the note at its exact length, to the nearest sample the
delay word holds, and holds at the end of the delay memory instead of wrapping.
`dp4_tempo_delay_tempo()` reports the delay the effect really runs, in milliseconds, and
whether the note was held at that end.

## Using the library

Call `dp4_device()` from `dp4.h` for the immutable effect and parameter catalog.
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

Hall Reverb's Ref 1 Send, Keyed Expander's LowPass Fc and Sine/Noise Gen's
Noise LP accept their full stored words. Factory programs can
use values outside the front panel's edit range. Tempo Delay follows
beat length, not transport position.

Every effect has setup, state initialization and four process entry points.
Include `dp4.h` for all effects, or the effect's `dp4_<name>_setup.h` for just
that effect. For example, in a C host:

```c
#include <dp4.h>
#include <stdlib.h>

dp4_context context;
dp4_context_init(&context);

dp4_rumble_setup_raw raw = {.high_pass_fc = 15, .low_pass_fc = 29,
                            .filter_gain_db = 2, .volume = 127, .mix = 127};
dp4_rumble_config config;
if (dp4_rumble_setup_config(&context, &raw, &config) != 0) {
  return EXIT_FAILURE;
}

dp4_rumble_state *state = malloc(sizeof *state);
if (state == NULL) {
  return EXIT_FAILURE;
}
dp4_rumble_state_init(state, &config);

/* For each audio block: left/right Q15 samples interleaved in int32_t buffers. */
dp4_rumble_process_interleaved(state, &config, in, out, frames);

/* When the host is done with the effect: */
free(state);
```

The raw values are the knob values the OS's parameter VM reads. `..._MIN`/`..._MAX` in the
setup header give each knob's descriptor window, the range a knob edit on the device
reaches; where the OS prints a different range, the knob's comment says so. A raw knob
takes any value its value byte holds, because a preset's stored byte can lie outside the
window. For a host that builds its own parameter table, each setup header also lists those
knobs as `DP4_X_SETUP_KNOBS(X)`, one `X(key, member, name, min, max, def)` row per knob in
struct order: the key it names the knob by, the member designator, the label the firmware
prints, the edit window and the factory preset. To turn a knob, run setup again and pass the
new config to the next process call without resetting the state.
The other entry points take planar Q15 (`process_split`), planar float
(`process_f32`) or one Q15 stereo pair (`process_frame`). Output may reuse its
corresponding input buffer; other overlap is not supported. The library does not
allocate or keep global state.

An effect with a free-running LFO also has `dp4_<name>_align(state, config, seconds)`: it
sets every modulation phase to where `seconds` of device time from the rest state leave it
(`round(seconds * 35720.96)` frames, the config unchanged), touching no delay line or
filter. A host calls it when playback starts, after a position jump and when the block's
latency changes, so a looped section sounds the same on every pass. It is safe on the audio
thread: every call takes under 15 microseconds whatever the position (`make check-align`
asserts 50), is a pure function of the config and the position, and negative or non-finite
times align to 0 and times past 4 hours to 4 hours. The DP/4's LFOs are coupled sine/cosine
pairs on saturating 24-bit adds with truncating products, which have no closed form, so
their words are not the stepped ones: the PitchShift-DDL's ramps, the sample-and-hold
clocks and the rotor's DIFF word are exact, and the pairs, the held and smoothed words and
the rotor's speed follow a deterministic rule (a placement on the pair's orbit at the exact
rotation angle per frame, `src/dp4_lfo.h`). Against the stepped pair the angle is off by
0.02 rad at 10 s and about 3 rad at 1 hour for the slowest LFO rate (0.003 Hz), by under
1e-3 rad and 0.3 rad at 0.3 Hz, and by 1e-4 rad and 0.02 rad at 8 Hz; the tremolo, panner,
phaser and EQ-Flanger pairs, which start on the rails, drift more above 8 Hz (`tests/README.md`
has the table). The radius is within 2 % at 10 s. The effects with the call are Hall, Large Room and Small
Room Reverb, 8 Voice Chorus, EQ-Chorus-DDL, Flanger, Phaser-DDL, PitchShift-DDL,
EQ-Tremolo-DDL, EQ-Vibrato-DDL, EQ-Panner-DDL, EQ-Flanger-DDL, EQ-DDL with LFO and Rotating
Speaker. Pitch Shifter, Fast Pitch Shift and Pitch Shift 2U (splice pointers with
conditional logic) and Sine/Noise Gen (a generator) stay free-running: they have no align
call. Every other effect has no free-running modulation.

## Building and checks

The 49 effects (`src/dp4_<name>.h`, one umbrella header `dp4.h`), the Q15 converter,
the parameter-VM helpers and the process macro build as `build/default/libdp4.a`.

```sh
make                    # build the static library
make check              # offline library and fixture checks, plus the firmware-backed ones when the ROM is present
make check-install      # staged install, C and C++ pkg-config consumers
make check-align        # every align call against the effect stepped through process, and its time
make check-tempo        # Tempo Delay's echo against the note's exact length, and its report
make check-convert      # every 32-bit float on every conversion path
make check-generated    # every generated effect module against the firmware decode
make check-export-presets # both ROM sets, all 400 records against firmware recall
make check-preset-audio # opt-in: the 50 standard 1U presets against libdp4
make check-preset-wiring # opt-in: each rendered from its exported JSON alone
make static-check       # Python, clang-format, cppcheck, clang and GCC
make sanitize           # library, fixtures, converter and harness under ASan/UBSan
sudo make install       # library, public headers and dp4.pc
```

`DP4_NO_SIMD` forces scalar conversion. `-march=x86-64-v3` and `-march=x86-64-v4`
select AVX2 and AVX-512 at compile time; AArch64 NEON and RISC-V vector paths
are also supported. `make record-fixture FIXTURE=<name>` records an effect from
the firmware (it needs `make ghidra-prepare` first), `make check-fixture` checks
every recorded fixture offline, `make coverage` reports line and branch coverage of
`src/` (the fixtures reach more than 99 % of every kernel). `make benchmark-all-fx`
reports nanoseconds per frame and speed relative to real time for each effect's
interleaved entry point at its default settings. Use `make benchmark-fx FIXTURE=<name>`
to measure a single effect.
