#!/usr/bin/env python3
"""Lift one canonical ES5510 instruction image into a bit-exact C17 pass.

A DP/4 effect runs on an Ensoniq ES5510 (ESP), a 24-bit fixed-point DSP that
executes a straight-line microprogram: slot 0 up to the first END, then slot 0
again, so one pass is one audio frame. reverse_engineering/harness/mame/es5510.cpp
is the oracle for what a pass does. This script turns its per-slot pipeline into
unrolled C with every instruction-word constant folded in, so a native kernel
reproduces the same arithmetic without an emulator.

    esp2c.py IMAGE.bin --name NAME --out FILE.c [--header FILE.h]
    esp2c.py --pool DIR --groups N [--random N --biased N --seed S] [--rest NAME:JSON] IMAGE.bin ...

The first form lifts one image. The second lifts a check pool into one translation
unit per group and writes lift_cases.c, lift_cases.h and cases.mk describing every
case, which is what reverse_engineering/harness/lift_check.cpp runs against the
core: the given canonical images, the program a rest dump shows the OS loading,
and two random families -- uniform, and shaped like the real images, which carry a
dense skip bit, CMP-gated slots, CMR writes and one-slot write-then-read
dependencies that a uniform word almost never spells out.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import random
import re
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Iterable
from pathlib import Path

WORD_BYTES = 6
MAX_SLOTS = 160
END_OP = 0xF
CMP_OP = 0x4

# Operand-select paths (instruction bits 8..11) and RAM control (bits 3..5),
# copied from es5510.h so the generated code and the core cannot drift.
PATH_REG = 1
PATH_DELAY = 2
PATH_BOTH = PATH_REG | PATH_DELAY
OPERAND_SELECT = (
    (PATH_REG, PATH_REG, PATH_REG, PATH_REG),
    (PATH_REG, PATH_REG, PATH_REG, PATH_DELAY),
    (PATH_REG, PATH_REG, PATH_REG, PATH_BOTH),
    (PATH_REG, PATH_REG, PATH_DELAY, PATH_REG),
    (PATH_REG, PATH_REG, PATH_DELAY, PATH_BOTH),
    (PATH_REG, PATH_DELAY, PATH_REG, PATH_REG),
    (PATH_REG, PATH_DELAY, PATH_DELAY, PATH_REG),
    (PATH_REG, PATH_BOTH, PATH_REG, PATH_REG),
    (PATH_REG, PATH_BOTH, PATH_DELAY, PATH_REG),
    (PATH_DELAY, PATH_REG, PATH_REG, PATH_REG),
    (PATH_DELAY, PATH_REG, PATH_REG, PATH_DELAY),
    (PATH_DELAY, PATH_REG, PATH_REG, PATH_BOTH),
    (PATH_DELAY, PATH_REG, PATH_DELAY, PATH_REG),
    (PATH_DELAY, PATH_REG, PATH_DELAY, PATH_BOTH),
    (PATH_DELAY, PATH_BOTH, PATH_REG, PATH_REG),
    (PATH_DELAY, PATH_BOTH, PATH_DELAY, PATH_REG),
)
RAM_READ = 0
RAM_WRITE = 1
RAM_DUMP = 2
RAM_DELAY = 0
RAM_TABLE_A = 1
RAM_TABLE_B = 2
RAM_IO = 3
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
ALU_OPERANDS = (2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1, 0)

REG_SER0R = 234
REG_MACL = 242
REG_MACH = 243
REG_MEMSIZ = 244
REG_DLENGTH = 245
REG_ABASE = 246
REG_BBASE = 247
REG_DBASE = 248
REG_SIGREG = 249
REG_CCR = 250
REG_CMR = 251

# SER register number to state field. The register order is SER0R, SER0L,
# SER1R, ... while each serial unit names its left word first.
SER_FIELDS = {
    234: "ser0r",
    235: "ser0l",
    236: "ser1r",
    237: "ser1l",
    238: "ser2r",
    239: "ser2l",
    240: "ser3r",
    241: "ser3l",
}

SPECIAL_NAMES = {
    234: "SER0R",
    235: "SER0L",
    236: "SER1R",
    237: "SER1L",
    238: "SER2R",
    239: "SER2L",
    240: "SER3R",
    241: "SER3L",
    242: "MACL",
    243: "MACH",
    244: "DIL/MEMSIZ",
    245: "DLENGTH",
    246: "ABASE",
    247: "BBASE",
    248: "DBASE",
    249: "SIGREG",
    250: "CCR",
    251: "CMR",
    252: "MINUS1",
    253: "MIN",
    254: "MAX",
    255: "ZERO",
}

# What the RAM controls do, for the header comment's wrap-up note.
RAM_OUTCOME = ("a delay read", "a write", "a dump read")
RAM_WRAP = (
    "so nothing is stored",
    "so DOL[0] is stored and ejected",
    "so the DOL is ejected",
)

DEFAULT_UNIDASM = Path(__file__).resolve().parents[1] / "build/harness/unidasm"
LISTING_LINE = re.compile(r"^[0-9a-fA-F]+:\s+(?:[0-9a-fA-F]{2}\s+)+(\S.*?)\s*$")

CASE_RESERVED = ("state", "cases", "case")

# How hard lift_check runs each family: a canonical image and the program the OS
# loads are what a kernel actually runs, so they get many states of many passes, and
# the two random families only have to prove the pipeline transcription.
CASE_RUNS: dict[str, tuple[int, int]] = {
    "real": (300, 40),
    "rest": (3000, 40),
    "rand": (1, 4),
    "bias": (2, 4),
}


def register_name(reg: int) -> str:
    if reg < 0xC0:
        return f"r{reg:02x}"
    return SPECIAL_NAMES.get(reg, f"unknown{reg:02x}")


def accepted_register(reg: int) -> bool:
    """Whether write_reg() stores to this register at all."""
    return reg < 0xC0 or REG_SER0R <= reg <= REG_CMR


def slot_ranges(values: Iterable[int]) -> str:
    """Slot numbers as a run-compressed list: 00..02 05."""
    numbers = sorted(values)
    if not numbers:
        return "-"
    runs = [[numbers[0], numbers[0]]]
    for at in numbers[1:]:
        if at == runs[-1][1] + 1:
            runs[-1][1] = at
        else:
            runs.append([at, at])
    return " ".join(
        f"{low:02d}" if low == high else f"{low:02d}..{high:02d}" for low, high in runs
    )


def word_bytes(word: int) -> bytes:
    return word.to_bytes(WORD_BYTES, "big")


class Slot:
    """One decoded instruction word, every constant of it resolved."""

    def __init__(self, index: int, word: int) -> None:
        self.index = index
        self.word = word
        self.dreg = (word >> 40) & 0xFF
        self.creg = (word >> 32) & 0xFF
        self.breg = (word >> 24) & 0xFF
        self.areg = (word >> 16) & 0xFF
        self.op = (word >> 12) & 0xF
        self.sel = (word >> 8) & 0xF
        self.skippable = bool((word >> 7) & 1)
        self.accumulate = bool((word >> 6) & 1)
        self.ram = (word >> 3) & 0x7
        self.alu_src, self.alu_dst, self.mac_src, self.mac_dst = OPERAND_SELECT[
            self.sel
        ]
        self.cycle, self.access = RAM_CONTROL[self.ram]
        self.io = self.access == RAM_IO
        self.operands = ALU_OPERANDS[self.op]

    @property
    def skip_var(self) -> str:
        return f"skip_{self.index:03d}"

    @property
    def alu_reads(self) -> list[int]:
        """Registers the ALU operand read of this slot touches."""
        if self.operands == 0:
            return []
        if self.alu_src != PATH_REG:
            return []
        return [self.breg, self.areg] if self.operands == 2 else [self.breg]

    @property
    def alu_writes(self) -> list[int]:
        """Registers the ALU result of this slot reaches, one slot later."""
        if self.op == CMP_OP or not self.alu_dst & PATH_REG:
            return []
        return [self.areg]

    @property
    def mac_reads(self) -> list[int]:
        return [self.dreg, self.creg] if self.mac_src == PATH_REG else [self.dreg]

    @property
    def mac_writes(self) -> list[int]:
        """Registers the multiplier result of this slot reaches, one slot later."""
        if not self.mac_dst & PATH_REG:
            return []
        return [self.creg]

    @property
    def alu_update_ccr(self) -> bool:
        return (not self.skippable) or self.op == CMP_OP

    @property
    def alu_write_result(self) -> str:
        """The core's `!skip || op == CMP`, as a C expression over this slot."""
        if (not self.skippable) or self.op == CMP_OP:
            return "1u"
        return f"(uint8_t)({self.skip_var} ^ 1u)"

    @property
    def mac_write_result(self) -> str:
        """The core's `!skip` for the multiplier write of this slot."""
        return "1u" if not self.skippable else f"(uint8_t)({self.skip_var} ^ 1u)"


