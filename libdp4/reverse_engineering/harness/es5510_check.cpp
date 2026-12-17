// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Focused checks for ES5510 host transfers, arithmetic and pipeline timing.

#include <cstdint>
#include <cstdio>

// MAME headers expect the framework header first.
#include "emu.h"
#include "es5510.h"

namespace {

constexpr uint8_t kRegMemsiz = 244;
constexpr uint8_t kRegCcr = 250;
constexpr uint8_t kRegCmr = 251;
constexpr uint8_t kRegZero = 255;

constexpr uint8_t kOpCmp = 0x4;
constexpr uint8_t kOpMov = 0x9;
constexpr uint8_t kOpEnd = 0xf;

// Operand select fields (instruction bits 8..11).
constexpr uint8_t kSelRegOnly = 0;     // ALU src/dst REG, MAC src/dst REG
constexpr uint8_t kSelAluDstDelay = 5; // ALU src REG, ALU dst DELAY, MAC src/dst REG

// RAM control fields (instruction bits 3..5).
constexpr uint8_t kRamWriteDelay = 1;

constexpr uint8_t kFlagZ = 0x08;

constexpr uint64_t kEndInstruction = uint64_t(kOpEnd) << 12;

int failureCount = 0;

void check(bool ok, const char *what, int line) {
  std::printf("%s %-58s (es5510_check.cpp:%d)\n", ok ? "ok  " : "FAIL", what, line);
  if (!ok)
    ++failureCount;
}

#define CHECK(expr) check((expr), #expr, __LINE__)

uint64_t instruction(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t op, uint8_t select,
                     bool skip = false, uint8_t ram = 0) {
  return (uint64_t(d) << 40) | (uint64_t(c) << 32) | (uint64_t(b) << 24) | (uint64_t(a) << 16) |
         (uint64_t(op) << 12) | (uint64_t(select) << 8) | (skip ? 0x80 : 0) | (uint64_t(ram) << 3);
}

struct esp_machine {
  machine_config config{};
  address_space bus{};
  es5510_device device;

  esp_machine() : device(config, "esp0", nullptr, 10000000) { device.start_device(); }

  uint8_t host_read(offs_t offset) { return device.host_r(bus, offset); }

  // run_once() steps one instruction before it asserts HALT, so every slot holds
  // END: whichever instruction it lands on, the core ends up halted.
  void halt() {
    for (int i = 0; i < 160; ++i)
      device._instr(i) = kEndInstruction;
    device.run_once();
  }

