# How the tests work

The H3500's three TMS32010s and its 6809 run in a cycle-level co-simulation
(`reverse_engineering/harness/`). The recorder stores the model's answers, and
`make check` requires the library to reproduce them exactly. A difference of one
LSB fails. Some adapters isolate DSPs, patch code, or substitute hardware timing.
`make check-firmware-trace` runs separate [unmodified-ROM checks](../reverse_engineering/FIDELITY.md),
including native audio comparisons for Long and Dual Digiplex, Dense Room,
Ultra-Tap, Reverb Factory and Band Delay, plus raw D/A conversion comparisons
for Reverse Shift. Dual Shift checks both replay from live tap jumps and
program 611 from rest. Separate checks cover the shift family's
live splice handoffs, Diatonic Shift's host-controlled retunes, and the
analyzers in Patch Factory, Multi-Shift and Vocoder.

`tests/h35k_record.c` builds with the harness library and records any effect
listed in `tests/h35k_effects.h`. `tests/h35k_presets_dump.c` drives the same
firmware adapters for `make export-presets`, which writes
`build/factory_presets.json` through `reverse_engineering/export_presets.py`.

## Record once, check offline

```
firmware --emulator--> h35k_record --> tests/fixtures/<name>.bin
                                              |
             library --> h35k_check <--------+
```

- `h35k_record` needs the firmware set and the harness library,
  `build/harness/libh35k_cosim.a`; `h35k_check` needs neither, so anyone can
  verify the library from a plain clone.
- Recording is deterministic. A fixture changes only when what it describes
  changes (an effect's knob table or test script, the input signal, the fixture
  format), never because `src/` changed.
- Inputs are generated (`h35k_signal.c`), never stored. The fixtures hold the
  answers from the recorder's firmware model.

## What a fixture holds

Each effect's fixture has the knob table it was recorded with, which must match
the effect's, then two parts.

| Part | Contents | What it proves |
|---|---|---|
| Setup words | the 16-bit DSP words the firmware's setup stages, for each knob on its own at every position (or 32 spread positions for wide knobs), for four multi-knob presets walked one knob at a time, and for every factory program built on the algorithm | the setup math, including its clamps and the ways knobs interact |
| Audio | one long scripted run on the generated signal, with every output sample | the audio kernel, the parameter glides and ramps |

For fixed-rate effects the recorder combines the modeled D/A words with the
ROM's MDAC codes using independent ideal Mix arithmetic. Where the D/As run
off the frequency synthesizers (the shift family and Stutter), the audio part
holds every conversion instead: its word, a timing record wherever a
converter's step changes, and each segment's Mix codes. The checker compares
each frame's conversions with `h35k_X_process_conversions`, then builds the
outputs the four entry points owe from them through the D/A output stage.

The audio script moves each knob through its minimum, 33 %, 66 %, maximum and
default, sweeps every knob, and turns each knob ten times 64 frames apart, so
every turn lands while the previous one still glides. Segments are offset so the
turns land on each phase of the test grid. A delay-time knob holds its maximum
for 65,536 frames, one full pass of the 64 K-word delay memory at 44.1 kHz, or
for as long as its own longest delay takes to fill where that is shorter.

The input signal cycles through full-scale noise, held notes, noise bursts,
quiet noise, a 20 Hz to 20 kHz sweep and full-scale clicks, which open and close
gates and detectors and drive filters and limiters to their rails. A clean note
change, 110 Hz to 300 Hz, exercises the pitch tracker's lock and handover.

Each setup record starts from a fresh load of the effect's program, applies only
the knobs that differ from the program defaults, in device order, and runs until
the host is quiescent. Swept Combs's and Swept Reverb's one-shot glide timer
(`$61D6` set) runs after the edits until it expires or for 8,192 ticks, the
native setup's limit.
Its setup words are the last host word sent to each address, from the
co-simulation's word log, because DSP3's sweep generator moves its own data
words. A factory record is read from its preset and then replayed through the
same default sequence, so unset lines do not inherit the previous vector's
state, nor a program's own analog Levels and Mix glide. A knob table entry's
`reach` is the largest value the device's own edit path sets when the knob's
window goes further: the script stays within it, and a factory program with a
value beyond it is recorded from its own load (Reverb Factory's line delays:
NRPN sets at most 8191 samples, the window is 0..65535, and programs such as
211 CANYON hold up to 35041). `step` spaces the scripted positions where NRPN
sets only every second or fourth value (Phaser's rates, Band Delay's delays,
frequencies, Q and Feedback). A value NRPN cannot set (Phaser's Release default
15, Band Delay factory 692's Q 95.69 %, String Modeller factory 648's Pitch
-36.50 notes) goes in through the panel
(`tests/h35k_panel.h`): the recorder walks the pages by the LCD's soft-key labels
and types the value on the keypad, then leaves the panel there, since returning
to Phaser's page 1 would resend its sweep words. Band Delay records a factory
program's values clamped to their windows, as the page uses them.

