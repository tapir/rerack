# H3500 cycle-level co-simulation

A cycle-level model of the Eventide H3500 board: a 6809 host, three TMS32010
processing elements, the global bus, the delay memory, the converters, the 6850
MIDI ACIA and the host interface. The vendored MAME 6809 and TMS320C1x cores are
compiled unchanged against `mame_shim/emu.h`.

## Build and run

```sh
make -C reverse_engineering/harness              # -> build/harness/: h35k_cosim, h35k_sweep, libh35k_cosim.a
make -C reverse_engineering/harness traces       # the steady-state bus traces of 108 and 109
make -C reverse_engineering/harness clean
```

The build runs `m6809make.py` on MAME's `m6809.lst` at build time. MAME's own
files need `-Wno-unused-parameter` (and `-Wno-sign-compare` for `6x09dasm.cpp`);
no project file has a warning suppressed.

Examples:

```sh
# Boot; print the decoded LCD and DSP tags
build/harness/h35k_cosim --boot-seconds 5

# MIDI program change 109 (no RAM thunk, no NVRAM edit by hand)
build/harness/h35k_cosim --boot-seconds 5 --program 109 --settle-seconds 2

# Long Digiplex click test with DSP3's delay words written directly
build/harness/h35k_cosim --boot-seconds 5 --program 109 --settle-seconds 2 \
  --delay-word AC10 --signal impulse --samples 132300
```

`--rom-dir` points at `reverse_engineering/firmware`, holding the ROMs and the
decoded `boot_pel{1,2,3}.bin`. For model-to-hardware comparisons, use the
[unmodified firmware trace](../FIDELITY.md) instead of the fixture adapters.

## Model

- One tick is one TMS32010 instruction cycle; one sample is 104 ticks.
- All four cores advance in whole instructions. At each step the core with the
  smallest next start tick executes one instruction. A 6809 E cycle is four
  ticks.
- MAME's TMS320C1x cycle table counts a conditional branch as one cycle when it
  is not taken. TI's TMS32010 data says every branch takes two cycles. The
  harness adds the missing cycle for not-taken conditional branches in
  `H35kDsp::branch_penalty`; without it the measured 1410/1411 loops are 102
  ticks instead of 104.
- Bus accesses are timestamped at the instruction start plus a fixed phase:
  `IN`/`OUT` on cycle 1 of their two cycles, `TBLR`/`TBLW` on cycle 2 of their
  three cycles, memory accesses at cycle 0. A port access stamped at the frame
  boundary runs after the new input is installed in real-time mode or with
  `instant_host_frame_io` enabled in instant-host mode.
- The 6809 map follows `HARDWARE.md`: RAM at `$6000..$7FFF` (also
  `$4000..$5FFF`), fixed ROM at `$8400..$FFFF`, I/O at `$8000..$83FF`, and the
  banked window at `$0000..$3FFF`.
- A host write to the window offsets `2w`/`2w+1` latches the packed index
  `(bank & 0xF) << 12 | w` and the 16-bit data word. A DSP `IN PA5` reads the
  address and sets status bit 6 (`ADDRESS STAT`); `IN PA6` reads the data and
  sets bit 0 (`DATA STAT`); a host window write clears both.
- DSP status port 0 has bit 15 = parity of the current instruction cycle within
  the 104-tick sample, bit 3 = OUT-5 D/A data needed, bit 2 = OUT-6 D/A data
  needed, and bit 1 = the PEL FIRQ flip-flop. Every bit the model returns is
  listed with its writer and reader under **Status word** below; it carries no
  host status bits.
- A DSP `OUT PA0` word with bits 15..13 = `110` (`$C000`) sets the PEL FIRQ
  flip-flop U80, which holds the 6809's FIRQ line and status bit 1 until the
  host writes `$8055`. Other port-0 words go to the synthesizers and the U83
  latch.
- The host reaches the mailboxes through global port addresses `$8002`,
  `$8004` and `$8006`: a write latches the high byte at the even address and
  completes the word at the odd one; a read latches the word, which the host
  reads back at `$8050`/`$8051`.
- With `h35k_cosim_config.boot_program` set and blank NVRAM, `h35k_cosim_boot`
  boots once, loads that program so the OS saves it, restarts the board
  (`reset` clears the 6809 RAM and the host-slot state) and powers up on it.
  The image is kept per process. With blank NVRAM the boot's program load
  (`$A206`) fails and the OS keeps FIRQ masked (`$A20B`; only `$A266` unmasks
  it), so an algorithm whose DSPs interrupt the host needs the power-up.
