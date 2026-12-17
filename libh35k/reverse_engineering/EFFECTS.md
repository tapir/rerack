# H3500 firmware map

Verified findings only, each checked in the disassembly. Host addresses are 6809
CPU addresses (ROM1 file offset = CPU address - `$8000`); page offsets are offsets
into a 16 KiB page as it sits in the window `$0000..$3FFF`; DSP addresses are
TMS32010 word addresses.

## Current status

Ported: 100 Diatonic, 101 Layered, 102 Dual, 103 Stereo and 104 Reverse Shift;
105 Swept Combs, 109 Long Digiplex and 110 Dual Digiplex on the shared DSP
programs `$1410..$1412`; 106 Swept Reverb on `$1E10..$1E12`; 107
Reverb Factory, 108 Ultra-Tap, 111 Patch Factory, 112 Stutter, 114 Dense Room,
115 Vocoder, 116 Multi-Shift, 117 Band Delay, 118 String Modeller (knobs only),
119 Phaser, 122 mod factory|one and 123 mod factory|two. Mapped below: banking, the
segment chain, where every algorithm's DSP programs are, the DSP load, the
parameter write and each ported algorithm. Open: the external clock mode.

## ROM checksums

| Chip | 16-bit byte sum | Last byte |
|---|---|---|
| ROM1 `OPSYS_2.17_ROM1.U53` | `0x8200` | `0xE8` |
| ROM2 `H3500_1.0_ROM2.U252` | `0x0C00` | `0xB7` |
| ROM3 `215031-A_5D00_ROM3-22.U253` | `0x5D00`, as labelled | `0x73` |
| ROM4 `215033-A_A500_ROM4.U251` | `0xA500`, as labelled | `0xFF` |

Every chip's sum ends in `00`. Each of ROM3's sixteen pages also sums to `xx00`;
no page of ROM1 or ROM2 does, and of ROM4 only its two empty pages. No code that
verifies these sums has been found yet.

## Banking

- A 16 KiB page appears at `$0000..$3FFF`. The OS writes the bank byte to `$8052`
  and keeps a shadow at `$600B`. `$FA20` pushes the current bank and selects B;
  `$FA3A` restores the pushed one.
- `$FF52` is the list of pages to search: `{bank, address high byte}` pairs ending
  in `$FFFF`: `E0/00`, `C0/00`, `C1/00`, `A0/03`, `E2/00`, `E3/00`, then the 64
  banks `00, 10, 20, 30, 01, 11, 21, 31, ... 0F, 1F, 2F, 3F`, each at `00`.
- `$8996` takes the next pair, writes its bank to `$8052` and `$6079` and returns
  the page address in D; `$88D6` starts the walk and stops at a page whose first
  word is `$AA55`; `$885D` walks until that word equals D on entry.
- Bank bytes `$80..$8F` open the DSP host window (below).

The order of the 64 ROM banks suggests bits 5..4 pick a socket and bits 3..0 a
page in it; the decode does not confirm that.

## Host I/O and interrupts

| Address | Use | Evidence |
|---|---|---|
| `$8052` | bank register, shadow `$600B` | `$FA20`, `$FA3A`, `$8996` |
| `$8053` | status: bits 0 and 6 must both be set before a parameter write; bit 7 is a DSP event the IRQ handler serves | `$C430`, `$85AB` |
| `$8056` | panel input; bit 2 is read by `$9123` during boot | `$9123` |
| `$8060`..`$8062` | the LCD: commands at `$8060`, data at `$8062`, busy in bit 7 of `$8061` | `$973D`, `$9750`, `$9727` |
| `$80A2`, `$80A3` | DSP load control: `$80A3 = $FF` before a load, `$80A2` pulsed `$00` / `$FF` around each word | `$C47F`, `$C506` |
| `$8300`, `$8301` | MIDI UART status (bit 0 receive full, bit 5 overrun) and data | `$85B7` |

- **IRQ** `$85A4`: calls `[$6006]` when `$8053` bit 7 is set, then drains the
  UART.
- **NMI** `$87F6`, the timekeeper tick: restarts the OS unless S is in
  `$6400..$64FF`, calls `[$6002]`, samples the wheel (`$9473`), increments
  `$61B8` and re-arms through `$80A7`.
- **FIRQ** `$8848` jumps to `$6600` in RAM, where each algorithm copies its own
  handler.
- **Boot:** after the RAM test and init (`$C289` table at `$8451`) the reset code
  reaches `$A206` (`$8549`), which reads the word at offset 8 of the NVRAM (bank
  `$A0`, through `$A71B`) and loads and enters that program's algorithm (`$8A08`,
  `$8A16`); the main loop starts at `$855B`.

## Board model

The co-simulation (`harness/README.md`) runs the firmware with these choices,
each confirmed by what the firmware then does; together they boot the OS, load
programs by MIDI and give Long Digiplex its programmed delay with no bus
contention.

| Point | Model | Confirmed by |
|---|---|---|
| ROM sockets | U250 empty, U251 = ROM4, U252 = ROM2, U253 = ROM3; bank bits 5..4 the socket, 3..0 the page | the OS boots and finds every algorithm's records |
| DSP control | `$80A2` = 0 holds the DSPs in reset; `$80A3` non-zero holds active-low `BIO` asserted. `$80A1` does not gate the DSP clock | On a saved-program boot, the OS releases `$80A3` and sends the setup before it restores `$80A1` at `$8552`. Reverb Factory's DSPs must leave the boot PROM to take those words. H3000 service sheets 4 and 10 likewise route latch Q3, not Q1, to BIO. |
| Status word, DSP port 0 | bit 15 = parity of the instruction cycle within the 104-cycle sample period; bits 3 and 2 = the OUT-5 and OUT-6 D/As want data; bit 1 = the PEL FIRQ flip-flop | parity aligns all three DSPs on one cycle; with bits 3 and 2 the shifts' D/A writers (`$0410`, `$0411`) write one word per synthesizer period; every reader of bit 1 (`$0012`, `$2811`, `$7312`, `$7412`, `$7812`) raises the interrupt and waits for it to clear, or raises it only while it is clear |
| PEL FIRQ | a DSP port-0 word with bits 15..13 = `110` (`$C000`) sets the flip-flop U80, which drives the 6809's FIRQ; the host's write to `$8055` (`$FD76`) resets it | Reverb Factory's DSP 2 interrupts on each gate crossing and its handler `$175F` reads the level DSP 2 left in mailbox 3; Vocoder's and Multi-Shift's DSP 3 wait in a host-word loop until their handlers have sent their words and reset it |
| Host global bus | `$8000`/`$8001` port 0, `$8002`/`$8004`/`$8006` the three mailboxes (the high byte latched, the low byte's write completes it); a read latches the word, which the host reads at `$8050`/`$8051` (`$C61A`) | Reverb Factory's handler sees the level's sign; Multi-Shift's load writes its splice lengths to mailboxes 1 and 3 |
| Power-up | with blank NVRAM the boot's program load (`$A206`) fails and leaves FIRQ masked (`$A20B`, unmasked only at `$A266`), so a unit powers up on a saved program | the 6809's main loop runs with FIRQ masked after a blank boot and unmasked after a boot on a saved program |
| Branch timing | every TMS32010 branch takes two cycles, taken or not (TI's data; MAME charges one when not taken) | the audio loops measure exactly 104 cycles (`$1412`'s 312, three samples) |
| Host handshake | `$8053` bit 6 / bit 0 are set by a DSP's read of port 5 / port 6 and cleared by the host's write | the OS's own parameter writes reach the DSPs |
| Delay memory | one address counter (`OUT` port 7) and one data register (port 4) shared by all DSPs. The memory runs one cycle every two ticks (ticks 2c + 1 and 2c + 2): at its start it stores a waiting write at the counter's address, then fetches the word there. A read returns that fetch on the cycle's second tick and the cycle before's on its first, then steps the counter by +1; a write only loads the data register and waits for the next cycle. So a read one tick after an address returns the word of the address before it, and a write a read follows lands one word up | the H3000 service manual pp. 6 and 37 (one memory cycle per two processor cycles; "the address register is incremented" after a read). The Digiplex family and Swept Reverb set each line's address one tick before a read and read again without one: each line's pair comes out as its two adjacent words, which their interpolation needs, and a sine through 105 or 106 is clean; with a read served at once the pairs mix two lines and it crackles. Ultra-Tap's twelve reads, each one tick after the next tap's address, return the twelve taps DSP 3 addressed. DSP3 `$0012` `$09F1..$0A0D` reads 9 then 7 words and adds `+9`/`+7` to `$0A` (subtracting 128 after 64 reads), producing a contiguous oldest-to-newest ramp only under +1; mod factory\|one's DSP 2 (`$7A11`) writes a block as write, dummy read, write ..., storing contiguous words up from the base; Stutter/shifts emit `$00` then `$01` in chronological order; Long Digiplex at 400 and 1000 ms delays a click by 17,650 and 44,052 samples |
| Shared delay read | two DSPs reading port 4 on one cycle latch the same word, and the address steps once (the service manual allows two DSPs to read one device at once) | Multi-Shift's DSP 1 and DSP 2 both read on cycles 10 and 30, each after only one of them set the address, and both keep the word as the same data word |
| MIDI | a 6850 at `$8300`/`$8301`; program change and NRPN go through the OS's parser `$F767` | programs 108 and 109 load by program change; NRPN 2 sets 109's Delay |
| Analog feedback | the A/D word = saturate(input + (converter word * code) >> 8), the converter word the channel's D/A holds at the read and the code the feedback MDAC's (`$8025`, `$8027`, OS `$A442`/`$A490`); decision 3's ideal model of U31 summing into the A/D input | only Stutter's and the shift family's pages call `$FC6C`/`$FC74` with a knob's code; every other page writes 0 at load |

In 108 and 109 DSP 3 writes every delay address and another DSP makes the data
access one to three cycles after each.

## Output rate and frequency synthesizers

- `$9A67` (service `$FC58`) sets the D/As' clock from B & 3: 0 writes `$80A4` =
  `$80A5` = 0, 1 sets `$80A5`, 2 sets `$80A4`, 3 sets both. These are the
  selector inputs the service manual describes: 0 = 44.1 kHz, 1 = both D/As on
  the right synthesizer, 2 = each D/A on its own synthesizer, 3 = an external
  clock. `$A273`, run by `$A206` on every algorithm load, selects 0.
- Mode 2 is set by Diatonic, Layered, Dual and Reverse Shift (100, 101, 102,
  104) and by Stutter (112); mode 1 by Stereo Shift (103); no other algorithm
  calls `$9A67`.
- The host writes the synthesizers' 12-bit words on its global-bus write port 0
  (`$8000`, through `$C644`, which first waits up to 50 reads for `$8053` bit 5
  to clear): `$C66E` (service `$FD52`) writes `$2000 | W`, `$C676` (`$FD54`)
  `$3000 | W`. Stereo Shift writes only through `$C676`, so sub-register 3 is the
  right synthesizer. Only the shifts' segment `$6502` and Stutter call them.
- For a pitch of c cents the page computes `W = 4096 - N`,
  `N = round(832 * 2^(-c/1200))` (`$2F92`: `LDD #4096; SUBD $70F6`); one period
  is `4096 - W` counts of CLK1, and one DSP tick is eight CLK1 counts.
- A synthesizer clock edge sets the data-needed flag of the D/A it clocks; the
  DSP's write to that D/A clears it. Mode 2: left synthesizer drives OUT-5, right
  drives OUT-6. Mode 1: the right synthesizer drives both. Mode 0: the 44.1 kHz
  sample clock drives both.

## Parameters

- **MIDI:** the OS's control-change handler (`$F7B9`, entered from the parser
  `$F767`) builds the NRPN number from CC 99 and CC 98 into `$6103` and the data
  word from CC 6 and CC 38; CC 38 applies it through `$F868`.
