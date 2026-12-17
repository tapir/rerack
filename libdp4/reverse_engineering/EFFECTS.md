# DP/4 effect reimplementation notes

This file records verified, reusable findings only. Addresses are CPU
addresses of the staged OS image (`$8000..$FFFF`, file
offset = address − `$8000`) unless a ROM bank is named; behavioural ideas from
other devices are not evidence.

## Reference oracle

The oracle is DP/4 OS v1.15 running on the board's HD6303 with four ESP cores.
The library target is native C17 algorithms, not whole-device emulation. Harness
emulation and static analysis exist to produce and check that library.

### ES5510 core behaviour

| Behaviour | Required implementation | Evidence / confidence |
|---|---|---|
| Host DADR delay-memory access | Mask and shift the left-justified address through MEMSIZ like program accesses; permit host access only while halted | ESP Specification Rev. 2.4 §5.1.3; MAME #16704/#16705. MAME `957aa39abdc88ab91fd1174e28a4d2aa13741de0` contains merge `d154d2a69e`, but does not enforce HALT on DADR access; the harness enforces it |
| Skip condition pipeline | Instruction N evaluates its skip after instruction N−1 writes CCR/CMR; the result controls both ALU and MAC phases | Datasheet §3.3.3 and §4.3; DP/4 firmware patterns in #16704. MAME `957aa39` tests skip before the previous ALU write; the harness carries a local patch |
| END restart | END resets the program counter to slot 0; the next pass starts there | Datasheet §5.2.1. MAME increments the counter after END reset it, so a free-running program skipped slot 0 |
| Delay and table addresses | Sum base and offset on the MEMSIZ address field only: delay `(DBASE>>s + offset>>s) mod (DLENGTH>>s + 1)`, tables `(base>>s + offset>>s)` wrapped to the field; bits below the field never carry | Datasheet §3.3.1 (LS15), §3.5.2, §3.5.3; the programs' interpolators need it. MAME adds full words, which with the OS's fill ones in DBASE/DLENGTH/ABASE/BBASE gave one-word tap jumps (first DBASE cycle, ring-end crossings, pitch-shifter table reads); the harness carries `ES5510_ADDRESS_FIELD_ONLY`. §3.5.4 step 2 takes the wrapped sum modulo the line, so a DBASE above a short DLENGTH folds. Under this rule the output does not depend on DBASE's start value, which the halted chip's refresh counting leaves unknown (seven effects, including short-DLENGTH ones, gave identical output from five start values). Not confirmed on silicon |
| Subtraction with B = MIN | SUB, SUBU, CMP and DIFF set V and LT from the true difference: A - $800000 overflows exactly when A >= 0, so SUB saturates `0 - MIN` to MAX | Datasheet §3.3.1 (classical saturating subtraction). MAME added the negation, which is MIN again, and inverted V there; the harness carries `ES5510_SUB_OVERFLOW` |
| Accumulator width | 48 bits plus two guard bits; a sum past the guard bits wraps, and MACH/MACL read the rail of the wrapped sign while the 48-bit range is exceeded | Datasheet §3.4 gives the width and covers only sums that return inside the 48 bits; the wrap is what an adder of that width does. MAME kept an unbounded sum; the harness carries `ES5510_MAC_50_BIT_ACCUMULATOR`. Reached only at extreme settings |
| DIL/DOL width | 16 bits, left-justified in the 24-bit data path | Datasheet §3.5.3; PR #15527 |
| DOL memory writes | Truncate toward negative infinity, not toward zero | ES5510 rev 6 silicon read-back in PR #15527; floor restored by PR #15537. ESP2 patent magnitude truncation does not establish ES5510 behaviour |
| Power-on state | A reset core has zeroed registers, an empty accumulator (`mac_overflow` clear), an empty DOL FIFO and MEMSIZ 0 | Upstream leaves these members indeterminate; the harness clears them (`ES5510_RESET_CLEARS_STATE`) |
| CCR store | A `MOV` to CCR is clobbered by the same instruction's CCR write-back, so CCR keeps its flags; datasheet §3.3.3 says MOV must not affect CCR | Core behaviour found by the lifter, followed; no native kernel has needed it |
| ALU operand width | DIL, SER and CCR operands are sign-extended past bit 23 and the carry is bit 24 of the raw sum, so ADD with a negative DIL/SER operand raises C where a 24-bit ALU would not | Core behaviour; `src/dp4_esp_math.h` normalises operands, the lifted kernels follow the core |
| Multiplier write-back | It reads MACH before its own register writes: `X+ MACL > MACL, Delay` preloads the accumulator and pushes the pre-write MACH to the delay line; a skipped END still leaves its (ZERO-register) write-back pending | Core behaviour, matched by the lifter |
| MAC preload dependency | Unresolved; do not invent a native rule from the SD-1 symptom | PR #15527 reports an SD-1 FLANGE+DLY+REV tail around 45 s versus seconds on hardware. DP/4 reverb impact is unverified |

Issue #16704 reports 163 skippable instructions across the DP/4 programs and
names the EQ-Compressor instructions `$4A..$4B` as the failure case without
corrected skip timing. These figures are not yet reproduced from the extracted
listings and must not serve as a validation gate until they are.

