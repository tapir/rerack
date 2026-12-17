# The board, from the H3000 service manual

What the H3000 service manual (Eventide, October 1989; `downloads/H3000-Service.pdf`)
says about the board the H3500 is built on, for the co-simulation. Page numbers
are the manual's printed ones; the schematics (drawing 132072) are PDF pages
45..62. This is the H3000's documentation: every point needs
the H3500's own firmware to confirm it, and `EFFECTS.md` holds what is confirmed.
Where the manual contradicts itself, both readings are given.

## Host ("brain")

- 68A09 (U50); E and Q at about 1.14 MHz, from a 4.5 MHz brain clock (p. 28).
  "BRAIN SYNC" marks the start of a sample period and keeps the host in step with
  the DSPs.
- Memory: the OS EPROM U53 (512 K; A14..A16 from the mux U52), 8 K static RAM
  U54, 8 K NVRAM U55 (DS1225Y), four effect ROM sockets U250..U253 whose chip
  selects come from U254, decoding the page bus. U56 is the address decode PAL:
  pin 16 selects U53, pin 15 U54, pin 14 U55; the others give I/O enable and
  "brain page enable". The page register is the latch U51, clocked by PAGE LATCH
  (pp. 28..29). The manual gives no numeric memory map.
- Effect ROM sockets take 256 K or 512 K EPROMs, set by jumpers X6..X8; "256 K
  and 512 K EPROMs cannot be mixed in the four EFFECT ROM slots. However, 1 M and
  512 K EPROMs can" (pp. 19..20).
- Interrupts: IRQ from the MIDI UART U66; FIRQ from the DSPs (flip-flop U80, reset
  by RESET PELIRQ); NMI from timekeeper flip-flop U213 on CLK1KS, which also
  samples the front panel wheel (pp. 28, 30, 41..42). The prose calls it 1 kHz,
  but sheet 11 connects CLK1KS to Q5 of U144, dividing CLK1S by 64.
- The host also drives the PEL reset, BIOZ ENABLE and the output-rate select
  FREQ SELECT A/B from the addressable latch U62 (p. 25). Sheet 4 connects
  U62 Q3 to BIOZ ENABLE and leaves Q1 unconnected. On sheet 10, Q3 is
  sampled on `CLK1S`; when high it holds the DSPs' active-low BIO pin low
  instead of passing the sample clock.

## Host interface

- Two 16-bit registers the host writes and the DSPs read: the Host Address
  Register and the Host Data Register, "a unidirectional bridge from the 6809 to
  the global bus" (p. 5).
- For a program load "the upper 4 bits of the address register determine which
  PEL the data is destined for. The lower 12 bits specify the destination address
  in the PEL's program memory." For a parameter "the address refers to the
  internal data memory of the PEL. The upper 8 bits of the Host Data Register
  then determine the destination PEL." The DSPs run code to read either: the boot
  PROM for loads, code in each program's loop for parameters (p. 5).
- The host gets one bus access per sample period, through the gate BRAINTIME
  (U216), "low while the Brain is allowed to access the Global Data bus" (pp. 7, 41).
- The host can also read the global bus, a byte at a time, through U70/U71 (READ
  PEL LOW/HIGH), and write it through U73/U74 (p. 41).
- On RESET TO PELS each DSP runs its boot PROM, which reads the host's address and
  data and keeps the word only when it is addressed to it (pp. 30..31).

## DSPs ("PELs")

- TMS32010 (U110/U120/U130) at 18.35 MHz ("approximately 18.6 MHz" on p. 27), 218
  ns per instruction, "exactly 104 single-cycle instructions per sample period";
  branches, calls, `IN` and `OUT` take two cycles (pp. 4, 30).
- 2 K words of program RAM (U111/U112 for DSP 1, CE1 from inverted PA11) and 144
  words of data RAM; a boot PROM pair (U113/U114 for DSP 1, "S288", 32 x 8) mapped
  into program space (pp. 4, 30; schematic sheet 6, PDF 52).
- A clock-correction circuit compares each DSP's CLKOUT with a reference and drops
  input clocks until they are in phase (pp. 7..8, 27..28).
- Sample sync is the `BIO` pin; since it is sampled only every other instruction,
  a status bit tells odd from even cycles (pp. 7..8). CLK5* tells which input
  channel is being converted (p. 41).

## Global bus

- 16 data lines and three address lines GA0..GA2: eight read and eight write ports
  through `IN`/`OUT` (pp. 4, 36).
- Read decode U93: A/D, host data, host address, delay data, status, mailboxes.
  Write decode U92: delay address, right D/A, left D/A, delay data, mailboxes. A
  further decode on three data bits and the write strobe: PEL FIRQ, RESET
  FASTHAND, WRITE FLAGS, WRITE FSYN, WRITE DELAY PAGE (pp. 36..37). The theory pages
  describe the same port as "sixteen 12-bit ports" chosen by the upper four data
  bits (p. 4).
- "Each 22 microsecond sample period is evenly divided into 104 time slots ... One
  bus cycle per sample period is reserved for the host processor ... the delay
  memory is unavailable for 4 time slots per sample period" (p. 7). Two DSPs may
  read one device at once, as for the A/D and the host registers; any other
  simultaneous access is contention.

## Delay memory

- 64 K x 16 words (four 64 K x 4 DRAMs U150..U153), one cycle every two processor
  cycles, about 1.5 s (pp. 6, 37).
- The delay data register U156/U157 and the address counter U140..U143 are
  shared. U203 clocks all four 74LS163 stages together, so one delay read
  strobe advances the address once, even if two DSPs read the same latch.
  The counters count up (p. 6), not down as described on p. 38.