class Case:
    """One lifted program: its slots, its disassembly and its C names.

    `first_slot` numbers the first word: a fragment of a pass, such as the serial-I/O
    tail window at slots 79..85, keeps the slot numbers it runs at, because a slot's
    delay offset is the GPR of the same number."""

    def __init__(
        self,
        name: str,
        words: list[int],
        texts: list[str],
        source: str,
        kind: str,
        gpr_seed: list[int] | None = None,
        first_slot: int = 0,
        fragment: bool = False,
    ) -> None:
        if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name) or name in CASE_RESERVED:
            raise SystemExit(f"{name!r} is not a usable C identifier for a case")
        self.name = name
        self.kind = kind
        self.uid = f"dp4_lift_{name}"
        self.state = f"{self.uid}_state"
        self.words = words
        self.fragment = fragment
        self.slots = [
            Slot(first_slot + index, word) for index, word in enumerate(words)
        ]
        self.texts = texts
        self.source = source
        self.gpr_seed = gpr_seed
        self.function_name: str | None = None
        self.states, self.passes = CASE_RUNS[kind]
        digest = hashlib.sha256(b"".join(word_bytes(word) for word in words))
        self.digest = digest.hexdigest()[:16]

    @property
    def pass_name(self) -> str:
        """The name the generated function is declared and defined with."""
        return self.function_name or f"{self.uid}_pass"