The issue author's private standalone HD6303/four-ES5510 emulator is not public.
The standalone harness in `reverse_engineering/harness/` keeps the upstream MEMSIZ
and DOL behaviour and adds the named skip-pipeline, HALT-only DADR,
END-restart, address-field, accumulator-width and subtraction patches; its checks run the real OS against four ESP cores. They are
core and loader checks, not an effect validation.

## Native scope

One algorithm is one effect; Pitch Shift 2U, 3.3 sec DDL 2U and the four-chip
Vocoder each remain one kernel with the firmware's own inter-chip order. The
seven ESP test programs are harness checks, not effects. Of the three algorithms
the OS names but the v1.02 manual lacks, Ring Modulator (56) and Octave Divider
(57) have their own descriptors and streams; Inv.Compressor (18) points at the
No Effect descriptor and stream in OS v1.15 and has no implementation of its own.

Samples crossing converters or unit links are signed 16-bit Q15. The native ESP
helpers must preserve 24-bit GPR/ALU state, 24×24→48-bit multiplication and its
shift/limit behaviour, CCR and skip semantics, delay address wrapping, TABLE A/B
reads and the exact DIL/DOL stores.

## Hardware identity and clocks

Main-board schematic sheet 2 marks the four processors `ESP REV 6` and `5510`,
confirming the ES5510 model and revision. Their clock net is labelled `10MHZ`;
the host is marked `6803` and has an 8 MHz crystal. The OS's use of internal RAM
`$0080..$00FF` and RAM-control register `$14` supports the HD6303R variant.

ESP `CLK IN` is the 10 MHz output of a 74HC74 dividing the board's 20 MHz master
by two. Datasheet §4.3.1 gives three input clocks per microinstruction, and END
restarts at slot 0 immediately when HALT is low (§5.2.1), so the harness runs an
N-slot program back to back at `3N` clocks a pass. The HD6303 never synchronises the
audio: its only periodic timer is the 1 ms output compare, and the HALT bits are
set at boot and not toggled per sample. Host serial control `$18 = $6B` selects
slave-mode I²S with SER3/SER1 outputs and SER2/SER0 inputs.

Every algorithm the OS loads runs an **86-slot pass**: the loader writes slots
0..78 of the stream and `$C247` then fills 79..85 with a seven-word serial-I/O
tail (below). A pass is one sample, so all algorithms share one sample rate (next
paragraph). Co-simulation confirms an 86-microinstruction pass for the canonical image
of every algorithm but PitchShift-DDL, whose stream is 80 words with its END in
slot 79 (that END is dropped by the load and replaced by the tail). DBASE moves
`$100` per pass with MEMSIZ `$0000FF`.

The sample rate is **35,720.96 Hz**, taken from the firmware's own frequency tables
and not from the clock tree. The Sine/Noise Gen table at `$2EC1` (41 entries of 3 bytes,
bank 9) maps the Sine Freq knob, whose value is in Hz and whose table index is the
value's high byte, so entry `i` is the coefficient for exactly 256·i Hz. Every
entry equals `K = 4·sin(π·f / (4·fs))` with `fs` = 35,720.96 Hz, to within 1.5 ppm
over all 40 non-zero points. The Rumble Filter's HighPass and LowPass tables
(`$305F`, `$3143`) follow `1 − e^(−2π·fc/fs)` at small coefficients on a
quarter-octave grid of cutoffs (`1000·2^(n/4)` Hz), again at 35.72 kHz, and every
millisecond-to-sample conversion in the host (`ms·$8E >> 2`: Dual Delay, Tempo
Delay, 3.3 sec DDL) uses 35.5 samples per ms. At 38.76 kHz each of them would be
8.5 % off its printed value. A third-party DP/4 plugin uses 35,720.9 Hz. The nearest
integer divisions of the board's clocks (8 MHz / 224 and 20 MHz / 560, 35,714.29 Hz)
are 187 ppm lower and the schematic's divider chain is not read at net resolution,
so the rate rests on the firmware. The sample period is 280 clocks at 10 MHz against
the 258 of the program, so the board paces one pass per sample where the harness
runs passes back to back; no arithmetic depends on the difference.

The 128 KiB ROM is `U54`, a 27C010. Its `A0..A12` come from the CPU bus and
`A13..A16` from a 74HCT377 latch, giving sixteen 8 KiB banks in the CPU window
`$2000..$3FFF`. OS routine `$870C` masks a requested bank to four bits, writes it
to latch `$0600` and mirrors it in RAM `$92`; `$870A` selects bank 9. Ucode file
offset `o` is bank `o >> 13` at CPU address `$2000 + (o & 0x1FFF)`. The latch
holds the ROM bank in its low nibble and the four ESP halt controls in its high
nibble (bit 4 = unit A); every bank switch preserves the high nibble.

The four ESP host ports are 256-byte windows at `$0800`, `$0A00`, `$0C00` and
`$0E00` (units A–D); host register offsets follow datasheet §5.1. External RAM
occupies `$4000..$7FFF`; `$86FC` selects a RAM bank through the low bits of
port 2 (`$02`), which the preset RAM at `$6000` uses. The 8 MHz crystal gives a
2 MHz E clock; the OCF setup reloads with 2000 counts the first time and then 2008
per tick, a 1 ms tick.

## HD6303 OS map