- On sheet 2, U103 pin 12 feeds U104 pin 3, whose Q drives `REFRESH SELECT`.
  U103 pins 1, 5, 6, 7, 8 and 11 are CLK6, CLK8, CLK7, CLK9, CLK10 and
  CLK1S. With that wiring, the H3500 `PALS2-6.U103.jed` equations select
  the last eight CLK2 periods at U101 count 15 with CLK1S high and the
  first eight at count 3 with CLK1S low, either side of the falling edge.
  U145 (sheet 11) uses seven bits from U144 and inverted CLK1S for the eighth
  row bit: two rows per sample and all 256 in 128 samples. The mapping assumes
  the H3500 retains the H3000's socket wiring.

## Mailboxes and status

- Three 16-bit mailboxes (U95..U98), "accessed every processor cycle", carry data
  between DSPs and from the DSPs to the host: "the only data path from the PELs to
  the Host" (pp. 5, 36).
- A status read returns one-bit flags: general-purpose bits, the odd/even bit, the
  left and right synthesizer status bits (data needed for a D/A), DATA STAT and
  ADDRESS STAT (the DSPs took the host's data or address), FASTHAND, FIRQ. Writes
  go to the addressable latch U83 (bit from GD0, address from GD10..GD12): Q0
  interrupts the host, Q7 the DSPs, Q1..Q6 are general purpose (pp. 6..7, 41..42).

## Converters

- A/D: one Sony CX20018, 16-bit, both channels at one bus address; the right
  channel's sample is there in the first half of the sample period and the left's
  in the second (pp. 6, 17, 24).
- Clock: 36.691 MHz from the converter's crystal, "XTAL/2/13/..." to exactly
  44.1 kHz (CLK1S), 22.05 kHz (CLK2S) (pp. 25, 27).
- D/A: two Burr-Brown PCM53, each at its own address (pp. 6, 26).
- Output rate: the selector U195, from FREQ SELECT A/B: 44.1 kHz for programs
  without pitch change; both channels on the right synthesizer (e.g. Stereo
  Shift); each channel on its own synthesizer (Dual Shift, Diatonic); an external
  clock, not implemented (p. 26).
- Two frequency synthesizers, 12-bit control words written through WRITE FSYN,
  counting down from the 36.68 MHz clock; "an output sample rate that can vary from
  22 kHz to 88 kHz". On each output clock they set a status bit that a DSP tests
  before writing that D/A. "The variable sample rate is provided in order to allow
  pitch shifting without the need for digital decimation/interpolation filters"
  (pp. 6, 39..40).
- Each synthesizer is a 12-bit F163 counter that reloads its divide number at
  terminal count; a write goes to an update latch, which an ALT STROBE copies into
  the divide number register, so the counter takes the new number at its next
  reload (sheet 12).
- Each D/A is double-buffered: WRITE LEFT/RIGHT DAC loads one HC374 pair from the
  global bus, and the output clock (through a 0.5 us one-shot) copies it into a
  second pair that drives the converter and sets the FSYN STAT flip-flop the DSPs
  read (sheet 13).

## Analog levels

- "The fader data bus carries all the level information for input, output, mix and
  feedback MDACs" (p. 22). Six chip selects (U65): left and right input level,
  output level and feedback; U64 latches the 8-bit code (pp. 25..26).
- The input MDAC U3 sets 0..-48 dB; the A/D input sums the input with the feedback
  MDAC U31's output; the dual "mix" MDAC U32 sums the processed signal with the dry
  input after the D/A (pp. 23..24, 42).

## The H3500's address decode PAL

`PALS1-4.U56`, decoded by `decode_pal.py` (`pal/PALS1-4.U56.eqn`), is the address
decode the service manual describes for U56: pins 13 and 18 are inputs and pins
12, 14, 15, 16, 17 and 19 outputs, with pin 16 the OS EPROM, pin 15 the static RAM
and pin 14 the NVRAM. The schematic does not name the input nets. Read with this
assignment, the equations give the map the firmware uses:

| Pin | Net (inferred) |
|---|---|
| 2 | A15 |
| 18 | A14 |
| 1, 5, 7, 8 | A13..A10, in some order |
| 9, 11, 13 | bank byte bits 7, 6, 5 |
| 6, and 3 with 4 | the 6809's valid-address timing |

| Output | Selected when | Firmware use |
|---|---|---|
| 12, I/O | `$8000..$83FF` | every I/O register sits there |
| 16, OS EPROM | `$8400..$FFFF`, or the window with bank bits `111` | the fixed OS; banks `$E0`, `$E2`, `$E3` hold ROM1's pages at `0x0000`, `0x8000`, `0xC000` |
| 15, static RAM | `$4000..$7FFF`, or the window with `110` | RAM `$6000..$7FFF`; banks `$C0`, `$C1` |
| 14, NVRAM | the window with `101` | bank `$A0`, searched from `$0300` |
| 17 | the window with `100` | banks `$80..$8F`, the DSP host window |
| 19, effect ROMs | the window with bit 7 clear | banks `$00..$3F` |

If bank bits 3..0 drive a chip's page lines A14..A17 and bits 5..4 pick one of the
four sockets through U254, each socket holds 16 pages of 16 KiB, a 128 KiB chip
shows its 8 pages twice, and the walk order `00, 10, 20, 30, 01, ...` reaches page
0 of every socket before page 8 of any. Then ROM4's pages 0..3 are found before
ROM2's copies at pages 8..11, whichever sockets they sit in, and ROM4's `$6902`
(+-11) is the one the OS runs. The co-simulation confirms this when the OS boots
from it.