- DSP program RAM powers up zero, so the lines and workspaces some programs
  keep past their image start at rest, as the library's effects do.
- `$80A2` pulses the DSP reset (0 asserted, non-zero released); `$80A3`
  non-zero holds active-low BIO asserted. `$80A1` does not gate BIO: the OS
  sends all setup words for a saved program before restoring that latch.
- The delay memory is 64K x 16 with one `OUT PA7` address register and one
  `IN`/`OUT PA4` data register. The memory runs one cycle every two ticks: at
  its start it stores a waiting write at the address counter's value and fetches
  the word there. A read returns that fetch on the cycle's second tick and the
  cycle before's on its first, then steps the counter by +1; a write waits for
  the next cycle. `--delay-pages 16` adds 1 Miword of card memory;
  `--delay-pages 64` adds 4 Miwords.
  A PA0 write with GD15..13 clear selects the 64 K-word base RAM if GD12 is
  set; otherwise it selects an audio page. PA7 changes only the low bits.
  Read increments carry into the card's page bits and wrap at the selected
  memory size. Contention counters keep the full totals; only the first
  1,024 events since reset or clear retain a text description.
- `IN PA7` returns the A/D sample selected by tick offset: right during the
  first 52 ticks, left during the second 52. `OUT PA5`/`OUT PA6` are the two
  D/As (PA5 = left by default).
- The analog feedback loop is an ideal one: the A/D word is the channel's input
  plus code/256 of the word the channel's converter holds when the DSP reads,
  the feedback MDAC's code (`$8025` left, `$8027` right), arithmetic shift,
  saturated to 16 bits. Input levels are unity; no filters.
- `$80A7` arms the timekeeper NMI. `nmi_period_samples` sets its period;
  0 disables it in real time or selects the legacy 44-frame cadence at
  the instant host's main loop. The `h35k_cosim` CLI defaults to 64 frames.
  The pulse is asserted and cleared in one tick so the 6809 core sees a single edge. The NMI handler's
  `tfr s,d; cmpa #$64` passes because the 6809 has already stacked the 12-byte
  state at `S=$6500` and sees `$64F4`.
- The 6850 ACIA is at `$8300` (status) / `$8301` (data). Status bit 0 is RDRF,
  bit 1 TDRE, bit 5 overrun and bit 7 IRQ; reading data clears RDRF and drops
  IRQ. MIDI program change and NRPN are the OS's own `$F767` parser path.
- The HD44780 LCD uses `$8060` for command bytes and `$8062` for data bytes;
  `$8061` is the busy/status byte. The CLI prints both display lines.
- `$8056` is the shared panel input port: bits 0,1,4,5 are the key-matrix
  columns (active low) for the row selected by the last `$8057` write, bit 2
  is the service switch (high on the normal boot path), and bits 7,6 are the
  wheel phases sampled by `$9473` on every NMI.
- `h35k_cosim_config.instant_host = 1` selects the recorder schedule under
  **Instant host mode** below. The default 0 keeps the real-time model.

### Panel inputs

`h35k_cosim_key(row, col, down)` drives one matrix contact.
`h35k_cosim_press(cosim, H35K_KEY_...)` presses and releases a named key.
The matrix is the `$8F51` key-code table: row 0..5 is the walking bit written
to `$8057`, columns 0..3 are `$8056` bits 0,1,4,5.

| row | col 0 | col 1 | col 2 | col 3 |
|---|---|---|---|---|
| 0 | `.` | `-` | `0` | ENTER |
| 1 | SOFT2 | SOFT4 | SOFT3 | SOFT1 |
| 2 | PROGRAM | PARAMETER | FUNCTION | LEVELS |
| 3 | `1` | `3` | `2` | UP |
| 4 | `7` | `9` | `8` | CLEAR |
| 5 | `4` | `6` | `5` | DOWN |

Timing: `$8569` arms a 30 ms software timer (`$BBF2`) and `$BBFC` gates the
panel scan `$8FDB` on it, so the matrix is scanned every 30 ms (1320 samples
at 44.1 kHz). `$8FE4` acts only when the code in `$60FD` changes; there is no
multi-scan filter. A key needs one scan down and one scan up. `h35k_cosim_press`
holds two scans and releases. In instant-host mode it runs the 6809 to idle
and delivers the 1 kHz ticks that advance the panel timer, without consuming
audio frames; in real-time mode the release is scheduled two scans (2 x 1320
samples) later.