  void program(uint64_t first, uint64_t second) {
    device._instr(0) = first;
    device._instr(1) = second;
    device._instr(2) = kEndInstruction;
  }
};

void write_dadr(esp_machine &esp, uint32_t dadr) {
  esp.device.host_w(0x10, (dadr >> 8) & 0xff);
  esp.device.host_w(0x11, dadr & 0xff);
  esp.device.host_w(0x0f, (dadr >> 16) & 0xff);
}

void write_dol(esp_machine &esp, uint32_t dol) {
  esp.device.host_w(0x0c, (dol >> 16) & 0xff);
  esp.device.host_w(0x0d, (dol >> 8) & 0xff);
  esp.device.host_w(0x0e, dol & 0xff);
}

void check_host_dadr_memsiz_mapping() {
  esp_machine esp;
  esp.halt();

  // MEMSIZ $000fff: 4096 words, host address shifted right by 12 bits.
  esp.device.write_reg(kRegMemsiz, 0x000fff);
  esp.device.host_w(0x14, 0x7f);
  write_dol(esp, 0x123456);
  write_dadr(esp, 0x123400);

  CHECK(esp.device._dram(0x123) == 0x1234);
  CHECK(esp.device._dram(0x23400) == 0);

  esp.device.host_w(0x14, 0xff);
  write_dadr(esp, 0x123400);
  CHECK(esp.host_read(0x09) == 0x12);
  CHECK(esp.host_read(0x0a) == 0x34);

  // MEMSIZ $00ffff: 256 words, shift changes to 16 bits.
  esp.device.host_w(0x14, 0x7f);
  esp.device.write_reg(kRegMemsiz, 0x00ffff);
  write_dol(esp, 0x567800);
  write_dadr(esp, 0x340000);
  CHECK(esp.device._dram(0x34) == 0x5678);
  CHECK(esp.device._dram(0x340) == 0);
}

void check_host_ram_control() {
  esp_machine esp;
  esp.halt();
  esp.device.write_reg(kRegMemsiz, 0x0000ff);
  esp.device.write_reg(245, 0x0001ff);
  esp.device.write_reg(248, 0x000100);
  esp.device._dram(0) = 11;
  esp.device._dram(1) = 22;
  esp.device._dram(2) = 33;
  esp.device.host_w(0x12, 0x02);
  CHECK((esp.host_read(0x12) & 2) != 0);
  CHECK(esp.device.read_reg(248) == 0x0001ff);
  esp.device.step(1);
  CHECK(esp.device._dram(1) == 0);
  CHECK(esp.device._dram(0) == 11);
  CHECK((esp.host_read(0x12) & 2) != 0);
  esp.device.step(1);
  CHECK(esp.device._dram(0) == 0);
  CHECK(esp.device._dram(2) == 33);
  CHECK(esp.device.read_reg(248) == 0);
  CHECK((esp.host_read(0x12) & 2) == 0);
  esp.device.step(1);
  CHECK(esp.device.read_reg(248) == 0x0001ff);
  esp.device.host_w(0x12, 0x01);
  CHECK((esp.host_read(0x12) & 1) == 1);
  esp.device.step(1);
  CHECK(esp.device.read_reg(248) == 0x0001ff);
  esp.device.host_w(0x12, 0);
  esp.device.step(1);
  CHECK(esp.device.read_reg(248) == 0x0000ff);

  esp.device.host_w(0x12, 0x03);
  esp.device.step(3);
  CHECK(esp.host_read(0x12) == 1);
  CHECK(esp.device.read_reg(248) == 0);

  // External I/O is unconnected, not an alias of delay RAM.
  esp.device._dram(0) = 0x5678;
  esp.device.host_w(0x14, 0x3f);
  write_dol(esp, 0x123400);
  write_dadr(esp, 0);
  CHECK(esp.device._dram(0) == 0x5678);
  esp.device.host_w(0x14, 0xbf);
  write_dadr(esp, 0);
  CHECK(esp.host_read(0x09) == 0);
}

void check_host_dadr_requires_halt() {
  esp_machine esp; // device_reset() leaves the core running

  esp.device.host_w(0x12, 0x02);
  CHECK((esp.host_read(0x12) & 2) == 0);
  esp.device.write_reg(kRegMemsiz, 0x000fff);
  esp.device.host_w(0x14, 0x7f);
  write_dol(esp, 0x123456);
  write_dadr(esp, 0x123400);
  CHECK(esp.device._dram(0x123) == 0);

  esp.device.host_w(0x14, 0xff);
  write_dadr(esp, 0x123400);
  CHECK(esp.host_read(0x09) == 0x00);

  esp.device.host_w(0x14, 0x7f);
  esp.halt();
  write_dadr(esp, 0x123400);
  CHECK(esp.device._dram(0x123) == 0x1234);
}

// Instruction 1 is skippable; instruction 0 writes CCR through CMP.
void check_cmp_in_previous_instruction_controls_skip(const char *what, bool cmrMatches,
                                                     int32_t expected) {
  esp_machine esp;
  esp.device.write_reg(0, 0x000005);
  esp.device.write_reg(1, 0x000005);
  esp.device.write_reg(2, 0x000000);
  esp.device.write_reg(3, 0x000abc);
  esp.device.write_reg(kRegCmr, cmrMatches ? (uint32_t(kFlagZ) << 16) : 0);

  esp.program(instruction(0, 1, 0, 0, kOpCmp, kSelRegOnly),
              instruction(2, 3, 0, 0, kOpMov, kSelRegOnly, true));
  esp.device.run_once();

  check(esp.device.read_reg(2) == expected, what, __LINE__);
  CHECK(esp.device.read_reg(3) == 0x000abc);
}

void check_mov_controls_skip(const char *what, uint8_t target, bool matches, int32_t expected) {
  esp_machine esp;
  esp.device.write_reg(0, uint32_t(kFlagZ) << 16);
  esp.device.write_reg(2, 0x000000);
  esp.device.write_reg(3, 0x000abc);
  esp.device.write_reg(target == kRegCcr ? kRegCmr : kRegCcr,
                       matches ? (uint32_t(kFlagZ) << 16) : 0);

  esp.program(instruction(target, 0, 0, 0, kOpMov, kSelRegOnly),
              instruction(2, 3, 0, 0, kOpMov, kSelRegOnly, true));
  esp.device.run_once();

  CHECK(esp.device.read_reg(target) == (uint32_t(kFlagZ) << 16));
  check(esp.device.read_reg(2) == expected, what, __LINE__);
}

// The multiplier result of the skippable instruction must obey the same skip
// decision its ALU result does.
void check_multiplier_result_uses_corrected_skip(const char *what, bool cmrMatches,
                                                 int32_t expected) {
  esp_machine esp;
  esp.device.write_reg(0, 0x000005);
  esp.device.write_reg(1, 0x000005);
  esp.device.write_reg(6, 0x001000);
  esp.device.write_reg(7, 0x001000);
  esp.device.write_reg(kRegCmr, cmrMatches ? (uint32_t(kFlagZ) << 16) : 0);

  // ALU: MOV ZERO,ZERO (no effect); multiplier: r6 x r7 written back to r6.
  esp.program(instruction(0, 1, 0, 0, kOpCmp, kSelRegOnly),
              instruction(kRegZero, kRegZero, 6, 7, kOpMov, kSelRegOnly, true));
  esp.device.run_once();

  check(esp.device.read_reg(6) == expected, what, __LINE__);
}

void check_alu_flags() {
  const auto flags = [](uint8_t op, uint8_t src, int32_t a, int32_t b, uint8_t before = 0) {
    esp_machine esp;
    esp.device.write_reg(1, a);
    esp.device.write_reg(src, b);
    esp.device.write_reg(kRegCcr, uint32_t(before) << 16);
    esp.program(instruction(1, src, kRegZero, kRegZero, op, kSelRegOnly), kEndInstruction);
    esp.device.run_once();
    return (uint32_t(esp.device.read_reg(kRegCcr)) >> 16) & 0xff;
  };
  constexpr uint8_t carry = 0x40;
  constexpr uint8_t ser0l = 235;
  CHECK(flags(0x2, ser0l, 0x100, -256) == (carry | kFlagZ));
  CHECK(flags(0x7, ser0l, 0xffff00, -256) == kFlagZ);
  CHECK(flags(kOpCmp, 2, 0, 0) == (carry | kFlagZ));
  CHECK(flags(0x8, 2, 0, 1, kFlagZ) == kFlagZ);
  CHECK(flags(0x8, 2, 0, -1) == carry);
  CHECK(flags(0xa, 2, 0, 1, carry) == carry);
  CHECK(flags(0xb, 2, 0, 0x10000) == 0x20);
  CHECK(flags(0xc, 2, 0, 0x100) == carry);
  CHECK(flags(0xc, 2, 0, 0x800000) == 0);
}

void check_macl_preserves_guards() {
  esp_machine esp;
  constexpr uint8_t macl = 242;
  constexpr uint8_t mach = 243;
  // -1 * -1 at shift 1 is +1, just above the positive rail.
  esp.device.write_reg(249, 0x400000);
  esp.program(instruction(macl, kRegZero, 253, 253, kOpMov, kSelRegOnly), kEndInstruction);
  esp.device.run_once();
  CHECK(esp.device.read_reg(mach) == 0x7fffff);
  CHECK(esp.device.read_reg(macl) == 0xffffff);
}

void check_halt_empties_dol(bool immediate) {
  esp_machine esp;
  esp.device.write_to_dol(0x123400);
  esp.program(instruction(kRegZero, 0, 0, 0, kOpMov, kSelRegOnly), kEndInstruction);
  esp.device.step(1);
  CHECK(esp.host_read(0x16) == 1);
  esp.device.set_HALT(true);
  if (immediate)
    esp.device.host_w(0x1f, 0x7e);
  else
    esp.device.step(1);

  esp.device.write_reg(3, 0x567800);
  esp.program(instruction(0, 3, 0, 0, kOpMov, kSelAluDstDelay, false, kRamWriteDelay),
              kEndInstruction);
  esp.device.run_once();
  CHECK(esp.device._dram(0) == 0x5678);
  CHECK(esp.host_read(0x16) == 1);
  esp.device.step(1);
  CHECK(esp.host_read(0x16) == 2);
  esp.device.set_HALT(false);
  esp.device.step(1);
  CHECK(esp.host_read(0x16) == 0);
}

void check_dol_floor_truncation(const char *what, int32_t value, int16_t expected) {
  esp_machine esp;
  esp.device.write_reg(3, value);

  esp.device.write_reg(245, 1);
  esp.device.write_reg(1, 1);

  // The second store has no new DOL word and must repeat the first.
  esp.program(instruction(0, 3, 0, 0, kOpMov, kSelAluDstDelay, false, kRamWriteDelay),
              instruction(kRegZero, 0, 0, 0, kOpMov, kSelRegOnly, false, kRamWriteDelay));
  esp.device.run_once();

  check(esp.device._dram(0) == expected, what, __LINE__);
  CHECK(esp.device._dram(1) == expected);
}

} // namespace

