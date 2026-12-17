# Standalone harness cores

Extracted MAME cores and the DP/4 board around them, built and checked without
MAME's machine framework. Two layers live here: the four Ensoniq ES5510 (ESP)
DSP cores and the Hitachi HD6303R host core with the board bus it needs to run
the OS, co-simulated at their own clock rates.

## Provenance

`mame/es5510.cpp`, `mame/es5510.h`, `mame/es5510d.cpp`, `mame/es5510d.h`,
`mame/m6800.cpp`, `mame/m6800.h`, `mame/m6801.cpp`, `mame/m6801.h`,
`mame/6800ops.hxx`, `mame/6800dasm.cpp` and `mame/6800dasm.h` are copies from
MAME commit `957aa39abdc88ab91fd1174e28a4d2aa13741de0`. The ES5510 files are by
Christian Brunschen; the m6800/m6801 files are by Aaron Giles. Both are
BSD-3-Clause, each file keeps its upstream licence header, and the BSD-3-Clause
text is in `mame/LICENSE`. The files are also kept in upstream tab formatting so
a future re-sync stays a readable diff. Do not reformat them: the repository's
`clang-format` check covers the harness's own top-level sources only.

The HD6303R is the m6801 core's `hd6303r_cpu_device` (128 bytes of internal RAM,
6803 opcode table, 63701 cycle table), which is the variant the OS's use of
internal RAM `$0080..$00FF` and RAM control register `$14` requires.

Local departures from upstream, each named after the behaviour it enforces:

| Name | Location | Why |
|---|---|---|
| `ES5510_SKIP_AFTER_WRITEBACK` | `mame/es5510.cpp`, `execute_run()` | Instruction N tests its skip after instruction N−1 has written CCR/CMR, and the multiplier result takes the same decision. Datasheet §3.3.3 and §4.3; MAME issue #16704. |
| `ES5510_HOST_DADR_HALTED_ONLY` | `mame/es5510.cpp`, host_w() offset `$0f` | Host DADR transfers reach RAM only in `STATE_HALTED`. Datasheet §5.1.3. MAME does not check this. |
| `ES5510_DOL_FLOOR_24_TO_16` | `mame/es5510.cpp` | `static_assert` that `DOL_ROUND_TOWARDS_ZERO` stays 0: 24-bit DOL stores truncate toward negative infinity. MAME PR #15527, PR #15537. |
| `ES5510_RESET_CLEARS_STATE` | `mame/es5510.cpp`, `device_reset()` | Upstream leaves the accumulator, `mac_overflow`, CCR/CMR, DIL/DOL, base registers and pipeline records indeterminate after reset; a reset core starts zeroed with MEMSIZ 0. A fresh core read back whatever its allocation held. |
| `ES5510_ADDRESS_FIELD_ONLY` | `mame/es5510.cpp`, `execute_run()`, RAM cycle N | Delay and table addresses are summed on the address field MEMSIZ selects: `(DBASE>>s + offset>>s) mod (DLENGTH>>s + 1)` and `(base>>s + offset>>s)` masked. The bits below it never carry in or shorten the ring. Datasheet §3.3.1 (LS15: the low offset bits "do not contribute to the physical addresses" and are the interpolation fraction), §3.5.2 (MEMSIZ sets the address bits compared; all address registers are 20 bits wide) and §3.5.3 (the delay area runs from 0 to DLENGTH). Upstream adds full 24-bit words. The OS fills the sub-address bits with ones (DLENGTH `$xxxxFF`, ABASE/BBASE ORed with `$0F` by `$C5A9`), so upstream read wrapped delay taps one word early during the first DBASE cycle, moved fractional taps by one word at every ring-end crossing, and moved interpolated table reads (pitch shifters) one word late whenever the fraction was `$F1..$FF`. Every program's interpolators only work if the fraction never moves the address. |
| `ES5510_SUB_OVERFLOW` | `mame/es5510.cpp`, `sub()`, used by SUB, SUBU, CMP and DIFF | Upstream subtracts by adding the negation, and the negation of $800000 is $800000, so for B = MIN the overflow flag came out inverted: `0 - MIN` gave MIN instead of saturating to MAX, and `MIN - MIN` saturated to MIN instead of giving 0. Datasheet §3.3.1 calls SUB a classical saturating subtraction; V and LT now follow the true difference. A Phaser-DDL coefficient that saturates at -1.0 hit this and turned the phaser into a full-scale Nyquist oscillator at Width ≥ 115 or Centre ≤ -99. |
| `ES5510_ALU_FLAGS` | `mame/es5510.cpp`, ALU | ESP Specification Rev. 2.4 §§3.3.2–3.3.3: carry and zero use the 24-bit operand buses, subtraction sets C on no borrow, ABS preserves Z, ASL2/8 preserve C and LS15 takes C from the bit shifted into the sign position (source bit 8). MOV and END have no implicit flag write, so MOV to CCR takes effect. |
| `ES5510_DOL_FIFO` | `mame/es5510.cpp`, `execute_run()` and `host_w()` | A write after the last word was consumed or dumped repeats that word. HALT empties the queue, including on forced stops. ESP Specification Rev. 2.4 §§3.5.3 and 5.1.3. |
| `ES5510_HALT_PC` | `mame/es5510.cpp`, `execute_run()` | §5.4.1 describes a refresh counter during HALT. Exposing it as PC at one slot per clock modulo 160 is an assumption: the OS at `$C57E` times out if PC stays above `$40`. |
| `ES5510_DELAY_CLEAR` | `mame/es5510.cpp`, `host_w()`, `execute_run()` | RAM clear writes one word per halted microinstruction, from DLENGTH through zero under MEMSIZ. Higher table words survive (§5.4.1). |
| `ES5510_HOST_RAM_SELECT` | `mame/es5510.cpp`, `host_w()` | RAM access control bit 6 selects RAM, not external I/O (§5.1.3). The OS uses `$7F` and `$FF` for table writes and reads. |
| `ES5510_MACL_GUARDS` | `mame/es5510.cpp`, `write_reg()` | A MACL preload replaces the low 24 bits only. Sign-extending the low 48 bits instead reverses saturation on an overflowed sum. Inferred from §§3.4 and 4.3.3, not measured on silicon. |
| `ES5510_MAC_50_BIT_ACCUMULATOR` | `mame/es5510.cpp`, `execute_run()`, multiplier write-back | The accumulator holds 48 bits plus the two guard bits of datasheet §3.4 and wraps past them; upstream kept the sum in a 64-bit host integer, so a sum beyond the guard bits still saturated MACH like an ideal accumulator. Only extreme settings reach it (every knob at minimum or maximum with full-scale noise in the reverbs); what silicon does there is inferred from the documented width. |
| `ES5510_END_RESTARTS_AT_ZERO` | `mame/es5510.cpp`, `execute_run()` | END resets the program counter to slot 0; upstream sets `pc = 0` inside `alu_operation_end()` and then increments it again, so a free-running program restarted at slot 1 and never executed slot 0 after the first pass. Datasheet §5.2.1. The old behaviour is what made every measured pass one instruction short. |

The harness retains upstream's DADR mapping through MEMSIZ (PR #16705), MEMSIZ
decoding and CCR/CMR skip mask. `copy_pipeline_from()` is a test hook for the
interrupted-state replay check, not a change to instruction execution.
The m6800/m6801 cores are unmodified.

## Shims

`mame/shim/` stands in for the MAME headers the cores include:

| Header | Provides |
|---|---|
| `emu.h` | fixed-width aliases, `BIT`, `mul_32x32`, `PAIR`, `util::sext`, `util::string_format`, a `cpu_device` base with no scheduler or save states, an `attotime`/`emu_timer` pair the board advances by hand, an `address_space_config` that hands its internal map back to the harness, `memory_access<..>::cache`/`specific` forwarding to a `device_bus`, an address-map recorder, `devcb_*` pin stand-ins, `device_nvram_interface`, `util::read_stream`/`write_stream` |
| `logmacro.h` | `LOG`/`LOGMASKED` that compile their arguments but never emit |
| `corestr.h` | `util::string_format` and `util::stream_format` on `vsnprintf` |
| `cpu/m68000/m68000.h` | empty; `es5510.cpp` includes it without using it |
| `cpu/m6800/m6800.h` | forwards to `mame/m6800.h`; `m6801.h` includes its base as `cpu/m6800/m6800.h`, the path MAME's device tree uses |

