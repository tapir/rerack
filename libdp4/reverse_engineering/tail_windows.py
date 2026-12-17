#!/usr/bin/env python3
"""The DP/4 serial-I/O tail library as an executable model.

Every unit's program ends in one of the fourteen seven-slot windows of the tail
library (ucode 0x621B, which `$C247` installs at slots `7n..7n+6`). A window decides
what the unit puts on SER1 and SER3, where its dry signal comes from and what it
writes back into its delay line, so the preset export has to know each one exactly.

This module carries

* `windows(firmware)`: the fourteen windows, read from the canonical image.
* `KERNEL_WINDOWS`: the windows the native kernels run, and `program()`: which
  window carries a given window's program.
* `describe(word)`: the instruction text MAME's ES5510 disassembler prints, which
  is also the text `src/dp4_*_pass.c` carries in its slot comments.
* `Machine`: the ES5510 pipeline of `harness/mame/es5510.cpp`, one window at a time.
* `forms(firmware)`: each window's outputs as linear forms in the unit's serial
  inputs, its wet result and the three mixer gains.
* `kernel_windows()`: which window each libdp4 kernel carries, from its pass file.
* `check(firmware, probe)`: the model against the harness `tail_probe` over one
  script of frames.

Model facts that matter, all from `es5510.cpp`: an instruction's delay offset is
GPR number *pc*; a read reaches DIL two instructions later; writes queue in a
two-deep DOL and land one instruction later; the multiplier computes
`c * d * 4 >> 24` because SIGREG's bit 22 selects a shift of two; the ALU and
multiplier saturate to 24 bits on the way to a register; a serial input reads
left-justified (16 bits << 8) and a serial output keeps the top 16 bits.

Standard library only.
"""

import argparse
import re
import subprocess
import sys
from fractions import Fraction
from pathlib import Path
from typing import NamedTuple

RE_ROOT = Path(__file__).resolve().parent
LIB_ROOT = RE_ROOT.parent
FIRMWARE = RE_ROOT / "firmware"
PROBE = LIB_ROOT / "build" / "harness" / "tail_probe"
PASS_FILES = LIB_ROOT / "src"

WINDOW_COUNT = 14
WINDOW_SLOTS = 7
TAIL_FIRST_SLOT = 79
SLOT_BYTES = 6

# The windows the native kernels run, from each unit's tail record byte ($C247
# masks it to $7F): every single-unit effect runs window 0, the Vocoder's two
# pairs run 2 and 3, the 3.3 sec DDL 2U's second unit the window 5 that algorithm
# 44 always runs, and the Pitch Shift 2U's second unit window 13. A unit whose
# stream ends in its own serial-I/O code runs no window at all.
KERNEL_WINDOWS = (0, 2, 3, 5, 13)

SER0L, SER0R, SER1L, SER1R, SER2L, SER2R, SER3L, SER3R = 0, 1, 2, 3, 4, 5, 6, 7
# Serial port index to name, in the core's ser_r()/ser_w() order.
SERIAL_NAMES = ("SER0L", "SER0R", "SER1L", "SER1R", "SER2L", "SER2R", "SER3L", "SER3R")
SERIAL_REG_NAMES = (
    "SER0R",
    "SER0L",
    "SER1R",
    "SER1L",
    "SER2R",
    "SER2L",
    "SER3R",
    "SER3L",
)
SERIAL_REGS = {
    0xEA: SER0R,
    0xEB: SER0L,
    0xEC: SER1R,
    0xED: SER1L,
    0xEE: SER2R,
    0xEF: SER2L,
    0xF0: SER3R,
    0xF1: SER3L,
}
SPECIAL_NAMES = SERIAL_REG_NAMES + (
    "MACL",
    "MAC",
    "DIL/MEMSIZ",
    "DLENGTH",
    "ABASE",
    "BBASE",
    "DBASE",
    "SIGREG",
    "CCR",
    "CMR",
    "MINUS1",
    "MIN",
    "MAX",
    "ZERO",
)
REG_DIL = 0xF4
REG_DLENGTH = 0xF5
REG_ABASE = 0xF6
REG_BBASE = 0xF7
REG_DBASE = 0xF8
REG_SIGREG = 0xF9
REG_MINUS_ONE = 0xFC
REG_MIN = 0xFD
REG_MAX = 0xFE
REG_ZERO = 0xFF