- **NRPN number to parameter:** `$F8ED` ignores a number not below `[$60F7]`,
  reads the page-relative word at `[$60F5] + 2 * number`, adds the page base
  `$600D` and calls that handler with the data word. Each algorithm's code
  segment sets the table and its count; the number is the parameter's place in
  that table. In the three algorithms of segment `$6902` the count is 51 and the
  tables sit at page offsets `$05A5` (105), `$0432` (109) and `$02D4` (110). 109
  follows its page's layout, not the manual's numbering: Mix 0, Delay 2,
  Feedback 3, Glide Speed 4, Glide Enable 5, Repeat 7, the four Levels 47..50.
- **Panel edits:** the parameters a page installs (`$CBE3`) sit in 48-byte slots
  at `$6B00 + 48 * index`; the walker `$CB3E` calls a slot's handler when its
  requested value differs from its applied one. A slot's handler and its NRPN
  handler lead to the same 38-byte descriptor and its conversion routine.
- **Knob windows:** the 38-byte descriptor holds the knob's window, min at
  `$13`, max at `$15` and step at `$17` (big-endian signed words); `$F223` copies
  them to `$606E`, `$606C` and `$60DC`, the edit path `$F039` clamps at `$606C`,
  and `$F2A8` (through `$BCD8`) clamps a value the page applies. A handler that
  is a bare RTS or that loads no descriptor has no window: a switch, a Level, and
  Patch Factory's Low Note, High Note and Source, whose page routine stores the
  word unchecked. `reverse_engineering/knob_table.py` reads every algorithm's
  windows out of the splits and writes `tests/h35k_windows.h`, which `make check`
  compares each test knob table against. The manual disagrees with the firmware
  for Multi-Shift's pitch delays and splices (675, not 700), Reverse Shift's
  lengths (1..1400, not 0..1400) and Band Delay's eight delays and feedback delay
  (0..14860 tenths, 1486.0 ms, not 1496.0 and 1485.0). The delay descriptors of
  the four tables in the shared `$6502` segment (`$134E` and `$144D`) read
  0..1000 ms, where the manual gives Dual Shift and Stereo Shift 0..500: 102's
  and 103's conversion clamps the applied delay at 500 ms (see Pitch-shifter
  splice delivery), and `knob_table.py` records that as the window.

## Digiplex family (105, 109, 110)

Each item was checked against the co-simulation word for word (every knob value,
random edit sequences) and the DSP programs sample for sample.

- **DSP programs:** DSP 3 (`$1412`) computes every line's delay address and glide,
  three 104-cycle copies per pass; DSP 2 (`$1411`) runs the right input and hands
  two words to DSP 1 by mailbox. Its `IN PA7` straddles the frame boundary and
  takes the new right input at tick 0. DSP 1 (`$1410`) runs the left input, the
  feedback and both D/As, one frame after the mailbox. DSP 3 must set the shared delay
  address register before DSP 2 and DSP 1 access it: three write addresses, each a
  tick before its write, then three read addresses among the bank's six reads,
  which return each line's two adjacent words (`r`, `r + 1`, then `r + 1`, `r + 2`
  for the later lines) for the glide fraction to crossfade. DSPs 1 and 2 take a host word
  once per three samples (their BANZ macro), DSP 3 once per pass, so the host's next
  word waits until every DSP in its mask has taken the last.
- **Arithmetic the spec missed:** DSP 3 adds `M49` into `M09`; `M1E..M23` are 15-bit
  remainders (`AND` with data word 1 = `0x7FFF`); only copies A and B step the
  `M24`/`M25` sweep counter; pairs 2 and 4 take `LT 25h`; DSP 1's and DSP 2's
  first-copy delay-write words use `2 * M0B * M46` (two `APAC`s for `M07`).
- **109's knobs** (page `$6902`/`$6D01`; NRPN handler -> conversion):
  - Delay `$2891` -> `$2E40` -> `$1B80`: clamp 0..1400 ms, word = `$BE6B($BE21(ms,
    44), $7FFF) + [$31F1 + line]`; sends `$044C` word, `$0440` glide rate (`$7130`),
    `$0452` 0, `$045E` word; with Glide Enable at -1 (`$7070`) `$044C`, `$0458` (the
    current pointer: a jump), `$045E`. A sent glide sets `$714A` = 100, `$7148` = 0.
  - Glide Speed `$145E`: the NRPN value is half the internal value (display x 50);
    `$703C` = min(2v & `$7FFF`, 10000); `$7130` = `$BE21(i, 3) + $BE6B(i, 9067)`. With
    `$7148` != -1 it resends all six lines (`$2E82`); it sends nothing otherwise.
  - Glide Enable `$14E2`: stores the NRPN value (0 on, 1 off) in `$7070`, sends
    nothing. The panel's slot (range -1..0, `$1553`) and a program load store -1 for
    off, and `$1B80` jumps only on -1, so off works from the panel and programs but
    not by MIDI; the recorder patches `$1B80` to jump on any nonzero word
    (`FIDELITY.md`). The display (`$157A`) shows "on" for 0. `$2E8E` forces the jump
    for a load's six-line refresh; `$2E82` resends with the knob's setting.
  - Feedback `$2AB6` -> `$23C5`: clamp -100..99, `$BE6B($BE1B(fb, 327) + $BE6B(fb,
    21953), $7FFF)` to `$0146`.
  - Repeat `$196B`: 0 -> 0, else `$FFFF`, to `$034A` twice.
  - Mix `$2497`: clamp 0..100, low byte of `$BE6B($4666, 100 - mix) + 2 * (100 -
    mix)`; `$A414`/`$A464` write it times `$E4` (RAM `$619D`/`$619F`) >> 8 to Mix A
    `$8026` / B `$8033` and its complement times `$E4` >> 8 to the outputs `$8036` /
    `$8023`: codes E3/00 at 0 %, 71/72 at 50 %, 00/E3 at 100 %.
- **110's knobs** run the same routines on their own slots: left/right Mix `$2549`/
  `$25F7` (each one MDAC pair), left/right Delay `$2942`/`$29FC` (0..700 ms, lines 0
  and 3, constants `$320B` = 1 and `$320D` = 2 instead of `$31F1`), left/right
  Feedback `$2B64`/`$2C12` to `$0146`/`$0246`, Stereo/Mono `$1767` to `$0349`. A load on
  a freshly booted unit sends a six-line refresh that a reload of the same page skips.
  The initial left/right delay positions after that reload are `$55F0/$6721`.
  The library's clean start reproduces the reload, not the fresh-load glide.
- **105's knobs** (NRPN table `$05A5`): Mix 0, M Delay 2, M Rate 3, Glide Speed 4,
  Glide Enable 5, Stereo/Mono 6, Repeat 7, M Depth 8, M Fdback 9, Image 10, then
  per line 1..6 Delay 11..16 (0..200 ms), Depth 17..22 (0..40), Rate 23..28,
  Level 29..34, Fdback 35..40, Pan 41..46 (-11..11), Levels 47..50. Each master
  sets a factor and resends its six lines:
  - Delay `$1B80` as in 109 with factor `$713A` = `$BE21(M Delay, 327)` (`$13A6`).
  - Rate `$1D9A`: `$BE6B(r * 327 + $BE6B(r, 21954), $7138)` to `$0440 + line`, with
    `$7138` the same scale of M Rate (`$124A`).
  - Depth `$1F15`: `$BE6B($BE21(d, 44), $7136)` to `$0452 + line`, `$7136` =
    `$BE21(M Depth, 327)` (`$1301`).
  - Fdback `$23C5` with factor `$713C` (the same scale of M Fdback, `$162C`) to
    `$0146..$0148` / `$0246..$0248`.
  - Level/Pan `$2095`: l = `$BE1B(level, 14)`, centre = `$BE1B(l, 11)`, offset =
    `$BE6B($BE1B(pan, l), $713E)`, `$713E` = `$BE1B(Image, 327)` (`$1745`); left =
    centre + offset, right = centre - offset, both 0 at level 0; to `$0140 + line` /
    `$0143 + line` for lines 1..3, `$0240` / `$0243` onwards for lines 4..6.
  - Rates and depths are sent only while `$7148` = -1; a glide-enabled line send
    sets it to 0, so they wait for the timer.
- **105's timer:** `$3572` installs `$2C84` on `$6097` (`$FC62`); 106 (`$36CD`) does
  the same, while 109 and 110 leave `$6097` at an `RTS`, so their words depend on
  the edit history, never on time. Every glide-enabled line send arms the OS
  one-shot (`$FCC4` -> `$BC5E`: count `$61D4` = `$7132`, pending flag `$61D6`); the
  main loop (`$BAED`) subtracts the NMI ticks counted in `$61B8`, so the one-shot
  advances once per timekeeper tick, never during an edit; the main loop runs `$BAED`
  every pass, so a count already at or below zero (`$7132` wraps negative when
  `$FCE6` * `$7140` passes 32767, or is -`$7140` at Glide Speed 0) expires on the
  pass right after the edit that armed it, and its words follow the edit's.
  Expiry leaves `$61D4` unchanged. On expiry `$2C84` decrements
  `$714A` if positive and stops; otherwise it sets `$7148` = -1 and sends all six
  rates (`$2F2A`) and depths (`$2F9E`), recomputes `$7140` = the longest line delay
  (`$2C3D`) and the glide words (`$145E`). `$7132` = `$FCE6(270 or 27000, glide) *
  $7140`.
