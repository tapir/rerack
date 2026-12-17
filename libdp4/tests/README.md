# How the tests work

The library is checked against the original firmware, not against expectations
written by hand. The OS runs on the extracted HD6303R and computes what it writes
to the ESPs; the recorder replays those writes into fresh ESP cores, runs audio
through them and stores what they answer. `make check` then requires the library
to reproduce every setup word and every output sample exactly.

`make benchmark-all-fx` times every effect's interleaved entry point and the
self-test control. `make benchmark-fx FIXTURE=<name>` selects one effect.

Checks that run today: `check-signal` (the generated input), `check-esp-math`
(the ESP arithmetic helpers against boundary vectors), `check-fixture` (the
framework's own `selftest` and all 49 effects), `check-align` and `check-tempo`
(both below), the fixture and benchmark CLI failure checks, and the quick converter
checks. `check-fixture` requires every registered fixture unless `FIXTURE` selects
specific names.
With staged firmware, `make check` also runs the core, board, loader, parameter-VM,
multi-unit, session and lifter checks in `reverse_engineering/harness/`. `make check-convert` verifies every
32-bit float on the scalar, SSE2, AVX2, AVX-512, NEON and RVV Q15 paths, and
`make check-install` builds C and C++ consumers from the staged package.
Two opt-in targets render audio per run: `make check-preset-audio` compares the
firmware's own rendering of the 50 one-unit ROM presets with the same script through
libdp4, and `make check-preset-wiring` renders those same 50 standard 1U entries of
`build/factory_presets.json` from that JSON alone (`dp4_preset_json`) and requires
every entry to be bit-exact.

## The tempo check

`make check-tempo` (`tests/test_tempo.c`) holds Tempo Delay to its tempo rule. Each case
runs an impulse through the effect's frame entry point with the mix fully wet and the
regeneration at zero, and requires the echo to land on the nearest sample of the note's
true length at the device rate, or at the end the memory reaches, which the report has to
call `limited`; the report's time has to be the echo's own. It covers all 12 notes at beats
of 100, 333.3, 500, 923, 1200 and 2500 ms, Fine Tune at -99, 0 and 99, and beats that are
NaN, zero, negative or infinite, which keep the Internal Clock Tempo knob's own word. The
ratios, the rate and the Fine Tune step are written out in the test, never read back from
the library.

## The align check

`make check-align` (`tests/test_align.c`) covers every effect with a `dp4_<name>_align` call,
listed in `DP4_ALIGNS` (`tests/dp4_effects.h`) and described next to its knob table by
`DP4_EFFECT_ALIGN` (the GPRs the call moves and how it places them, from
`reverse_engineering/gen_align.py`). Each effect is held against itself, run from its rest
state through the process entry point on silence, on the defaults, all minimums, all
maximums and one random knob vector:

- Determinism: the same position gives the same words on a fresh state and on one that has
  run audio, which changes nothing but the phase words (and the phaser's CMR); negative and
  non-finite times give the rest words; `dp4_lfo_frames` gives back every frame count.
- Time: no call takes more than 50 microseconds, the fastest of five calls at each of
  positions from 0 to the cap (`DP4_LFO_SECONDS_MAX`) and beyond it, over the four knob
  vectors (not asserted under a sanitizer). The slowest call is printed per effect.
- Exact words (accumulators, hold clocks, the rotor's DIFF word) equal the stepped run's at
  0, 1, 2, 3, 5 and counts around block and smoothing-window boundaries up to 10 s, and the
  1 hour words equal those of the state 10 s earlier stepped on; `dp4_lfo_last_fire` equals
  the clock run frame by frame.
- The LFO pairs lie on the stepped orbit: radius within 2 % of full scale and angle within
  0.03 rad plus 0.1 % of the angle travelled at those counts (an euler pair above 0.02 rad
  per frame saturates chaotically and is not compared); at 1 hour the placed radius is
  within 2 % of the pair stepped alone on the default vector. The held and smoothed words
  beside a pair are within 1 % of full scale plus the pair's angle error, and the rotor's
  speed and rate within 10 %.
- Continuity: a state aligned to n and run F frames sits where a state aligned to n + F
  does, and aligning a running state to the frame it is at, or the next, leaves the output
  with no step larger than twice the output's own largest sample to sample change in that
  window.

`test_align --report` prints each pair's radius and angle error against the stepped pair at
10 s (through the effect) and 1 hour (the pair stepped alone), and the held and smoothed
words. For a pair that starts on the rail (the rest word `$7FFFFE`) with rate `a` per frame,
the angle error of the leapfrog and euler pairs, in rad, is:

| rate | k | leapfrog 10 s | leapfrog 1 h | euler 10 s | euler 1 h |
|---|---|---|---|---|---|
| 0.003 Hz | 5 | 0.018 | 2.9 | 0.018 | 1.9 |
| 0.03 Hz | 50 | 0.002 | 0.75 | 0.002 | 0.72 |
| 0.3 Hz | 428 | 7e-4 | 0.28 | 5e-4 | 0.19 |
| 2.2 Hz | 3318 | 3e-4 | 0.087 | 1e-3 | 0.34 |
| 8.1 Hz | 11957 | 8e-5 | 0.023 | 0.012 | 2.1 |
| 68 Hz | 100000 | 2e-5 | 2e-4 | 2.0 | 1.1 |

The error comes from the truncation of the program's own words, which the rule models as a
centre shift but not as a drift of the rate, and grows linearly with the position; the
euler pair also saturates against the rails.

## Record once, check offline

```
OS (HD6303R) --writes--> fresh ESP cores --audio--> dp4_record --> tests/fixtures/<name>.bin
                                                                         |
                          native library --------------> dp4_check <-----+
```

- Run `make ghidra-prepare` before recording so the harness has the staged ROMs.
  `dp4_check` needs neither the ROMs nor the harness, so a plain checkout verifies
  every recorded effect.
- Recording is deterministic: a fixture changes only when its effect description,
  the generated input or the fixture format changes, never because `src/` did.
- Inputs are generated (`dp4_signal.c`), never stored. Fixtures hold only the
  firmware's answers and the knob values that produced them.

## Describing an effect

One description per effect, shared by recorder and checker (`tests/dp4_effect.h`):

- `tests/effect_<name>.c`: the knob table, the setup-word list and the native
  adapter. A knob is `{name, min, max, def, max_frames, offset, bytes}`: its
  descriptor window, and where its value sits in the unit's 34-byte
  value array (byte 0 is the algorithm number; two-byte knobs are big-endian;
  Volume is byte 32 and Mix byte 33). The description also names the OS side: the
  algorithm number, a factory preset (50..99, the ROM presets) and its class that
  load the algorithm, the number of ESP units, and the setup words as
  `{unit, gpr}` pairs, the 24-bit GPR values the OS writes for a knob vector.
  `DP4_EFFECT_DEFINE` builds the native adapter from two functions: `raw()` fills
  the module's raw struct from a knob vector, `words()` lists the config's setup
  words in that order. `knob_unit` names the ESP unit whose value array each knob
  belongs to (NULL: the algorithm's first unit). A description whose knobs do not all
  sit on the first unit uses `DP4_EFFECT_DEFINE_UNITS(..., knob_unit, ...)`, which
  fills `.knob_unit` and checks each unit's value bytes for collisions separately;
  the Vocoder's knob table has six entries per band.
- `tests/firmware_<name>.c`: one line, `DP4_FIRMWARE_GENERIC(name)`. A single
  generic adapter drives every algorithm through the OS's own parameter code.
- One entry in `tests/dp4_effects.h`.

Then `make record-fixture FIXTURE=<name>`, `make check-fixture FIXTURE=<name>`,
`make coverage`, and confirm that a deliberately broken constant makes the check
fail.

## What a fixture proves

| Part | Contents | What it proves |
|---|---|---|
| Setup words | the GPR words the OS writes for each knob alone (every position, or 32 spread positions for wide knobs) and for four multi-knob walks | the setup math, its clamps and the way knobs interact |
| Audio | one long scripted run on the generated signal, every output sample | the audio kernel and the effect of a knob turn |

The script moves each knob through its minimum, 33 %, 66 %, maximum and default,
sweeps knobs, and turns each ten times 64 frames apart so that turns land while
the previous one still acts. Segment lengths are offset. Delay-time knobs hold
their maximum long enough for the delay memory to wrap (`max_frames`).

The generated signal cycles through noise, held notes, bursts, quiet noise, a
sweep, clicks and a 110 → 300 Hz note change. A frame is one ESP pass per occupied
unit: Q15 in `int32_t`, one pair in and one pair out. The inputs feed SER0L/SER0R
of every unit and SER2 of a unit takes its pair partner's SER3 pair from the
previous frame, so the units of a multi-unit algorithm exchange their internal link
the way the board wires it. A one-unit effect's output is read from SER3L/SER3R of
unit A; a multi-unit one takes SER1 and SER3 of the second unit of each pair (B, D),
summed and saturated to Q15. The fixture header stores the rate the
signal was generated at in millihertz (38,759,690; the generator takes the nearest
whole hertz, 38,760). That is a property of the recorded input, not the device's
sample rate.

## How the checker compares

- **Description:** the effect's own invariants (windows, offsets, no two knobs on
  the same value bytes, algorithm and preset ranges), that the fixture's knob
  table equals the effect's, and that the effect's `DP4_X_SETUP_KNOBS` list holds
  one row per knob in the table's order with a label starting with the table's
  (a fixture name holds 23 bytes, so it is cut there), the same window and the same
  factory preset. The self-test effect has no list; its knobs are the framework's.
- **Setup:** every recorded knob vector's words, with configs filled with junk
  first so a word the setup forgets to write shows up; each knob at min−1 and
  max+1 must give exactly the words of min and max; NULL pointers and a context
  without a rate are refused.
- **Audio:** every run is replayed through split Q15, planar float (in place),
  interleaved and per-frame entry points with random chunk sizes; the paired
  paths get junk in the input bits above bit 15, which the kernel must ignore.
  Outputs are compared as signed 16-bit values.
- **Fixture container:** magic, exact device rate, section kinds and sizes, no
  trailing bytes. Internal state is not compared.

## How the recorder drives the firmware

A knob turn is the OS's own parameter code: the value bytes go into the unit's
value array and the same routine the encoder uses sends the parameter, writing the
GPR words through the host port. Because the native setup is a function of the
knob vector alone while the OS's words also depend on history (two records can
write one GPR, and the post-load declick ramp quantises the mixer gains `$7C/$7D`),
the recorder defines the state of a knob vector as the one the OS settles to when
every knob record of every unit is sent twice, the mixer records last, and the
ramps have run out. The recorder captures those writes and applies them
to the replayed ESPs between frames. An adapter never copies staged words onto
live ones and never takes a value from the library, so a fixture cannot agree
with the library by construction. `selftest`, an effect that exists only to test
the framework, has an independent stand-in adapter (`firmware_selftest.c`) and a
committed fixture.

## Limits

- Everything is recorded at the device rate. The library runs at that rate and
  the host resamples; other rates are not compared with the firmware.
- Each fixture is one scripted run; a knob combination the script never reaches is
  not covered.
- Host writes are applied at frame boundaries on the port's fixed schedule; the
  recorder uses the same schedule, so fixtures check the arithmetic, not the
  device's real timing of the HD6303 around the ESP.
- Modulators, bypass, kill, routing and the device's input/output level
  controls are not part of an effect and are not recorded.