Vectors at file `0x7FF0`: SCI `$B91D`, TOF `$84E4`, OCF `$838A`, ICF `$ADE5`, IRQ1
`$8699`, SWI `$84CD`, NMI `$84E4`, RESET `$84E4`. Reset sets the stack to `$510C`,
writes `$40` to RAM control `$14`, clears internal RAM `$0080..$00FF` and
`$5041..$50EC`; the cold-start path also clears `$5239..$5338`, `$510D..$5238` and
`$482E..$5040`. The OS is cooperatively multitasked (tasks switch stacks through
SWI and `$80BE`), so a firmware routine that yields cannot be called from outside
the way a leaf routine can; a harness enters routines at the idle loop
(`$8073..$8098`) with `call_preserving`.

OS file `0x4F4B` (CPU `$CF4B`) holds 62 space-padded 14-byte algorithm names in
algorithm-number order. Entries 51 and 52 carry non-space bytes (`DCR test     8`,
`REV test    G8`); preserve the raw fields.

## Algorithm table

62 big-endian descriptor pointers at `$CECB` (file `0x4ECB`), indexed by algorithm
number (`$8CAD`). A descriptor is 12 bytes:

| Offset | Meaning |
|---|---|
| +0..1 | post-load handler: `$CC08` (send every parameter) for almost all, 0 or `$CC05` for second halves of multi-chip algorithms |
| +2..3 | second handler, default `$3C1F` (bank 9) |
| +4..5 | pointer to the parameter-record pointer list |
| +6 | parameter count n |
| +7..8 | stream address in the `$2000..$3FFF` window |
| +9 | stream ROM bank |
| +10..11 | table block address in bank 8 (`$C938` writes it into delay memory), 0 if none |

The stream's ucode file offset is `bank*0x2000 + (address − 0x2000)`. Several
algorithms share a stream: 9, 11, 43 and 44 use `0x0826B`; 13 and 27 use
`0x1C791`; 0 and 18 share one descriptor. 57 distinct streams serve the 62
algorithms. Algorithm 36/37 (Pitch Shift 2U), 43/44 (3.3 sec DDL 2U) and 32..35
(Vocoder) are the per-chip halves of multi-chip algorithms. Three typed streams
that no descriptor references are at `0x621B` (the tail library), `0x1C4B2` and
`0x1EB76`; the last two hold 86 words each and are unexplained.

## ESP load streams and the tail library

A stream is a typed host-write stream: `0x45` plus two bytes, `0x00` plus four,
blocks of tags 1 (count, select, N×9 bytes: GPR value then instruction, select
`$E0`), 2 (N×6 bytes, instructions, `$C0`), 3 (N×3 bytes, GPR values, `$A0`) and 4
(N×4 bytes, four-byte host operations through `$C3FC`), ending at `0xFF`. `$C2CF`
walks it; `$C691`, `$C729` and `$C5A9` write instruction, instruction-plus-GPR and
GPR words and every value is read back through select `$80`.

`$C200` loads a unit: clears GPRs `0..$A0` (except `$7B`) through `$C4B6`, walks
the stream with `$5020 = 0`, which drops writes to selects 79..85, then `$C247`
fills slots 79..85. For a unit record whose algorithm byte is not `$24`, `$2B` or
`$2C` it copies the window `7n..7n+6` of the **tail library** (ucode `0x621B`,
bank 3 `$221B`, 98 words = 14 windows each ending in END) with `n` taken from
unit record `$22,x` (the unit index by default, up to 14 routing variants). For
the multi-chip algorithms 36, 43 and 44 it runs the record's own stream with the
window fixed at 79..85. The canonical images extracted from the ROM therefore
differ from the loaded programs only in slots 79..85.

Unit A's tail reads SER0L/SER0R into GPRs `$80/$81` and writes SER3L/SER3R from the
MAC; GPRs `$7C/$7D` hold the wet and dry gains the Mix and Volume parameters set.
Free-run pass length equals the first END of the loaded program: slot 85. The
canonical image of a stream is not the program that runs: its own slots 79..84
write different serial registers (SER2L/SER3R), so a kernel must be lifted from
the loaded core's image, not from `firmware/esp/algNN_*.bin`.

The tail's gains: `$7C` is the wet gain and `$7D` the dry gain. The Mix and
Volume parameters both stage them from the pair (Volume, Mix); after a recall the OS
slews the live words to their targets (`$C7EC`, `$C860`, `$C8B2`: `$00C0` per sweep
into GPR `$7D/$7C/$7B`, about 87 ms to full scale) and then writes nothing more:
steady state has no host writes. A knob edit writes the words at once (flags
`$90` clear). The recall is `$8A48` with the natural unit tasks: preset 87 class 0
loads Rumble Filter onto unit A, GPR `$7C` ends at `$7FFF00` and the audio is
live.

## Parameters

The unit record (60 bytes at `$510D + 0x3C*n`) holds: +0 flags (bits 3/4: load in
progress / ESP halted), +2 preset number, +3 preset class, +6 algorithm number,
+7..8 descriptor, +9..10 parameter list, +0x0B parameter count, +0x1E..1F pointer
to the unit's 34-byte value array (byte 0 = algorithm, knobs at the records'
offsets, Mod1/Mod2 at `0x18..0x1F`, Volume at 32, Mix at 33; two-byte knobs
big-endian), +0x21 unit index, +0x22 tail variant, +0x23 unit mask bit, +0x24..25
ESP window.

