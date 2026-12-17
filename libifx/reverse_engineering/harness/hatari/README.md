# Vendored DSP56001 core

Hatari's Falcon DSP emulation, taken from upstream so the firmware runs against
a real DSP56001 instruction set instead of a model of our own.

- Upstream: https://github.com/hatari/hatari.git, commit
  `36a8acf02bb3f08749d1a4db165f85328e60793b`, directory `src/falcon/`.
- Files kept: `dsp_core.c`, `dsp_core.h`, `dsp_cpu.c`, `dsp_cpu.h`,
  `dsp_disasm.c`, `dsp_disasm.h`, `COPYING`.
- Not vendored: `dsp.c`, `dsp.h`, `crossbar.c`, `crossbar.h` and the rest of
  Hatari. The board glue in `../ifx_dsp_board.c` drives the core directly.
- Licence: GPL-2.0-or-later, see `COPYING`.

Instruction decoding, cycle counting and the register set are upstream's.
Run `make dsp-core-check` for the memory map, reset, ALU and SSI clock checks.
`build/tools/ifx_mcu_bringup verify:timing` runs the firmware.

## Memory map

The Falcon gives P, X and Y separate external RAM halves and folds X into the
upper half of the same array. The Intellifex board has one 64K-word RAM that P,
X and Y all address at the same word addresses, so a word written as `P:$0F80`
is read back as `Y:$0F80`.

- `dsp_core.h`: `DSP_RAMSIZE` (32768) becomes `DSP_EXTSIZE` (0x10000), and
  `ramext` grows to match.
- `dsp_cpu.c`: `read_memory()`, `read_memory_p()` and `write_memory_raw()`
  index `ramext` with the address unchanged instead of masking it and setting
  the X offset.

Internal memory stays as upstream: 512 program words, 256 words each of X and
Y, and the `$0100..$01FF` data ROMs only while `OMR.DE` is set. X and Y space
still answer from their peripheral arrays at `$FFC0` and above — the firmware
keeps everything below that in P and Y, and only X has side effects there.

## One word at a time

`dsp56k_write_memory()` and `dsp56k_read_memory()` expose a single word
through the same path an instruction takes, peripheral side effects included.
The board uses the write side to load the boot overlay; the check tool uses
both. `dsp_cpu.h` and `dsp_disasm.h` gained `<stdint.h>`, `<stdio.h>` and the
prototypes, which upstream got from `main.h`.

## SSI frame sync

`dsp_core_ssi_Receive_SC1()` and `_SC2()` set RFS and TFS on the frame sync
edge in normal mode as well as network mode, and clear `waitFrameRX` and
`waitFrameTX` only when the edge asserts. Upstream ties both to network mode,
which leaves a receiver that the firmware enables mid-frame waiting for a
transition that never comes, and the firmware never runs network mode.

## Checked against the DSP56001

- No recording makes the core report an illegal instruction, a stack error or
  an unpredictable modulo update, and the firmware never sets a scaling mode.
- `dsp_core.instr_cycle` counts DSP clock cycles, two per instruction cycle.
- Every opcode word the firmware executes while the fixtures are recorded,
  apart from `do`, `rep`, calls, returns, `movep` and `andi`, was run once from
  20,000 random states beside the independent dsp56300 emulator
  (`/usr/local/include/dsp56300.h`): 798 words, with registers, memory,
  address updates and the N, Z, U and E flags in agreement.
- The firmware executes no move to an address register that the next
  instruction uses, so the core's partial model of that pipeline delay is
  never in play.

Local DSP56001 behavior per the Motorola family manual:

- Reset masks interrupts (`SR = $0300`).
- A2 and B2 sign-extend to 24 bits on the data bus.
- `addl` and `subl` take carry from the addition or subtraction, not the shift.
  `macr` and `rnd` include rounding overflow in V and sticky L.

## Build glue

- `ifx_hatari_glue.h` stands in for `main.h`, `log.h`, `debugui.h`,
  `profile.h`, `ioMem.h` and `dsp.h`: tracing and the profiler are compiled
  out, `Log_Printf()` writes to stderr, and the crossbar/DMA hooks do nothing.
- The three `.c` files silence `-Wconversion` and `-Wsign-conversion` around
  themselves: Hatari keeps DSP values in wide unsigned types and truncates
  them on purpose, and the casts that would say so bury the emulation.
- `dsp_cpu.c` marks the interrupt case that executes a second instruction as
  `__attribute__((fallthrough))`.
- `dsp_disasm.c` adds `dsp56k_getInstructionOnlyText()`, which
  `../ifx_dsp_disasm.c` needs to print a mnemonic without operands.

These files keep upstream's formatting; `make format` and the static checks
only cover the harness sources around them.