int main() {
  std::printf("ES5510 harness checks\n");

  check_host_dadr_memsiz_mapping();
  check_host_dadr_requires_halt();
  check_host_ram_control();
  check_halt_empties_dol(false);
  check_halt_empties_dol(true);
  check_alu_flags();
  check_macl_preserves_guards();

  check_cmp_in_previous_instruction_controls_skip("CMP in N-1 skips N", true, 0x000000);
  check_cmp_in_previous_instruction_controls_skip("CMP in N-1 runs N without matching CMR", false,
                                                  0x000abc);

  check_mov_controls_skip("MOV to CMR in N-1 skips N", kRegCmr, true, 0);
  check_mov_controls_skip("MOV to CMR in N-1 runs N without matching CCR", kRegCmr, false, 0xabc);
  check_mov_controls_skip("MOV to CCR in N-1 skips N", kRegCcr, true, 0);
  check_mov_controls_skip("MOV to CCR in N-1 runs N without matching CMR", kRegCcr, false, 0xabc);

  check_multiplier_result_uses_corrected_skip("skipped N leaves the multiplier register", true,
                                              0x001000);
  check_multiplier_result_uses_corrected_skip("unskipped N writes the multiplier register", false,
                                              0x000004);

  check_dol_floor_truncation("DOL of $ffffff stores -1", -1, -1);
  check_dol_floor_truncation("DOL of $ff0001 stores -256", 0xff0001, -256);

  if (failureCount != 0) {
    std::printf("%d check(s) failed\n", failureCount);
    return 1;
  }
  std::printf("all checks passed\n");
  return 0;
}