# A fresh core's memory control: MEMSIZ $0000FF, DLENGTH and DBASE all ones. The
# tail stream then writes MEMSIZ, DLENGTH and SIGREG itself (0xFFFFFF, which selects
# the multiplier shift of one), so a window runs in the setup the loader leaves.
MEMSIZ_INIT = 0x0000FF
DLENGTH_INIT = 0xFFFFFF
DBASE_INIT = 0xFFFFFF
REG_SIGREG_DEFAULT = 0xFFFFFF  # bit 22 set: the multiplier shifts by one

ALU_NAMES = (
    "ADD",
    "SUB",
    "ADDU",
    "SUBU",
    "CMP",
    "AND",
    "OR",
    "XOR",
    "ABS",
    "MOV",
    "ASL2",
    "ASL8",
    "LS15",
    "DIFF",
    "ASR",
    "END",
)
ALU_OPERANDS = (2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 0)
OP_MOV = 9
OP_CMP = 4
OP_END = 15

RAM_READ, RAM_WRITE, RAM_DUMP = 0, 1, 2
RAM_DELAY, RAM_TABLE_A, RAM_TABLE_B, RAM_IO = "Delay", "Table A", "Table B", "I/O"
RAM_CONTROL = (
    (RAM_READ, RAM_DELAY),
    (RAM_WRITE, RAM_DELAY),
    (RAM_READ, RAM_TABLE_A),
    (RAM_WRITE, RAM_TABLE_A),
    (RAM_READ, RAM_TABLE_B),
    (RAM_DUMP, RAM_DELAY),
    (RAM_READ, RAM_IO),
    (RAM_WRITE, RAM_IO),
)
RAM_CONTROL_NAMES = (
    "RD dd[]",
    "WR dd[]",
    "RD ta[]",
    "WR ta[]",
    "RD tb[]",
    "RD dd (dump)",
    "RD io[]",
    "WR io[]",
)

REG, DELAY, BOTH = 1, 2, 3
OPERAND_SELECT = (
    (REG, REG, REG, REG),
    (REG, REG, REG, DELAY),
    (REG, REG, REG, BOTH),
    (REG, REG, DELAY, REG),
    (REG, REG, DELAY, BOTH),
    (REG, DELAY, REG, REG),
    (REG, DELAY, DELAY, REG),
    (REG, BOTH, REG, REG),
    (REG, BOTH, DELAY, REG),
    (DELAY, REG, REG, REG),
    (DELAY, REG, REG, DELAY),
    (DELAY, REG, REG, BOTH),
    (DELAY, REG, DELAY, REG),
    (DELAY, REG, DELAY, BOTH),
    (DELAY, BOTH, REG, REG),
    (DELAY, BOTH, DELAY, REG),
)

# The gains the OS stages in GPRs the tail multiplies by: $7B the pair's amount,
# $7C the wet gain, $7D the dry gain.
GAIN_AMOUNT, GAIN_WET, GAIN_DRY = 0x7B, 0x7C, 0x7D
GAIN_NAMES = {GAIN_AMOUNT: 0, GAIN_WET: 1, GAIN_DRY: 2}
GAIN_LETTERS = "BCD"


class Instruction(NamedTuple):
    d_reg: int
    c_reg: int
    b_reg: int
    a_reg: int
    alu: int
    select: int
    skip: bool
    accumulate: bool
    ram_control: int


def decode(word):
    return Instruction(
        d_reg=(word >> 40) & 0xFF,
        c_reg=(word >> 32) & 0xFF,
        b_reg=(word >> 24) & 0xFF,
        a_reg=(word >> 16) & 0xFF,
        alu=(word >> 12) & 0x0F,
        select=(word >> 8) & 0x0F,
        skip=bool(word & 0x80),
        accumulate=bool(word & 0x40),
        ram_control=(word >> 3) & 0x07,
    )


def register_name(reg, destination):
    if reg < 0xEA:
        return f"r{reg:02x}"
    if reg == REG_DIL:
        return "MEMSIZ" if destination else "DIL"
    return SPECIAL_NAMES[reg - 0xEA]


def memory_name(ram_control):
    return RAM_CONTROL_NAMES[ram_control][4:].split("[")[0].strip() or RAM_DELAY


def memory_text(ram_control):
    access = RAM_CONTROL[ram_control][1]
    return access


def destination_text(reg, path, memory):
    zero_is_placeholder = reg == REG_ZERO and path & DELAY
    write_reg = bool(path & REG) and not zero_is_placeholder
    text = register_name(reg, True) if write_reg else ""
    if write_reg and path == BOTH:
        text += ", "
    if path & DELAY:
        text += memory
    return text


