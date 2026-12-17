// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Minimal DP/4 board around the extracted HD6303R core and the four extracted
// ES5510 cores: the CPU's own registers and internal RAM, the 32 KiB OS ROM, the
// banked ROM window, external RAM, the ROM bank / ESP halt latch and the four
// ESP host windows. Enough to execute the OS, not a machine driver.

#ifndef HARNESS_HD6303_BOARD_H
#define HARNESS_HD6303_BOARD_H

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The shim must precede the extracted headers: it stands in for the MAME device
// base that m6801.h and es5510.h derive from. Keep them apart so clang-format
// leaves the order alone.
#include "mame/shim/emu.h"

#include "mame/es5510.h"
#include "mame/m6801.h"

namespace dp4 {

// E clock: the main board marks the host crystal 8 MHz and the HD6303R divides
// it by four.
constexpr u32 HOST_XTAL_HZ = 8'000'000;
constexpr u32 E_CLOCK_HZ = HOST_XTAL_HZ / 4;

// The four processors run from the schematic's 10 MHz clock net, three input
// clocks per microinstruction (ESP Specification Rev. 2.4 §4.3.1), so one ESP
// instruction takes 1.5 host E cycles and the host must advance them 5 ESP
// clocks per E cycle.
constexpr u32 ESP_XTAL_HZ = 10'000'000;
constexpr u32 ESP_CLOCKS_PER_INSTRUCTION = 3;
constexpr u32 ESP_CLOCKS_PER_E_CYCLE = ESP_XTAL_HZ / E_CLOCK_HZ;
static_assert((ESP_XTAL_HZ % E_CLOCK_HZ) == 0, "ESP and host clocks must divide exactly");

constexpr offs_t LATCH_ADDR = 0x0600;
constexpr offs_t ROM_WINDOW_START = 0x2000;
constexpr offs_t ROM_WINDOW_END = 0x3FFF;
constexpr offs_t EXT_RAM_START = 0x4000;
constexpr offs_t EXT_RAM_END = 0x7FFF;
constexpr size_t EXT_RAM_SIZE = EXT_RAM_END - EXT_RAM_START + 1;
constexpr offs_t OS_ROM_START = 0x8000;
constexpr offs_t ESP_WINDOW_BASE = 0x0800;
constexpr offs_t ESP_WINDOW_STRIDE = 0x0200;
constexpr offs_t ESP_WINDOW_SIZE = 0x100;
constexpr int ESP_COUNT = 4;
constexpr offs_t ESP_SPAN_START = ESP_WINDOW_BASE;
constexpr offs_t ESP_SPAN_END = ESP_WINDOW_BASE + ESP_COUNT * ESP_WINDOW_STRIDE;

// Instruction slots and GPR slots the host selects address, from the core's own
// opcode and GPR maps.
constexpr int ESP_INSTRUCTION_SLOTS = 0xa0;
constexpr int ESP_GPR_SLOTS = 0xc0;

// Vectors from the OS image, file offset 0x7FF0.
constexpr u16 VECTOR_SCI = 0xfff0;
constexpr u16 VECTOR_OCF = 0xfff4;
constexpr u16 VECTOR_ICF = 0xfff6;
constexpr u16 VECTOR_IRQ1 = 0xfff8;
constexpr u16 VECTOR_SWI = 0xfffc;
constexpr u16 VECTOR_RESET = 0xfffe;

// Emulated time of a number of E cycles.
inline attotime time_of_cycles(s64 cycles) { return attotime::from_hz(E_CLOCK_HZ) * cycles; }

// The six host-visible bytes of an instruction word, most significant first,
// which is the order the OS loader and the canonical images use.
inline std::array<u8, 6> instruction_bytes(u64 word) {
  return {u8(word >> 40), u8(word >> 32), u8(word >> 24), u8(word >> 16), u8(word >> 8), u8(word)};
}

inline u64 instruction_word(std::span<const u8> bytes) {
  u64 word = 0;
  for (u8 byte : bytes)
    word = (word << 8) | byte;
  return word;
}

// One ESP and its host window. The window is the extracted core's own host_w()/
// host_r() port, so the latch registers, the select registers, the DADR path
// through MEMSIZ and the HALT gate are the core's and not a stand-in.
class esp_unit {
public:
  esp_unit() : m_device(m_config, "esp", nullptr, ESP_XTAL_HZ) {}

  void start();

