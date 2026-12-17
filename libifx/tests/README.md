# How the tests work

The library is checked against the original firmware, not against expectations
written by hand. The Intellifex LTD's firmware runs in the two-CPU harness in
`reverse_engineering/harness/`, the recorder stores what it computes, and
`make check` requires the library to reproduce it exactly: every table word and
every output sample. A difference of one LSB fails.

## Record once, check offline

```
firmware --harness--> ifx_record --> tests/fixtures/<name>.bin
                                             |
           library --> ifx_check <-----------+
```

- `ifx_record` needs the EPROM and links the harness; `ifx_check` needs neither,
  so anyone can verify the library from a plain clone.
- Recording is deterministic. A fixture changes only when what it describes
  changes (the tables, an effect's knob table or script, the input signal, the
  fixture format), never because `src/` changed.
- Inputs are generated (`ifx_signal.c`: noise, held notes, bursts, quiet noise, a
  sweep, clicks, a 110 to 300 Hz note change and a long silent stretch, mono at
  39 kHz), never stored. The fixtures hold only the firmware's answers.

## Fixtures

A fixture (`ifx_fixture.h`) is the magic `IFXFIX01` and little-endian sections of
records, each section a kind, a record size and a record count. The recorder
writes `<path>.tmp` and renames it, so a failed run leaves the old file alone.

| Kind | Records |
|---|---|
| `IFX_FIX_KNOBS` | the effect's knob table: name, minimum, maximum and default |
| `IFX_FIX_SETUP` | one knob vector and the config words the firmware staged |
| `IFX_FIX_SEGMENT` | one knob vector and the frames it runs for |
| `IFX_FIX_OUTPUT` | one device output frame, 24-bit L and R words |
| `IFX_FIX_TABLE_INDEX` / `_WORDS` | a lookup table's name, first word and words |

`tables.bin` holds the library's eleven tables as the DSP's P memory holds them
(the ten shared-image tables at `P:$07BE..$0A0F` and configuration 2's reverb type
table at `P:$0172`) and the MCU's direct latch curve at EPROM `0x31CE`, proving
`src/ifx_tables.c` is the firmware's word for word, and the MCU's 108-byte window
table at EPROM `0x12C8`, each parameter's exclusive maximum.

An effect fixture holds its knob table, setup records for each knob on its own
(every position when it has 32 or fewer, else 32 spread positions plus the
default), four multi-knob presets (every knob at 33 %, 66 %, minimum and
maximum, built one knob at a time), the configuration's factory presets, and one
audio run with every knob swept and given fast turns 64 frames apart.

Each knob also carries an explicit active value, chosen so all of the effect's
paths move: for Delay that is DELAY on, DUCKER on, HUSH on with a moving
threshold, DIRECT HUSH at POST, short delay times, and high regeneration. A knob
marked as a mode knob gets one full active walk per value; D TYPE therefore runs
the whole walk for Stereo, Ping-Pong and 2-Tap. Each walk starts with the mode
change and an 8,192-frame settle, long enough for the wipe and several echoes.
Delay-time knobs hold their maximum long enough for the buffer to wrap in every
mode. The audio run starts through `ifx_emu_start` at the first frame of the
block whose pass initialises the configuration; fixture output frame m is the
device's output at feed index m + 32.

The signal's four-pattern cycle ends with cycle 3 silent for its first 2048
frames, so the impulse at the end of cycle 2 runs into a quiet stretch of 80
blocks, long enough for the reverb gate's shortest hold. A per-effect list of
extra scripted turns (`ifx_effect_extra`) runs after the generated segments:
`tests/effect_reverb.c` uses it to raise RV HF DAMP while the gate holds a gain
staged with REVERB DECAY 99 and no damping, `tests/effect_delay.c` to mute the
delay under each MUTE TYPE while the lines hold signal, and the chorus and pitch
effects to walk the voice sweeps into the phase re-sync and to set levels, pans
and regeneration whose limiter sum lands on its rounding boundary.

## How the checker compares

- **Tables:** every table's word count and words against the fixture, which must
  hold every table the library has and no other. The fixture's window table then
  ties each knob to the firmware: its `min` must be 0 and its `max + 1` the
  window entry for its MCU parameter.
- **Host:** what has no firmware counterpart, checked against its definition.
  `IFX_PROCESS_DEFINE` runs a test-only block
  function: the first 32 output frames are the zero rest output, output frame m
  is the block's answer for input frame m − 32, a block uses the config passed
  with the frame that completes it, all four entry points agree over random
  buffer sizes (0, 1, 31, 32, 33 and large among them), split and float work in
  place, and junk in the upper eight input bits is ignored. The float entry
  point's one word is the mean of its two inputs: two different channels must
  render as the split path renders that mean, either channel alone must reach
  the effect, and the two must act alike. The modelled analog stages: every
  effect runs twice on the same input and turns, once with
  `analog_direct` 0 and `output_level` 100 as every fixture replay runs, once as
  scheduled. The second output must be the first plus the negated input of 32
  frames before times latch/256, rounded half up and saturated, then times the
  output gain, rounded half up, the latches and the gain gliding together along
  a smoothstep of 1,024 frames from where they are to each block's setting.
  The run walks every DIR LVL with L and R apart and every OUTPUT LEVEL, turns
  mid-block and several times within one block, switches to POST, passes both
  knobs past each end of their windows, and must saturate at both rails.
