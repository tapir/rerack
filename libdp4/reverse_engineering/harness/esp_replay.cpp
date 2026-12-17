// license:BSD-3-Clause
// copyright-holders:libdp4 harness

#include "esp_replay.h"

namespace dp4 {
namespace {

// A pass is 86 microinstructions at most; the guard only stops a log that
// never reaches an END from hanging a caller.
constexpr int PASS_STEP_LIMIT = 4096;

} // namespace

esp_replay::esp_replay() { m_unit.start(); }

void esp_replay::release() {
  // A write log carries the HALT pin state each write saw, so a log made while the
  // OS held the unit leaves the pin asserted. Between frames the unit runs, and
  // the first clock after the pin goes low restarts it at slot 0 without running
  // an instruction.
  m_unit.set_halt(false);
  if (m_unit.halted())
    m_unit.step();
}

void esp_replay::load(std::span<const esp_host_write> writes) {
  for (const esp_host_write &write : writes)
    m_unit.write(write.offset, write.data, write.halt);
  release();
}

void esp_replay::adopt(esp_unit &source) {
  es5510_device &from = source.device();
  es5510_device &to = m_unit.device();
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot)
    to._instr(slot) = from._instr(slot);
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg)
    to.write_reg(u8(reg), from.read_reg(u8(reg)));
  for (int index = 0; index < 18; ++index) {
    u8 const reg = u8(0xea + index);
    // $F4 writes MEMSIZ and reads DIL, so it cannot round-trip; a load sets it.
    if (reg != 0xf4)
      to.write_reg(reg, from.read_reg(reg));
  }
  for (u32 addr = 0; addr < es5510_device::DRAM_SIZE; ++addr)
    to._dram(int(addr)) = from._dram(int(addr));

  // Start at slot 0 with that state: the $1F halt-enable write with the pin high,
  // then the pin released, which is the chip's own restart and runs no
  // instruction.
  m_unit.write(0x1f, 0x7e, true);
  release();
}

void esp_replay::apply(std::span<const esp_host_write> writes) {
  for (const esp_host_write &write : writes)
    m_unit.write(write.offset, write.data, write.halt);
  release();
}

void esp_replay::frame(s16 in_left, s16 in_right) {
  // A core with no END would read past the core's instruction array, which is
  // the same guard the board applies to its own units.
  if (!m_unit.executable())
    return;

  m_unit.device().ser_w(SER_IN_LEFT, in_left);
  m_unit.device().ser_w(SER_IN_RIGHT, in_right);

  // One pass is the image's END slot plus one instruction. esp_unit's report counts
  // DBASE moves, which the END makes -- but a program that writes DBASE itself makes
  // one too (algorithms 26, 37 and 48 do), so watching the report ends those frames
  // mid-pass and every sample a fixture records is then a frame out.
  int period = 0;
  for (int slot = 0; (slot < ESP_INSTRUCTION_SLOTS) && (period == 0); ++slot) {
    if (((m_unit.instruction(slot) >> 12) & 0x0f) == 0x0f)
      period = slot + 1;
  }
  for (int step = 0; (step < PASS_STEP_LIMIT) && (step < period); ++step)
    m_unit.step();
}

} // namespace dp4