  // A host bus cycle. The HALT pin the board drives from the latch nibble is
  // sampled by the core for this write, as on the chip.
  void write(offs_t offset, u8 data, bool halt_asserted);
  u8 read(offs_t offset);

  void set_halt(bool halt_asserted) { m_device.set_HALT(halt_asserted); }

  // A halted unit still clocks its refresh counter until release at slot 0.
  void step();

  // The core holds 160 instruction slots and indexes a 8-bit program counter
  // into them, so a program with no END would read past the end. The board only
  // advances a unit that has somewhere to stop.
  bool executable();

  u64 instruction(int slot) { return m_device._instr(slot); }
  s64 steps() const { return m_steps; }
  int ends() const { return m_ends; }
  int period() const { return m_period; }
  bool halted() const { return m_halted; }

  // Host traffic the core does not retain: which slots a select $C0/$E0 write
  // landed in, and how many halt-enable writes arrived with HALT asserted.
  bool slot_written(int slot) const { return m_slot_written[slot]; }
  int halt_writes() const { return m_halt_writes; }

  es5510_device &device() { return m_device; }

private:
  machine_config m_config;
  es5510_device m_device;
  std::array<bool, ESP_INSTRUCTION_SLOTS> m_slot_written{};
  // A single knob sweep can execute over four billion microinstructions.
  s64 m_steps = 0;
  s64 m_end_step = 0;
  int m_ends = 0;
  int m_period = 0;
  int m_halt_writes = 0;
  bool m_halted = false;
  bool m_executable = false;
  bool m_rescan = true;
};

// The CPU exposes the register file through these; the extracted core keeps
// them protected, so the harness derives instead of patching it.
class cpu_t : public hd6303r_cpu_device {
public:
  cpu_t(const machine_config &config, u32 clock)
      : hd6303r_cpu_device(config, "hd6303r", nullptr, clock) {}

  u16 pc() const { return m_pc.w.l; }
  u16 ppc() const { return m_ppc.w.l; }
  u16 sp() const { return m_s.w.l; }
  u16 x() const { return m_x.w.l; }
  u16 d() const { return m_d.w.l; }
  u8 cc() const { return m_cc; }
  u8 ram_ctrl() const { return m_ram_ctrl; }
  u8 tcsr() const { return m_tcsr; }
  u16 counter() const { return m_counter.w.l; }
  // The port 1 output latch; bits 2 and 3 are the board's ESPSEL1/ESPSEL2.
  u8 port1() const { return u8(m_port_data[0]); }

  // Everything a booted board needs put back, so a fresh session costs a recall
  // instead of a boot. The timer and interrupt latches are in here because the
  // OS's task switch is driven by the output compare.
  struct state {
    u16 pc = 0;
    u16 ppc = 0;
    u16 sp = 0;
    u16 x = 0;
    u16 d = 0;
    u8 cc = 0;
    u8 ram_ctrl = 0;
    u8 tcsr = 0;
    u8 pending_tcsr = 0;
    u8 p3csr = 0;
    u16 counter = 0;
    u16 output_compare[3] = {};
    u16 input_capture = 0;
    bool pending_isf_clear = false;
  };

  state save() const;
  void load(const state &state);

  // The harness enters firmware routines directly for targeted checks.
  void set_pc(u16 pc) { m_pc.w.l = pc; }
  void set_x(u16 x) { m_x.w.l = x; }
  void set_a(u8 a) { m_d.b.h = a; }
  void set_b(u8 b) { m_d.b.l = b; }
  void set_d(u16 d) { m_d.w.l = d; }
  void set_sp(u16 sp) { m_s.w.l = sp; }
  void set_cc(u8 cc) { m_cc = cc; }
  u16 output_compare() const { return m_output_compare[0].w.l; }
};

struct bus_event {
  s64 cycle;
  offs_t addr;
  u8 data;
  u16 pc;
  bool read;
  // Latched HALT pins during the cycle, one bit per unit.
  u8 halt_bits = 0;
};

struct call_args {
  std::optional<u16> x = {};
  std::optional<u16> d = {};
};

class board : public device_bus {
public:
  board(std::span<const u8> os_rom, std::span<const u8> ucode_rom);

  // Cycles executed since power-on, at the E clock.
  s64 cycles() const { return m_cycles; }
  attotime time() const { return m_now; }