- **105's DSP 3 sweeps** every line's delay from its first main-loop pass, about
  1,566 frames after a program change (after the delay-memory clear), so its data
  words change every frame and only the host's words are static.
- **OS math:** `$BE9E` splits a signed 16x16 product into a high word (product >>
  15) and a 15-bit low word, both negated for a negative product; `$BE1B` (`$FCEC`)
  returns the low word, `$BE6B` (`$FCF2`) the high word rounded half away from zero,
  `$BE21` (`$FCEE`) the unsigned low 16 bits, `$BD67` (`$FCE2`) a 16-bit add.

## Reverb Factory (107)

Checked against the co-simulation sample for sample and host word for host word
over the whole fixture script, and word for word over every knob value and
random edit sequences.

- **DSP programs** `$2810..$2812` (code segment `$6B01`, ROM4 page 0): DSP1 one
  104-tick loop (four line taps, four-stage decay filter); DSP2 a 312-tick loop of
  three blocks (`$0886`, `$08F3`, `$094D`) that writes the six line inputs and the
  network input, runs the six-word network, reads the A/D and runs the input
  gate; DSP3 one loop that emits eight delay addresses from its moving base
  `data[5]`, reads three network taps, runs a two-stage decay filter and drives
  both D/As. DSP2's write for line k comes one tick after `address[k]` and DSP1's
  or DSP3's read one tick after that: the read returns `address[k]`'s word from
  before, line k - 1's tail, and the write lands at `address[k] + 1`, behind the
  read's step. Line 0's write has no read behind it and lands at `address[0]`.
- **Rest state:** DSP3 enters its loop two frames before DSP2 reaches its third
  block; the first frame with DSP1 `$0891`, DSP2 `$094D`, DSP3 `$087C` comes
  1,570 frames after a program change, 1,569 after a power-up on 107 (sample
  index 11 modulo 44). By then DSP2's level `$07` is `$8000` and DSP3's base
  `$05` is -2. `bio_phase` 0..102 all reach it.
- **Host words** (21): broadcast (mask 7) `$0740..$0744` Off set, `$0745..$0749`
  On set, `$074A` gate word (0 the On set, -1 the Off set); DSP2 `$024B` Threshold,
  `$024C` Speed, `$024D` decay word; DSP3 `$044B..$0450` the six line delays in
  samples (page order 1, 4, 5, 6, 2, 3 by the table at `$1030`), `$0451` predelay
  (`44 * ms + 1`). DSP1 and DSP3 check a host word every frame, DSP2 once per
  three frames at `$0942`.
- **Gate:** DSP2's third block scales `abs(input)` by Speed; its first block
  keeps the level minus Threshold (`$07`) and, when the product of the last two
  levels (`$1F`) is not positive and status bit 1 is clear, raises PEL FIRQ and
  writes the previous level to mailbox 3. The handler `$175F` reads it: a
  level of 0 or more sends `$074A = 0` (the On set) and `$70DA = 0`; a negative
  one arms the OS one-shot timer (`$61D4`) with `$70A6 = 68 * Gate Time`. The
  timer's routine `$6097` is `$1792` (send `$074A = -1`, `$70DA = -1`) while
  Enable is 0 and an `RTS` while it is -1, as the Enable edit installs it.
  `$BAED` runs the one-shots on every main-loop pass: it subtracts the ticks
  since the last pass and runs the routine once the count would reach 0 or
  less, so a count of 0 runs out on the handler's own pass.
- **Knobs** (NRPN table page offset `$02F2`, 26 entries): Mix 0; Predelay 1
  (0..500 ms); On Decay 2 and Off Decay 3 (0..74, table `$19BC`; each recomputes
  its EQ/decay set with `$1671` and sends it through both slots, `$13BF`/`$1518`);
  Gate Time 4 (0..250, `$70A6`); the EQ 5..12 (crossover
  index 0..3, cut -6..0 dB, tables `$17C3` and `$1833`); Speed 13,
  Threshold 14 (1..100), Enable 15 (0 enabled, -1 disabled, as the page prints
  it; program 107 leaves it disabled); Delays 16..21; Levels 22..25.
- **Line delays:** the panel window is 0..5000 samples and NRPN accepts up to
  8191; program records carry any 16-bit word (211/581 CANYON 5637..10177, 739
  12513, 717 -30495), which DSP3 takes unchanged.
- **Program loads** do not leave the same MDAC codes as edits from the default
  program: after five of the factory loads the Mix and output codes differ (one
  output code reads 254, above the `$E3` full scale the default Levels give).

## Ultra-Tap (108)

Checked against the co-simulation sample for sample (10 s steady, 12 s through 12
knob edits, factory program 201).

- **DSP programs** `$0110..$0112` (identical copies on ROM2 and ROM4): three
  free-running 104-cycle loops, one per sample, no multi-sample macro. DSP 3 writes
  the delay addresses (13 taps, then 4 all-pass) and drives both D/As from DSP 1's
  mailbox words, one frame late; DSP 1 reads the 12 taps, each one tick after DSP 3 has written the next tap's
  address (the first at its address, the others one word up, behind the read
  before), and runs two 12-tap FIRs;
  DSP 2 reads the A/D (right at loop tick 12, left at 92), diffuses the input and
  writes it at the head. With `bio_phase` 90 the next frame starts at
  `$088E/$088D/$0878`. DSP2's `IN PA7` straddles the boundary and reads the new
  right sample at tick 0. Its input sum uses that sample and the prior left
  sample. DSP1's AR0 load and DSP3's T load, made before the host check at
  ticks 93..101, carry into the next frame's port-3 tap and right output word.
- **Host words** (57): DSP 1 `$011E..$0129` and `$0132..$013D` (tap gains), `$0140`
  (Fb Tap: `LAR AR0,40h` makes `OUT *,PA3` send `d1[tap + 9]`); DSP 2
  `$0212..$021D` (diffusor), `$0240..$0242`; DSP 3 `$041E..$0429` (tap delays),
  `$043C..$043F` (all-pass), `$0440` (output scale).
- **Knobs** (NRPN): Mix L/R 0, 1 (`$2426`/`$24D4`); Length 2 (1..100, `$0C09`);
  Diffusor 3 (`$1B6B` -> `$0212..$021D`); Width 4 (-100..100, `$0F75`, all tap
  gains through `$2790`); Stereo/Mono 5 (`$0E33` -> `$0240`/`$0241`); the
  Quicksets Spacing 6 (`$119D`), Weights 7 (`$155F`), Pans 8 (`$1936`); Tap Delay
  9..20 (`$1CDA`/`$275E`/`$1E30`, offsets `$293E`); Tap Level 21..32
  (`$1EDA`/`$20C7`/`$1FFC`); Pan 33..44 (-11..11); All-pass 45..48 (`$2245`/`$280C`/
  `$235D`, 0..8000); Feedback 49 (`$0CC7` -> `$0242`); Fb Tap 50 (1..12, `$0D79`);
  Levels 51..54.
- **Units:** Tap Delay and All-pass are tenths of a ms, at most `$1F40` (800.0 ms)
  each. Tap Level is tenths of a percent, -1000..1000, not the manual's 0..100 %.
  The default program's tap levels sit at record offsets `$7A..$91`.
- **Delay sum:** MIDI accepts any sum of tap delays; the panel's 1450.0 ms check
  (`$1D88`/`$28CF`, message `$291A`) is the panel's alone.
- **Length** sets its coefficient, then `$0AE0` ramps the output scale `$0440` down
  in steps of 300, one word per main-loop pass, sends the twelve taps (`$2742`)
  and ramps it back up.
- **Random:** the OS's 24-bit LFSR (`$BF59`, `$61DC..$61DE`) steps once per
  main-loop pass (`$8579`); `$BF71` draws from it for the random Quicksets, whose
  values therefore depend on how many passes ran since the load. At bound 1,
  `$BFC3` takes bit 0 of `$61DC`, the byte `$BF59` rotates into first.
- **Width:** the two tap gain banks need not start producing audio at the
  same tap. At Width 0 both sides use the same pan law.

## Swept Reverb (106)

Checked against the co-simulation sample for sample and host word for host word
(frame and value) over the whole fixture script, and word for word over every
knob value and random edit sequences.

- **DSP programs** `$1E10..$1E12`: DSP 3 writes the shared delay memory's twelve
  addresses and advances six sweep generators two per copy, sending two glide
  fractional words per copy to DSP 1; DSP 2 writes the six lines from the A/D
  sample and DSP 1's six output words and drives both D/As from DSP 1's first two
  outputs; DSP 1 reads the twelve line taps, two adjacent words a line, and runs six
  first-order filters.
  DSP 1 and DSP 3 are unrolled three copies per frame; DSP 2 is one 104-tick body.
- **Rest state:** after a program change, DSP 3's first main-loop rest frame
  (PC `$087A`, `data[5] = 0`) is 1,568 frames later, 1,447 frames after a
  `load_program` return; DSP 1 is then at `$088C`, DSP 2 at `$088F`, delay memory
  is zero. `bio_phase` 90 puts DSP 2's A/D read on the left channel.
- **Host words** (38): DSP 2 `$0240` output-word scale and `$0241` input-sample
  scale. DSP 3 `$0440..$0445` six sweep rates, `$0446..$044B` six delay-line base
  offsets, `$044C..$0451` six delay/target coefficients, `$0452..$0457` six sweep
  depths, `$0458..$045D` six glide current pointers, `$045E..$0463` six glide
  targets. DSP 1 takes no host words; DSP 3 checks at the end of the last frame
  of its three-frame loop and DSP 2 at the end of every frame; the host's next
  word reaches the registers on the frame after.