The factory programs are `tests/h35k_factory.h`: every program 150..999,
grouped by the algorithm the OS reports in `$600A` after loading it in the
co-simulation. A record's code tag is not enough (398 carries 109's tag and
loads 106). A program whose knob a modulation source keeps moving (Swept
Combs 420 and 632 sweep Image) is recorded with the value the knob holds after
the load's start-up silence; the modulation itself is not ported.

Digiplex recordings start at DSP3 copy 0. For Swept Combs and Swept Reverb the
sweeps start on the first main-loop pass, so the recorder finds that pass by
reading the DSP3 PC and write counter. Their timekeeper runs every 64 frames
from the audio origin. The per-line knobs use 768-frame segments; M Delay and
Delay 6 hold their maximum for 65,536 frames.

Reverb Factory's DSP2 interrupts the host, which a unit only services after
powering up on a saved program, so its recorder powers up on 107
(`h35k_cosim_config.boot_program`) instead of changing program, and starts at
the first frame with the three DSPs at their loop heads (`$0891`, `$094D`,
`$087C`, DSP2 at the head of its third block), 1,569 frames after the power-up
on tick phase 11. A program change to the loaded program sends nothing, so every
setup record starts from a power-up. The script changes one knob at a time from
the defaults, where the gate is disabled, so the gate never closes while the On
and Off sets differ and Gate Time does not show in the audio.

Vocoder's DSP3 interrupts the host too, so its recorder powers up on 115 and
starts at the first frame with DSP1 at `$08BF`, DSP2 at `$08AD` and DSP3 at
`$0B0D`, 1,567 frames after the power-up, and every setup record starts from a
power-up. Its DSP3 words reach the DSP only at the next interrupt, so a setup
record waits until the page's `$7086` is clear before reading them.

Multi-Shift's DSP3 interrupts the host as well: its recorder powers up on 116
and starts at the first frame with DSP1 at `$089C` and DSP2 at `$089B`, 1,567
frames after the power-up, on tick phase 9 for the page's timers. A load on
top of earlier edits keeps some page state, so every setup record starts from
a power-up.

Patch Factory's DSP3 interrupts the host once a pass: its recorder powers up
on 111 and starts at the first frame with DSP1 and DSP2 at `$083F`, 17,376
frames after the power-up, and every setup record starts from a power-up. The
splice length the page leaves in DSP mailbox 1 is read from `$713E`, since
DSP3 overwrites the mailbox. NRPN reaches only even Delay words, the upper
half through negative data, so the Delay knobs step by two and a program's
odd Delay is replayed one lower.

Stutter powers up on 112 too and starts 17,372 frames after the power-up, the
frame the host model's rest stands for. Its sequencer runs from the load and
sends stutter words DSP1 reads only while it stutters, so the host queue never
drains: the setup words are read where the page keeps them (`$7094`, `$7090`,
`$708E`, `$7024`), with the synthesizer words and the MDAC codes. The trigger
knobs fire on every change and keep no page word; they, the switches and the
action choices use 2,048-frame segments. Speed stops at 99 in the script: at
100 the firmware fires the sequencer on every main-loop pass, so its host is
never quiet, and the library fires it every tick. Speed holds 99 for 32,768
frames, where the sequencer fires every 50 timekeeper ticks rather than 750.

Dense Room, Band Delay and String Modeller have no host timer, so any tick phase will do:
their recorders start at the first frame after the load where the three DSPs
sit at their loop heads (114: `$085F`, `$0863`, `$0863`, 8,195 frames after
the program change; 117: `$082F`, `$0831`, `$0831`, 1,568 frames after it; 118:
`$0836`, `$0831`, `$0830`, 1,567 frames after it). String Modeller's DSPs count
their gate words down, so its setup words come from the host-word log, as Swept
Combs's do.
Phaser's starts at its first main-loop frame (all three at `$084D`), before the
load's 38 host words arrive; the library's `state_init` queues those same words.

