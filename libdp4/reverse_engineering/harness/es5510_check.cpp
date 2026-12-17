// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Focused checks for the extracted ES5510 core: host DADR MEMSIZ mapping, the
// HALT restriction on DADR transfers, the skip pipeline across ALU/CMR
// write-back, and DOL truncation toward negative infinity.

#include <cstdint>
#include <cstdio>

// MAME headers expect the framework header first; the extracted core is kept as
// it is upstream and relies on that order.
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
  write_dol(esp, 0x123456);
  write_dadr(esp, 0x123400);

  CHECK(esp.device._dram(0x123) == 0x1234);
  CHECK(esp.device._dram(0x23400) == 0);

  esp.device.host_w(0x14, 0x80); // read select
  write_dadr(esp, 0x123400);
  CHECK(esp.host_read(0x09) == 0x12);
  CHECK(esp.host_read(0x0a) == 0x34);

  // MEMSIZ $00ffff: 65536 words, shift changes to 16 bits.
  esp.device.host_w(0x14, 0x00);
  esp.device.write_reg(kRegMemsiz, 0x00ffff);
  write_dol(esp, 0x567800);
  write_dadr(esp, 0x340000);
  CHECK(esp.device._dram(0x34) == 0x5678);
  CHECK(esp.device._dram(0x340) == 0);
}

void check_host_dadr_requires_halt() {
  esp_machine esp; // device_reset() leaves the core running

  esp.device.write_reg(kRegMemsiz, 0x000fff);
  write_dol(esp, 0x123456);
  write_dadr(esp, 0x123400);
  CHECK(esp.device._dram(0x123) == 0);

  esp.device.host_w(0x14, 0x80);
  write_dadr(esp, 0x123400);
  CHECK(esp.host_read(0x09) == 0x00);

  esp.device.host_w(0x14, 0x00);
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

// Instruction 1 is skippable; instruction 0 writes CMR through MOV.
void check_cmr_write_in_previous_instruction_controls_skip(const char *what, bool ccrMatches,
                                                           int32_t expected) {
  esp_machine esp;
  esp.device.write_reg(0, uint32_t(kFlagZ) << 16);
  esp.device.write_reg(2, 0x000000);
  esp.device.write_reg(3, 0x000abc);
  esp.device.write_reg(kRegCcr, ccrMatches ? (uint32_t(kFlagZ) << 16) : 0);

  esp.program(instruction(kRegCmr, 0, 0, 0, kOpMov, kSelRegOnly),
              instruction(2, 3, 0, 0, kOpMov, kSelRegOnly, true));
  esp.device.run_once();

  CHECK(esp.device.read_reg(kRegCmr) == (uint32_t(kFlagZ) << 16)); // CCR/CMR read left-justified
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

void check_dol_floor_truncation(const char *what, int32_t value, int16_t expected) {
  esp_machine esp;
  esp.device.write_reg(3, value);

  // MOV into the delay line, RAM write cycle at offset gpr[0] = 0.
  esp.program(instruction(0, 3, 0, 0, kOpMov, kSelAluDstDelay, false, kRamWriteDelay),
              kEndInstruction);
  esp.device.run_once();

  check(esp.device._dram(0) == expected, what, __LINE__);
}

} // namespace

int main() {
  std::printf("ES5510 harness checks\n");

  check_host_dadr_memsiz_mapping();
  check_host_dadr_requires_halt();

  check_cmp_in_previous_instruction_controls_skip("CMP in N-1 skips N", true, 0x000000);
  check_cmp_in_previous_instruction_controls_skip("CMP in N-1 runs N without matching CMR", false,
                                                  0x000abc);

  check_cmr_write_in_previous_instruction_controls_skip("MOV to CMR in N-1 skips N", true,
                                                        0x000000);
  check_cmr_write_in_previous_instruction_controls_skip(
      "MOV to CMR in N-1 runs N without matching CCR", false, 0x000abc);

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