- **Knobs** (NRPN table `$60F5` = page offset `$08BC`, 51 entries): Mix 0 `$0922`
  -> `$2497`; Fdback 1 `$092D` -> `$115D`, which with Repeat on (`$7068` !=
  0) sets `$7146 = $FCEC($7034, 308) + $FCF2($7034, 30801)` and sends `$0240` and
  `$0241` = `$7FFF`, and with Repeat off does neither; m Delay 2 `$0938` ->
  `$13A6`; m Rate 3 `$0943` -> `$124A`; Glide Speed 4 `$094E` -> `$145E`; Glide En
  5 `$0959` -> `$14E2` (no word); Repeat 7 `$096F` -> `$196B`; m Depth 8 `$097D` ->
  `$1301`; Delays 1..6
  11..16 `$1A39..$1A5C` -> `$1B80` (0..225 ms); Depths 1..6 17..22 `$1DEC..$1E0F`
  -> `$1F15`; Rates 1..6 23..28 `$1C71..$1C94` -> `$1D9A`; 29..46 are `RTS` stubs;
  Levels 47..50 `$098A..$09AB` are the analog path and are not ported. The manual
  wrongly calls 29..32 the levels; NRPN 6 has a live Stereo/Mono handler
  (`$0964` -> `$1767` -> `$1833`, `$0349`) but no page shows the knob, so it is
  not ported.
- **Conversions:** delay `$1B80` = `$FCF2($FCEE(ms, 44), $713A) + $31F1[line]`,
  rate `$1D9A` = `$FCF2($FCEE(r, 327) + $FCF2(r, 21954), $7138)`, depth `$1F15` =
  `$FCF2($FCEE(d, 44), $7136)`; `$713A`/`$7136` = master * 327, `$7138` = rate
  scale. Glide Speed `$145E` stores `min(2 * NRPN & $7FFF, 10000)` in `$703C`,
  `$7130 = $FCEE(i, 3) + $FCF2(i, 9067)`, `$7134` = 100 below 100 else 0, `$7132 =
  $FCE6(i, 270 or 27000) * $7140`. Repeat (`$196B` with `$7144` = 0) on calls
  `$115D` twice; off runs two 328-step fades of `$0241` (down from `$7FFF` by 100)
  and `$0240` (up from `$7146` by 200 to `$78AF`), 1,312 words.
- **Timer:** `$36CD` installs `$2C84` on `$6097` (`$FC62`), as 105 does; every
  glide-enabled line send arms the one-shot. On expiry it sets `$7148` = -1,
  sends all six rates (`$2F2A`) and depths (`$2F9E`), then recomputes `$7140` and
  the glide words (`$145E`).
- **DSP 3 sweeps** run from its first main-loop pass and move the current
  pointers every frame, so only the host's last words are static.

## Patch Factory (111)

Checked by the recorder fixture. The live comparison replays each DSP3 input
window to check the splice word and persistent decimator history independently
of how often the library runs its searches.

- **Decimator history:** `$09C9` carries its two prior inputs and outputs into
  the next analysis. The correlation subroutine `$0AF6` reuses the older output
  word for its window index, leaving it at the next 32-word boundary at or past
  the half-table length (at least 64) after any nonquiet scan.
- **DSP programs** `$6F10`, `$6F11` and `$6F12`, an overlay on `$0012`'s
  `$0800..$0870` (code segment `$6F01`, ROM2 page `0x34000`). The BIO pulse is
  on cycles 90..93.
- **DSP1** keeps the modules' outputs in data words 0..15: 0 the A/D word (left
  only, cycle 61), 1/2 Sum 1/2, 3/4 Delay 1/2, 5/6 Scale 1/2, 7/8 Lowpass 1/2,
  9/10 Bandpass 1/2, 11/12 Highpass 1/2, 13 noise, 14 the pitch shift, 15 zero.
  Every module input, `$48..$54`, is the address of its source, so a patch
  knob sends the source number; source 16 is the word `$7FFF`. Filters are
  state-variable (Cutoff `$40`/`$41`, Q `$42`/`$43`); Scale multiplies by
  `$46`/`$47`. The delay pointer `$32` steps -1 a frame: Delay 1 is written at
  it (cycle 69) and read `$44` on (76); Delay 2 is written one word past that
  tap (78) and read `$45` past it (84). The D/A words (cycles 7 and 13) are the
  L/R Output sources of the frame before; the Shift In word goes to mailbox 3
  on cycle 11.
- **DSP2** writes the Shift In word at its pointer `$10` (cycle 59, the pointer
  to mailbox 2 on 55) and reads two tap pairs at `$12` and `$12 + $35` behind
  it. The phase `$13` steps by twice Coarse `$40`, its high half moves `$12`,
  and its top bits index the window table at program `$0946` (256 steps of
  four words, a linear crossfade). The crossfaded output goes to DSP1 through
  mailbox 3 (cycle 51), then the noise word `$28` (cycle 53; `$29 += $28`,
  then `$28 += $29`). `$27 += $42` each frame, and BV `$08A0` starts the
  splice pass on the overflow flag, which is sticky: any overflow since the last
  BV starts it, the ramp's ADDH or a tap crossfade's or `ADDH $12`'s, also one
  in the previous splice pass. Loud input through a pitch-up can splice early
  this way. The pass reads one tap pair through a history window,
  takes host words (address cycle 64, data 72; DSP2 reads them only in this
  pass) and the splice length from mailbox 1 (cycle 74). When `$12 - $41`
  (P Delay) is at least the splice, `$12` drops by it; when it is not positive,
  `$12` grows by it; either restarts the crossfade. Otherwise the pass repeats.