Wheel: `$9473` samples `$8056` bits 7,6 on every timekeeper NMI and decodes the
2-bit history through `$94C2`; one full 1<->2 phase step is one detent count.
The board changes one phase per NMI. In instant-host mode `h35k_cosim_wheel`
advances frames until every phase has been sampled and then runs to idle; in
real-time mode it queues the phases and the caller's frames supply the NMIs.

### Chosen parameters and evidence

| Parameter | Value | Evidence |
|---|---|---|
| Socket map | `{-1,0,1,2}` = U250 empty, U252=ROM2, U253=ROM3, U251=ROM4 | OS boots to `$855B`; MIDI program changes find their records and DSP tags. |
| BIO pulse | phase 0, width 4 ticks | Boot PROMs leave `$0014`; loaded programs run. |
| `$80A2` | 0 = reset, non-zero = release | One boot-PROM pass per word lands every `TBLW` at `$0800+`. |
| `$80A3` | non-zero holds active-low BIO asserted | Programs remain at `$0014`; after `$C70A` writes 0 they run, even before `$80A1` is restored on a saved-program boot. |
| Delay memory cycle | one counter, +1 after a read; one memory cycle per two ticks, which stores a waiting write and fetches the counter's word; a read returns the fetch of its cycle on the second tick, of the cycle before on the first | `EFFECTS.md`'s Delay memory row: the service manual's two-cycle memory; the Digiplex family's and Swept Reverb's read pairs come out as each line's two adjacent words; DSP3 `$0012` reads 9 then 7 words and adds `+9`/`+7` to its pointer, a contiguous oldest-to-newest ramp only under +1; Long Digiplex at 400 and 1000 ms delays a click by 17,650 and 44,052 samples. |
| Conditional branch cost | 2 cycles always | 1410/1411 main loops measure 104 ticks after adding the not-taken penalty; without it they measure 102. |
| Status bit 15 | tick parity within the 104-tick sample, invert 0 | Releasing the same DSP program at ticks 0..5 and watching `$0830` gives the same first hit tick (532) for every release; polarity 1 shifts all hits by one tick. |
| NMI period | CLI: 64 frames. C API: disabled by default; instant-host mode falls back to 44 frames once ready. | See [FIDELITY.md](../FIDELITY.md) for the timekeeper calibration. |
| D/A side | PA5 = left | H3000 service sheet 9 labels GA5 left and GA6 right. |
| Synth period | `4096 - W` counts of CLK1, one count = 1/8 DSP tick | `$2F92` computes `LDD #4096; SUBD $70F6` after the pitch table; `W = 4096 - N`. Parameter `synth_count_up`. |
| Rate mode | `$80A4` = bit 1, `$80A5` = bit 0 | `$9A67` writes the two selector bits; 0 = 44.1 kHz, 1 = both on right synth, 2 = each on its own, 3 = external. |
| Key matrix | `$8056` bits 0,1,4,5 active low; `$8057` walking 1 rows 0..5 | `$8F6A` stores six reads at `$604E..$6053`; `$8FB9` counts set bits to index `$8F51`; row/col probes give the table above. |
| Panel scan period | 30 ms (1320 samples) | `$8569` loads 30 into `$BBF2`; `$BBFC` returns the `$61BE` flag and gates `$8FDB`/`$9515`. |
| Wheel decode | one count per 1<->2 phase transition | `$9473` builds `$616E` from `$8056` bits 7,6 and indexes `$94C2`; a 1<->2 sequence moves `$616D` by one per step. |

### Loop periods measured (steady state, PC revisits)

| Program | Watch PC | Period |
|---|---|---:|
| 1410 (DSP1) | `$08E9` | 104 ticks |
| 1411 (DSP2) | `$090A` | 104 ticks |
| 1412 (DSP3) | `$0870` | 312 ticks = 3 x 104 |
| 0110 (DSP1, Ultra-Tap) | `$0882` | 104 ticks |
| 0112 (DSP3, Ultra-Tap) | `$086D` | 104 ticks |

`FE1E` is a one-instruction program and has no loop. The 312-tick 1412 loop is
an exact multiple of 104, so it does not drift against the sample.

### Bus contention

With the single delay register, NMI on, the corrected branch cost and the
odd/even status bit, these paths report **zero** contention:

- boot to `$855B` with blank NVRAM;
- MIDI program change to 109 and five seconds of steady state;
- MIDI program change to 108 and five seconds of steady state.

### Algorithm sweep (default programs)

Each row is the algorithm's default program loaded by MIDI, 2 seconds of noise,
44.1 kHz. RMS is per D/A channel; contention is during the audio window.

| Alg | LCD line 1 | DSP tags | RMS L | RMS R | Contention |
|---:|---|---|---:|---:|---:|
| 100 | 100 DIATONIC SHIFT | $0410 / <no match> / $0312 | 662.3 | 684.6 | 0 |
| 101 | 101 | $0410 / $0411 / $0412 | 447.3 | 839.2 | 0 |
| 102 | 102 | <no match> / <no match> / $0412 | 1045.8 | 1074.5 | 0 |
| 103 | 103 | <no match> / <no match> / $0212 | 1071.7 | 1071.7 | 0 |
| 104 | 104 | <no match> / <no match> / $FE1E | 671.3 | 671.4 | 0 |
| 105 | 105 SWEPT COMBS | $1410 / $1411 / $1412 | 853.6 | 875.5 | 0 |
| 106 | 106 SWEPT REVERB | $1E10 / $1E11 / $1E12 | 549.1 | 575.4 | 0 |
| 107 | 107 REVERB FACTORY | $2810 / $2811 / $2812 | 1216.7 | 929.4 | 0 |
| 108 | 108 ULTRA-TAP | $0110 / $0111 / $0112 | 0.0 | 504.5 | 0 |
| 109 | 109 LONG DIGIPLEX | $1410 / $1411 / $1412 | 771.0 | 771.0 | 0 |
| 110 | 110 DUAL DIGIPLEX | $1410 / $1411 / $1412 | 893.2 | 921.5 | 0 |
| 111 | 111 PATCH FACTORY | $6F10 / $6F11 / $6F12 | 165.9 | 477.4 | 0 |
| 112 | 112 STUTTER | $7010 / $7011 / $7012 | 842.7 | 435.4 | 0 |
| 114 | 114 DENSE ROOM | $7210 / $7211 / $7212 | 296.2 | 666.1 | 0 |
| 115 | 115 VOCODER | $7310 / $7311 / $7312 | 20.1 | 20.1 | 5623 |
| 116 | 116 | $7410 / $7411 / $7412 | 627.7 | 646.6 | 0 |
| 117 | 117 BAND DELAY | $7510 / $7511 / $7512 | 268.3 | 71.1 | 0 |
| 118 | 118 STRING MODELLER | $7610 / $7611 / $7612 | 496.3 | 649.8 | 0 |
| 119 | 119 PHASER | $7710 / $7711 / $7712 | 419.5 | 419.5 | 0 |
| 122 | 122 mod factory\|one | $7A10 / $7A11 / $7A12 | 211.9 | 252.0 | 0 |
| 123 | 123 mod factory\|two | $7A13 / $7A14 / $7A15 | 860.5 | 841.2 | 0 |

The table uses the base delay RAM and a two-second settle.

### First factory programs

First factory program per algorithm, selected by MIDI program change (bank
select + program change), 2 s noise.

| Alg | First program | RMS L | RMS R | Contention |
|---:|---:|---:|---:|---:|
| 100 | 202 | 0.0 | 0.0 | 0 |
| 101 | 205 | 0.0 | 0.0 | 0 |
| 102 | 217 | 0.0 | 0.0 | 0 |
| 103 | 238 | 0.0 | 0.0 | 0 |
| 104 | 200 | 0.0 | 0.0 | 0 |
| 105 | 215 | 795.8 | 766.7 | 0 |
| 106 | 207 | 594.3 | 596.0 | 0 |
| 107 | 206 | 1162.8 | 889.5 | 0 |
| 108 | 201 | 213.6 | 178.4 | 0 |
| 109 | 235 | 0.0 | 0.0 | 0 |
| 110 | 233 | 598.2 | 614.8 | 0 |
| 111 | 263 | 555.8 | 545.0 | 0 |
| 112 | 388 | 0.0 | 0.0 | 0 |
| 114 | 368 | 0.0 | 0.0 | 0 |
| 115 | 668 | 0.0 | 0.0 | 29400 |
| 116 | 266 | 963.7 | 1020.8 | 44100 |
| 117 | 429 | 2700.9 | 2390.7 | 0 |
| 118 | 296 | 443.7 | 442.8 | 0 |
| 119 | 416 | 579.1 | 579.1 | 0 |
| 122 | 273 | 30.2 | 603.7 | 0 |
| 123 | 284 | 370.4 | 401.1 | 0 |