A parameter record: +0 flags (display page bits `0x80/0x40`), +1 kind, +2..3
window or option-list pointer, +4..5 value offset, +6..7 display string pointer,
+8.. program. Entry 0 of each list is a header record; entries 1..n are Mix,
Volume, the algorithm's own knobs (a shared EQ block for some), then eight
modulator records shared by all algorithms. The encoder routine `$B036..$B2F5`
defines the windows by kind:

| Kind | Value | Window |
|---|---|---|
| `00 07 0A 0E 10 13 14` | unsigned byte | min = +2, max = +3 |
| `01` | signed byte | signed min = +2, max = +3 |
| `02 03` | byte, steps skip equal display values through `$CE05` | min = +2, max = +3 |
| `06` | 16-bit | `0..(+2..3)` |
| `12` | 16-bit | `100..(+2..3)` |
| `04 11 15` (also `08 0D 0F`) | choice | `0..byte 3 of the descriptor at (+2..3)` |

`$CC08` runs every record's program through the interpreter `$CBE2` (the single
knob update `$CBBD` is the same loop, reached from the encoder through `$B342`):
the program is a byte-coded list of ops (low six bits; 0 or ≥ `$3D` ends; bits 7..6
route the write to unit + 1..3), table `$319D` in ROM bank 9 gives the 61 handlers,
which live in bank 9 code (`$3200..$37FF`) with their lookup tables below `$3000`.
Direct-page variables: `$FE` knob value pointer, `$FC` program pointer, `$EE` ESP
window, `$503B` op byte, `$E5..$E7` the 24-bit result; the common tail `$3217`
reads the target GPR number from the program and jumps to `$C5A9`, the 3-byte GPR
write. The OS makes no ESP writes in steady state; only recalls and knob edits
write. The 1 ms tick calls firmware timer callbacks that reuse the direct page, so a
harness that calls a handler directly must mask interrupts. Bank 9 is the OS's default overlay (selected by `$870A`): host code, tables
and shared strings; parameter display strings live in bank 0xA.

### Preset recall

`$8A48` recalls a preset into the units: set `$BA` = preset number, `$BB` = class
(0..3 = 1U..4U), `$BC` = 0, call it at the idle point and run ~500 ms; the unit
tasks then run `$89F6`, `$C200`, `$C247`, the descriptor handler, `$C938` and
release the halt. Presets 0..49 are RAM presets (class base from the table at
`$CCAF`, RAM bank through `$86FC`), 50..99 are the ROM presets in ucode order
(1U preset k is number 50+k; recalling 87 loads Rumble Filter onto unit A).

## Preset ROM map

Two preset sets begin at ucode offsets `0x00000` and `0x16000`; each has four
classes of 50 fixed-stride records:

| Class | Relative start | Record bytes | Payload after tag and 16-byte name |
|---|---:|---:|---:|
| 1U | `0x0000` | `0x33` (51) | 34 bytes |
| 2U | `0x09F6` | `0x57` (87) | 70 bytes |
| 3U | `0x2000` | `0x9E` (158) | 141 bytes |
| 4U | `0x4000` | `0xA3` (163) | 146 bytes |

The first byte is the record length in 399 of the 400 records; the 4U record at
`0x4847` (`All Purp Mixdown `) has tag `0xE0`. The ucode ROM also holds the bank 9
code and tables (`0x12000`), bank 8 table blocks (`0x10000`), parameter strings
(`0x14000`) and a string pool at `0xE000`.

### Which set is the default

`$CCAF` holds one pointer per class to a nine-byte entry (RAM base, ROM base,
bank, ROM bank, stride, length). `$8DC5` reads preset `n >= 50` at
`stride * (n - 50) + ROM base` in the bank `$8DB2` selects, which is the entry's
bank byte plus `$5081`. Reset clears `$5041..$50EC`, so `$5081` is zero, and only
`$8F78` raises it, to `$0B`, from `$4ECB`; `$8F78` runs only on the save path and
nothing but `$8831`'s `clr` writes `$4ECB`. Factory recall therefore reads banks
0, 0, 1, 2: the set at `0x00000`, whose names are the manual's
(`Small Room Rev`, `3.3 sec Delay 2U`, `Select 4U Psets`). The set at `0x16000`
is the alternate bank behind System parameter 62 (`Vocal Plate 1`,
`Crystal Cave`, `MonoInVocalSetup`), which `$8D8B` also copies into the RAM
presets when the DP/4 reinitialises.

### Record layout per class

`$8BB9` copies each unit's 34-byte value array from the record offset `$8C32`
returns: `$11`, `$33`, `$57`, `$79` for the unit its mask names. `$8B8A` gives the
1U class one unit (the one `$BC` names), the 2U class the AB or CD pair, and the
3U and 4U classes all four units, so a 3U record carries four value arrays and
differs from a 4U one only in the config bytes it omits. A 4U record's bytes from
`$55` are the config value array `$48DB` holds: offset equals record byte, because
`$4838 + $A3 = $48DB` and `$BB9` writes every staged byte twice, `$A3` apart.

| Value offset | 1 Source | 2 Source | 3 Source | 4 Source |
|---|---|---|---|---|
| `85` `0x55` | AB Unit Routing | ← | AB Output Select | ← |
| `86` `0x56` | AB amount | ← | - | - |
| `155` `0x9B` | CD Unit Routing | ← | ← | CD Output Select |
| `156` `0x9C` | CD amount | ← | ← | - |
| `157` `0x9D` | AB/CD Routing | - | - | - |
| `158` `0x9E` | config type | ← | ← | ← |
| `159` `0x9F` | AB Input Select | ← | - | - |
| `160` `0xA0` | - | CD Input Select | ← | - |
| `161` `0xA1` | unit states, see below | ← | ← | ← |