- **DSP3** (`h35k_deglitch_core`): each pass syncs, sets the PEL FIRQ
  (`$08E2`, OUT PA0 `$C000`), takes host words (mask `$0400`) while the
  flip-flop is set, sends its splice `$1E` on PA1 (`$0B4C`), reads DSP2's
  pointer from mailbox 2 (`$090B`) and collects the input from delay memory at
  the pointer plus `$20`, 64 words a call to `$09DC` (four blocks of 16 reads,
  one block per sync), filtered by `$28..$2C` and decimated by the multiplier
  `$23` (1 to 16: `$0920`, `$0935`, `$094F`, `$096D`, `$0993`) into program RAM
  `$0D68` (`$0D48` with the filter's warm-up) until `2 * $21` words are in.
  Then it scales the table to its range (`$0A21`, `$0A48`, `$0A65`), ending the
  pass when the half range is at most `$2D`; correlates it in 32-word windows
  at lags 0..15 and from `$22` up into `$0C08` (`$0A80`, `$0AF6`); takes the
  first peak past the first fall at or above `$26` times the row's first
  maximum (`$0880`, ending the pass when none); refines the period to a
  fraction from the sign changes a period apart (`$0A93`); and sets the splice
  to the multiplier times the period (`$0B34`). A pass takes from under a
  hundred frames, when it ends early, to some 1,100.
- **Start:** DSP1 and DSP2 reach their loop (`$083F`) 17,376 frames after a
  power-up on 111; DSP3 leaves its start-up loop `$0830` 9,450 frames and 84
  cycles later, its splice 5,120, and its first pass raises the first FIRQ. The
  load's last host word, Q Factor 2's at `$0143`, stays in the host registers.
- **Host words** `$0140..$0154` (DSP1) and `$0240..$0242` (DSP2: Coarse, P
  Delay plus the shortest lag `$70EE`, the crossfade step `$70F0`). DSP3's
  `$0420..$042D` come only from the FIRQ hook `$05F5`, which the body `$05C6`
  installs while `$7106` is clear: `$0428..$042C` (the High Note's filter row), `$0426` (Source *
  327), `$0421..$0424` (half the table by Low Note, the shortest lag, the
  multiplier, 3000), `$0420` and `$042D` (100), each after a 10-tick wait, then
  `$7106 = -1`; with it set the body resets the FIRQ at once. `$23B9` (P Delay,
  Low and High Note) and Source clear `$7106`. Low and High Note also write the
  shortest-lag product `$713E` to DSP mailbox 1 (`$22A8`, `$FD3C`).
- **Knobs** (NRPN table page offset `$0401`, 32 entries): Cutoff 1/2, Q Factor
  1/2, Delay 1/2, Scale 1/2, Coarse/Fine, P Delay, Left/Right Mix (the MDACs),
  Levels 12..15, Low Note, High Note, Source, then the 13 patch destinations.
  The Delay windows reach 32,000, so `$F125` takes their NRPN data at twice
  scale, `& $7FFF`: negative data reach the words from 16,384 up. A Q Factor
  of 1.000 also sends its filter input 15, 16, 15 and then its source. Low
  Note, High Note and Source have no window.

## Pitch-shifter splice delivery (100–103)

- **Knob tables:** the shared segment `$6502` holds four NRPN tables, and each
  algorithm's own entry segment installs its own: 100's is page offset `$0911`,
  101's and 102's `$04D8` (they share it), 103's `$063C` and 104's `$07BB`
  (count 40 each; read `$60F5` after a program change to each). 102 and 103
  share 101's delay descriptor `$144D` (0..1000 ms) but their conversion routine
  `$1516` clamps the applied delay to 0..500 ms while `$714C` and `$7154` are
  both set, as `$6601` and `$6701` leave them; `$6501` leaves `$714C` 0 and
  `$6401` leaves `$7154` 0, so 101's and 100's run to 1000 ms. The manual's
  0..500 for 102 and 103 is the usable range, not a smaller knob window.
- DSP3 commits the refined splice to `$1E` (`$0B44`) and publishes it after a
  sync on PA1 (`$0B4C`) or PA3 (`$0B54`). Dual Shift publishes at the start of
  each pass, before it gathers the other input. It keeps one result word:
  both a window below the signal floor (`$0867`) and a window with no
  qualifying correlation peak (`$086F`) leave `$1E` unchanged, so both sides
  can jump by the last valid lag, even if it came from the other input.
  Layered Shift sends the same search result to both sides. In Diatonic and
  Stereo Shift, the loaded DSP2 mailbox reads use PA1, like DSP1.
- The shifters read the mailbox in their steady-prefix checks (DSP1
  `$08FE`/`$09C1`, DSP2 `$0900`/`$09C5`), not while fading. A tap outside the
  window jumps by the signed length (DSP1 `$09DB..$09DF`, DSP2 `$09FC..$0A00`).
  The next frame crossfades between taps spaced by that signed length.
- `tests/h35k_shift_live.c` follows two notes through both shifters in each
  stock program (with pitch edits on Layered Shift). Dual Shift also checks
  the first D/A write after the taps are read, using the Q15 blend of the
  actual tap words during stale and recovered crossfades. At `bio_phase=90`,
  over 2,800 frames can pass between fresh results on the same mailbox even
  without an explicit rejection segment. A finished result can wait about 14 frames
  for its first mailbox write; a shifter can read it that frame or more than
  150 frames later. A read does not itself trigger the jump. These are
  co-simulation measurements, not hardware bounds.
- Diatonic loads DSP3 overlay `$0312`. A pass can publish the splice on PA1
  (`$0867`) and then search again with a different lower lag bound. That
  search publishes the period on PA3 (`$0875`) only if both peak selection
  and refinement succeed. The host routine `$1EB7` reads PA3 first (`$70E2`),
  then PA1 (`$70E4`), and calculates the note period in tenths of a sample at
  `$70E6`. The live trace sees both synthesizers retune from a new splice
  paired with the previous period, and checks that each finishes its
  in-flight interval before using the new divide word.

## Stutter (112)

Checked against the co-simulation over 1,500,000 frames with 979 random edits:
DSP1's and DSP2's data words every frame, DSP3's at every pass, every D/A
conversion's time and word, both synthesizer words, the host's ordered words,
mailbox writes and FIRQ resets, and its LFSR; and by the fixture.

- **DSP programs** `$7010` (DSP1, right), `$7011` (DSP2, left) and `$7012`, an
  overlay on `$0012`'s main loop (code segment `$7001`, ROM2 page `0x30000`).
  D/A rate mode 2: synthesizer 0 clocks the left D/A, 1 the right. DSP2 writes
  the left A/D word into delay memory; each DSP reads it back as a pitch
  shifter whose read distance moves one word per conversion of its D/A, with
  a crossfaded splice. The D/A data-needed flags are polled three times a
  frame. A stutter pair (`$0148`/`$0149` DSP1, `$0248`/`$0249` DSP2: length in
  samples, count) repeats a stretch.
- **DSP3** `$7012` differs from `$6F12` only in its loop (`$082E`): no data
  clear; `$1B ^= $7FFF` alternates the sides: nonzero sends on PA1 (`$0B46`)
  and collects from the pointer plus `$25` (`$0910`), zero sends on PA3
  (`$0B4E`) from the pointer plus `$20` (`$0900`). Its poll-to-send sync costs
  16 cycles.
- **Start:** 17,372 frames after a power-up on 112 the DSPs sit at `$083A`,
  `$083B`, `$0827`, synthesizer words 3261 and 3267; DSP3 first reaches
  `$082E` at frame 26,822, cycle 61.
- **Host words:** `$0141`/`$0241` (the delay targets `$7094`/`$7090`), `$0342`
  (splice step `$708E`) and `$034A` (`$7024`, the catch-up rate the load
  converts; no page shows it). DSP3's `$0420..$042D` come only from the FIRQ
  hook `$06F2`, which the FIRQ body `$6600` installs at `$6013` while `$7174`
  is clear; the hook sends 13 words, sets `$7174 = -1` and resets the
  flip-flop (`$FD76`), behind its words. With `$7174` set the body resets it
  at once. `$16AC` (the Delays, Low and High Note) and Source clear `$7174`;
  Low and High Note also write the splice `$71B2` to DSP mailbox 1 (`$22A8`).
- **`$16AC`:** `$7190 = [$1D02 + 2 Low]`, `$7192 = ($7190 >> 1) - 2`, `$7194`
  = 16, 8, 4, 2, 1 for High Note 0..3 and above, the filter row
  `$7184..$718C = [$1D7A + 10 High]` for High Note 0..3, the span
  `$71B0`/`$71AE = [$1A62 + ((46 - Low) & ~3) + 48 High]` and the next word,
  then per side `$719A`/`$719C`: from the delay `d = Delay * 44`, `$7160 +
  d - $71AE` when `d` is negative or not below the span, else `$7160 - $71B0`.
  Then `$7160 = $7192 * $7194 / 2`, `$71B2 = $7160`, the targets `$7090`,
  `$7094 = $7160 +` each delay, `$708E = 32767 / $7160 + 5`; it sends
  `$0342`, `$0141`, `$0241`.
- **Pitch:** `$0CCF`/`$0E63` add the knob, `$7028`/`$7038` and an offset in 16
  bits, clamp to -2400..1200 cents and write the divide word through `$187E`
  (tables `$18FC` and `$1996`).
- **Host schedule:** a main-loop pass (`$855B`) runs the timers (`$BAED`), the
  slots `$600F`, `$6011`, `$6013`, `$6015`, then steps the LFSR (`$BF59`). The
  instant host runs passes until two are quiet, a pass being active when it
  wrote a host word or an MDAC; one run serves the tick and the FIRQ together.
  An NRPN edit costs 22 passes before its handler runs, then two or three.
- **Sequencer:** timer 3 (`$608F` -> `$3B40`) fires the next two actions of
  Program's list (`$3ACC`, `$3AF4`, `$3B1C`, `$3B28`, -1 restarts it) every
  `$7158 = (100 - Speed) * 50` ticks while Auto `$70CE` is 0. Speed 100 arms
  it with 0, which fires on every pass, so the host is never quiet.
- **Actions** (`$2F84`, 35, each left, right or both): stutter 1 and 2 (the
  knobs' length and count), random stutter (`$2511`: count up to `$7156`,
  length 1000 plus up to 60000 / count, 16-bit), sweeps up and down 1 and 2
  (`$2378`, `$23B0`, `$23F9`, `$2431`: a step a tick on timers 5 and 4,
  accumulators `$70B0`/`$70BA` by the rate, the offset the accumulator times
  the max; overflow stops the sweep at zero), the two crossed sweeps, random
  pitch 1 and 2 (`$247A`/`$249E`: twice a draw up to the bound, less it) and
  zero sweep 1 and 2. Random Pitch 2's knob writes `$7150`, Random Pitch 1's
  bound, so `$7152` keeps its load value.
- **Knobs** (NRPN table page offset `$0462`, 44 entries): Trigger 1..4, Auto,
  Speed, Program, Left/Right Mix, Levels 9..12, Length 1/2, Count 1/2, Trigger
  1a..4b, Left Pitch, Left Delay, Right Pitch, Right Delay, Left/Right
  Feedback, up1 rate, up1 max, dn1 rate, dn1 min, up2 rate, up2 max, dn2
  rate, dn2 min, rpitch1/2, Low Note, High Note, Source. Any data fires a
  trigger. The panel side effects follow every MIDI edit: a trigger edit shows
  the Auto page and selects its soft key, so Trigger 1 also toggles Auto
  (`$3974`: `$70CE = ~$70CE`, then `$3A6F` restarts the sequencer at 0);
  Speed and Program edits select the trigger page's keys 3 and 4 and fire
  those triggers. Low Note, High Note and Source keep the raw NRPN word; their
  wheel windows are 0..46, 0..4 and 5..95. The Feedback codes are
  `(2v + v * $4666) * 255 / 256` (`$0FB8`/`$1063`); the right one feeds the
  right A/D input, which no DSP reads.

## Dense Room (114)

Checked against the co-simulation sample for sample, data word for data word
every frame and host word for host word over the whole fixture script, and word
for word over every knob value and random edit sequences.

- **DSP programs** `$7210..$7212` (code segment `$7201`, ROM2 page 0): three
  one-frame loops. DSP3 emits ten delay addresses from its moving base `$05`
  (cumulative lengths `$4B..$54`, `$51` the predelay), runs a two-stage filter
  with `$55..$57` and hands `$1D` to DSP1 and DSP2 on PA2; DSP2 writes the six line
  heads and runs the six-word network with `$40/$41`; DSP1 reads the taps, runs the
  early and line filters with `$40..$51`, reads the A/D and drives both D/As.
  The first main-loop frame is 8,195 frames after a program change; only
  `bio_phase` 90 and 91 reach it. In DSP1 the right sum (`$085F..$088A`)
  adds the predelay after the six taps; the left sum (`$088B..$08A1`)
  adds it after the diffuser and before the taps. OVM is set for both sums.
- **Host words:** each DSP checks a word every frame and takes it in the same
  frame. DSP1+2 `$0340/$0341` (decay and high cut), DSP2 `$024D`, DSP1
  `$0142..$0151` (early pans and the six line gain pairs), DSP3 `$044B..$0457`
  (six delays, predelay `44 * ms + 1`, three all-pass delays and gains).
- **Knobs** (NRPN table page offset `$03B5`, 37 entries): Predelay 0, Rev Time 1
  (0..69, the shared decay table), High Cut 2, Size 3 (1..1000, `$C0EF`, scales all
  nine lengths), Position 4 (0..23), Pan 5 (0..20), Early Mix 6, Diffusion 7, Mix 8,
  Levels 9..12, Delays 13..18 (0..5000), All-pass delays 19..21 and gains 22..24
  (-1000..1000), line Pans 25..30 and Levels 31..36. The curves are the OS's
  `$C0CD` (`$BE1B(v, 327) + $BE6B(v, 21954)`); a line's gain pair is
  `g = $BE6B($7042, curve(level))`, left `$BE6B(g, curve(5 * pan))`, right `g - left`.
- **Diffusion:** program records hold 100.0 % as 1000 (the default program and
  four factory programs); the page clamps it to 0..100 before use.

## Vocoder (115)

Checked against the co-simulation sample for sample, data word for data word
every frame (DSP1's and DSP2's, and DSP3's host words) and host word for host
word over the whole fixture script.

- **DSP programs** `$7310..$7312` (code segment `$7301`, ROM2 page `0x3C000`).
  DSP2 runs a three-frame loop: it reads Right In (analysis) and Left In
  (synthesis), filters each through its sections, stores one analysis word
  (`$0C`) at its write pointer `$13` every third frame, and drives both D/As from
  the pseudo-stereo line, 1,024 words of program RAM at `$09CC` (Width `$44`,
  Depth `$45`). Formant Shift (`$43`) steps a phase accumulator `$30` whose
  carry `$2F` DSP2 counts down, holding `$13` and the interpolated `$0C`. On
  its first frame it swaps words with DSP1 on PA1 (`$79` = `$0D`; `$2C`,
  `$43..$45` = DSP1's `$7F`, `$44..$46`) and leaves `$13` there for DSP3.
- **DSP3** loops: raise the PEL FIRQ (`$08C5`) and take its host words (mask
  `$04`) until the host resets it; read DSP2's pointer on PA1; read 35 blocks of
  15 delay words, one block a frame from the pointer minus `$230` (16 further
  each block), into program RAM `$0DD7`, and zero `$0FD7..$0FEB`. Then analyse
  (`$093D..$0B0B`): the peak and `$7FFF / peak`; the Hamming window, whose rising
  half is the 256 words at `$0C90`; 20 lags of 32-word block products into
  `$0D97`, shifted right until lag 0 fits 15 bits; Schur's recursion, each
  coefficient capped at `$7A` (Max Resonance), stopping when the error falls to
  `$7B` (Min Error), into `$0E97`; the gain, the error's square root (`$0B44`,
  constants `$0D90..$0D96`) times four times lag 0's over the scale. A peak
  under `$78` (Gate) sends a zero gain and the coefficient words as the
  workspace holds them, which the samples overlap. The send puts pairs 1..20
  (index on PA2, word on PA3, the 20th always 0 after a full pass) one a frame,
  then the gain as pair 0.
- **Timing:** a block's first two reads come at cycle 99 and the rest on the
  next frame's cycles 2..26, sharing the address register with DSP2's address
  (cycle 15) and write (17). The analysis takes about 87,500 cycles, depending
  on the data; with S its start frame and N its cycles, the pairs arrive on frames
  C + 3 .. C + 22, C = (104 S + 34 + N) / 104, the gain on C + 23, and the
  interrupt on C + 26. DSP1 reads PA3 on cycle 2 of frames 0 and 3 of its
  six-frame loop and PA2 on cycle 103 of frames 2 and 5, before DSP3's write on
  that cycle.
- **DSP1** runs the lattice on DSP2's word and glides its words toward DSP3's:
  the gain (`$00` -> `$16`) at Envelope Speed (`$42`/`$43`) and the coefficients
  (`$01..$13` -> `$17..$29`) at Formant Speed (`$40`/`$41`), half on each third
  frame; it checks the host on frames 2 and 5.
- **Start:** the first main-loop frame comes 1,567 frames after a power-up on
  115 (`$08BF`, `$08AD`, `$0B0D`), and DSP3 raises its first interrupt 3 frames
  later. The line and the workspace live past the program images and start
  empty.
- **Knobs** (NRPN table page offset `$02BE`, 13 entries): Formant Speed 0 and
  Envelope Speed 1 (`$0140`/`$0142` = `$C0EF(v)` and their complements), Formant
  Shift 2 (`$0144` = `$C0EF(v >> 1)`), Depth 3 (`$0146` = `$C0CD(v)`), Width 4
  (`$0145` = `$C155(v)`, tenths of a millisecond to samples), Mix 5 (the Mix
  MDACs), Levels 6..9, Max Resonance 10 and Min Error 11 (`$7034`/`$703E` =
  `$C0EF(v)`), Gate 12 (`$7020` = `$C0CD(v >> 2)`). The last three only store
  their words and set `$7086`; the interrupt handler `$0D17` then installs the
  hook `$0D46`, which sends `$0144`, `$0478`, `$047A`, `$047B`, clears `$7086`
  and resets the interrupt. With `$7086` clear the handler resets it at once.
  A load runs the handlers of 0, 1, 2, 12, 10, 11, 3 and 4.

## Multi-Shift (116)

Checked against the co-simulation sample for sample, data word for data word
every frame (DSP1's and DSP2's) and host word for host word over the whole
fixture script. The live test also captures the unmodified DSP3's raw decimated
window before normalization and compares its splice to the native result. It
checks result publication, mailbox reads and splice jumps separately.

- **DSP programs** `$7410..$7412` (code segment `$7401`, ROM2 page `0x04000`).
  DSP1 (left) and DSP2 (right) are each one pitch shifter in a 104-cycle loop
  with two paths that touch the bus on the same cycles. The steady path reads one
  interpolated tap at distance `$1C`.`$1B`, which moves by the rate `$50`/`$51`
  every frame, and takes the splice length `$10` from mailbox 1 (DSP1, cycle 17)
  or 3 (DSP2, cycle 37); leaving the window `$52..$54` (`$53..$55`) jumps the
  distance by it and enters the crossfade path, which fades from the old
  position (`$13`, `$11` away) to the new one along `$23 += $56` (`$57`) until
  the ADDH overflows. DSP1 owns the write pointer `$1D`; DSP2 writes at
  `$1D + $8000`. Each side also reads a fixed tap `$58`/`$59` behind its write,
  and both DSPs read each fixed tap on one bus cycle (10 and 30). The two
  feedback words, data addresses `$5A..$5D` (1..4: left pitch, left delay,
  right pitch, right delay) times `$5E..$61`, are each accumulated twice. The
  mix words `$62..$69` sum the four signals per side. Both store the staged
  host word at its low byte every frame whatever its DSP bits. Mailbox 2 carries
  DSP2's distance (cycle 5), DSP1's (cycle 25) and DSP1's write pointer (cycle 97).
- **DSP3** waits between port accesses on `$0963`, which returns on cycle 92 of
  the second frame after the call, or of the third when the call comes after
  cycle 93; its run time between calls decides where its accesses land. Its
  loop: read the write pointer (`$0A67`, cycle 98) and every 2,048 words of it
  raise the PEL FIRQ (`$0921`) and take host words (mask `$04`) every frame
  until the host resets it; read the pointer and both distances (`$099D`,
  cycles 98, 6, 26); per side, while its deglitch word `$4A`/`$4B` is set and
  the time to the splice (`$09C5`: the distance to the window edge over the
  rate, as `$62:$63`, which each pointer step takes 2 off) is at most 4,096,
  wait until the pointer has passed the stretch the splice will cross (giving
  up when that time runs out first), then collect it, one
  block a frame: the address on cycle 2 and 16 reads on cycles 4..34, which
  share DSP1's and DSP2's address register, averaged four at a time into
  program RAM `$0D80`. Then (`$0B6F..$0B4B`) centre and scale the samples,
  correlate them in 32-word blocks against themselves at every fourth lag from
  `$46`/`$47` (half the splice) to the splice `$48`/`$49` into `$0C90`, and send
  the lag with the largest correlation (none below zero: the splice) on
  mailbox 1 or 3 at the next sync, cycle 2. The search takes some 300 frames.
- **Start:** the first main-loop frame comes 1,567 frames after a power-up on
  116 (DSP1 `$089C`, DSP2 `$089B`), with DSP3 waiting for its first pointer
  read on the next frame; its first interrupt comes 5 frames later. Its
  workspaces start zero.
- **Host words** `$0350..$0369`, both DSPs; DSP3's `$0440..$044B` come only from
  the interrupt hook `$2E36`, which the handler `$2E07` installs while an edit
  has left `$716C` set: `$0440..$0445` (rates, windows), then per side, while
  its splice is 1,920 samples or less, the shortest lag `$70BE`/`$70C0`, the
  splice and the deglitch word (left: `$044A` before `$0448`, right `$0449`
  before `$044B`) and, with deglitch off, the splice on the side's mailbox;
  past 1,920 the deglitch word 0 and the mailbox. With `$716C` clear the handler
  resets the interrupt at once.
- **Knobs** (NRPN table page offset `$05AB`, 37 entries): L Pitch 0, L Pitch
  Delay 1, L Delay 2, R Pitch 3, R Pitch Delay 4, R Delay 5, Mix 6 (the Mix
  MDACs), Feedback 7, Image 8, Levels 9..12, Pitch and Delay Levels 13..16, Pans
  17..20, L and R Feedback 1/2 and their sources 21..28, then per side
  Direction, Xfade, Deglitch and Splice 29..36. Pitch is `$2C40`, a semitone
  table times a fine fraction; times are `$C133` (milliseconds to samples).
  Deglitch (`$1260`/`$1358`) and Splice set `$716C`; Splice also sets the
  shortest lag, half the splice (at most 1,920) less 3.
- **Timers:** a pitch delay edit under Forward, `|pitch| <= 200` and Slow Xfade
  sends the splice step and arms a 5000-tick one-shot (`$233E`/`$2493`) that
  sends `$7030`/`$7032` again when it runs out; a pitch edit sends its step at
  once only when it grows or its timer is idle. The load arms both, and the first
  main-loop frame finds them at 4,964.
- **Load state:** a load on top of earlier edits keeps page words its handlers
  do not rerun (Xfade's and Direction's results, the last step sent) and arms
  the timers only when the old pitch allows, so the library starts from a
  power-up on 116.
- **Factory programs:** 61 hold Image at 200, which the page clamps to 100.

## Band Delay (117)

Checked against the co-simulation sample for sample, data word for data word
every frame and host word for host word over the whole fixture script, and word
for word over every knob value and random edit sequences.

- **DSP programs** `$7510..$7512` (code segment `$7501`, ROM2 page `0x08000`):
  one-frame loops. DSP2 runs filters 1..4 and DSP3 filters 5..8, each a
  state-variable bandpass on its own delay tap, and each sends its two pan sums
  to DSP1 on PA1; DSP1 moves the delay base `$5A`, sums the four buses into the
  D/A words (`6 * (DSP3 + DSP2)` per side), reads the A/D and writes the feedback
  word, `$5B` plus `$59 * $32` from the tap at `$5A + $31`. `$33` scales feedback
  from the outputs and stays 0. The first main-loop frame is 1,568 frames after a
  program change, PCs `$082F/$0831/$0831`, at `bio_phase` 89 or 90. At the
  recorder's frame split, the Q multiply for filters 1 and 5 runs before the
  boundary (`$0831`), and its addition after it (`$0832`). Their first step
  after an atomic edit still uses the previous frame's Q product.
- **Silence after input.** The fixed-point filters can settle at a nonzero DC
  value. A swept tone at the defaults left 133 and 10 Q15 counts for the rest
  of a 61-second run in both the ROM co-simulation and the library. This is
  digital output, not a measurement at the analog jacks.
- **Host words** carry no DSP bits; every program stores a word at its low byte
  and takes one per frame. Filter n's five words start at `1 + 6 * (n - 1)`:
  frequency, Q, left gain, right gain, delay offset; then `$31` feedback delay
  and `$32` feedback.
- **Knobs** (NRPN table page offset `$04B0`, 60 entries): Delay 0, Frequency 1,
  Q Factor 2, Mix 3 (the Mix MDACs), Levels 4..7, Global Pan 8, F1..F8 Frequency,
  Q, Delay, Out, Pan and Note from 9 in steps of 6, Note Mode 57 (MIDI notes only;
  sends nothing), Feedback Delay 58, Feedback 59. `$F125` doubles the NRPN word
  of a window above 8191 (Delay, Q Factor, band Frequency and Delay, Feedback
  Delay) and quadruples it when the window is also negative (Frequency,
  Feedback). A filter's frequency word is the `$BFF3` interpolation of the
  102-word table at `$171A` at `Fn Frequency + 100 * Fn Note + Frequency`,
  each sum clamped to 0..12800; delays go through `$34CB`
  (`$BE6B(v, 13439) + 4v + 1`) after scaling by `$C111(Delay)`.
- **Factory programs:** 488 and 697 hold values outside their windows, which the
  page clamps; 692 sweeps its eight filter frequencies, about 3,300 host words a
  second, from outside the page, which installs no timer.

## String Modeller (118)

Checked against the co-simulation sample for sample, data word for data word
every frame and host word for host word over the whole fixture script, and word
for word over every knob value and random edit sequences.

- **DSP programs** `$7610..$7612` (code segment `$7601`, ROM2 page `0x0C000`):
  six-block loops, one block per frame. DSP1 reads the A/D, runs the string delay
  line and drives both D/As; DSP2 and DSP3 each run three four-tap filters per
  block, the six strings' loops, and return their sums to DSP1. Each block counts
  one voice's gate word down by its decay word while it is positive. All three
  check the host port before blocks 1 and 4, so a word waits 3, 2 or 1 frames.
  The first main-loop frame is 1,567 frames after a program change, with DSP1 at
  `$0836`, DSP2 at `$0831` and DSP3 at `$0830`, at `bio_phase` 89 or 90.
- **Host words** carry no DSP bits. The load sends 163. `$01` noise Q, `$02`
  noise frequency, `$03..$05` high, band and low amounts, `$07` In Amt,
  `$09..$0D` chorus; voice v's nine words from `$0E + 9v`: gate, length, five
  line words, a fixed line base and the gate's decay. `$00`, `$06` and `$08` are
  never sent, `$0C` is always 100.
- **Knobs** (NRPN table page offset `$04D7`, 45 entries): Pitch 0, Decay 1,
  Release 2, Sustain 3, Gate 4, Gate Mode 5, Hold 6, Offset 7, Freq 8, Q 9,
  Bright 10, High/Band/Low/In Amt 11..14, Chorus 15, Speed 16, Depth 17 (18 is not
  used), Mix 19 (the Mix MDACs), K Decay/Gate/Level/Bright 20..23, V
  Decay/Gate/Level/Bright 24..27, K Release 28 (the panel's "decay velocity" and
  "Release key scl"; the manual numbers K Release 24 and V 25..28), Note 1..6
  29..34, Start 1..6 35..40, Levels 41..44. `$F125` stores four times the NRPN word for Pitch and
  Offset and twice for Freq. The K and V knobs and Offset send nothing; they
  change what later Pitch, Note and Start edits send (Offset is added to Pitch at
  `$70EE`). The page's `$21B7` is the OS's `$C111` curve.
- **MIDI notes** pluck and retune a voice through the same routine, `$2479`, as a
  Note or Start edit, and a note-off sends the voice's release words. They are
  not ported; without them Open mode sounds from the input, Keyed is silent.
- **Factory programs:** 376 sends words of its own after loading; the page
  installs no timer.

## Phaser (119)

Checked against the co-simulation sample for sample, data word for data word
every frame and host word for host word over the whole fixture script, and word
for word over every knob value and random edit sequences.

- **DSP programs** `$7710..$7712` (code segment `$7701`, ROM2 page `0x38000`):
  one-frame loops. DSP3 follows the left input with the envelope follower, runs
  the ramp or the ADSR and turns the sweep position into three coefficients
  (`$78..$7A`, base `$6E..$70` plus span `$71..$73` times the position), sent to
  DSP1 and DSP2 on PA1; DSP1 and DSP2 each run six second-order all-pass sections,
  DSP2's output feeding back into DSP1's input; DSP2 drives both D/As.
- **Start:** the first main-loop frame comes 6 frames after the DSP boot, all
  PCs `$084D`, only at `bio_phase` 90, before any of the load's 38 host words
  arrives. Until a DSP's first host store its ARP is 0, so the first word lands
  in data word 0.
- **Host words** carry no DSP bits (mask 0): the index is the data address, and
  every DSP stores the word at it the frame after the host writes it. Mix `$1E`,
  Feedback `$1F` and its complement `$5B` (`$7FFF - |$BE6B($1F, $6000)|`), Sweep
  Rate `$28`, Env Decay `$2B`, ADSR `$2E/$2F/$30/$31`, thresholds `$32/$33`, Mode
  `$23`, the sweep group `$6E..$73` + `$7E` (`$0CE1`: the three 257-word tables at
  `$1776/$197E/$1B86` interpolated by `$BFF3` at `$C0EF(bottom)` and
  `$C0EF(top)`), Env Channel `$2D`, Env Exp `$2C`.
- **Knobs** (NRPN table page offset `$046A`, 21 entries): Mix 0, Feedback 1,
  Sweep Rate 2, Env Decay 3, ADSR Rate 4, Mode 5, Bottom 6, Top 7, Attack 8,
  Decay 9, Sustain 10, Release 11, thresholds 12/13, a trigger 14 no page shows,
  Env Channel 15, Env Exp 16, Levels 17..20. Rates use `$C111`
  (`$BE1B(v, 3) + $BE6B(v, 9067)`). Sweep Rate and the three ADSR rates are
  0..10000 and NRPN sets only even values (`$F125` doubles the NRPN word above
  8191); the panel's keypad sets any. Page 1's knobs end with its refresh, which
  resends the sweep group; Mode sends it twice. Env Channel and Env Exp toggle:
  their NRPN sends `x` then `1 - x`.
- **Mix** is digital (`$1E`); the 6809 writes no MDAC during edits, and the
  output codes stay at the load's.

## mod factory|one (122)

Checked against the co-simulation sample for sample over the whole fixture
script, each DSP data word for data word over 300,000 frames of random edits,
and word for word over every knob value.

- **BIO phase 101.** At 90 DSP1's two A/D reads (`IN 02` and `IN 03`) both
  fall in the left channel's half of the sample period, so the Right In source
  would copy the left input; at 101 `IN 03` reads the right channel, `IN 02` the
  left, and every port access of the three programs lies inside one frame.
- **DSP programs** `$7A10..$7A12` (code segment `$7A01`, ROM3 page 0): one
  416-cycle loop of four frames each, all three starting it on a frame whose
  sample index is a multiple of 4. The 26 sources are DSP1's data words
  `$01..$1A` (zero, left, right, mixers 1..4, AM 1/2, delays 1/2, filters 1/2,
  duckers 1/2, envelopes 1/2, LFOs 1/2, knobs 1/2, noise, `$7FFF`, `$8000`, mod
  scalers 1/2); the 28 destinations `$30..$4B` hold a source's address. Words
  pass on mailbox 1 alone, in a fixed order each frame: DSP2's three (cycles
  69..73), DSP3's three (75..79), DSP1 reads all six, then writes three for
  DSP2 (read at 84..90) and three for DSP3 (93..99). Frame cuts: DSP1 `$094E`,
  `$09A4`, `$09FC`, `$0A54`; DSP2 `$0960`, `$09B0`, `$0A02`, `$0A6B`; DSP3
  `$0924`, `$09A3`, `$0A24`, `$0B1F`.
- **DSP1** runs the four mixers (each `high(2Ka*A + 2Kb*B)`; a mixer's A input
  is read before the mixer before it stores), the two AMs (`4 * gain * in`, the
  gain `offset + 2 * amount * mod` updated once per loop), both mod scalers, the
  Fibonacci noise and the D/As. DSP2 runs the two delays: four input words per
  loop into memory at a pointer falling 4 per loop (delay 2 at pointer +
  `$8000`), each `in + 2 * feedback * out`, and five words read from `base * 32 +
  mod * depth` behind it, interpolated by the product's fraction; and the two
  envelopes (a one-pole follower of `|in|` with attack and release rates, the
  `$0AD4` dB curve, a threshold and ratio, the `$0BD5` gain curve). DSP3 runs
  the two state-variable filters (low, band, high pass by Type), the LFOs (the
  waveform table `$0C18..$0D9D`, free or triggered by a threshold) and the knob
  glides.
- **Knob glide** (`$131E`, `$1441`): the page marks the knob (`$074F`), waits
  1,900 cycles while DSP3 publishes that knob's loop count in mailbox 3, and
  divides the change by its high byte: a turn within 256 loops of the knob's
  last accepted one is ignored, otherwise the count restarts (`$077C`/`$077F`)
  and the glide steps `max(1, |change| / count)` per loop.
- **Firmware faults** the port corrects: a falling LFO ramp that runs below its
  table clamps at the table's start (`$0A7A`, `$0B75` read the phase's high word,
  not its low), and a fall that starts beyond the table starts at its end; a
  Delay In patch made while the delay loops is put back to the loop's zero
  source, as Loop On leaves it.