The 108 first factory (201) produces audio on both channels, while the 108
default has a silent left; that supports the default record's pan/level values
as the explanation for the left-only default.

Program 235 (109 MIDIPLEX) is not silent: its record has **Delay 1400 ms** and
Repeat off. With a 10 s noise run the output starts at frame 61651 (~1.4 s),
after the 2 s window of the row above.

### Ultra-Tap (108) investigation

With noise in, the DSP1 A/D read is nonzero every sample; DSP1 writes PA2/PA3
mailboxes with 3,998 nonzero words/s; DSP2 reads PA3 and writes 20,000 delay
words/s, 3,999 nonzero; DSP1 reads 48,005 delay words/s, 3,998 nonzero. DSP3
writes PA6 with a nonzero value (word `$03` = `$E7A1` at one sample) while PA5
is zero. The right channel carries 504.5 RMS; the left is silent at this
default because its image setting pans hard to one side (`EFFECTS.md`).

The host-parameter trace also shows the 108 parameter burst arriving immediately
after the DSP reset (`$80A3=0` at sample 57503, first parameter at 57541) while
DSP3 is still in startup clear; DSP2 samples host address `$0440` rather than
its own `$0212..$021D` burst. That remains a real model concern even though the
right channel is audible.

### Host handshake / C430

The model gives the 6809 one global-bus slot per sample: each access to the
host window or `$8053` consumes the slot and stalls the 6809 to the next sample
(`m_host_slot_tick`). `$C430` calls are instrumented in `host_words`: polls,
timeout (255 polls without bits 0/6), and the DSP + sample that read port 6 with
the index in place.

For 108, the DSP2 burst `$0212..$021D` is read by DSP2 (`taken_by_dsp=2`), no
timeout is reported, and the D/A right channel is audible (RMS 504.5). The
remaining left-channel zero is the record's pan/level path: DSP3 writes PA5
from word `$02`=0 while PA6 word `$03` is nonzero.

### Instant host mode

`h35k_cosim_config.instant_host = 1` makes the 6809 run in no audio time after
the OS first reaches its main loop. Boot itself still runs both clocks, because
the boot PROM has to execute the program load. At the start of each frame, if a
MIDI byte is pending in the ACIA or the timekeeper tick is due (every 44 frames, or
`nmi_period_samples` when set), the DSPs stop and the 6809 runs alone until it
is idle; then audio resumes. A FIRQ the DSPs raise is serviced the same way at
the start of the next frame, and a power-up on a saved program runs the load
`$A206` starts as one such slice.

**Idle rule.** The board counts instruction starts at `$855B` in the 6809's
`debugger_instruction_hook`, which `MAIN` calls before the opcode fetch. It
calls the OS idle after **two consecutive full passes of `$855B..$8577`** in
which no MIDI byte is pending in the ACIA FIFO, **the OS MIDI ring is empty
(`$6082 = $FF`)**, no host-window word was completed and no MDAC write
happened. A pass includes the `$8579` body: `$BAED` runs the software timers
and `$CAE6` drains the MIDI ring into the parser, then the four handler vectors
run. Two passes are the smallest count that covers that whole body twice:
`$CAE6` may consume a multi-byte MIDI message over more than one call when the
ring is refilled, and `$BAED`'s timer expiry can enqueue work for the next pass.
The second quiet pass proves all three queues (ACIA, ring, host words) are
empty.

The main-loop top cannot be found by sampling the PC: the 6809 runs on a
one-cycle budget and MAME suspends a multi-cycle instruction at its
`push_state` checkpoints, so `m_host->pc()` reads `$855C`/`$855D` (operands of
`ldb $6102`) and never `$855B`; only the instruction hook sees it.

The ring test is required as well: an ACIA-empty pass can end at the `rti` into
`$855B` before `$CAE6` has drained a byte, and the ring then backs up until Mix
(`$A414`/`$A464`) stops writing after 11 values in one sweep. Verified against
the real-time path: program change 109 and NRPN 2 produce the same host words
in the same order. Holding a queued word until its DSPs read port 6 is also
required: without it the program-change burst overwrites DSP1's first
initialisation word `$0140` while the DSPs are still in startup, and the
algorithm stays silent.