  // Executes at most the given number of E cycles and returns how many ran;
  // one instruction is the finest step, as in MAME's scheduler. The four ESPs
  // advance inside the same step, 5 clocks per E cycle, so no ESP instruction is
  // ever executed before the clock that would have run it.
  s64 run(s64 cycles);

  void run_msec(s64 msec) { run((E_CLOCK_HZ * msec) / 1'000); }

  // Enters the firmware routine at addr as a subroutine call and runs until it
  // returns. Returns the cycles it took, or -1 when it never returned.
  s64 call(u16 addr, s64 cycles_budget);

  // Like call(), but restores the interrupted context afterwards: registers, the
  // two stack bytes the return address overwrites and the program counter. The
  // routine may yield to other firmware tasks and run for as long as the budget
  // allows; the OS keeps running around it.
  s64 call_preserving(u16 addr, s64 cycles_budget, call_args args = {});

  cpu_t &cpu() { return m_cpu; }
  const cpu_t &cpu() const { return m_cpu; }

  // Bus without side effects: ROM, RAM, latch and internal RAM only. The ESP
  // windows are not readable this way because a host read loads the select
  // latches.
  u8 peek(offs_t addr) const;

  u8 read_byte(offs_t addr) override;
  void write_byte(offs_t addr, u8 data) override;

  u8 latch() const { return m_latch; }
  u8 rom_bank() const { return m_latch & 0x0f; }
  u8 esp_halt_bits() const { return u8(m_latch >> 4); }
  bool esp_halted(int index) const { return (m_latch >> (4 + index)) & 1; }

  esp_unit &esp(int index) { return m_esp[index]; }

  // The same bus cycle a CPU access to an ESP window would make.
  u8 esp_read(int index, offs_t offset);
  void esp_write(int index, offs_t offset, u8 data);

  // Serial inputs the board feeds each DSP directly, replacing the sample clock
  // net and the converters.
  void set_serial(int index, int channel, s16 sample) {
    m_esp[index].device().ser_w(channel, sample);
  }
  s16 serial(int index, int channel) { return m_esp[index].device().ser_r(channel); }

  // Turning tracing on records latch writes, host-window writes and accesses
  // that no device answers.
  void set_tracing(bool tracing) { m_tracing = tracing; }
  const std::vector<bus_event> &latch_writes() const { return m_latch_log; }
  const std::vector<bus_event> &esp_writes() const { return m_esp_log; }
  const std::vector<bus_event> &unmapped_accesses() const { return m_unmapped_log; }

  s64 unmapped_count() const { return m_unmapped_count; }

  // A booted board, minus the ESP cores: a recall rebuilds those from its own
  // writes, so restoring this is enough to start a second session from the same
  // OS state. Restoring also replays the latch, so the HALT pins follow.
  struct snapshot {
    cpu_t::state cpu;
    attotime now;
    s64 cycles = 0;
    s64 esp_clocks = 0;
    u16 ocf_target = 0;
    bool ocf_armed = false;
    u8 latch = 0;
    std::array<u8, EXT_RAM_SIZE> ext_ram{};
    std::array<u8, 0x80> internal_ram{};
  };

  snapshot save() const;
  void restore(const snapshot &state);

  // OCF entries seen, with the cycle they happened on.
  const std::vector<s64> &ocf_entries() const { return m_ocf_entries; }

private:
  static constexpr offs_t EXTERNAL_RAM_SIZE = EXT_RAM_END - EXT_RAM_START + 1;

  void trace(std::vector<bus_event> &log, offs_t addr, u8 data, bool read);
  void record_ocf_entry();
  void drive_halt_pins();
  void advance_esps(s64 e_cycles);

  std::span<const u8> m_os_rom;
  std::span<const u8> m_ucode_rom;
  machine_config m_config;
  attotime m_now;
  cpu_t m_cpu;

  std::array<u8, EXTERNAL_RAM_SIZE> m_ext_ram{};
  std::array<esp_unit, ESP_COUNT> m_esp{};
  u8 m_latch = 0;
  s64 m_cycles = 0;
  s64 m_esp_clocks = 0;
  u16 m_ocf_target = 0;
  bool m_ocf_armed = false;

  bool m_tracing = false;
  s64 m_unmapped_count = 0;
  std::vector<bus_event> m_latch_log;
  std::vector<bus_event> m_esp_log;
  std::vector<bus_event> m_unmapped_log;
  std::vector<s64> m_ocf_entries;
};

} // namespace dp4

#endif // HARNESS_HD6303_BOARD_H