def alu_text(instruction, memory):
    operands = ALU_OPERANDS[instruction.alu]
    alu_src, alu_dst = (
        OPERAND_SELECT[instruction.select][0],
        OPERAND_SELECT[instruction.select][1],
    )
    if operands == 0:
        return ALU_NAMES[instruction.alu]
    if (
        instruction.alu == OP_MOV
        and alu_src == REG
        and alu_dst == REG
        and instruction.a_reg == REG_ZERO
        and instruction.b_reg == REG_ZERO
    ):
        return "NOP"
    text = ALU_NAMES[instruction.alu] + " "
    if operands == 2:
        text += register_name(instruction.b_reg, False) + ", "
        text += register_name(instruction.a_reg, False) if alu_src == REG else memory
        if instruction.alu != OP_CMP and (alu_src != REG or alu_dst != REG) and alu_dst:
            text += " > " + destination_text(instruction.a_reg, alu_dst, memory)
        return text
    text += register_name(instruction.b_reg, False) if alu_src == REG else memory
    redundant = (
        alu_src == REG and alu_dst == REG and instruction.a_reg == instruction.b_reg
    )
    if not redundant and alu_dst:
        text += " > " + destination_text(instruction.a_reg, alu_dst, memory)
    return text


def mac_visible(instruction):
    mac_dst = OPERAND_SELECT[instruction.select][3]
    return not (
        instruction.accumulate
        and instruction.c_reg == REG_ZERO
        and instruction.d_reg == REG_ZERO
        and mac_dst == REG
    )


def mac_text(instruction, memory):
    _, _, mac_src, mac_dst = OPERAND_SELECT[instruction.select]
    text = register_name(instruction.d_reg, False)
    text += " X+ " if instruction.accumulate else " X "
    text += register_name(instruction.c_reg, False) if mac_src == REG else memory
    if mac_dst != REG or instruction.c_reg == REG_ZERO:
        text += " > "
        if mac_dst & REG and instruction.c_reg == REG_ZERO:
            text += "MAC"
        elif mac_dst & REG:
            text += register_name(instruction.c_reg, True)
        if mac_dst == BOTH:
            text += ", "
        if mac_dst & DELAY:
            text += memory
    return text


def describe(word):
    """The instruction text of es5510d.cpp's describe(), without operands."""
    instruction = decode(word)
    memory = memory_text(instruction.ram_control)
    text = "*" if instruction.skip else ""
    text += alu_text(instruction, memory)
    if mac_visible(instruction):
        text += "; " + mac_text(instruction, memory)
    select = OPERAND_SELECT[instruction.select]
    if instruction.ram_control != 0 or any(path & DELAY for path in select):
        text += "; " + RAM_CONTROL_NAMES[instruction.ram_control]
    return text


class Window(NamedTuple):
    index: int
    instructions: tuple

    def lines(self):
        return tuple(describe(word) for word in self.instructions)


def uses_delay_read(window):
    """Whether a window folds the delay read into a register or an output."""
    for word in window.instructions:
        instruction = decode(word)
        paths = OPERAND_SELECT[instruction.select]
        if paths[0] == DELAY or paths[2] == DELAY:
            return True
    return False


class Tail(NamedTuple):
    """The tail library: its fourteen windows and the setup its stream writes."""

    windows: tuple
    setup: tuple


def read_tail(firmware=FIRMWARE):
    """The tail library from its load stream, checked against the canonical image."""
    stream_path = Path(firmware) / "esp" / "tail_library.stream.bin"
    image_path = Path(firmware) / "esp" / "tail_library.bin"
    if not stream_path.is_file() or not image_path.is_file():
        raise SystemExit(f"{stream_path} is missing: run make ghidra-prepare")
    stream = stream_path.read_bytes()
    words = {}
    setup = []
    at = 0
    while at < len(stream):
        tag = stream[at]
        if tag == 0xFF:
            break
        if tag in (0x45, 0x00):  # header and skip groups carry nothing to apply
            at += 3 if tag == 0x45 else 5
            continue
        count, select = stream[at + 1], stream[at + 2]
        width = {1: 9, 2: 6, 3: 3, 4: 4}.get(tag)
        if width is None:
            raise SystemExit(f"{stream_path}: tag {tag} at {at} is not a load group")
        for item in range(count):
            group = stream[at + 3 + item * width : at + 3 + (item + 1) * width]
            if tag == 1:
                setup.append((select, int.from_bytes(group[:3], "big")))
                words[select] = int.from_bytes(group[3:], "big")
            elif tag == 2:
                words[select] = int.from_bytes(group, "big")
            elif tag == 3:
                setup.append((select, int.from_bytes(group, "big")))
            else:
                setup.append((group[0], int.from_bytes(group[1:], "big")))
            select += 1
        at += 3 + count * width
    image = image_path.read_bytes()
    if len(image) != WINDOW_COUNT * WINDOW_SLOTS * SLOT_BYTES:
        raise SystemExit(
            f"{image_path} is not {WINDOW_COUNT} windows of {WINDOW_SLOTS} slots"
        )
    for index in range(WINDOW_COUNT * WINDOW_SLOTS):
        canonical = int.from_bytes(
            image[index * SLOT_BYTES : (index + 1) * SLOT_BYTES], "big"
        )
        if words.get(index) != canonical:
            raise SystemExit(
                f"the stream's instruction {index} differs from the canonical image"
            )
    windows = []
    for index in range(WINDOW_COUNT):
        start = index * WINDOW_SLOTS
        windows.append(
            Window(index, tuple(words[start + slot] for slot in range(WINDOW_SLOTS)))
        )
    return Tail(tuple(windows), tuple(setup))