The harness drives the cores through additions on the shim base classes:
`device_t::start_device()` builds the internal address map, calls `device_start()`
then `device_reset()`; `cpu_device::set_bus()` points the memory macros at the
board; `cpu_device::step(n)` sets the instruction count and calls
`execute_run()`, with `cycles_used()` reporting what the step consumed including
interrupt entry; `device_t::run_timers()` fires the timers the board's clock
reached. The ESP steps in the core's own cycle unit, which
`execute_clocks_to_cycles()` divides by three. Nothing about either core's own
interface changed.

The shim keeps the pieces MAME's framework would supply as small, named
stand-ins instead of pulling the framework in: a `device_bus` virtual pair for
memory, a `std::function` timer with nanosecond `attotime`, an address-map
recorder that stores the CPU's internal map for the board to consult, and pin
callbacks that read their configured default (an idle serial line therefore
reads as the mark level).

## Board

`hd6303_board.h`/`.cpp` implement the bus the OS runs on. Decode, in priority
order, with the evidence the checks rely on:

| Range | What | Evidence |
|---|---|---|
| `$0000..$001F` | HD6303R on-chip registers (ports, timer, SCI, RAM control at `$14`) | the core's own `m6803_mem` internal map |
| `$0080..$00FF` | internal RAM, 128 bytes | the core's internal map; reset clears it with `clr 0,x` |
| `$0400` | unidentified input byte, reads `$FF` | polled by the OS task at `$847D..$849D`, about every 24.2k E cycles |
| `$0600` | bank/halt latch, write only, reads back | `$84E4` clears it; `$870C`, `$BF47`, `$BF5A` write it |
| `$0800`, `$0A00`, `$0C00`, `$0E00` | ESP host windows A–D, 256 bytes each, stride `$200` | the loader writes host offsets `$80`/`$A0`/`$C0`/`$E0`, so the window is 256 bytes; EFFECTS.md's "32-byte window" covers the latch registers only |
| `$1800`/`$1801` | unidentified device: `$1800` status, `$1801` data | written and polled by `$8689..$8698` and `$B385..$B38E`; status reads `$FF` |
| `$2000..$3FFF` | 8 KiB ROM bank window, bank = low nibble of `$0600` | `$870C`, `$C1E3` bank walk |
| `$4000..$7FFF` | external RAM, 16 KiB | the OS writes `$7800..$7FFF` once past boot; with 8 KiB it faults there |
| `$8000..$FFFF` | 32 KiB OS ROM | reset vector at `$FFFE` |

The latch holds the ROM bank in its low nibble and the four ESP halt controls in
its high nibble, one bit per unit (`$10` = A through `$80` = D). `$8622`, `$862B`,
`$8634` and `$863D` set one bit each and write host offset `$1F` of the matching
window; `$864C`, `$8652`, `$865E` and `$8664` clear it with a latch write only.
The board drives each ESP's HALT input from its bit, so a `$1F` write only halts
while that bit is set, and a clear bit restarts the core at slot 0.

Each window is the extracted core's own host port: `board::read_byte`/`write_byte`
forward to `es5510_device::host_r()`/`host_w()`. The latch registers, the
`$80`/`$A0`/`$C0`/`$E0` select writes into the 160 instruction and 192 GPR slots,
host control `$12` (including its RAM clear), RAM select `$14`, halt enable `$1F`
and the DADR transfer through MEMSIZ are therefore the chip's, not a stand-in.
Host offset `$16` reads the program counter. `$12` reports refresh disable and
RAM clear in progress. GPR and instruction transfers complete synchronously,
so the firmware's access poll passes immediately. A host DADR write only
reaches delay memory while halted.