class Lifter:
    """Emits the C for one case, tracking which helpers it needs."""

    def __init__(self, case: Case) -> None:
        self.case = case
        self.u = case.uid
        self.s = case.state
        self.fixed_memsiz = not any(
            REG_MEMSIZ in slot.alu_writes or REG_MEMSIZ in slot.mac_writes
            for slot in case.slots
        )

    @property
    def function(self) -> str:
        """The generated function's name, unless the case names its own."""
        return self.case.pass_name

    def memsiz(self) -> str:
        return "memsiz" if self.fixed_memsiz else "dp4_esp_memsiz_decode(st->memsiz)"

    def read(self, reg: int) -> str:
        """read_reg(): a 24-bit operand, sign-extended where the core's int16_t
        and int8_t shifts leave the word above bit 23 set."""
        if reg < 0xC0:
            return f"(int32_t)dp4_esp_word((uint32_t)st->gpr[0x{reg:02x}])"
        if reg in SER_FIELDS:
            return f"((int32_t)st->{SER_FIELDS[reg]} * 256)"
        if reg == REG_MACL:
            return "dp4_esp_read_macl(st)"
        if reg == REG_MACH:
            return "dp4_esp_read_mach(st)"
        if reg == REG_MEMSIZ:
            return "((int32_t)st->dil * 256)"
        if reg == REG_DLENGTH:
            return "(int32_t)st->dlength"
        if reg == REG_ABASE:
            return "(int32_t)st->abase"
        if reg == REG_BBASE:
            return "(int32_t)st->bbase"
        if reg == REG_DBASE:
            return "(int32_t)st->dbase"
        if reg == REG_SIGREG:
            return "(int32_t)st->sigreg"
        if reg == REG_CCR:
            return "dp4_esp_cc_word(st->ccr)"
        if reg == REG_CMR:
            return "dp4_esp_cc_word(st->cmr)"
        if reg == 252:
            return "0x00ffffff"
        if reg == 253:
            return "0x00800000"
        if reg == 254:
            return "0x007fffff"
        if reg == 255:
            return "0"
        return "0"

    def store(self, reg: int, value: str) -> list[str]:
        """write_reg() for one constant register number."""
        word = f"dp4_esp_word((uint32_t)({value}))"
        if reg < 0xC0:
            return [f"st->gpr[0x{reg:02x}] = dp4_esp_sext24((uint32_t)({value}));"]
        if reg in SER_FIELDS:
            return [
                f"st->{SER_FIELDS[reg]} = dp4_esp_sext16((uint32_t)({value}) >> 8u);"
            ]
        if reg == REG_MACL:
            return [
                f"st->mac = dp4_esp_sext48(((uint64_t)st->mac & 0xffffff000000ull) | (uint64_t){word});"
            ]
        if reg == REG_MACH:
            high = f"((uint64_t)st->mac & 0x00ffffffull) | ((uint64_t){word} << 24u)"
            return [f"st->mac = dp4_esp_sext48({high});", "st->mac_overflow = 0;"]
        if reg == REG_MEMSIZ:
            return [f"dp4_esp_write_memsiz(st, (uint32_t)({value}));"]
        if reg == REG_DLENGTH:
            return [f"st->dlength = {word};"]
        if reg == REG_ABASE:
            return [f"st->abase = {word};"]
        if reg == REG_BBASE:
            return [f"st->bbase = {word};"]
        if reg == REG_DBASE:
            return [f"st->dbase = {word};"]
        if reg == REG_SIGREG:
            return [f"st->sigreg = {word};"]
        if reg == REG_CCR:
            return [
                f"st->ccr = (uint8_t)(((uint32_t)({value}) >> 16u) & DP4_ESP_CC_MASK);"
            ]
        if reg == REG_CMR:
            mask = "(DP4_ESP_CC_MASK | DP4_ESP_CC_NOT)"
            return [f"st->cmr = (uint8_t)(((uint32_t)({value}) >> 16u) & {mask});"]
        return []

    def operand(self, path: int, reg: int) -> str:
        return self.read(reg) if path & PATH_REG else "((int32_t)st->dil * 256)"

    def alu_result(self, slot: Slot) -> list[str]:
        """The core's alu_operation() for one op, as statements over alu_a/alu_b."""
        if slot.op in (0x0, 0x1):  # ADD, SUB: saturate against operand A's sign
            raw = "dp4_esp_add_raw" if slot.op == 0x0 else "dp4_esp_sub_raw"
            return [
                f"int32_t const result = dp4_esp_alu_saturate({raw}(alu_a, alu_b, &flags),",
                "    &flags, (alu_a & 0x00800000) != 0);",
            ]
        if slot.op == 0x2:  # ADDU
            return ["int32_t const result = dp4_esp_add_raw(alu_a, alu_b, &flags);"]
        if slot.op == 0x3:  # SUBU
            return ["int32_t const result = dp4_esp_sub_raw(alu_a, alu_b, &flags);"]
        if slot.op == CMP_OP:  # the flags of A - B, and no result written
            return ["dp4_esp_sub_raw(alu_a, alu_b, &flags);"]
        if slot.op in (0x5, 0x6, 0x7):  # AND, OR, XOR
            symbol = {0x5: "&", 0x6: "|", 0x7: "^"}[slot.op]
            return [
                f"int32_t const result = alu_a {symbol} alu_b;",
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_N, (result & 0x00800000) != 0);",
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_Z, result == 0);",
            ]
        if slot.op == 0x8:  # ABS
            return [
                "dp4_esp_result const abs = dp4_esp_abs((uint32_t)alu_b, flags);",
                "int32_t const result = (int32_t)abs.value;",
                "flags = abs.ccr;",
            ]
        if slot.op == 0x9:  # MOV
            return ["int32_t const result = alu_b;"]
        if slot.op in (0xA, 0xB):  # ASL2, ASL8
            shift = 2 if slot.op == 0xA else 8
            return [
                f"dp4_esp_result const asl = dp4_esp_asl((uint32_t)alu_b, {shift}u, flags);",
                "int32_t const result = (int32_t)asl.value;",
                "flags = asl.ccr;",
            ]
        if slot.op == 0xC:  # LS15
            return [
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_N, false);",
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_C, (alu_b & 0x00800000) != 0);",
                "int32_t const result = (int32_t)(((uint32_t)alu_b << 15u) & 0x007fffffu);",
            ]
        if slot.op == 0xD:  # DIFF
            return [
                "int32_t const result = dp4_esp_sub_raw(0x007fffff, alu_b, &flags);"
            ]
        if slot.op == 0xE:  # ASR
            return [
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_N, (alu_b & 0x00800000) != 0);",
                "flags = dp4_esp_ccr_set(flags, DP4_ESP_CC_C, (alu_b & 1) != 0);",
                "int32_t const result = dp4_esp_asr(alu_b);",
            ]
        # END: the stale write-back slot 0 performs, which the core turns into 0.
        return ["int32_t const result = 0;"]

    def emit_mac_write(self, slot: Slot) -> list[str]:
        register = bool(slot.mac_dst & PATH_REG) and bool(self.store(slot.creg, "0"))
        delay = bool(slot.mac_dst & PATH_DELAY)
        lines = [
            "if (mac_pending != 0u) {",
            "  dp4_esp_mac mac = {st->mac, st->mac_overflow};",
            (
                "  mac = dp4_esp_mac_step(mac, (uint32_t)mac_c, (uint32_t)mac_d,"
                f" dp4_esp_mac_shift(st->sigreg), {'true' if slot.accumulate else 'false'});"
            ),
            "  st->mac = mac.acc;",
            "  st->mac_overflow = mac.overflow;",
        ]
        if register or delay:
            # read_reg(MACH) of the result the core latched before any of the
            # writes below, one of which may change the accumulator itself.
            lines.append("  int32_t const result = dp4_esp_read_mach(st);")
        if register:
            lines += [f"  {line}" for line in self.store(slot.creg, "result")]
        if delay:
            lines.append("  dp4_esp_dol_push(st, result);")
        lines.append("}")
        return lines

    def alu_write_visible(self, slot: Slot) -> bool:
        """Whether writing this slot's ALU result changes anything at all. With no
        register and no delay destination, only a flag it touches can."""
        if slot.op == CMP_OP or slot.alu_dst & PATH_DELAY:
            return True
        if (slot.alu_dst & PATH_REG) and self.store(slot.areg, "result"):
            return True
        return slot.alu_update_ccr and slot.op not in (0x9, END_OP)

    def emit_alu_write(self, slot: Slot) -> list[str]:
        if not self.alu_write_visible(slot):
            return []
        register = []
        if slot.op != CMP_OP and slot.alu_dst & PATH_REG:
            register = self.store(slot.areg, "result")
        # The CCR write-back runs after the register write, so a result the
        # instruction also stored in CCR or CMR never survives.
        flags_write = slot.alu_update_ccr and (
            slot.op not in (0x9, END_OP) or bool(register)
        )
        lines = ["if (alu_pending != 0u) {"]
        if slot.op not in (0x9, END_OP) or flags_write:
            lines.append("  uint8_t flags = st->ccr;")
        lines += [f"  {line}" for line in self.alu_result(slot)]
        if slot.op != CMP_OP:
            lines += [f"  {line}" for line in register]
            if slot.alu_dst & PATH_DELAY:
                lines.append("  dp4_esp_dol_push(st, result);")
            if not register and not slot.alu_dst & PATH_DELAY:
                lines.append("  (void)result;")
        if flags_write:
            lines.append("  st->ccr = flags;")
        lines.append("}")
        return lines

    def address(self, slot: Slot) -> str:
        offset = f"(uint32_t)st->gpr[0x{slot.index:02x}]"
        memsiz = self.memsiz()
        if slot.access == RAM_DELAY:
            return f"dp4_esp_delay_address(st->dbase, {offset}, st->dlength, {memsiz})"
        if slot.access == RAM_TABLE_A:
            return f"dp4_esp_table_address(st->abase, {offset}, {memsiz})"
        if slot.access == RAM_TABLE_B:
            return f"dp4_esp_table_address(st->bbase, {offset}, {memsiz})"
        return f"({offset} & 0x00fffff0u)"

    def emit_commit(self, slot: Slot, note: str | None = None) -> list[str]:
        """The write-back of one slot's results, which the slot after it performs.

        A pass fragment hands this to whoever runs next: the body of a two-part pass
        finishes it for its last slot, and the tail window starts without one."""
        lines = [
            note
            or f"  /* the write-back of slot {slot.index:03d}, which the tail window's first"
            " slot performs */",
            "  {",
        ]
        lines += [f"    {line}" for line in self.emit_mac_write(slot)]
        lines += [f"    {line}" for line in self.emit_alu_write(slot)]
        lines.append("  }")
        return lines

    def emit_slot(
        self, index: int, commit: bool = True, commit_call: str | None = None
    ) -> list[str]:
        slot = self.case.slots[index]
        pending = self.case.slots[index - 1] if index > 0 else self.case.slots[-1]
        text = self.case.texts[index]
        lines = [f"  /* slot {slot.index:03d}: {text} */", "  {"]
        lines.append("    dp4_esp_ram_cycle const ram_pp = ram_p;")
        lines.append("    ram_p = ram;")
        lines.append("    dp4_esp_ram_fetch(st, ram_pp, delay);")
        lines.append(f"    ram.address = {self.address(slot)};")
        lines.append(f"    ram.cycle = {slot.cycle}u;")
        lines.append(f"    ram.io = {int(slot.io)}u;")
        if commit_call is not None:
            lines.append(f"    {commit_call}(st);")
        elif commit:
            lines += [f"    {line}" for line in self.emit_mac_write(pending)]
        lines.append(f"    mac_c = {self.operand(slot.mac_src, slot.creg)};")
        lines.append(f"    mac_d = {self.read(slot.dreg)};")
        if commit:
            lines += [f"    {line}" for line in self.emit_alu_write(pending)]
        if slot.skippable:
            skip = "dp4_esp_skips(st->ccr, st->cmr) ? 1u : 0u"
            lines.append(f"    uint8_t const {slot.skip_var} = {skip};")
        lines.append(f"    mac_pending = {slot.mac_write_result};")
        lines.append(f"    alu_pending = {slot.alu_write_result};")
        if slot.op == END_OP:
            lines.append("    st->dbase = dp4_esp_dbase_step(")
            lines.append(f"        st->dbase, st->dlength, {self.memsiz()});")
        else:
            if slot.operands == 2:
                lines.append(f"    alu_a = {self.operand(slot.alu_src, slot.areg)};")
                lines.append(f"    alu_b = {self.read(slot.breg)};")
            elif slot.operands == 1:
                lines.append(f"    alu_b = {self.operand(slot.alu_src, slot.breg)};")
        lines.append("    dp4_esp_ram_finish(st, ram_p, delay);")
        lines.append("  }")
        return lines

    def emit_pass(
        self,
        first_commit: bool = True,
        trailing_commit: bool = False,
        pending_commit: str | None = None,
    ) -> list[str]:
        """The case's slots, or a fragment of one.

        `first_commit` writes back the results of the slot before the case's first one,
        which a fragment takes from whoever ran before it. `trailing_commit` writes back
        the last slot's own results, which the code that runs after this fragment
        performs. `pending_commit` names a function that writes back the results of the
        slot before the case's first one instead, for a fragment whose predecessor is
        not the same program from frame to frame."""
        lines = [
            f"void {self.function}({self.s} *restrict st, int16_t *restrict delay) {{"
        ]
        if self.fixed_memsiz:
            lines.append(
                "  dp4_esp_memsiz const memsiz = dp4_esp_memsiz_decode(st->memsiz);"
            )
        lines.append("  int32_t alu_a = st->alu_a_value;")
        lines.append("  int32_t alu_b = st->alu_b_value;")
        lines.append("  uint8_t alu_pending = st->alu_write_result;")
        lines.append("  int32_t mac_c = st->mac_c_value;")
        lines.append("  int32_t mac_d = st->mac_d_value;")
        lines.append("  uint8_t mac_pending = st->mac_write_result;")
        lines.append("  dp4_esp_ram_cycle ram;")
        lines.append("  ram.address = st->ram_address;")
        lines.append("  ram.cycle = st->ram_cycle;")
        lines.append("  ram.io = st->ram_io;")
        lines.append("  dp4_esp_ram_cycle ram_p;")
        lines.append("  ram_p.address = st->ram_address_prev;")
        lines.append("  ram_p.cycle = st->ram_cycle_prev;")
        lines.append("  ram_p.io = st->ram_io_prev;")
        lines.append("")
        for index in range(len(self.case.slots)):
            lines += self.emit_slot(
                index,
                commit=first_commit or index > 0,
                commit_call=pending_commit if index == 0 else None,
            )
            lines.append("")
        if trailing_commit:
            lines += self.emit_commit(self.case.slots[-1])
            lines.append("")
        lines.append("  st->alu_a_value = alu_a;")
        lines.append("  st->alu_b_value = alu_b;")
        lines.append("  st->alu_write_result = alu_pending;")
        lines.append("  st->mac_c_value = mac_c;")
        lines.append("  st->mac_d_value = mac_d;")
        lines.append("  st->mac_write_result = mac_pending;")
        lines.append("  st->ram_address = ram.address;")
        lines.append("  st->ram_cycle = ram.cycle;")
        lines.append("  st->ram_io = ram.io;")
        lines.append("  st->ram_address_prev = ram_p.address;")
        lines.append("  st->ram_cycle_prev = ram_p.cycle;")
        lines.append("  st->ram_io_prev = ram_p.io;")
        lines.append("}")
        return lines

    def implementation(
        self,
        *,
        include_image: bool = True,
        first_commit: bool = True,
        trailing_commit: bool = False,
        pending_commit: str | None = None,
    ) -> str:
        parts = ["/*\n", "\n".join(documentation(self.case)), "\n */\n\n"]
        if include_image:
            parts.append(f"const uint32_t {self.u}_slots = {len(self.case.words)}u;\n")
            parts.append(
                f"\n/* The instruction image, one 48-bit word per slot. */\n"
                f"const uint64_t {self.u}_words[{len(self.case.words)}] = {{\n"
            )
            for slot in self.case.slots:
                text = self.case.texts[slot.index]
                parts.append(f"    0x{slot.word:012x}ull, /* {text} */\n")
            parts.append("};\n\n")
        parts.extend(
            line + "\n"
            for line in self.emit_pass(
                first_commit=first_commit,
                trailing_commit=trailing_commit,
                pending_commit=pending_commit,
            )
        )
        return "".join(parts)