- **Align:** `ifx_X_align` has no firmware answer, so `host/align` holds it to its definition on each
  effect that has it. `ifx_align_blocks` is checked first: rounding to the frame, whole blocks, and 0
  for a negative, non-finite or past-12-hour position.
  Eleven knob vectors (the defaults, the active values, minimum, maximum, DEPTH at maximum with RATE
  at minimum or one above, DEPTH at a third with RATE at minimum, four seeded random) each get
  these checks:
  - Stepped: an instance run through silence to 15 frame counts (0, 1, 31 to 33, 63 to 65, 95,
    4,095 to 4,097, 12,345, 100,003 and 390,000, which is 10 s) against a fresh instance aligned to
    the same time. A pitch effect must match word for word. A chorus voice's LFO must match, and
    its sweep must be within half a word (exactly under one block, and for a voice at rate 0);
    a voice whose LFO differs has resynced in the stepped run, which no constant-time align
    follows, and only the first four vectors, which stay clear of the resync window, may not.
  - Determinism: the aligned words are identical from a fresh instance, one holding audio with its
    ring pointers elsewhere, and one aligned elsewhere first, with each read pointer taken relative
    to its write pointer. On the second, zeroing the phase words before and after the call must
    leave identical bytes, so nothing else moved.
  - Continuity: aligned to 0, 1 s, 10 minutes, one hour and 12 hours, then run on through 12,288
    silent frames, an instance must hold the words of the later position aligned directly, to the
    same tolerance. After 12,288 and 99,968 silent frames the stepped run and an aligned instance
    (which first ran 2,048 frames so the regeneration limiter settles) must answer a 440 Hz tone
    alike: exactly for a pitch effect, within 2^-11 of full scale for a chorus effect.
  - Bound: every position from 0 to 12 hours and past it, with the best of a few calls under
    50 microseconds.

  `tests/align_golden.h` holds the words a full stepped run reaches at one hour and 12 hours on the
  first two vectors of each chorus effect, which `make check` cannot afford to run: the sweeps'
  rounding drift, which only such a run shows, must stay within half a word. `ifx_check golden
  <effect> <setting>` writes the entries (about two minutes each); rewrite them only when an
  effect's step arithmetic changes.
- **Effect fixtures:** the knob table matches, and the effect's `IFX_X_SETUP_KNOBS`
  list holds one row per knob with the table's name, window and factory preset
  (`analog_direct` and `output_level` stand in for the two the fixture leaves
  out); every setup record's words match;
  setup at min−1 and max+1 equals setup at min and max; configs are filled with
  junk before setup; setup rejects NULL pointers.
  The audio run replays through split, float, interleaved and frame with random
  buffer sizes and junk in the upper input bits, the float run feeding one
  buffer to both inputs; the output must equal the fixture's words minus
  `0x066666`, saturated to Q23.
- **Converter:** `make check-convert` checks `ifx_convert.c` on every float and
  every Q23 pattern, on each SIMD path the machine has and on NEON and RVV under
  qemu; `make check` and `make sanitize` run its quick subset.
- **Packaging:** `make check-install` installs the library into a staging
  directory and builds a C and a C++ host from `ifx.h` and `libifx.a` alone.

## Targets

```
make check                          every table, host and effect fixture
make check-tables                   the tables fixture
make check-host                     the process entry points
make check-fixture FIXTURE=delay    one effect fixture
make record-fixture FIXTURE=delay   rewrite it from the firmware harness
make record-all-fixtures            rewrite every fixture
make benchmark-all-fx               every effect, ns per frame
make benchmark-fx FX=delay          one effect
```

## Adding an effect

Describe it once: a knob table with each knob's MCU parameter, active value and
default, and its native adapter in `tests/effect_<name>.c`; the configuration
number and its setup record's DSP words in `tests/firmware_<name>.c`; and one
line in `tests/ifx_effects.h`. An effect with a modulation source defines its adapter with
`IFX_EFFECT_DEFINE_ALIGN`, which also takes the function that reads its phase words and the one
that zeroes them. Then run `make record-fixture FIXTURE=<name>`,
`make check` and `make coverage`, and prove the fixture by mutation: a constant
off by one LSB, a rounding dropped or a branch changed in each new source must
make `make check` fail.

## Limits

- Each fixture is one scripted run; behaviour the script never reaches is not
  covered.
- Internal state is not compared, only setup words and outputs.
- Knob turns are recorded through the MCU's send routine, one message per change;
  the panel's one message per detent is checked by the harness, not here.
- Everything is at the device rate; no arithmetic depends on the rate.