## Timing

The host crystal is 8 MHz and the HD6303R divides it by four, so one E cycle is
500 ns. The four ESPs run from the board's 10 MHz clock net and take three input
clocks per microinstruction (datasheet §4.3.1), so one ESP instruction is 300 ns
and the host must hand them 5 clocks per E cycle. `board::run()` advances the
CPU one instruction at a time, then converts the cycles it consumed into ESP
clocks and executes at most `clocks / 3` microinstructions on every unit that can
run, so no ESP instruction is ever executed before the clock that would have run
it and the two clocks cannot drift apart.

`cpu_device::step()` reports the exact cycles of every CPU instruction, so
emulated time, the free-running counter and the SCI timer stay in step with the
core. A running unit samples HALT at END, not on changes to DBASE, which some
programs also write mid-pass. A host `$1F` write with HALT high stops it
immediately. The first clock with HALT low restarts it at slot 0 without
executing an instruction.

Two board-level guards keep MAME's model inside its own limits. The core indexes
a 160-entry opcode array with an 8-bit program counter, so an image with no END
anywhere in `0..159` would be read past the end; `esp_unit::executable()` scans
for an END and the board does not advance a unit that has none. And because a
host read of a select register reloads the latches, `board::peek()` stays
side-effect free by covering ROM, RAM, the latch and internal RAM only.

## Load streams

`esp_stream.h`/`.cpp` carry the typed load-stream grammar the OS loader at
`$C2CF` walks and replay a stream through the host port the way `$C691`, `$C729`
and `$C5A9` write it (latch bytes first, then the select), reading every slot and
GPR back through select `$80`. `firmware/esp/algNN_*.stream.bin` are the 57 distinct
streams the algorithm descriptors name, and `tail_library.stream.bin` is the
serial-I/O tail library; replaying one reproduces its canonical image
`algNN_*.bin` exactly. A loaded program differs from the canonical image in slots
79..84: the OS loader drops selects 79..85 and `$C247` installs the tail window of the
unit.

## Build and checks

From `libdp4/`, run `make ghidra-prepare` once. All targets below use
`reverse_engineering/firmware/` as generated; no ROM copies or separate MAME
build are needed.

```sh
make -C reverse_engineering/harness check          # core, board, loader, parameter VM group 1
make -C reverse_engineering/harness param2-check param3-check param4-check
make -C reverse_engineering/harness session-check  # OS session + recorder adapter
make -C reverse_engineering/harness lift-check     # lifter against the core
make -C reverse_engineering/harness multi-check    # multi-unit effects
make -C reverse_engineering/harness multi-wiring   # candidate wirings
```

Run standalone binaries from `reverse_engineering/harness/` so their relative
`../firmware` default resolves correctly, or pass their firmware path explicitly.

Harness sources build with `-Wall -Wextra -Wpedantic -Werror` plus
AddressSanitizer and UBSan; the extracted MAME units add `-Wno-unused-parameter
-Wno-sign-compare`. Products land in `build/harness/` for the default compiler and
`build/harness-clang/` for clang++; each check runs under both, so a diagnostic that
only one emits cannot hide. The library’s `make check` runs the core and parameter
checks, `session-check`, `lift-check` and `multi-check` when the firmware is
present. The lifter uses the caller's `make -j` limit; use `make -j2 check-lift`
from `libdp4/` on memory-constrained machines. Targets that others may run
concurrently take a private `OUT=` directory.

`es5510_check` covers ALU flags, MACL preloads, host DADR through MEMSIZ and its
HALT-only rule, corrected skip timing with a control case for each skip check,
the multiplier obeying the skip decision, DOL truncation and empty FIFO writes.