def analysis(case: Case) -> list[str]:
    """The per-register read/write table and the wrap-up note for the .c header."""
    reads: dict[int, set[int]] = {}
    writes: dict[int, set[int]] = {}
    delay_writes: list[int] = []
    for slot in case.slots:
        for reg in slot.alu_reads + slot.mac_reads:
            reads.setdefault(reg, set()).add(slot.index)
        for reg in slot.alu_writes + slot.mac_writes:
            writes.setdefault(reg, set()).add(slot.index)
        writes_delay = (slot.op != CMP_OP and slot.alu_dst & PATH_DELAY) or (
            slot.mac_dst & PATH_DELAY
        )
        if writes_delay:
            delay_writes.append(slot.index)

    never = len(case.slots) + 1
    lines = [
        " * Register use in one pass. A write in slot s reaches a read in slot s+1 or",
        " * later, so a register whose first read comes before its first write is an",
        " * input: from the host, or left behind by the previous pass.",
        " *",
    ]
    for reg in sorted(set(reads) | set(writes)):
        first_read = min(reads.get(reg, {never}))
        first_write = min(writes.get(reg, {never}))
        mark = "input" if first_read <= first_write else "     "
        lines.append(
            f" *   {mark} {register_name(reg):10s} read {slot_ranges(reads.get(reg, ())):24s}"
            f" write {slot_ranges(writes.get(reg, ()))}"
        )
    lines.append(" *")
    if delay_writes:
        lines.append(f" * Delay RAM is written by slots {slot_ranges(delay_writes)}.")
    else:
        lines.append(" * Delay RAM is never written.")
    lines.append(" *")
    if case.fragment:
        lines.append(
            " * In flight when the fragment ends, completed by the code after it:"
        )
    else:
        lines.append(" * In flight when the pass ends, completed in the next pass:")
    last = case.slots[-1]
    previous = case.slots[-2] if len(case.slots) > 1 else case.slots[-1]
    for slot, which in ((last, "multiplier"), (last, "ALU")):
        if which == "multiplier":
            reaches, name = slot.mac_dst, slot.creg
        else:
            reaches, name = (slot.alu_dst if slot.op != CMP_OP else 0), slot.areg
        if not reaches:
            continue
        where = register_name(name) if reaches & PATH_REG else ""
        if (reaches & PATH_REG) and not accepted_register(name):
            where += " (a write the core drops)"
        if reaches & PATH_DELAY:
            where = f"{where} and the delay line" if where else "the delay line"
        lines.append(f" *   the {which} result of slot {slot.index:02d} to {where}")
    after = "the slot after it" if case.fragment else "slot 0"
    if previous.cycle != RAM_WRITE:
        lines.append(
            f" *   the RAM cycle of slot {previous.index:02d}: {RAM_OUTCOME[previous.cycle]},"
            f" so {after} loads from it"
        )
    else:
        lines.append(
            f" *   the RAM cycle of slot {previous.index:02d}: a write, so {after} loads no DIL"
        )
    lines.append(
        f" *   the RAM cycle of slot {last.index:02d}: {RAM_OUTCOME[last.cycle]},"
        f" {RAM_WRAP[last.cycle]} at slot {case.slots[0].index if case.fragment else 0}"
    )
    return lines


