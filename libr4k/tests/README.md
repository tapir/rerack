# How the tests work

The library is checked against the original firmware, not against expectations
written by hand. The Reverb 4000's H8 host and DSP firmware run in emulators (GDB's
H8/300 simulator, the xemu DSP56300 core and the harness in
`reverse_engineering/harness/`), the recorder stores what they compute, and
`make check` requires the library to reproduce it exactly: every setup word and
every output sample. A difference of one LSB fails.

## Record once, check offline

```
firmware --emulators--> r4k_record --> tests/fixtures/<name>
                                              |
             library --> r4k_check <----------+
```

- `r4k_record` needs the firmware and both emulators
  (`reverse_engineering/README.md`). `r4k_check` needs neither, so anyone can
  verify the library from a plain clone.
- Recording is deterministic. A fixture changes only when what it describes
  changes, never because `src/` changed.
- Audio inputs are generated, never stored. Preset fixtures use impulses or
  full-scale noise. Audio coverage also uses held tones, noise bursts, quiet
  noise, sweeps, clicks and a silent tail.

## What the fixtures hold

A fixture starts with an eight-byte magic and holds 24-bit big-endian words
(`r4k_preset_io.h`, `r4k_fixture_stream.h`). `host-math.be32` holds 32-bit words
and the `*-params.bin` files hold packed setup maps.

| Fixture | What it proves |
|---|---|
| `<preset>-<rate>` | One factory preset per effect at each rate: up to 4,096 eight-frame blocks of audio and status |
| `<effect>-stress` | The same at 48 kHz with full-scale noise |
| `ambiator-status-<rate>`, `reverb4-status-<rate>` | Both DSP status streams alongside 4,096 frames of deterministic audio |
| `vss4ts-signal-48` | Compact regression for the deterministic audio coverage signal |
| `reverb4-rapid`, `reverb4-same-chunk` | Ten edits 64 frames apart, and consecutive and simultaneous edits in one chunk |
| `vss4ts-link-sequence` | Linked and unlinked edits in the same running stream |
| `nonlin2-status-48`, `vss4ts-status-96` | Audio and both DSP status streams |
| `<effect>-edit` and applicable `-dry`, `-dry-off`, `-kill-dry`, `-wet`, `-wet-off` fixtures | A knob turned in the middle of a running stream |
| Stage fixtures (`shared`, `dvr2-tank-*`, `vss3-tail`, `vss4-96k-fir`, ...) | One firmware routine run from a known memory state |
| `nonlin2-kernel` | 48 and 96 kHz kernels at ring wrap: audio, status, cursors, and memory hashes |
| `reverb4` | Wet stage with full-scale status mix, phase state, and both status rings |
| `*-params.bin`, `ambiator-design` | The words the H8 sends for a set of knob values |
| `panel-bounds` | The front-panel window of every knob word, read from the WIZ |
| `host-math.be32` | The H8's software-float routines |

`r4k_check <fixture>` rebuilds the config from the knob values in the fixture and
replays the audio through all four entry points (`process_frame`,
`process_interleaved`, `process_split`, `process_f32`), each with the input
buffer as its own output. The first two aperture streams are the stereo audio
of the previous eight-frame block and the other two carry DSP status.

Status fixtures compare the two extra streams in the `process_frame` replay.
`make verify-status` regenerates those fixtures in the emulator.

## One source, three builds

Every `tests/test_<name>.c` is a diagnostic with its own `main`:

- `r4k_check --diagnostic <name>` runs it from the one test binary, which is what
  `make check` uses. `HOST_CHECKS` run without command-line arguments and may read packed setup fixtures. `FIXTURE_DIAGNOSTICS` take an explicit fixture path.
- `make build/default/test_<name>` links it alone, for a debugger or for the
  manual harnesses that take captured files on the command line
  (`test_vss4_reflection_input`).
- The recorder links the stage diagnostics with `R4K_LIVE_REFERENCE` defined. The
  same code then runs the firmware routine in the emulator, compares the native
  result with it and writes the fixture instead of reading it.

`align` has no fixture. It runs Reverb 4, VSS-3 and VSS-4 on silence, compares every modulation word with a rest state aligned to the same time at each rate, checks an hour and the latest accepted time by aligning, stepping and aligning again, times each call at 0, an hour and that cap against a 50 microsecond limit, and moves a running state away and back to see that nothing else changes.

A new diagnostic is listed in three places: `R4K_DIAGNOSTIC_VOID` or
`R4K_DIAGNOSTIC_ARGS` in `r4k_diagnostics.h`, `HOST_CHECKS` or
`FIXTURE_DIAGNOSTICS` in the `Makefile`, and, when it reads a fixture, the name
mapping in the `check-internals` recipe. A stage the recorder writes is also
listed in `R4K_RECORD_STAGES` and `STAGE_OBJECTS`.

`panel bounds` has no firmware capture. For every numeric knob of every effect
it builds the config at the firmware's panel bound and one step outside it: the
outside step must build the bound's config, and the bound must build a different
config than its inside neighbour. `tests/test_panel_bounds.c` lists the windows
that differ from the panel bound and the ends where the mapping quantizes or
saturates, so the config cannot tell the bound from its neighbour there. It also
holds every `R4K_X_SETUP_KNOBS` row to its panel knob's offset and window, in
struct order, with a default inside the window, and `r4k_check` holds each row's
default to the raw value the reference preset fixture records.

## Limits

- The reference is emulated firmware, not a physical unit. The emulator's address
  steps longer than a modulo buffer follow the rule in
  `reverse_engineering/README.md`, which no unit has confirmed.
- `make check-rate-reset` fills audio history at the old rate, reinitializes the
  state, then compares it against a fresh firmware capture. It covers both
  directions between 48 and 96 kHz for all seven effects.
- Each fixture is one scripted run. `make record-audio-coverage` adds longer
  signal, impulse and silence runs using the emulator at all four rates. The
  DVR-2 runs use EMT 250 and Crystal Hall with Lo Res enabled and 5.5-second tails. These
  runs do not establish parity for arbitrary knob combinations or edit schedules.