`hd6303_check` runs the staged OS and observes the bus and the cores, so no
expected value is written by the harness itself: reset vector, stack and RAM
clears (both RAMs start with the `$A5` power-on pattern, which is what makes the
clear checks meaningful), ROM banking with the preserved halt nibble, the halt
routines, the output-compare tick (2000 then 2008 E cycles), bring-up `$C8E9` (halt
enable, host control sequence, serial control `$6B`, DLENGTH/DBASE writes), the OS
loader on algorithm 0, the tail library and algorithm 25 (79 of the 86, 91 of the
98 and 79 of the 80 words), the census of the canonical images (62 algorithms,
5,326 words, 61 with their only END in slot 85, PitchShift-DDL with one in slot 79,
the tail library with fourteen), stream replay, `$C247` with plain and `$24`
records, the serial tail and the pass length of 86 or 80 microinstructions.

`param_check`, `param_check_ops1/2/3` run every parameter-VM handler in ROM bank 9
on the booted OS with the ESPs halted and the timer masked, compare each written
GPR and `$FC`'s advance against `src/dp4_param*.c` (hundreds of thousands of
comparisons) and prove they can fail by mutating a table. A unit only stops after
a host `$1F` write while its HALT pin is high, so these checks halt all four cores
first.

## Recorder (device side)

`os_session.{h,cpp}` boots the OS once and recalls a factory preset the way the
front panel does: `$BA` preset, `$BB` class, `$BC` variant, then `$8A48`; the OS's own
unit tasks dispatch, load (`$C200`, `$C247`, the descriptor handler, `$C938`) and
release. Classes dispatch as 1U → one unit, 2U → units A and B (consecutive
algorithms, handler 0 for the first), 3U/4U → all four. The session logs every
host-window write from reset with the HALT pin state at each write and captures the
unit's core at the `$866E` store that releases it. `hold()` stops program execution
while the OS stages parameters. It does not undo passes run during recall.
`settle()` runs the OS until the level ramps stop.
`settle_ramps()` requires 300 ms without a host write across all units. The recorder
stops if it cannot confirm that quiet window within one second.
`save()`/`restore()` put back CPU registers, both RAMs, the latch and the cycle
phase, so a session costs a recall instead of a four-second boot.

The recorder starts `esp_replay` from host writes alone. It records a cold start,
not a preset switch with the board's previous audio and modulation history. Replay
clocks each delay clear to completion but omits idle refresh clocks, so an empty
delay line can start at a different address. It runs one pass per frame, from
`SER0L/SER0R` to `SER3L/SER3R`, with later writes applied between frames.

`dp4_firmware.{h,cpp}` is the recorder's device adapter for
`tests/dp4_record.h`'s `dp4_firmware_ops`, one implementation for every algorithm,
driven by the `dp4_effect` description: `open()` recalls the effect's factory preset,
holds the unit, forces every knob to its default through `$CC08`, settles and
releases; `set_knob()` writes the value bytes and runs `$CBBD` with
`$4EF9`/`$4F06`/`$4F08`; `words()` returns the signed 24-bit GPRs; `frame()` runs
one pass. Effects that span units run through `dp4_firmware_multi.cpp`, which
replays each unit's own host-write log into a fresh core and `esp_chain` runs them
as one frame-locked chain on the schematic's board (see EFFECTS.md, "Serial chain
between units"). Multi-unit edits send each unit's parameter records twice, then
the mixer records once more. Each pass ends in one `settle_ramps()`.
`dp4_multi_unit_rest()` uses the same recall as `open()`, so a generated effect initialises from
exactly the state the recorder starts it in, and `rest_dump --unit N` reports one
unit of a class that a one-unit effect shares (Ducker/Gate and Keyed Expander);
`multi-check` proves the 3.3 sec DDL 2U answers at the knob's own delay and
regenerates around both memories, Pitch Shift 2U shifts an octave and the
Vocoder's carrier is gated by the modulator, and `multi-wiring` prints the candidate
SER2 and output-pair table. `DP4_FIRMWARE_DIR` names the firmware directory.

`dp4-record-fw` builds the recorder with this adapter at `-O2` without sanitizers
(`dp4-record-fw-san` with them); `make record-fixture FIXTURE=<name>` uses it.
`session-check` checks the Small Room Rev load and replay, one knob turn,
determinism and the host-write schedule. `dp4_firmware_check` checks the Rumble
Filter adapter. The optional `session-check-full` compares five families from the
board's settled state over 12,000 passes each. This check also copies in-flight
operations because a forced halt can split an instruction in the emulator. The
chip's state after a forced halt is unspecified. Frames align at END because
Pitch Shifter writes DBASE mid-pass. `dp4_session_probe` inspects a recall;
`rest_dump` prints the rest state a generated effect initialises from.