def documentation(case: Case) -> list[str]:
    first = case.slots[0].index
    last = case.slots[-1].index
    opening = (
        [
            f" * {case.pass_name}: slots {first}..{last} of one ESP pass.",
            " *",
            f" * Generated by reverse_engineering/esp2c.py from {case.source};",
            f" * instruction image sha256 {case.digest}.. Do not edit.",
            " *",
            " * This is a fragment of a pass, not a whole one: the results of the slot",
            " * before it are written back by the code that runs first, and its own are",
            " * written back by the code that runs next. The pipeline registers travel in",
            " * the state, so the two halves are one pass.",
            " *",
        ]
        if case.fragment
        else [
            f" * {case.pass_name}: one ESP pass of {case.name}.",
            " *",
            f" * Generated by reverse_engineering/esp2c.py from {case.source};",
            f" * instruction image sha256 {case.digest}.. Do not edit.",
            " *",
            f" * The pass runs slots 0..{last}; slot {last} is END and the ESP restarts at",
            " * slot 0, so one pass is one audio frame.",
        ]
    )
    return [
        *opening,
        " * Every constant of the instruction",
        " * words is folded into the code: register numbers, operand select, ALU op,",
        " * shifts, and the skip, accumulate and RAM-control bits. Only the state and",
        " * the skip condition are left to run time.",
        " *",
        " * The arithmetic and the pipeline order are the extracted core's",
        " * (reverse_engineering/harness/mame/es5510.cpp). At slot N: the RAM cycle of",
        " * slot N-2 lands in DIL, slot N's RAM address is generated, slot N-1's",
        " * multiplier result is written, slot N's multiplier operands are read, slot",
        " * N-1's ALU result and CCR are written, slot N's skip is evaluated from that",
        " * CCR and CMR, slot N's ALU operands are read, and slot N-1's RAM cycle stores",
        " * DOL[0] and ejects it.",
        " *",
        " * ALU operands keep the bits above bit 23 that a sign-extending register read",
        " * leaves, which is what lets the core's carry test see bit 24, so the ALU",
        " * helpers below are the core's own. src/dp4_esp_math.h supplies the",
        " * multiplier, MEMSIZ decoding, delay and table addressing, DIL and DOL",
        " * conversion, the skip condition, and the ops whose operands it normalises the",
        " * way the core does.",
        " *",
        " * delay[] is the delay line: 1<<16 words, addressed as the core addresses it.",
        " * That bounds every delay and table address below 1<<16 as long as MEMSIZ keeps",
        " * the address LSB at bit 8 or above, which the DP/4's $0000ff does.",
        " * shortcut: a 64K-word line, so an image that writes MEMSIZ below $0000ff",
        " * would alias it; upgrade to the core's 1 MiB line when one does.",
        " *",
        *analysis(case),
        " *",
    ]