The four parameter lists are at `$D73A` (pointer and count, `count + 1` entries of
11 bytes, each program `02 xx yy` = a call into bank 9); `$8FCB` picks the list by
offset 158 and stores it in the fifth unit record at `$51FD`. The routing byte is
`serial`, `parallel`, `feedback1`, `feedback2`, `Not Available` (one two-unit
algorithm) or, once `$3982`/`$3A09` add 4 in a 3 or 4 source config, `Dual Mono`
or `Mixed Stereo`. `$3982` turns it into the units' serial-I/O tail window
(`record +$22`): `2 * mode` for the pair's first unit and `2 * mode + 1` for its
second, plus `$80` when `$C490` patches the window for a mono input (`SER0R` ->
`SER0L`, `r78` -> `r79`; the flag itself is `$40` before the shift).
`$3A4F`/`$3A5E` write the amount into GPR `$7B`, positive in the pair's second unit
and negated in its first, from the 128-entry bank 9 table `$2002` (entry = Q23 gain
>> 8); the serial mode spends it on a dry path around the pair, the feedback modes
on `feedback2`'s `B -> A` path, and parallel ignores it.

### Unit bypass and kill

Record byte `$A1` packs two bits per unit: bit `0x80` bypassed and `0x40` kill.
`$9039` copies them into each unit record's flags and derives the four config
bytes at `$497E..$4981` (offsets 163..166, `b` or `k`). `$8975` ramps a bypassed
unit's mixer to full dry and a killed one's to zero, so a unit whose algorithm is
No Effect is silenced by kill too. A 1U, 2U or 3U record carries no such byte and
keeps the state the config in force has.

## Parameter VM opcodes

Each op consumes the operand bytes after the op byte (the target GPR byte through
`$3217`, then op-specific bytes); bits 7..6 of the op byte add a unit offset to the
destination window. `src/dp4_param*.c` implement every op as a pure function and
`reverse_engineering/harness/param_check*.cpp` run the real handlers against them
(`make -C reverse_engineering/harness check`). Table indexes are byte offsets in
the pair ops and every table is read big-endian from ROM bank 9; a handler that
clamps stops at its clamp, the others read past the authored end, and the
generated arrays carry the reachable range.

| Op | Handler | Operands | Word |
|---|---|---|---|
| `$3C` | `$36B3` | gpr, table address | 24-bit entry `table[3·knob]` |
| `$1C` | `$35C9` | gpr | knob < `$80`: `$2302[2·knob]` in the high half; else entry `knob+$30` in the low half |
| `$30`, `$31` | `$34C3`, `$34B4` | 3 × (gpr, scale, add) | gain words of levels `v`, `v+v₂`, `v+v₂`: `((scale·level)>>8 + add)` in the top two bytes (`$31` reads the knobs two bytes back) |
| `$17`, `$18`, `$3A`, `$3B` | `$335A`, `$334D`, `$3345`, `$3338` | gpr, gpr | the Mix/Volume pair: `carry_add` of tapers `$2903[v]` and `$2903[unit level]`, curve `$2803` (`$2883` for `$3A/$3B`) and level table `$2983`; they read the unit record (`+$32` unit level, flags) and write it (`+$12..$19` staged and live copies) |
| `$04`..`$0F`, `$10`, `$11`, `$12`, `$15`, `$19`, `$1A` | `$3253..$3574` | see `src/dp4_param_ops1.h` | rate, pan and level words; `$15` is the delay/rate converter (`>>2`, low 16 bits, plus an offset) used by 21 algorithms |
| `$02`, `$1D`..`$2B` | `$3239..$3787` | see `src/dp4_param_ops2.h` | curves and interpolated tables; `$02` is a computed tail call into eight bank-9 routines (`$37E5`, `$3833..$3847`, `$3872..$3884`, `$3B3C`, `$3BF6`) used by algorithms 11, 16 and 43 |
| `$2E`, `$2F`, `$32`..`$39` | `$3500..$37A0` | see `src/dp4_param_ops3.h` | table words, the Dual Delay ms word and the interpolated `$2526`/`$2EC1` curves |

Quirks that matter to an implementation: a suppressed write (`$17/$18/$3A/$3B`
with unit flag bits `$90`) also skips its index bytes; the Mix op reads the record
of window `$EE + ($40 ? $200 : 0)` but writes window `$EE + $200·(op>>6)`;
`$10/$11` test the sum's sign bit before the overflow flag; the interpolating
ops complement a falling difference instead of negating it, so a falling step
lands one LSB low; `$C5A9` ORs `$0F` into `$E7` for GPRs `$F5/$F6/$F7/$F9`.

## Selecting an algorithm, variants, keys and tempo

- The algorithm selector (record 0 of every parameter list, kind 4, value offset 0)
  has an empty program: editing it writes the byte and sends nothing. The OS has no
  per-algorithm defaults table and does not clear the knob bytes when the algorithm
  changes; values come only from a preset record (`$8BB9` copies its 34-byte
  payload). Algorithms that no one-unit factory preset recalls (Ducker/Gate and
  Keyed Expander occur in two-unit presets, Ring Modulator and Octave Divider in
  none) are loaded by the harness through the OS's own stages: `$8919` halt, the
  encoder routine `$B033`, `$8CA1` set algorithm, the descriptor list/count, then
  `$C200`, `$C247`, `$CC08`, `$C938` and the release `$8928`. Their defaults are the
  two-unit preset's unit-A values (42, 58) or the middle of each window (56, 57).