Three probes serve the preset export (`reverse_engineering/export_presets.py`) and the
library's preset checks. `make factory-preset-dump` builds `factory_preset_dump`, which
recalls every preset of one class and prints the unit records, the config value array,
each unit's staged mixer words and the board's own select and HALT pins as one JSON
object per preset; the export's `--verify` compares its own decode against that.
`make preset-audio-dump` builds `preset_audio_dump`, which recalls each of the ROM's 50
1U presets, settles its mixer words through the OS's own sweep
(`os_session::sweep_mixers()`, $8948), and writes the unit's algorithm and value array
plus the audio it plays from a fixed script of noise and impulses. `make
check-preset-audio` and `make check-preset-wiring` in `libdp4/` compare that
with the same script rendered through libdp4, the second one from
`build/factory_presets.json` alone; both are opt-in and render this dump per run.
`make tail-probe` builds `tail_probe`, which installs one window of the serial-I/O tail
library with the GPR writes its stream carries, then runs six frames that pulse one source
at a time (SER0L, SER0R, each unit's wet GPRs) and prints what reaches SER1 and SER3, so
`tail_windows.py --check` can compare its model with the core (`TAIL_WINDOW=n` for
one window).

## Lifter check

`reverse_engineering/esp2c.py` turns an instruction image into an unrolled C pass
function; `lift_check` compiles the generated code for the 62 canonical images and
2,000 random programs and compares it with the core after every pass: all 192
GPRs, the SER words, MACL/MACH, DIL, the base registers and the whole 64K-word
delay memory (752,000 passes, both compilers). The generated delay memory is a
`1<<16`-word array, so MEMSIZ's address LSB must be bit 8 or higher, as the firmware
writes it.

## Observed OS behaviour

- Boot halts all four ESPs once (`$8584`), bring-up `$C8E9..$C910` initialises each
  (host offset `$1F` = `$7E`, host control `$12` sequence, serial control `$18` = `$6B`,
  MEMSIZ `$0000FF`, DLENGTH/DBASE `$FFFFFF`), and the OS then loads four default
  presets; all units run 86-slot passes after about 3.1 s of emulated time.
- The output-compare handler `$838A` reloads the compare with `$07D0` once and then adds
  `$07D8` per tick: 1.000 ms, then 1.004 ms.
- During a normal load the loader drops select values `$4F..$55` in both its six- and
  nine-byte paths; `$C247` then fills them with the unit's tail window, so a completed
  load has its END in slot 85 and a pass of 86 microinstructions (PitchShift-DDL's own END
  at 79 is dropped).
- In steady state the OS makes no ESP host writes; a recall writes about 4,300 host
  words per unit and a knob edit about 40, all while the unit is halted or between
  passes.

## Not implemented

- No serial bus on the OS board: inputs are fed with `board::set_serial()` and outputs
  read with `board::serial()`, and there is no LRCLK, serial PAL or converter model.
  `esp_chain` carries the inter-unit links for audio; the OS board keeps its four units
  independent.
- On the OS board, refresh advances DBASE every halted microinstruction unless
  disabled or clearing RAM. Write-only replay runs the clear to completion
  but has no idle refresh clocks between writes. The OS selects the board's
  64K words from 1M words of backing memory with MEMSIZ.
- External I/O reads return zero and writes have no effect, so the `Sweep I/O Test`
  and `DCR test` programs cannot be checked here.
- The `$0400` input byte and the `$1800`/`$1801` device are stubs that read `$FF`; the
  panel, MIDI and display paths are not modelled, so recalls enter through `$8A48`.
- External RAM is a flat 16 KiB: preset RAM (presets 0..49) is banked on the board
  through port 2 and is not usable here, so factory presets are recalled as 50..99.