def read_windows(firmware=FIRMWARE):
    return read_tail(firmware).windows


def windows_by_text(firmware=FIRMWARE):
    """Window text to window index, for the pass-file match."""
    table = {}
    for window in read_windows(firmware):
        table.setdefault(window.lines(), window.index)
    return table


def program(window, firmware=FIRMWARE):
    """The window whose slots carry `window`'s program.

    Three of the library's windows are the same seven instructions, and the loader's
    record decides which of them a unit claims to run."""
    windows = read_windows(firmware)
    words = windows[window].instructions
    return next(item.index for item in windows if item.instructions == words)


SLOT_COMMENT = re.compile(r"/\* slot 0(7[9]|8[0-5]): (.*?) \*/")


def kernel_windows(directory=PASS_FILES, firmware=FIRMWARE):
    """Per libdp4 module, the tail window each of its ESP units carries.

    A kernel's pass stops at slot 78 and leaves the window to src/dp4_tail_slots.c, so
    a pass file carries window slots only for the two algorithms that end in serial-I/O
    code of their own; `gen_tail.py --check-inline` reports which units run which."""
    table = windows_by_text(firmware)
    kernels = {}
    for path in sorted(Path(directory).glob("dp4_*_pass.c")):
        text = path.read_text(encoding="utf-8")
        unit = []
        lines = []
        for _, line in SLOT_COMMENT.findall(text):
            lines.append(line)
            if len(lines) == WINDOW_SLOTS:
                unit.append(table.get(tuple(lines)))
                lines = []
        if lines:
            unit.append(None)  # a partial trailing unit cannot be identified
        kernels[path.name] = tuple(unit)
    return kernels


class Value:
    """A linear value: a sum of terms, each a gain polynomial times one input symbol.

    A term's key is (symbol, (amount, wet, dry) exponents); a constant term has
    symbol None. No tail window multiplies two signals, so every product has a
    constant side and every value stays linear.
    """

    __slots__ = ("terms",)

    def __init__(self, terms=None):
        self.terms = terms or {}

    def __add__(self, other):
        terms = dict(self.terms)
        for key, coefficient in other.terms.items():
            terms[key] = terms.get(key, Fraction(0)) + coefficient
            if terms[key] == 0:
                del terms[key]
        return Value(terms)

    def __neg__(self):
        return Value({key: -value for key, value in self.terms.items()})

    def __sub__(self, other):
        return self + (-other)

    def __mul__(self, other):
        terms = {}
        for (symbol_a, gain_a), value_a in self.terms.items():
            for (symbol_b, gain_b), value_b in other.terms.items():
                if symbol_a is not None and symbol_b is not None:
                    raise ArithmeticError("two signals multiplied")
                key = (
                    symbol_a if symbol_a is not None else symbol_b,
                    tuple(a + b for a, b in zip(gain_a, gain_b)),
                )
                terms[key] = terms.get(key, Fraction(0)) + value_a * value_b
        return Value({key: value for key, value in terms.items() if value != 0})


def constant(value):
    return Value({(None, (0, 0, 0)): Fraction(value)})


def gain_value(reg):
    exponents = [0, 0, 0]
    exponents[GAIN_NAMES[reg]] = 1
    return Value({(None, tuple(exponents)): Fraction(1)})


def signal(name):
    return Value({(name, (0, 0, 0)): Fraction(1)})