- **Mix** is analog through the output and mix MDACs, as for the others.

## mod factory|two (123)

Checked against the co-simulation sample for sample over the whole fixture
script, each DSP data word for data word over 50,000 frames of random edits, and
word for word over every knob value.

- **DSP programs** `$7A13..$7A15` (code segment `$7B01`, ROM3 page 0), BIO phase
  101 as for 122; the four-frame loop starts on frames whose sample index is 2
  modulo 4. DSP1 (`$7A13`) is 122's DSP1 with its words moved: destinations
  `$2C..$47`, mixer amounts `$4C..$53`, AM amounts `$54/$55` and offsets
  `$56/$57`, mod scalers `$8A/$8B`; 22 sources (zero, left, right, mixers 1..4,
  AM 1/2, delays 1/2, detuners 1/2, ducker, envelope, LFO, knob, noise, `$7FFF`,
  `$8000`, mod scalers 1/2). DSP2 (`$7A14`) runs two highcut-filtered delays
  (memory at pointer + `$2000` and + `$A000`) and the envelope and ducker; DSP3
  (`$7A15`) runs two detuners (a crossfaded pair of heads moving through a
  splice window, four-point interpolation), the LFO and the knob glide. DSP1
  never sends Detune 2 Mod: DSP3's second mod input repeats Detune 1 Mod.