def header_text(case: Case) -> str:
    guard = f"{case.uid.upper()}_H"
    return "".join(
        [
            (
                "/* One ES5510 pass of the program this header was generated for. The\n"
                " * translation unit's header comment describes the image, the state and\n"
                " * the folded pipeline. Zero the state before the first pass: that is the\n"
                " * core's power-on pipeline. `delay` is the delay line, 1<<16 words. */\n"
            ),
            f"#ifndef {guard}\n#define {guard}\n\n",
            '#include "dp4_esp_state.h"\n\n',
            '#ifdef __cplusplus\nextern "C" {\n#endif\n',
            f"typedef dp4_esp_state {case.state};\n\n",
            f"extern const uint32_t {case.uid}_slots;\n",
            f"extern const uint64_t {case.uid}_words[{len(case.words)}];\n\n",
            f"void {case.uid}_pass({case.state} *state, int16_t *delay);\n\n",
            "#ifdef __cplusplus\n}\n#endif\n\n",
            f"#endif /* {guard} */\n",
        ]
    )


def load_image(path: Path) -> list[int]:
    data = path.read_bytes()
    if not data or len(data) % WORD_BYTES:
        raise SystemExit(
            f"{path}: {len(data)} bytes is not a whole number of instruction words"
        )
    words = [
        int.from_bytes(data[at : at + WORD_BYTES], "big")
        for at in range(0, len(data), WORD_BYTES)
    ]
    if len(words) > MAX_SLOTS:
        raise SystemExit(
            f"{path}: {len(words)} slots, the program counter stops at {MAX_SLOTS}"
        )
    return words


def pass_length(words: list[int]) -> int:
    """Slots in one pass: slot 0 up to the first END, which restarts the core."""
    for index, word in enumerate(words):
        if (word >> 12) & 0xF == END_OP:
            return index + 1
    raise SystemExit("the image has no END, so nothing restarts it")


def resolve_unidasm(value: str) -> str:
    candidate = Path(value).expanduser()
    if candidate.is_file():
        return str(candidate.resolve())
    found = shutil.which(value)
    if found is None:
        raise SystemExit(
            f"--unidasm {value!r}: no such executable, needed for the slot comments"
        )
    return found


def disassemble(exe: str, images: list[list[int]]) -> list[list[str]]:
    """unidasm's text for every slot of every image, from one pass over one blob."""
    blob = b"".join(word_bytes(word) for image in images for word in image)
    total = sum(len(image) for image in images)
    with tempfile.NamedTemporaryFile("wb", suffix=".bin", delete=False) as stream:
        stream.write(blob)
        listing = stream.name
    try:
        done = subprocess.run(
            [exe, listing, "-arch", "es5510", "-basepc", "0x0"],
            capture_output=True,
            text=True,
            check=False,
        )
    finally:
        Path(listing).unlink()
    if done.returncode != 0:
        raise SystemExit(f"{exe}: {done.stderr.strip() or 'disassembly failed'}")
    texts = [
        match.group(1)
        for match in map(LISTING_LINE.match, done.stdout.splitlines())
        if match
    ]
    if len(texts) != total:
        raise SystemExit(f"{exe}: {len(texts)} disassembled slots, {total} expected")
    out = []
    at = 0
    for image in images:
        out.append(texts[at : at + len(image)])
        at += len(image)
    return out


def encode_slot(
    op: int,
    a: int,
    b: int,
    c: int,
    d: int,
    sel: int,
    skippable: bool,
    accumulate: bool,
    ram: int,
) -> int:
    return (
        (d << 40)
        | (c << 32)
        | (b << 24)
        | (a << 16)
        | (op << 12)
        | (sel << 8)
        | (int(skippable) << 7)
        | (int(accumulate) << 6)
        | (ram << 3)
    )


def random_words(rng: random.Random, slots: int) -> list[int]:
    """A random but encodable program: END only in the last slot.

    shortcut: no write of MEMSIZ, which could move the delay address LSB below bit
    8 and alias the caller's 64K-word line; drop this once the line grows."""

    def write_target() -> int:
        reg = rng.randrange(0, 256)
        return REG_MEMSIZ - 1 if reg == REG_MEMSIZ else reg

    def word(op: int) -> int:
        return (
            (rng.randrange(0, 256) << 40)  # D operand
            | (write_target() << 32)  # C operand, the multiplier's destination
            | (rng.randrange(0, 256) << 24)  # B operand
            | (write_target() << 16)  # A operand, the ALU's destination
            | (op << 12)
            | (rng.randrange(0, 16) << 8)
            | (rng.randrange(0, 2) << 7)
            | (rng.randrange(0, 2) << 6)
            | (rng.randrange(0, 8) << 3)
        )

    return [word(rng.randrange(0, END_OP)) for _ in range(slots - 1)] + [word(END_OP)]