- Op `$2B` knobs (Guitar Amp 1/2/3 speaker low-pass, Pitch Shifter delay/quality)
  load one of N small streams of tag-4 operations that write eight (six) GPRs with
  constants; no instruction slot differs between variants, so one kernel serves all
  and the config carries the constants.
- Programs that write DBASE themselves (algorithms 26, 37, 48) must not be cut at
  the DBASE move: a pass is the image's first END slot plus one instruction.
- Ducker/Gate and Keyed Expander take the key on the right input: Input 1 is
  SER0L, the key SER0R, output SER3L/SER3R (tail window 0).
- Tempo Delay: the four tempo knobs (note, internal clock bpm, fine tune, control)
  stage GPR `$1F` through routines `$3872..$3884`: `base = floor(60000/bpm)` from
  table `$2B7F`, times the note multiplier `$2D11`, plus the signed fine tune, scaled
  by `$8E`, clamped to `$FFE0`. Only the Internal Clock path is recorded.
- GPR `$1F` leaves five samples between the word and the echo, measured with an impulse
  through Tempo Delay's process path. The seven the routine adds after the `$FFE0` clamp
  is a 16-bit add, so a scaled count within seven of `$FFFF` wraps to a full-length delay
  rather than a short one.
- Each ESP's HALT input is the host halt bit latched on L/RCLK (a 74HCT175, schematic
  sheet 2), so a release restarts the unit on a frame edge and the units start in
  lockstep.

## Serial-I/O tail windows

Every unit's program ends in one of fourteen seven-slot windows of the tail library
(ucode `0x621B`). `$C247` installs window `n` at slots `79..85` and the stream's own
GPR writes set the registers the window runs with: `MEMSIZ` `$0000FF`, `DLENGTH`
`$FFFFFF` and `SIGREG` `$FFFFFF`. SIGREG's bit 22 selects the multiplier's shift of
one, so a gain word behaves as `word / 2^23`. A slot's delay read or write addresses
`dbase + GPR[pc]`; no kernel writes GPRs `$4F..$55`, and the loader installs the
offsets the window's own slots read there, which the tail library stream keys by
`window * 7 + slot`. Windows 0, 2 and 3 carry zero, so their access lands on the word
`dbase` itself; the others reach words two to five addresses away (window 1: `$200`,
`$ffffff`, 0, `$500`, `$300`, 0, 0). The native window function stages them itself.
A read arrives in DIL two instructions later, writes queue in a two-deep DOL and land
one instruction later, and a delay write keeps the top 16 bits rounded down.

`$C247` masks the record byte to `$7F` before it indexes the library, so the window is
the low bits and bit 7 is only the mono flag. Two algorithms never run a library window
there: 36 (Pitch Shift 2U's first half) and 43 (3.3 sec DDL 2U's first half) keep their
own stream's slots 79..85, and 44 always runs window 5 whatever its record says. The
other thirteen words a window needs come from the stream's own GPR writes.

A kernel's window is fixed, so `src/dp4_tail_slots.c` carries only the four distinct
programs the kernels run: window 0's (every single-unit effect, No Effect, and the
Vocoder's first and third units, whose records name window 2 for the same seven slots),
window 3's (the Vocoder's second and fourth units), window 5's (the 3.3 sec DDL 2U's
second unit) and window 13's (the Pitch Shift 2U's second unit). Each function stages
its window's seven GPR offsets and runs the seven slots, and the pass stops at slot 78
to call it.
$C490's mono fix-up never runs: it rewrites a window so the right channel reads the
left jack, and a DP/4 stereo pair always has both.

The window's END slot leaves its writes pending, and the core applies them in slot 0 of
the following pass. A kernel splits there: its slot 0 calls the same window's own
write-back, so the pipeline state crosses the boundary unchanged.

`tail_windows.py` carries that pipeline as a model, reproduces the MAME listing's
instruction text, and `--check` compares it with `harness/tail_probe` over six frames
of one-source-at-a-time pulses: all fourteen windows of the ROM's library match the
corrected core sample by sample. The forms below write a serial word as `S`, a wet
result (GPR `$82/$83`) as `W`, the pair's amount as `B`, the wet gain (GPR `$7C`) as
`C` and the dry gain (GPR `$7D`) as `D`; `[n]` is `n` frames later and `W/256`
converts a 24-bit GPR word to a serial one.

| Window | SER1L / SER1R | SER3L / SER3R |
|---|---|---|
| 0, 2, 12 | 0 | `C*W/256 + D*S[n-1]` |
| 1 | `C*W_L/256 + D*S2_L[n-1]` / `C*W_R/256 + B*S0_L` | 0 |
| 3 | `C*W/256 + MAX*S2` (the right channel one frame later) | 0 |
| 4, 6 | 0 | `C*W_L/256` / `C*W_R/256 + D*S0_L + C*D*W_R[n-1]` |
| 5 | `C*W/256` / `C*W_R/256 + D*S0_L` | `W/256` |
| 7 | `C*W/256 + D*S2[n-1]` | `W/256` |
| 8 | `C*(W_L+W_R)/256[n-1]` | `C*(W_L+W_R)/256 + D*S0_L[n-1]` |
| 9 | `MAX*S2_L` / `C*(W_L+W_R)/256 + D*S0_R[n-1]` | 0 |
| 10, 11 | `C*W_L/256 + D*S0_R[n]` / `C*W_R/256[n+1] + D*S0_R[n+1]` | the same dry on the left only |
| 13 | `C*W_L/256 + D*S0_L[n-1]` / `C*W_R/256[n] + D*S0_R[n]` | 0 |