The panel task's `$94E9` waits for the next 1 kHz NMI to publish the wheel
snapshot. In this mode no sample clock runs while the 6809 is inside that
wait, so `run_host_until_idle` delivers one NMI when it sees the 6809 in the
`$94F0..$9507` loop with `$6172` set, exactly as the real 1 kHz tick would
arrive during the spin. Only `h35k_cosim_wheel` and `h35k_cosim_press` enable
this; MIDI and NRPN edits never do, so their word logs and `$61B8`/`$61D4`
evolution are unaffected.

Host-window writes are not put in the registers directly in this mode. A
completed pair appends `{index, value}` to a queue; index 0 and the loader's
`$08xx` words are dropped. At the start of a frame the next queued word is put
in the address/data registers exactly where the host's own write would, and the
host-word log records that frame. A queued word is held until every DSP its
mask names has read port 6 (all three for a word with no mask bits: 119's
programs store any word at its address's data word), so a DSP still in startup
cannot lose it; after 65536 frames the queue gives up on a mask nobody takes. `$8053` always reads
bits 0 and 6 set, so `$C430` never waits. The host's reset of the FIRQ
flip-flop and its mailbox writes take their place in the same queue behind any
word still queued, as the 6809 sends them only after the DSPs took the words
before; each takes one frame's slot.

**Program loads.** The code shows the load runs with BIO held (`$80A3 = $FF`
from `$C714`) and pulses `$80A2` low around every word (`$C506`); the boot PROM
sits in its `$0014` BIOZ loop and writes one program word per release. In
instant mode the DSP clock is stopped while the 6809 loads, so the harness does
the boot PROM's `TBLW` itself: a completed host word with packed index
`>= $1000` writes `prog[index & $0FFF] = data` for DSP `index >> 12`. The DSPs
stay at the `$0014` wait and enter the loaded program when `$80A3` is released.

**Settle.** `h35k_cosim_settle(cosim, max_frames)` runs silence until the host
word queue has been empty and no host-written DSP data word has changed for
**64 frames** (1.45 ms at 44.1 kHz), and returns the frames used. It does not
wait for a DSP-internal glide: after NRPN 2 goes from 1000 to 400 ms the delay
pointer takes about 9 s at the default Glide Speed to reach `$44EE`. The 400 ms
click check therefore runs 9 s of silence after the NRPN before the impulse;
the 1000 ms value is already at its target.

### Inspection API

Read-only, never used to change firmware state:

- `h35k_cosim_dsp_data(cosim, dsp, addr)` — DSP data-RAM word, `dsp` 1..3,
  `addr` 0..`$8F`.
- `h35k_cosim_dsp_program(cosim, dsp, addr)` — DSP program-RAM word, where
  some programs keep their workspaces.
- `h35k_cosim_set_dsp_hook(cosim, fn, user)` — calls `fn(user, dsp, pc, tick)`
  before every DSP instruction (`tick` at 104 per sample); for checking a
  model routine by routine. NULL removes it.
- `h35k_cosim_delay_word(cosim, addr)` — delay-memory word, `addr` 0..`$FFFF`;
  `h35k_cosim_delay_address(cosim)` — its address register.
- `h35k_cosim_synth_next_edge(cosim, synth)`, `h35k_cosim_da_need`,
  `h35k_cosim_da_latch`, `h35k_cosim_da_converter(cosim, da)` — a synthesizer's
  next edge in eighths of a cycle, and each D/A port's data-needed flag, input
  latch and converter word.
- `h35k_cosim_bus_access_count`, `h35k_cosim_bus_access(cosim, i, &tick, &dsp,
  &pc, &port, &read, &value)`, `h35k_cosim_clear_bus_accesses` — every DSP port
  access with its access tick and word, up to 200,000 until cleared; for
  checking a model's port timeline access by access.
- `h35k_cosim_host_word_count`, `h35k_cosim_host_word(cosim, i, &frame,
  &index, &value)`, `h35k_cosim_clear_host_words` — every parameter word the
  host puts in the DSP address/data registers, in order. `frame` is the sample
  index at which it reaches the registers; `index` is the packed DSP mask plus
  data address. Index 0 is not logged.
- `h35k_cosim_mdac_count`, `h35k_cosim_mdac(cosim, i, &frame, &select,
  &code)`, `h35k_cosim_clear_mdac` — each fader-bus write. The selects follow
  the service manual's fader cells: `$8022` left input level, `$8024` right
  input level, `$8036` left output level, `$8023` right output level, `$8025`
  left feedback, `$8027` right feedback, `$8026` mix A, `$8033` mix B.
- `h35k_cosim_host_mailbox_count`, `h35k_cosim_host_mailbox(cosim, i, &frame,
  &mailbox, &value)` — the host's DSP mailbox writes (`mailbox` 0..2 for
  mailboxes 1..3), with the sample at whose start each reached the mailbox;
  `h35k_cosim_mailbox(cosim, i)` — a mailbox's current word.