# The registers a biased program draws its operands from: the scratch words the
# real images use, the serial words, and the special registers whose single write
# moves the addressing, the multiplier shift, the skip mask or the flags mid-pass.
# MEMSIZ stays out for the same reason the uniform family leaves it out.
BIAS_REGISTERS = (
    *range(0x30),
    0x60, 0x61, 0x63, 0x64, 0x71, 0x72, 0x73, 0x74, 0x78, 0x79, 0x7C, 0x7D, 0x80,
    0x81, 0x8D, 0x90, 0xA0, 0xB0, 0xBF,
    REG_SER0R, REG_MACL, REG_MACH, REG_DLENGTH, REG_ABASE, REG_BBASE, REG_DBASE,
    REG_SIGREG, REG_CCR, REG_CMR, 252, 253, 254, 255,
)  # fmt: skip

# MOV sources that stage a known word into CMR or CCR when they are the operand.
# MINUS1 and MAX both mask to $3c, ZERO and MIN to $00; a GPR carries whatever the
# check seeded it with, which is where the NOT-only masks come from.
BIAS_MASKS = (252, 254, 255, 253, 0x00, 0x01)


# How often a biased slot takes each operand-select path: the multiplier writing
# the delay line is what the real images do most, the ALU reading DIL after it.
BIAS_SELECT_WEIGHTS = (6, 34, 8, 4, 4, 12, 2, 8, 4, 4, 4, 2, 2, 2, 2, 2)


def biased_words(rng: random.Random, slots: int) -> list[int]:
    """A random program shaped like the real images, not uniformly random.

    Algorithms 48 and 26 (fast_pitch_shift, pitch_shifter) put a dense skip bit in
    front of this pipeline: CMP sets the flags the next slots test, MOV stages a new
    CMR, an ALU write feeds the very next slot's multiplier, accumulate chains run
    several slots, and delay writes, DOL pushes and table reads sit under the skip.
    Every motif below is one of those shapes; the uniform family almost never spells
    them out. Same MEMSIZ rule as random_words."""

    def register() -> int:
        return rng.choice(BIAS_REGISTERS)

    words: list[int] = []
    gated = 0  # slots still riding on the flags a CMP just set
    chain = 0  # slots left in an accumulate chain
    written = -1  # the register the previous slot's ALU wrote, -1 for none

    while len(words) < slots - 1:
        left = slots - 1 - len(words)
        if gated <= 0 and chain <= 0 and left > 2 and rng.random() < 0.2:
            # CMP writes no result, only the CCR the slots below it test.
            words.append(
                encode_slot(
                    CMP_OP,
                    register(),
                    register(),
                    register(),
                    register(),
                    0,
                    skippable=rng.random() < 0.2,
                    accumulate=False,
                    ram=RAM_READ,
                )
            )
            gated = rng.randint(1, 3)
            written = -1
            continue

        if chain <= 0 and rng.random() < 0.1:
            chain = rng.randint(2, 5)
        op = rng.choices(
            (0x0, 0x1, 0x2, 0x3, 0x5, 0x6, 0x7, 0x8, 0x9, 0xA, 0xB, 0xC, 0xD, 0xE),
            (18, 18, 8, 8, 3, 3, 3, 3, 10, 3, 3, 3, 3, 3),
        )[0]
        sel = rng.choices(range(len(OPERAND_SELECT)), BIAS_SELECT_WEIGHTS)[0]
        a = register()
        # The multiplier reads what the previous slot's ALU wrote, one slot later.
        c = written if written >= 0 and rng.random() < 0.5 else register()
        if rng.random() < 0.15:
            # MOV into CMR or CCR stages a new skip mask or new flags mid-pass.
            op = 0x9
            a = REG_CMR if rng.random() < 0.75 else REG_CCR
            c = rng.choice(BIAS_MASKS)
        words.append(
            encode_slot(
                op,
                a,
                register(),
                c,
                register(),
                sel,
                skippable=gated > 0 or rng.random() < 0.5,
                accumulate=chain > 0,
                ram=rng.choices((RAM_READ, RAM_WRITE, RAM_DUMP), (45, 40, 15))[0],
            )
        )
        written = a if (OPERAND_SELECT[sel][1] & PATH_REG) and op != CMP_OP else -1
        gated = max(gated - 1, 0)
        chain = max(chain - 1, 0)

    words.append(encode_slot(END_OP, 255, 255, 255, 255, 0, False, True, RAM_READ))
    return words