- **Parameters.** The page sends every word at index `$3F2C..$3F8B`, which all
  three DSPs take as data `$2C..$8B`. Loop On sends the delay's input patch as
  the zero source and its feedback as `$8000`.
- **Windows.** On the base board the detuner delays hold 0..175 ms and the
  delays' sum of Delay and its BPM share 0..550 ms; the clamped copies of the
  delays (`$7168`, `$716E`) hold that sum, the knob words `$7064`, `$7066` the
  delay alone.
- **Cut mod** (`$28E8`): the word is the cutoff word at Highcut + Cut Mod less
  the one at Highcut, but converting Highcut (`$24AA`) overwrites the first with
  its range's step (10, 100 or 1000) when Highcut is 10 Hz or more. A Highcut
  edit does not resend the word.
- **Knob glide:** each Mod Knob edit sends `$3F4B = 1`, which makes DSP3 report
  its loop count on mailbox 3 every loop; the page reads the last report, as 122
  does, so the first turn after power-up, read as 0, is lost.

## Segments

Every page is a chain of tagged segments. A segment is an 8-byte header, `{tag,
length}` as big-endian words then four bytes, followed by `length - 8` payload
bytes; the next segment follows at `offset + length`. A page starts with tag
`$AA55` (header bytes `AA 55 00 08 F9 00 00 00`) and its chain ends with tag
`$FFFF` (`FF FF 00 08 FA 00 00 00`). No segment crosses a page boundary in this
set; the walker `$893A` would carry one into the next bank of the list.