- `h35k_cosim_firq_resets(cosim)` — how many times the host has reset the PEL
  FIRQ flip-flop.
- `h35k_cosim_synth_word(cosim, synth)` — the divide word synthesizer 0 (left)
  or 1 (right) holds.

### Status word

The DSP status word includes the four signals below. Real-time host mode also
returns U83's latched flags through U82 (H3000 service sheet 10): Q0..Q7 feed
bits 10, 0, 9, 8, 13, 11, 14 and 12.

| Bit | Meaning | Writer | Reader |
|---:|---|---|---|
| 15 | parity of the instruction cycle within the 104-tick sample | harness clock | `IN PA0; ZALH` startup alignment in every program (e.g. `0410:0823`, `0110:081A`) |
| 3 | OUT-5 D/A data needed | synthesizer/sample clock edge (see below) | `0410:0903/0926`, `7011:083C` |
| 2 | OUT-6 D/A data needed | synthesizer/sample clock edge | `0411:0905/0921`, `7010:083D` |
| 1 | PEL FIRQ pending | a DSP's `OUT 0` word `$C000` sets it; the host's `$8055` write (`$FD76`) resets it | `0012:08FA`, `2811:089C`, `7312:08E0`, `7412:094D`, `7812:0A26` |

No DSP program in the set tests any other status bit (0, 4..14); those are
left 0 by the model. Bit 1 is not the U83 latch's Q1: every program that reads
it either raises the interrupt and loops taking host words until it clears
(`0012`, `7312`, `7412`, `7812`) or raises it only while it is clear (`2811`),
and the pages' FIRQ handlers end with the `$8055` reset after their words.

### 116 contention

With the status flags evaluated at the DSP access tick, 116 reports zero bus
contention. Status is a per-DSP flag register, and the read and write decoders
are separate, so a status read does not contend with a D/A write or a delay
address write.

### Frequency synthesizers and D/A clocks

The two 12-bit FSYN registers are written through global-bus write port 0:
`$8000` is the high byte and `$8001` the low byte; upper nibble 2 = left
synthesizer (`$C66E`), 3 = right (`$C676`). A DSP `OUT 0` word `0x2000..0x2FFF`
or `0x3000..0x3FFF` reaches the same registers.

For a pitch of `c` cents the firmware computes `W = 4096 - N`,
`N = round(832 * 2^(-c/1200))`. CLK1 = 36.6912 MHz = 832 * 44100 Hz, and one DSP
tick is eight CLK1 counts. The model's synthesizer period is therefore
`4096 - W` eighths of a tick (`synth_count_up = 1`, confirmed by `$2F92`);
unison `W = 0x0CC0` gives 832 eighths = 104 ticks = exactly 44.1 kHz.

`$9A67` selects the D/A clock: 0 = both D/As on the 44.1 kHz sample clock;
1 = both on the right synthesizer; 2 = each on its own synthesizer; 3 =
external (not modelled).

Each synthesizer is a 12-bit counter that loads `W` at its terminal count
(sheet 12 of the service manual): a write reaches the divide number register a
moment later and the counter loads it at its next reload, so the period running
when `W` is written completes, and the next one is `4096 - W` eighths. A reload
at the write's own eighth still loads the old `W`. The 44.1 kHz sample clock has
its edges at the start of every frame.

Each D/A is double-buffered (sheet 13): a DSP write goes to its input latch and
clears its data-needed flag; a clock edge moves the latch into the converter and
sets the flag. Mode 2 clocks OUT-5 from the left synthesizer and OUT-6 from the
right; mode 1 clocks both from the right; mode 0 from the sample clock. The flags
are status bits 3 (OUT-5) and 2 (OUT-6); `da_left_is_pa5` maps the ports to
left/right audio.

Edges are evaluated lazily against the absolute tick in eighths, in the same
global time order as the DSP accesses, and every frame ends with its edges done.
A clock edge at the eighth of a DSP access comes first.