def shr(value, bits):
    """Arithmetic shift right: a constant term floors, a signal term divides exactly."""
    terms = {}
    for key, coefficient in value.terms.items():
        if key[0] is None:
            scaled = coefficient / (1 << bits)
            terms[key] = Fraction(scaled.numerator // scaled.denominator)
        else:
            terms[key] = coefficient / (1 << bits)
    return Value({key: value for key, value in terms.items() if value != 0})


def total(value):
    """The constant part, which is what a numeric run is."""
    return sum(
        coefficient
        for (symbol, _), coefficient in value.terms.items()
        if symbol is None
    )


def sext(value, bits):
    """Wrap a constant to `bits`; a form is left alone (the tails never overflow)."""
    if any(symbol is not None for symbol, _ in value.terms):
        return value
    number = total(value)
    if number.denominator != 1:
        raise ArithmeticError("a fraction where a register write was due")
    number = int(number) & ((1 << bits) - 1)
    if number & (1 << (bits - 1)):
        number -= 1 << bits
    return constant(number)


def sext_value(number, bits=48):
    number &= (1 << bits) - 1
    return number - (1 << bits) if number & (1 << (bits - 1)) else number


def saturate(value):
    if any(symbol is not None for symbol, _ in value.terms):
        return value
    return constant(max(-0x800000, min(0x7FFFFF, int(total(value)))))


def chartext(value):
    return form_text(value)


def to_dol(value):
    """What a delay write stores: the top 16 bits, rounded towards -infinity."""
    return sext(shr(value, 8), 16)


class Machine:
    """The ES5510 pipeline holding one window, exactly as the harness core does."""

    def __init__(self, window, setup=()):
        self.window = window
        self.instructions = window.instructions
        self.gpr = [constant(0)] * 192
        self.serial = [constant(0)] * 8
        self.memory = {}
        self.dil = constant(0)
        self.dol = []
        self.machl = constant(0)  # the 48-bit accumulator, in its own units
        self.mac_low = Fraction(0)
        self.ccr = 0
        self.cmr = 0
        self.sigreg = 0
        self.mulshift = 2
        self.memshift = 0
        self.memmask = 0
        self.memincrement = 1
        self.dlength = DLENGTH_INIT
        self.dbase = DBASE_INIT
        self.set_memsiz(MEMSIZ_INIT)
        self.abase = 0
        self.bbase = 0
        self.mulacc = None
        self.alu = None
        self.ram_prev = (0, RAM_READ)
        self.writes = []
        self.symbolic = False
        self.current = 0
        self.trace = None
        for reg, value in setup:
            self.write(reg, constant(value))

    def set_memsiz(self, value):
        shift = 0
        while (value >> shift) & 1:
            shift += 1
        self.memshift = shift
        self.memsiz = 0x00FFFFFF >> (24 - shift)
        self.memmask = 0x00FFFFFF & ~self.memsiz
        self.memincrement = 1 << shift
        self.dbase &= self.memmask

    def read(self, reg):
        if reg < 0xC0:
            return self.gpr[reg]
        if reg in SERIAL_REGS:
            return self.serial[SERIAL_REGS[reg]] * constant(256)
        if reg == REG_DIL:
            return self.dil * constant(256)
        if reg == REG_DLENGTH:
            return constant(self.dlength)
        if reg == REG_DBASE:
            return constant(self.dbase)
        if reg == REG_ABASE:
            return constant(self.abase)
        if reg == REG_BBASE:
            return constant(self.bbase)
        if reg == REG_SIGREG:
            return constant(self.sigreg)
        if reg == REG_MINUS_ONE:
            return constant(0xFFFFFF)
        if reg == REG_MIN:
            return constant(0x800000)
        if reg == REG_MAX:
            return constant(0x7FFFFF)
        if reg == 243:  # MACH
            return shr(self.machl, 24)
        if reg == 242:  # MACL
            return constant(self.mac_low)
        return constant(0)

    def write(self, reg, value):
        if reg < 0xC0:
            self.gpr[reg] = sext(value, 24)
            return
        if reg in SERIAL_REGS:
            self.serial[SERIAL_REGS[reg]] = sext(shr(value, 8), 16)
            if self.trace is not None:
                self.trace.append(
                    (
                        TAIL_FIRST_SLOT + self.current - 1,
                        SERIAL_NAMES[SERIAL_REGS[reg]],
                        self.serial[SERIAL_REGS[reg]],
                    )
                )
            return
        if reg == 243:  # MACH: the accumulator's high half
            self.machl = value * constant(1 << 24)
            return
        if reg == 242:  # MACL: its low half
            self.mac_low = Fraction(int(total(value)) & 0xFFFFFF)
            return
        if reg == 244:  # MEMSIZ when written
            self.set_memsiz(int(total(value)) & 0xFFFFFF)
            return
        if reg == REG_DLENGTH:
            self.dlength = int(total(value))
        elif reg == REG_DBASE:
            self.dbase = int(total(value))
        elif reg == REG_ABASE:
            self.abase = int(total(value))
        elif reg == REG_BBASE:
            self.bbase = int(total(value))
        elif reg == REG_SIGREG:
            self.sigreg = int(total(value))
            self.mulshift = 1 if self.sigreg & (1 << 22) else 2

    def address(self, offset, access):
        if access == RAM_IO:
            return int(total(offset)) & 0xFFFFF0
        base = {
            RAM_DELAY: self.dbase,
            RAM_TABLE_A: self.abase,
            RAM_TABLE_B: self.bbase,
        }[access]
        field_base = (base & 0x00FFFFFF) >> self.memshift
        field_offset = (int(total(offset)) & 0x00FFFFFF) >> self.memshift
        if access == RAM_DELAY:
            ring = ((self.dlength & 0x00FFFFFF) >> self.memshift) + 1
            return (field_base + field_offset) % ring
        return (field_base + field_offset) & (0x00FFFFFF >> self.memshift)

    def step(self, slot):
        self.current = slot
        instruction = decode(self.instructions[slot])

        previous_address, previous_cycle = self.ram_prev
        if previous_cycle != RAM_WRITE:
            # The tail's own registers hold its delay offsets, so a read lands on the
            # word the ring is about to overwrite, one ring cycle (65536 frames) old.
            # The model reads that from memory; a symbolic run starts with it empty.
            self.dil = self.memory.get(previous_address, constant(0))

        cycle, access = RAM_CONTROL[instruction.ram_control]
        # The window runs at slots 79..85 in the loaded image, and a slot's delay
        # offset is GPR number pc.
        self.ram_prev = (self.address(self.gpr[TAIL_FIRST_SLOT + slot], access), cycle)

        alu_src, alu_dst, mac_src, mac_dst = OPERAND_SELECT[instruction.select]

        # The multiplier result of the previous instruction.
        mac = self.mulacc
        if mac is not None and mac["write"]:
            try:
                product = mac["c"] * mac["d"] * constant(1 << self.mulshift)
            except ArithmeticError:
                raise ArithmeticError(
                    f"slot {TAIL_FIRST_SLOT + self.current}: {chartext(mac['c'])} x"
                    f" {chartext(mac['d'])}"
                ) from None
            result = product + self.machl if mac["accumulate"] else product
            self.machl = result
            value = sext(shr(result, 24), 24)
            if mac["dst"] & REG:
                self.write(mac["c_reg"], value)
            if mac["dst"] & DELAY:
                self.dol.append(to_dol(value))

        c_value = (
            self.read(instruction.c_reg) if mac_src == REG else self.dil * constant(256)
        )
        self.mulacc = {
            "c_reg": instruction.c_reg,
            "c": c_value,
            "d": self.read(instruction.d_reg),
            "dst": mac_dst,
            "accumulate": instruction.accumulate,
            "write": True,
        }

        # The ALU result of the previous instruction.
        alu = self.alu
        if alu is not None and alu["write"]:
            value = alu_operation(alu["op"], alu["a"], alu["b"])
            written = value if alu["op"] == OP_MOV else saturate(value)
            if alu["op"] != OP_CMP:
                if alu["dst"] & REG:
                    self.write(alu["a_reg"], written)
                if alu["dst"] & DELAY:
                    self.dol.append(to_dol(written))

        if instruction.alu == OP_END:
            self.alu = None
            self.dbase -= self.memincrement
            if self.dbase < 0:
                self.dbase = self.dlength
            return

        operands = ALU_OPERANDS[instruction.alu]
        if operands == 1:
            a_value = constant(0)
            b_value = (
                self.read(instruction.b_reg)
                if alu_src == REG
                else self.dil * constant(256)
            )
        else:
            a_value = (
                self.read(instruction.a_reg)
                if alu_src == REG
                else self.dil * constant(256)
            )
            b_value = self.read(instruction.b_reg)
        self.alu = {
            "op": instruction.alu,
            "a_reg": instruction.a_reg,
            "a": a_value,
            "b": b_value,
            "dst": alu_dst,
            "write": True,
        }

        if previous_cycle != RAM_READ:
            if previous_cycle == RAM_WRITE and self.dol:
                self.memory[previous_address] = self.dol[0]
                self.writes.append((previous_address, self.dol[0]))
            if self.dol:
                self.dol.pop(0)


def alu_operation(op, a, b):
    name = ALU_NAMES[op]
    if name == "ADD":
        return a + b
    if name == "SUB":
        return a - b
    if name == "MOV":
        return b
    if name == "ASL2":
        return b * constant(4)
    if name == "ASL8":
        return b * constant(256)
    if name == "LS15":
        return shr(b, 15)
    if name == "ASR":
        return shr(b, 1)
    raise NotImplementedError(f"the tail library does not use {name}")


class Frame(NamedTuple):
    """One frame of the script the probe and the model share."""

    ser0l: int
    ser0r: int
    ser2l: int
    ser2r: int
    wet_left: int
    wet_right: int
    amount: int
    wet_gain: int
    dry_gain: int


# One source moves per frame, so each input is pinned to each output, and the
# frame after a pulse shows the tail's one-frame state.
SCRIPT = (
    Frame(0x1000, 0, 0, 0, 0, 0, 0x200000, 0x300000, 0x180000),
    Frame(0, 0, 0, 0, 0, 0, 0x200000, 0x300000, 0x180000),
    Frame(0, 0, 0x2000, 0, 0, 0, 0x200000, 0x300000, 0x180000),
    Frame(0, 0, 0, 0x3000, 0, 0, 0x200000, 0x300000, 0x180000),
    Frame(0, 0, 0, 0, 0x040000, 0, 0x200000, 0x300000, 0x180000),
    Frame(0, 0, 0, 0, 0, 0x080000, 0x200000, 0x300000, 0x180000),
)


def stage(machine, frame, symbolic=False):
    """Put the script's gains and sources into the machine."""
    machine.gpr[GAIN_AMOUNT] = (
        gain_value(GAIN_AMOUNT) if symbolic else constant(frame.amount)
    )
    machine.gpr[GAIN_WET] = (
        gain_value(GAIN_WET) if symbolic else constant(frame.wet_gain)
    )
    machine.gpr[GAIN_DRY] = (
        gain_value(GAIN_DRY) if symbolic else constant(frame.dry_gain)
    )
    # r7e and r7f are not staged: no kernel writes them, the loader clears them and
    # the windows that use them accumulate into them.
    for reg, value, name in (
        (0x82, frame.wet_left, "W_L"),
        (0x83, frame.wet_right, "W_R"),
    ):
        machine.gpr[reg] = signal(name) if symbolic and value else constant(value)
    for channel, value, name in (
        (SER0L, frame.ser0l, "X_L"),
        (SER0R, frame.ser0r, "X_R"),
        (SER2L, frame.ser2l, "S2_L"),
        (SER2R, frame.ser2r, "S2_R"),
    ):
        machine.serial[channel] = (
            signal(name) if symbolic and value else constant(value)
        )


def run(machine, frame, symbolic=False):
    machine.symbolic = symbolic
    stage(machine, frame, symbolic)
    machine.writes = []
    for slot in range(WINDOW_SLOTS):
        machine.step(slot)
    return {
        "s1l": machine.serial[SER1L],
        "s1r": machine.serial[SER1R],
        "s3l": machine.serial[SER3L],
        "s3r": machine.serial[SER3R],
        "write": machine.writes[-1][1] if machine.writes else constant(0),
    }


OUTPUTS = ("s1l", "s1r", "s3l", "s3r", "write")


def form_text(value):
    """One linear form, with B the amount, C the wet gain and D the dry gain."""
    if not value.terms or all(coefficient == 0 for coefficient in value.terms.values()):
        return "0"
    parts = []
    for symbol, gain in sorted(
        value.terms.items(), key=lambda item: (item[0][0] or "", item[0][1])
    ):
        name, powers_key = symbol
        coefficient = value.terms[(name, powers_key)]
        powers = "".join(
            letter if count == 1 else f"{letter}^{count}"
            for letter, count in zip(GAIN_LETTERS, powers_key)
            if count
        )
        # Fold the /2^23 of every gain multiplication back in, so a term reads as
        # the product of the gain words it uses.
        scaled = coefficient * (1 << (23 * sum(powers_key)))
        if scaled.denominator == 1:
            number = str(scaled.numerator)
        else:
            number = f"{scaled.numerator}/{scaled.denominator}"
        text = ("" if number == "1" else number + "*") + powers
        parts.append(f"{text}*{name}" if name is not None else text)
    return " + ".join(parts) if parts else "0"


def symbolic_trace(window, setup=()):
    """Every serial write of one window, in slot order, as a linear form."""
    machine = Machine(window, setup)
    machine.trace = []
    gained = Frame(1, 1, 1, 1, 1, 1, 0x200000, 0x300000, 0x180000)
    machine.gpr[GAIN_AMOUNT] = gain_value(GAIN_AMOUNT)
    machine.gpr[GAIN_WET] = gain_value(GAIN_WET)
    machine.gpr[GAIN_DRY] = gain_value(GAIN_DRY)
    machine.gpr[0x82] = signal("W_L")
    machine.gpr[0x83] = signal("W_R")
    machine.serial[SER0L] = signal("X_L")
    machine.serial[SER0R] = signal("X_R")
    machine.serial[SER2L] = signal("S2_L")
    machine.serial[SER2R] = signal("S2_R")
    _ = gained
    for slot in range(WINDOW_SLOTS):
        machine.step(slot)
    return machine.trace


def forms(firmware=FIRMWARE):
    """Each window's outputs, per frame of the script, as exact linear forms."""
    tail = read_tail(firmware)
    table = {}
    for window in tail.windows:
        machine = Machine(window, tail.setup)
        script = (
            Frame(1, 1, 1, 1, 1, 1, 0x200000, 0x300000, 0x180000),
            Frame(0, 0, 0, 0, 0, 0, 0x200000, 0x300000, 0x180000),
            Frame(0, 0, 0, 0, 0, 0, 0x200000, 0x300000, 0x180000),
        )
        results = [run(machine, frame, symbolic=True) for frame in script]
        table[window.index] = results
    return table


def check(firmware=FIRMWARE, probe=PROBE):
    """The model against the harness core over the shared script."""
    if not Path(probe).is_file():
        raise SystemExit(
            f"{probe} is missing: run make -C reverse_engineering/harness tail-probe"
        )
    result = subprocess.run(
        [str(probe), "-1", str(firmware)],
        capture_output=True,
        text=True,
        check=True,
    )
    expected = {}
    for line in result.stdout.splitlines():
        fields = line.split()
        if not fields or fields[0] != "win":
            continue
        numbers = {}
        key = None
        for field in fields[3:]:
            if field in ("in", "s2", "w", "t", "s1", "s3", "d"):
                key = field
                numbers[key] = []
            elif key is not None and field.lstrip("-").isdigit():
                numbers[key].append(int(field))
        expected[(int(fields[1]), int(fields[2][1:]))] = numbers

    tail = read_tail(firmware)
    problems = []
    for window in tail.windows:
        machine = Machine(window, tail.setup)
        for index, frame in enumerate(SCRIPT):
            outputs = run(machine, frame)
            want = expected.get((window.index, index))
            if want is None:
                problems.append(
                    f"window {window.index} frame {index}: the probe printed nothing"
                )
                continue
            for name, key, side in (
                ("s1l", "s1", 0),
                ("s1r", "s1", 1),
                ("s3l", "s3", 0),
                ("s3r", "s3", 1),
            ):
                model = int(total(outputs[name]))
                if model != want[key][side]:
                    problems.append(
                        f"window {window.index} frame {index} {name}: model {model},"
                        f" core {want[key][side]}"
                    )
    return problems


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--firmware", type=Path, default=FIRMWARE)
    parser.add_argument("--probe", type=Path, default=PROBE)
    parser.add_argument(
        "--decode", action="store_true", help="print each window's instructions"
    )
    parser.add_argument(
        "--forms", action="store_true", help="print each window's linear forms"
    )
    parser.add_argument(
        "--kernels", action="store_true", help="print each kernel's tail window"
    )
    parser.add_argument(
        "--check", action="store_true", help="compare the model with the probe"
    )
    args = parser.parse_args(argv)

    if args.decode:
        for window in read_windows(args.firmware):
            print(f"window {window.index}:")
            for slot, line in enumerate(window.lines()):
                print(f"  {(TAIL_FIRST_SLOT + slot):3d} {line}")
    if args.forms:
        for index, results in forms(args.firmware).items():
            for frame, result in enumerate(results):
                print(f"window {index} frame {frame}:")
                for name in OUTPUTS:
                    print(f"  {name} = {form_text(result[name])}")
    if args.kernels:
        for name, units in kernel_windows(firmware=args.firmware).items():
            print(f"{name}: {units}")
    if args.check:
        problems = check(args.firmware, args.probe)
        for problem in problems[:20]:
            print(f"check: {problem}")
        if problems:
            raise SystemExit(f"check: {len(problems)} mismatches")
        print(f"check: {WINDOW_COUNT} windows match the core over {len(SCRIPT)} frames")
    if not (args.decode or args.forms or args.kernels or args.check):
        parser.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