Ultra-Tap's core has no multi-sample macro, so its recorder aligns the DSP tick
phase instead: after program 108 loads, it runs silence until DSP1, DSP2 and
DSP3 have sat at PCs `$088E`, `$088D`, `$0878` at the frame start for 16
consecutive frames. DSP2's right A/D read is deferred to that boundary, where
it sees the new input. The recorder seeds the host LFSR
with `$6B $F7 $A3` for the page's randomized Quicksets.

Ultra-Tap's twelve tap delays each take 0..800.0 ms (`0..8000` tenths) and there
is no sum limit: the library follows the MIDI path, which accepts any sum. The
panel's 1450.0 ms "OOPS, no delay left" check is panel-only and is not ported.
The per-tap delay, level and pan knobs use shorter ordinary segments; Tap Delay
1 and All-pass 4 keep the 65,536-frame maximum segments, so the preset-max step
at Tap Delay 1 wraps the delay memory with every tap and all-pass at maximum.

The shift family (100–104) and Stutter record the DSPs' actual D/A writes as
latched by the synthesizer edges, from reset converter phase and zero held
words. Knob delivery is atomic. The four pitch trackers, Stutter and Patch
Factory run DSP3 on the same board as the audio DSPs during recording.
Layered Shift, Dual Shift and Stutter share the last DSP3 result across
both channels, including rejected searches. Reverse Shift has no splice finder.

`h35k_tracker_live` checks quiet startup and replays the input batches read
by the unmodified DSP3 across level changes. It compares each result and
working RAM. `h35k_dualshift_replay` also compares both converters from the
first audio frame of program 611 and checks search timing under atomic edits.
With the real-time host it checks that large steps coincide with delay writes,
not that the steps occur on the same frame as with atomic controls.

mod factory|one and mod factory|two power up on 122 and 123 at BIO phase 101,
where DSP1's two A/D reads fall on their own channels and every port access
lies inside one frame, and start on a frame where all three programs begin
their four-frame loop. Knob turns go through NRPN with atomic parameter
delivery. Both recorders check the stock DSP instructions before correcting
the falling LFO ramp's lower-bound test. A fall that starts beyond the table
starts at its end. These fixtures test the guarded LFO, not stock out-of-table reads.

## How the checker compares

- **Setup:** every recorded knob vector's 16-bit words, plus knobs one step
  outside their range, which must clamp to the end values. Configs are filled
  with junk before setup, so a word the setup forgets to write shows up.
- **Knob lists:** each effect's `H35K_X_SETUP_KNOBS` list is compared with its test
  knob table: every knob has exactly one row with the table's label, window and
  factory preset, every row is exactly one knob, and no two rows share a key. With
  the setup pinned to the table's window, a match means the list carries the window
- **Knob windows:** each test table's window is compared with the window the
  firmware's own descriptor gives that knob, from `tests/h35k_windows.h`: 423
  knobs of 21 effects, every one whose descriptor it can read.
  `reverse_engineering/knob_table.py` reads those out of the ROM splits (min at
  `$13`, max at `$15` of the knob's descriptor, the words `$F223` installs and
  `$F039`/`$F2A8` clamp to) and writes the table in the test knob order; `make
  windows` regenerates it, `make check-windows` fails when it drifted, and
  `make check` needs neither the ROMs nor the firmware. A knob whose descriptor
  is a bare RTS or that stores its word unchecked has no window and is skipped,
  and where the page narrows a descriptor's window before applying it (the shift
  family's delays and mod factory|two's detune delays) the generator holds the narrowed window
  with the addresses behind it.
- **Audio:** every run is replayed through all four entry points: split,
  interleaved, per frame, and float, in place (Q15 to float is exact, so its
  output converts back for an exact compare). Buffer sizes are random.
- **TMS32010 arithmetic:** `tms32010` compares every helper in
  `src/h35k_dsp_math.h` with the harness's own MAME core: 37,948 cases of
  every accumulator instruction the helpers stand for (every `LAC`/`ADD`/`SUB`
  shift, OVM on and off, the edge values and random operands from a fixed
  seed), each run with the sticky OV flag clear and set.
  `tests/h35k_tms32010_record.cpp` runs the core alone on a short program per
  case (`make record-fixture FIXTURE=tms32010`) and writes
  `tests/fixtures/tms32010.bin`; the record layout is `tests/h35k_tms32010.h`.