The pair's audio is SER1 of the pair's second unit; SER3 stays inside the pair and
reaches the partner's SER2 one frame late, in both directions. A kernel with window 0,
which is every single-unit effect, is fed its own input pair and already computes
`C*W/256 + D*S[n-1]` per channel, so a block between the converters and jacks needs
nothing else.

`export_presets.py` converts all 400 standard and alternate ROM slots to stereo.
The 1U entries use one block. Larger configurations reuse the stereo pair for
extra sources, approximate feedback with one return pass and omit inter-unit
frame delays. A No Effect unit has zero wet output and carries the dry path.
Per-preset notes describe the routing compromises.

`tests/dp4_preset_json.c` (`make check-preset-wiring`, opt-in) builds the 50 standard 1U entries
from the exported JSON alone, runs the audio `preset_audio_dump` recorded and requires
the output pair to match it sample for sample; all 50 do.

## Serial chain between units

The wiring is the schematic's (main board, sheet 2, nets A/D_1_2, ESPnSER0,
ESPnSER1, D/A_1_2, D/A_3_4). The converter pair drives SER0 of ESP1 (A) and ESP2
(B); SER2 of a unit is its pair partner's SER3 (A to B, C to D, and back); U32
74HC4052 puts one of AB's output pair, the converter pair, input jacks 3/4 or
ground on SER0 of ESP3 (C) and ESP4 (D); and U50 74HC253 takes each pair's SER1
pair, from its second unit or from its first while the second's HALT pin is high,
to that pair's output net: 1Y to jacks 1/2, and 2Y, net D/A_3_4, to jacks 3/4.
U32's own second half grounds jacks 1/2 at index 0 and 3. No SER3 net reaches a
converter. A pair that holds no second unit therefore has no SER1 path at all, so the
lone first unit's own output pair answers instead, which a first-unit window writes on
SER3: that is what a 1U preset plays, its unit running window 0. A multi-unit kernel
reports the pair its own units make, SER1 plus SER3 of each pair's second unit.
Every transfer crosses the frame boundary: each unit's serial words are registered
during its pass and read by everything downstream on the next one, and the muxes are
transparent at that instant.

U32's index is OS port 1 bits 2/3, which `$8728` loads from config byte 157
clamped to 2. Index 0 is AB into CD with jacks 1/2 muted, 1 feeds CD from the
converter pair with each pair on its own jack, and 2 feeds CD from input jacks 3/4
(2, 3 and 4 Source configs) with each pair on its own jack. That byte is a config
parameter only in a 1 Source config, and the records split as the board needs: 35
of the 50 3U records and 3 of the 5 type-0 4U records store 0, the other 15 and 2
store 1, and all 45 4U records of the other config types store 2. A 1U or 2U
record carries no config, so the OS keeps the config in force; a cold start leaves
index 0, which mutes jacks 1/2, and the preset export therefore states the parallel
1 Source config the ROM's 1U presets are authored for. HALT1..4 are the high nibble
of the U57 74HCT377 at
`$0600` (its low nibble is the ROM bank), latched onto the pins by U55 74HCT175
at L/RCLK; a recall leaves them clear for every factory preset, and killed or
bypassed units keep running with their mixer ramped. A unit the class does not
occupy takes no part, which is the same case as a halted one.

`make -C reverse_engineering/harness multi-wiring` scores 21 candidate SER2
shapes and output pairs against the manual's behaviour, and the schematic's rule
satisfies all four: the 3.3 sec DDL answers at the firmware's own delay (op
`$3BF6` splits 3668 ms into 1834 ms per unit and each unit's address word is
`((ms·$8E)>>2)+7`, so the two memories in series answer at 3645.7 ms, 0.6 % under
the knob's 3668 ms), repeats at whole multiples with Regen 99, Pitch Shift 2U
moves a tone an octave up with the input pitch gone, and the Vocoder's carrier is
gated by the modulator's band envelope. The rows that put SER3 on a jack score the
same as SER1 alone, so nothing in those behaviours depends on the clause the
schematic drops. Host serial control `$18 = $6B` fixes the directions (SER0/SER2
inputs, SER1/SER3 outputs); the 14 windows of the tail library show SER1 as the
link output and SER2 as the link input. A two-unit preset loads consecutive
algorithms (43/44, 36/37) with unit B's handler 0 or `$CC05`, and alg 44 forces
tail window 5 while 36 and 43 keep the stream's own slots 79..85. Pitch Shift 2U's
unit A writes only SER3L (its detector stream for B) and unit B only SER1, so B's
SER3 stays zero and unit A's SER2 input is inert there: no pitch fixture can see
that wire, while the DDL's regeneration does exercise it.