Two streams are logged, each entry `(tick_eighths, channel, word)` with
`tick_eighths` the absolute time since reset in eighths of a DSP tick and channel
0 left, 1 right: the D/A writes (`OUT PA5`/`OUT PA6`), and the conversions of the
synthesizer-clocked D/As (modes 1 and 2), one per edge with the word the input
latch held. A frame's output samples are the last words written in it.

C API: `h35k_cosim_rate_mode`, `h35k_cosim_da_event_count`,
`h35k_cosim_da_event(..., &tick_eighths, &channel, &word)`,
`h35k_cosim_clear_da_events`, and the same three for conversions
(`h35k_cosim_conversion_count`, `h35k_cosim_conversion`,
`h35k_cosim_clear_conversions`).

Measured with 102 (Dual Shift), pitches set through `h35k_cosim_nrpn`: left
coarse is NRPN 4 and right coarse NRPN 6 (manual # + 2 for these two; 109's
Delay is NRPN 2). With left `+1200` and right `-1200` the event rates are
exactly 88,200 Hz and 22,050 Hz; a 441 Hz sine gives 880 Hz and 220.3 Hz by
zero crossings over the event timestamps. At `0/0` both channels convert at
44,100 Hz.

### Limits

- `h35k_cosim_send_word` writes a DSP word past the OS; only the CLI's
  `--delay-word` uses it, never the recorder.
- LCD custom characters are ignored.

## C API

`h35k_cosim.h` is C17-safe and `extern "C"`. Main entry points:

```c
void h35k_cosim_config_default(h35k_cosim_config *config);
h35k_cosim *h35k_cosim_create(const h35k_cosim_config *config);
void h35k_cosim_destroy(h35k_cosim *cosim);
int h35k_cosim_reset(h35k_cosim *cosim);
int h35k_cosim_boot(h35k_cosim *cosim, int max_samples);
int h35k_cosim_run(h35k_cosim *cosim, const int16_t *in_l, const int16_t *in_r,
                   int16_t *out_l, int16_t *out_r, size_t frames);
int h35k_cosim_midi(h35k_cosim *cosim, const uint8_t *bytes, size_t count);
int h35k_cosim_program_change(h35k_cosim *cosim, int program);
int h35k_cosim_nrpn(h35k_cosim *cosim, int parameter, int value);
int h35k_cosim_key(h35k_cosim *cosim, int row, int col, int down);

uint16_t h35k_cosim_dsp_data(const h35k_cosim *cosim, int dsp, int addr);
uint16_t h35k_cosim_delay_word(const h35k_cosim *cosim, int addr);
size_t h35k_cosim_host_word_count(const h35k_cosim *cosim);
int h35k_cosim_host_word(const h35k_cosim *cosim, size_t index, int64_t *frame,
                         uint16_t *word_index, uint16_t *value);
void h35k_cosim_clear_host_words(h35k_cosim *cosim);
size_t h35k_cosim_mdac_count(const h35k_cosim *cosim);
int h35k_cosim_mdac(const h35k_cosim *cosim, size_t index, int64_t *frame, int *select,
                    uint8_t *code);
void h35k_cosim_clear_mdac(h35k_cosim *cosim);
int h35k_cosim_settle(h35k_cosim *cosim, int max_frames);
int h35k_cosim_load_program(h35k_cosim *cosim, int program);
```

`h35k_cosim_midi` feeds bytes to the 6850 receive FIFO; the 6809 IRQ handler
drains it. `h35k_cosim_program_change` sends MIDI bank select (parameter 8197)
when needed and a program change; `h35k_cosim_nrpn` sends CC 99/98 and CC 6/38
with a 14-bit two's-complement value, applied by the OS on the data LSB.

## Files

| File | Purpose |
|---|---|
| `mame_shim/emu.h`, `mame_shim/logmacro.h` | Minimal MAME device/memory shim for the two vendored cores |
| `board.h`, `board.cpp` | Board, memory map, DSP host window, delay memory, ACIA, LCD, bus log |
| `h35k_cosim.h`, `h35k_cosim.cpp` | C API |
| `main.cpp` | Experiment CLI, `h35k_cosim` |
| `sweep.cpp` | `h35k_sweep`: the host words and MDAC codes the firmware sends for every value of one NRPN parameter |
| `trace_delay.sh` | `make traces`: the steady-state global-bus traces of 108 and 109 |
| `Makefile` | Builds into `build/harness/` |