- **Align:** `h35k_align_check` (also run by `make check`) needs no fixture: the firmware
  has no song position, so each align call is checked against the library's own stepped
  run, which the fixtures above tie to the firmware. Per effect, per setting (the defaults,
  stress settings that make each source turn over fast, stand still or glide into a rest,
  and random knob vectors with the sources a signal could move held at 0):
  - *Determinism:* a fresh instance and one that has played audio and been aligned
    elsewhere give the same words at every position: every frame of the first 600 and of
    windows around 1 s, 4.5 s and 10 s, a spread up to 30 s.
  - *Exactness:* those words equal the stepped run's wherever the call is exact, which is
    every position for all but Swept Combs and Swept Reverb. For those it is up to 3 sweep
    steps' frames for every setting, up to a longer position set for the defaults, and
    always for the words the rule keeps exact (the phases, and Swept Reverb's random words).
    An hour is checked by aligning to an hour less two seconds and stepping the rest.
  - *Time:* the fastest of three calls at fixed positions (up to 2^32 frames) and 48 random
    ones must stay under 50 us (1 ms in an instrumented build, where sanitizers and no
    optimization make everything slower).
  - *Reachable state:* beyond the exact positions the swept lines must lie between the words
    a glide or a retarget can reach.
  - *Run on:* aligning to n and then running d frames gives the words aligning to n + d gives,
    wherever both are exact; the output of a tone that starts after an align never steps by more
    than twice what the same tone steps by in a steady unaligned run, plus 256; Phaser, Swept
    Combs and Swept Reverb give the output a silent run gives, where the call is exact.
  - A time that is negative, NaN or infinite aligns to 0, one between frames rounds to the
    nearest, and a huge one holds at 2^32 frames.
- **Deglitch:** a full-scale input with a short analysis window checks the
  correlation tail past the normalized samples, where the accumulator can saturate.
- **Resampler:** the firmware has no answer for `h35k_resample`, the output
  stage of the algorithms whose converters run off the frequency synthesizers,
  so `resample` checks its definition: the step table runs from -1 to 0, words
  written on cycle 0 of every frame come back exactly 16 frames later, a held
  word settles exactly on every cycle, a step follows its table to the nearest
  word, overlapping steps at all phases and ring positions match a linear
  schedule, a 1 kHz sine converted at 88.2 kHz stays within 1.5 LSB of its
  filtered staircase, and a full-scale step's overshoot clamps.
  `tools/h35k_resample_table.py` generates `src/h35k_resample_table.c`.
- **Tempo:** `tempo` checks what the host's beat really runs. An impulse through each
  delay of mod factory|one and |two at five BPM indexes and five beats must echo within
  16 samples of the true note, or hold at the word limit with `limited` set, and within
  one sample of the report; mod factory|two's detune delay and report likewise, at the
  175 ms hold. Each LFO runs 16,384 steps and its phase must advance by exactly its rate
  word, at a rate within half a rate word of the true note or held at the last word. A
  beat that is not positive and finite must leave both configs word for word as the BPM
  knob gives them.
- **Conversion:** `test_convert.c` checks every Q15 pattern and every tie, and
  `make check-convert` runs all 2^32 float patterns through every compiled path.
- **Packaging:** `make check-install` installs the library into a staging
  directory and builds a C and a C++ host from `h35k.h` and `libh35k.a` alone.

## Limits

- Everything is recorded at the device rate, 44.1 kHz; the library runs at
  `H35K_DEVICE_RATE` and a host at another rate resamples to it.
- Each fixture is one scripted run. Behaviour that needs a longer run, or a knob
  combination the script never reaches, is not covered.
- Internal state is not compared, only outputs and setup words; the align check also compares the
  modulation phases the align calls set.

## Adding an effect

Describe it once: a knob table and native adapter in `tests/effect_<name>.c`, a
firmware adapter in its block's `tests/firmware_<block>.c` on the shared steps
of `tests/h35k_firmware.c`, and one line in `tests/h35k_effects.h`. Then
`make record-fixture FIXTURE=<name>`, `make check`, and `make coverage`, and
confirm that a deliberately broken constant makes the check fail.

An effect with a free-running modulation source (an `h35k_X_align` call) is defined
with `H35K_EFFECT_DEFINE_ALIGN` and a function listing the state words the call sets,
and gets a case in `tests/h35k_align_check.c`: the knobs a signal could move held at
0, and stress settings that make each source turn over fast.