A second-half unit of a multi-chip algorithm has no parameter records: its words
arrive through the first half's knob programs and the op byte's window bits 7..6.
A unit whose algorithm has no factory preset of its own (the Vocoder's
Mid1/Mid2/High, the second halves 37 and 44) takes its knob defaults from the value
array the multi-unit preset loads, because `$8BB9` copies all 34 bytes for every
unit of the class. The Vocoder's four units each run their own array and their own
`$A0..$A2`; its Response Time knob (op `$2B`) loads one of three streams that write
`$6E..$71` with the same four values on all four units.

The 3.3 sec DDL 2U's GPR `$16` is the program's own loop counter (written at slot
53, read at 56, cleared by `$3B3C` alone), so no config owns it, and `$17` reads 1 in
every mode the knob window reaches because Loop/Record writes 0 and then 1 in the
same send. The Loop/Replay mode of `$3B3C` re-splits a count it reads back from GPR
`$39` of the unit's running program (written at slot 54, read at 56: a live loop
position), which a knob vector cannot carry; the native Delay Mode window therefore
stops at Loop/Record.

A unit that stays halted across a whole declick window is one the OS's own unit task
takes for a unit that needs loading: it sets the record flags `$18` and the Mix op
then suppresses the very GPR write the send staged. The recorder keeps every unit
running and settles once per send pass.

## Modulation sources

What the align calls (`dp4_<name>_align`, `reverse_engineering/gen_align.py`) move. Each
source was read off the loaded program's slots and matched word for word against the
program's own frames from the rest state, over silence, full-scale noise and random knob
vectors; `tests/test_align.c` holds the calls against the stepped effect.

- An LFO is a coupled pair `x += k*y`, `y -= k*x` on GPRs: `ADD MAC, x` takes the product
  issued the slot before, `SUB MAC, y` the product of `k` and `x`. Both adds saturate at
  24 bits and the product is `c*d << 1` read as MACH (bits 47..24, floor). `y` takes the new
  `x` when the `k*x` product is issued after the `ADD` that writes `x` has landed
  ("leapfrog": the chorus, EQ-DDL with LFO, the flanger, the reverbs, the vibrato and 8 Voice
  Chorus's first six pairs) and the old one when it is issued in the `ADD`'s own slot
  ("euler": the panner, tremolo, phaser, EQ-Flanger, the rotating speaker and 8 Voice
  Chorus's last two).
- `k` is the rate word the OS stages (`$90` in the EQ-x-DDL family, `$8E` phaser, `$04`
  flanger, `$6A` reverbs, `$90..$97` 8 Voice Chorus) or a loader constant (the flanger's
  other two pairs, `$05` and `$06`). With `a = k / 2^23` the real-valued leapfrog map turns
  by `2 asin(a/2)` a frame with `x_n = A cos(psi_n)`, `y_n = -A sin(psi_n + theta/2)` and
  keeps `A` (the euler map grows by `sqrt(1 + a^2)` a frame). Truncating the product holds
  the integer pair about the centre `(0.5/a, 0.5/a)`, which fits the stepped orbit to within
  1e-3 rad of angle over 10 s from 0.3 Hz up. The orbit does not close within hours, so the
  pair has no closed form and the align calls place it on that circle instead.
- The sample-and-hold effects add a clock `phase += rate` (ADDU, 24-bit wrap) beside the
  pair. A skippable `MOV x > held` runs when the skip test passes on the flags of that add
  under the CMR the program last moved (a loader word, `$24` in all five: it passes on V,
  the carry out of the accumulator read in offset binary, which counts in closed form; the
  phaser reads the one its slot 78 wrote the frame before, which is 0 on the first frame).
  The held word feeds a one-pole smoother `smooth = a*held + b*smooth` (a multiplier
  accumulate written back to the smoothed GPR, pole 0.995). The tremolo routes `x` to the
  smoother directly when a CMP of its rate against a constant passes the skip test. The
  vibrato holds both `x` and `y` and smooths each from its new held word.
- PitchShift-DDL's two sawtooth phases are ADDU accumulators: `start + n * step` modulo
  2^24.
- The rotating speaker's pair rate is `$42`, the product of `$21` and the motor speed `$09`
  (a MAC result written back, so the first frame still runs `$42`'s rest word), and the
  speed glides one-pole toward the speed knob's word `$6C` (ASL8) with `$07` the DIFF of
  the inertia word `$B1`. The truncating glide stalls at `floor(s*)` from above, so the
  align call uses the real glide less the mean truncation loss and sums the rates it
  passes through for the pair's angle.
- Exact in an align call: the ramps, the clocks, the frame a clock last fired on and `$07`.
  Placed by the rule: every pair, the held and smoothed words and the rotor's speed and
  rate.
- Words that change under silence and are not phases: the depth smoother `$8E` of the
  tremolo, vibrato and panner and the rotating speaker's parameter smoothers, which fade in
  from rest over seconds; the reverbs' idle limit cycle of a few LSBs; the multitap, tempo
  and 3.3 sec DDL loop counter `$16` and the expanders' one changing word, which no output
  depends on; the NonLin reverbs' and the Tunable Speaker's filter limit cycles.
- Not aligned: Pitch Shifter, Fast Pitch Shift and Pitch Shift 2U move splice pointers on
  48-bit MACH/MACL accumulators with conditional updates and carry circles whose rates that
  logic rewrites, which is not modelled; Sine/Noise Gen is a signal generator whose noise
  LFSR feeds a filter; the Vocoder, Ring Modulator, Van der Pol Filter and the rest hold no
  free-running word at rest.