def write_pool(directory: Path, cases: list[Case], groups: int) -> None:
    for case in cases:
        (directory / f"{case.uid}.h").write_text(header_text(case))

    sources = []
    for kinds, family in (
        (("real", "rest"), "real"),
        (("rand",), "rand"),
        (("bias",), "bias"),
    ):
        batch = [case for case in cases if case.kind in kinds]
        if not batch:
            continue
        per_group = max(1, (len(batch) + groups - 1) // groups)
        for index, at in enumerate(range(0, len(batch), per_group)):
            name = f"lift{family}{index:03d}"
            sources.append(name)
            pieces = [
                "/* Generated by reverse_engineering/esp2c.py -- do not edit. */\n\n",
                '#include "dp4_esp_core.h"\n\n',
            ]
            pieces += [
                f'#include "{case.uid}.h"\n' for case in batch[at : at + per_group]
            ]
            for case in batch[at : at + per_group]:
                pieces.append("\n")
                pieces.append(Lifter(case).implementation())
            (directory / f"{name}.c").write_text("".join(pieces))

    write_cases(directory, cases, sources)


def write_cases(directory: Path, cases: list[Case], sources: list[str]) -> None:
    header = [
        "/* Generated by reverse_engineering/esp2c.py -- do not edit. */\n",
        "#ifndef DP4_LIFT_CASES_H\n#define DP4_LIFT_CASES_H\n\n#include <stddef.h>\n\n",
        '#include "dp4_esp_state.h"\n\n',
        '#ifdef __cplusplus\nextern "C" {\n#endif\n',
        """
typedef struct dp4_lift_case {
  const char *name;
  const char *family; /* "real", "rest", "rand" or "bias" */
  uint32_t slots;  /* instructions in one pass */
  uint32_t states; /* data-path seeds the check runs this case from */
  uint32_t passes; /* passes per seed */
  const int32_t *gpr_seed; /* 0xc0 words to seed the GPRs with, or NULL for random */
  const uint64_t *words;
  void (*pass)(dp4_esp_state *state, int16_t *delay);
} dp4_lift_case;

extern const dp4_lift_case dp4_lift_cases[];
extern const size_t dp4_lift_case_count;

""",
        "#ifdef __cplusplus\n}\n#endif\n\n#endif /* DP4_LIFT_CASES_H */\n",
    ]
    (directory / "lift_cases.h").write_text("".join(header))

    source = [
        "/* Generated by reverse_engineering/esp2c.py -- do not edit. */\n\n",
        '#include "lift_cases.h"\n\n',
        "".join(f'#include "{case.uid}.h"\n' for case in cases),
        "\n",
    ]
    for case in cases:
        if case.gpr_seed is None:
            continue
        source.append(
            f"/* The GPRs the loaded program starts from. */\n"
            f"static const int32_t {case.uid}_gpr_seed[0xc0] = {{\n"
            + "".join(
                f"  {', '.join(str(word) for word in case.gpr_seed[at : at + 6])},\n"
                for at in range(0, len(case.gpr_seed), 6)
            )
            + "};\n\n"
        )
    source.append("const dp4_lift_case dp4_lift_cases[] = {\n")
    for case in cases:
        seed = "NULL" if case.gpr_seed is None else f"{case.uid}_gpr_seed"
        source.append(
            f'    {{"{case.name}", "{case.kind}", {len(case.words)}, {case.states},'
            f" {case.passes}, {seed},\n"
            f"     {case.uid}_words, {case.uid}_pass}},\n"
        )
    source.append("};\n\n")
    source.append(
        "const size_t dp4_lift_case_count = sizeof dp4_lift_cases / sizeof dp4_lift_cases[0];\n"
    )
    (directory / "lift_cases.c").write_text("".join(source))

    manifest = ["# Generated by reverse_engineering/esp2c.py -- do not edit.\n"]
    manifest += [
        f"LIFT_GEN_SOURCES += {directory}/{source_name}.c\n" for source_name in sources
    ]
    manifest.append(f"LIFT_GEN_SOURCES += {directory}/lift_cases.c\n")
    (directory / "cases.mk").write_text("".join(manifest))


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "images", nargs="+", help="canonical instruction image, 6 bytes per slot"
    )
    parser.add_argument(
        "--name", help="C identifier for the state type and pass function"
    )
    parser.add_argument("--out", help="the translation unit to write")
    parser.add_argument(
        "--header", help="also write this header and include it from the unit"
    )
    parser.add_argument(
        "--unidasm", default=str(DEFAULT_UNIDASM), help="MAME unidasm binary"
    )
    parser.add_argument("--pool", help="lift a whole check pool into this directory")
    parser.add_argument(
        "--groups", type=int, default=16, help="translation units for --pool"
    )
    parser.add_argument(
        "--random", type=int, default=0, help="random programs for --pool"
    )
    parser.add_argument(
        "--biased", type=int, default=0, help="real-image-shaped random programs"
    )
    parser.add_argument(
        "--rest",
        action="append",
        default=[],
        metavar="NAME:JSON",
        help="a rest dump to lift beside the images: the loaded program and its GPRs",
    )
    parser.add_argument("--seed", type=int, default=1, help="random program seed")
    parser.add_argument(
        "--min-slots", type=int, default=8, help="shortest random program"
    )
    parser.add_argument(
        "--max-slots", type=int, default=MAX_SLOTS, help="longest random program"
    )
    args = parser.parse_args(argv)
    exe = resolve_unidasm(args.unidasm)

    if args.pool:
        if not 1 <= args.min_slots <= args.max_slots <= MAX_SLOTS:
            parser.error(f"random program lengths must lie in 1..{MAX_SLOTS}")
        directory = Path(args.pool)
        directory.mkdir(parents=True, exist_ok=True)
        rng = random.Random(args.seed)
        images = []
        for text in args.images:
            path = Path(text)
            words = load_image(path)
            images.append((path.stem, words[: pass_length(words)], path.name, "real"))
        for index in range(args.random):
            length = rng.randrange(args.min_slots, args.max_slots + 1)
            source = f"random case {index}"
            images.append(
                (f"rand_{index:04d}", random_words(rng, length), source, "rand")
            )
        for index in range(args.biased):
            length = rng.randrange(args.min_slots, args.max_slots + 1)
            source = f"real-image-shaped case {index}"
            images.append(
                (f"bias_{index:04d}", biased_words(rng, length), source, "bias")
            )
        seeds: dict[str, list[int]] = {}
        for entry in args.rest:
            name, _, text = entry.partition(":")
            if not text:
                parser.error(f"--rest {entry}: give NAME:JSON")
            dump = json.loads(Path(text).read_text())
            words = [int(word, 16) for word in dump["instructions"]]
            case_name = f"rest_{name}"
            seeds[case_name] = list(dump["gpr"])
            images.append((case_name, words[: pass_length(words)], text, "rest"))
        texts = disassemble(exe, [image[1] for image in images])
        cases = [
            Case(name, words, slot_texts, source, kind, seeds.get(name))
            for (name, words, source, kind), slot_texts in zip(images, texts)
        ]
        write_pool(directory, cases, args.groups)
        print(f"esp2c: {len(cases)} cases in {args.groups} groups under {directory}")
        return 0

    if not args.name or not args.out:
        parser.error("--name and --out are required outside --pool")
    path = Path(args.images[0])
    words = load_image(path)
    texts = disassemble(exe, [words[: pass_length(words)]])[0]
    case = Case(args.name, words[: pass_length(words)], texts, path.name, "real")
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if args.header:
        header = Path(args.header)
        header.parent.mkdir(parents=True, exist_ok=True)
        header.write_text(header_text(case))
        out.write_text(
            '#include "dp4_esp_core.h"\n\n'
            f'#include "{header.name}"\n\n' + Lifter(case).implementation()
        )
    else:
        out.write_text(
            '#include "dp4_esp_core.h"\n\n'
            f"typedef dp4_esp_state {case.state};\n\n"
            f"extern const uint32_t {case.uid}_slots;\n"
            + f"extern const uint64_t {case.uid}_words[{len(case.words)}];\n"
            + f"void {case.uid}_pass({case.state} *state, int16_t *delay);\n\n"
            + Lifter(case).implementation()
        )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