`$885D` finds a segment by tag: it walks every page in the `$FF52` order and
returns the first segment whose tag equals D. So segments, not pages, are the
unit the OS loads, and a tag present twice is taken from the page met first.

| Tag | Content |
|---|---|
| `$NN00` | an algorithm's descriptor, `NN` = the algorithm number in hex, `$64..$7B` (100..123) |
| `$NN0k`, k = 1..6 | 6809 code and tables of algorithm `NN`; on the pages of 100..104 and of 105, 106, 109, 110 each `$NN01` is short and one large segment, `$6502` or `$6902`, holds the rest |
| `$xx1k`, `$0812`, `$0012` | a DSP program (below) |
| `$C8xx..$CBxx`, `$9600..$C700` | a program (below) |
| `$F803..$FFF1` | the ROM1 page at `0x8000` |
| `$FE1E` | ROM1's own DSP program, `B 0800h` at `0x0800` |

A program record starts with the algorithm's code tag `$NN01` and the 16-byte
name, then the program's values. Every code segment `$NN01` starts with `JSR [$FC60]`
and an inline word that equals its own offset in the page; `[$FC60]` is `$9B0C`,
which stores the inline word's address minus its value, the page's base, at
`$600D`.

The pages `0x20000..0x2FFFF` of ROM2 hold the same segments as ROM4
`0x00000..0x0FFFF` but for two bytes in segment `$6902` (code of Swept Combs,
Swept Reverb, Long and Dual Digiplex): at page offsets `0x228..0x233` ROM2 has
`LDD #-10; STD $7098; LDD #10; STD $709E` where ROM4 has `-11` and `11`. Which
copy the OS takes depends on the walk order and the socket decode.

## Programs

`$9DCD` turns a record's tag into its program number: `$NN00` is program `NN`, and
`$C8xx..$CBxx` with `xx < 200` is `200 * (1 + (tag >> 8 & 3)) + xx`, so `$C8` holds
200..399, `$C9` 400..599, `$CA` 600..799 and `$CB` 800..999. `$9DF5` is the
inverse. The ROMs hold 701 programs:

- 21 of 100..123 (`$6400..$7B00`): each supported algorithm's default program
  and its descriptor.
- 150..199, all 50, in ROM3 `0x30000..0x3FFFF` (`$9600..$C700`).
- 628 of 200..999, the factory programs, on the preset pages of all three ROMs.

Programs per algorithm, all three ranges together:

| Algorithm | Programs | | Algorithm | Programs |
|---|---|---|---|---|
| 100 | 24 | | 111 | 60 |
| 101 | 35 | | 112 | 4 |
| 102 | 18 | | 114 | 41 |
| 103 | 14 | | 115 | 2 |
| 104 | 32 | | 116 | 60 |
| 105 | 40 | | 117 | 23 |
| 106 | 53 | | 118 | 24 |
| 107 | 62 | | 119 | 13 |
| 109 | 8 | | 122 | 66 |
| 110 | 15 | | 123 | 56 |

Seventeen numbers among 269..988 have two records, all on ROM3's pages
`0x30000..0x3FFFF`; thirteen pairs differ. The walk takes the one at the lower
offset, if bank bits 3..0 are the page within a chip (`HARDWARE.md`).

## DSP programs

A DSP program segment's payload is a big-endian start word address (`0x0800` in
every one) and big-endian TMS32010 instruction words. Nearly all begin `SOVM;
LDPK 0; DINT` (or the first two swapped), clear data RAM and wait on `BIOZ`.
Algorithm code loads them with `LDB #pel; LDX #tag; JSR [$FD30]`:

| Code segment (page) | Loads, DSP 1 / 2 / 3 |
|---|---|
| `$7201` Dense Room (ROM2 `0x00000`) | `$7210` / `$7211` / `$7212` |
| `$7401` Multi-Shift (ROM2 `0x04000`) | `$7410` / `$7411` / `$7412` |
| `$7501` Band Delay (ROM2 `0x08000`) | `$7510` / `$7511` / `$7512` |
| `$7601` String Modeller (ROM2 `0x0C000`) | `$7610` / `$7611` / `$7612` |
| `$6B01` Reverb Factory (ROM4 `0x00000`) | `$2810` / `$2811` / `$2812` |
| `$6902` (ROM4 `0x04000`) | `$1E10` / `$1E11` / `$1E12`, and `$1410` / `$1411` / `$1412` |
| `$6502` (ROM4 `0x08000`) | `$0410` / `$0411` / one of `$0012`, `$0212`, `$0312`, `$0412`, `$0812` |
| `$6C01` Ultra-Tap (ROM4 `0x0C000`) | `$0110` / `$0111` / `$0112`, which sit on ROM4 page `0x00000` |
| `$7001` Stutter (ROM2 `0x30000`) | `$7010` / `$7011` / `$0012` then `$7012` |
| `$6F01` Patch Factory (ROM2 `0x34000`) | `$6F10` / `$6F11` / `$0012` then `$6F12` |
| `$7701` Phaser (ROM2 `0x38000`) | `$7710` / `$7711` / `$7712` |
| `$7301` Vocoder (ROM2 `0x3C000`) | `$7310` / `$7311` / `$7312` |
| `$7A01` mod factory\|one (ROM3 `0x00000`) | `$7A10` / `$7A11` / `$7A12` |
| `$7B01` mod factory\|two (ROM3 `0x08000`) | `$7A13` / `$7A14` / `$7A15` |

Which algorithm of a shared code segment loads which set is not traced.

## DSP host window

With bank byte `$80 | n`, a 16-bit write at window offset `2w`, high byte first,
gives the host's address register `n << 12 | w` (`w` 12 bits) and its data
register the word. The host's packed index is that address. A program load uses
`n` = the DSP number, 1..3, which the boot PROM matches.

- **Load:** `$C47F` (vector `$FD30`), with B the DSP number (1..3) and X the
  segment's tag. It writes `$FF` to `$80A3`, then (`$C577`) `$00` to `$80A2`, the
  word 0 to index 0 through `$C3F8` and `$FF` to `$80A2`; it selects bank `$80 | B`, finds
  the segment with `$885D`, skips its header, reads the 12-bit start address and
  copies the words, writing `$00` to `$80A2` before and `$FF` after each word
  (`$C506`). It returns Z set on success. No read-back: the page's "TMS320
  LOADING ERROR" follows a Z-clear return, a segment it could not find or read.
- **Parameter word:** `$C430` (vector `$FD2E`), with Y the packed index and D the
  word. It polls `$8053` until bits 0 and 6 are both set (at most 255 reads),
  writes the previous word (`$61DF`) to offset 0 of bank `$80`, then D to the
  index's place, and keeps D in `$61DF`. `$C3F8` is the same write without the
  poll and the extra write. `$C56B` brackets a `$C3F8` write with `$00` and
  `$FF` to `$80A2`; `$C59E` (vector `$FD38`) sends an inline list of `{index,
  word}` pairs, ended by `$FFFF`, through it.
- **On the DSP side** every program reads the host's address register (port 5)
  once per sample and ANDs it with its own mask in data word 5, `0x0100`,
  `0x0200` or `0x0400` for DSPs 1, 2, 3 in the programs seen; on a hit it stores
  the host's data register (port 6) at the data-RAM address in the low bits (`LAR
  AR1`; `IN *,PA6`). So a parameter index is a DSP mask in bits 10..8 and a
  data-RAM address in bits 7..0; the algorithms send indices `$01xx`, `$02xx`,
  `$04xx`, and `$03xx` and `$07xx` to several DSPs at once, all in bank `$80`.
  Only the boot PROM writes program memory.

## Boot PROMs

Each DSP's PROM pair forms 32 program words at addresses `0x000..0x01F`. Chip
address pin `Ai` is driven by DSP address line `[2, 1, 3, 0, 4][i]`, and the data
outputs give these bits of the word (output `O1` is bit 0 of the dumped byte):

| Output | `O1` | `O2` | `O3` | `O4` | `O5` | `O6` | `O7` | `O8` |
|---|---|---|---|---|---|---|---|---|
| A PROM (`PROMSLnA`, U113/U123/U133) | D11 | D12 | D0 | D9 | D13 | D10 | D1 | D8 |
| B PROM (`PROMSLnB`, U114/U124/U134) | D6 | D14 | D2 | D15 | D3 | D7 | D4 | D5 |

The H3000 schematic shows this map except that it swaps `O3` and `O8` of the A
PROM; only the map above turns the fill word `BB/22` into `NOP` and the contents
into code. With it, the three pairs hold one program that differs only in
`LACK n`, the DSP's number:

```
000  B    0004h
002  B    0802h        ; the interrupt vector
004  LACK n
005  SACL 00h          ; 00h = n
006  LACK 0Fh
007  SACL 02h
008  LAC  02h,12       ; ACC = F000h
009  IN   01h,PA5      ; the host's address word
00A  AND  01h
00B  SUB  00h,12
00C  BZ   0011h        ; its top four bits name this DSP
00E  IN   02h,PA6      ; the host's data word, taken and dropped
00F  B    0014h
011  ZALS 01h
012  IN   02h,PA6
013  TBLW 02h          ; program word (address & 0FFFh) = data
014  BIOZ 0014h        ; wait while BIO is low
016  B    0800h        ; then run the loaded program
```

So port 5 reads the host's address register and port 6 its data register, and a
host word for DSP `n` carries `n` in bits 15..12 of its address, as the host
window's packed index does.
