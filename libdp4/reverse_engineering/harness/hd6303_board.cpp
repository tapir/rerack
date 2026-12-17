// license:BSD-3-Clause
// copyright-holders:libdp4 harness

#include "hd6303_board.h"

#include <cassert>

namespace dp4 {

void esp_unit::start() {
  m_device.start_device();
  // The latch is clear after reset, so every HALT pin sits low; a unit only
  // advances once it has a program the core can end.
  m_device.set_HALT(false);
}

void esp_unit::write(offs_t offset, u8 data, bool halt_asserted) {
  // The pin is the latch bit for this bus cycle, not the value the last latch
  // write left: $1F halts only while the pin is high, and DADR only transfers
  // while the core is halted.
  m_device.set_HALT(halt_asserted);

  // $1F halts the core where it stands, without waiting for an END.
  if ((offset == 0x1f) && halt_asserted) {
    ++m_halt_writes;
    m_halted = true;
  }

  // Select $C0 writes instruction slots, $E0 instruction slots and a GPR, and a
  // RAM clear leaves the whole array zeroed. Anything else cannot change what
  // the core would execute next.
  if (((offset == 0xc0) || (offset == 0xe0)) && (data < ESP_INSTRUCTION_SLOTS))
    m_slot_written[data] = true;
  if ((offset == 0xc0) || (offset == 0xe0) || (offset == 0x12))
    m_rescan = true;

  m_device.host_w(offset, data);
}

u8 esp_unit::read(offs_t offset) {
  address_space space;
  return m_device.host_r(space, offset);
}

void esp_unit::step() {
  if (m_halted) {
    if (m_device.get_HALT())
      return;
    // The clock that releases the core restarts it at slot 0 without executing
    // an instruction, so it does not count towards a pass.
    m_device.step(1);
    m_halted = false;
    return;
  }

  // DBASE is a progress marker, not an exact pass count: some programs also write it.
  s32 const before = m_device.read_reg(248);
  m_device.step(1);
  ++m_steps;
  if (m_device.read_reg(248) != before) {
    ++m_ends;
    m_period = m_steps - m_end_step;
    m_end_step = m_steps;
    m_halted = m_device.get_HALT();
  }
}

bool esp_unit::executable() {
  if (m_rescan) {
    m_rescan = false;
    m_executable = false;
    for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot) {
      if (((m_device._instr(slot) >> 12) & 0x0f) == 0x0f) {
        m_executable = true;
        break;
      }
    }
  }
  return m_executable;
}

board::board(std::span<const u8> os_rom, std::span<const u8> ucode_rom)
    : m_os_rom(os_rom), m_ucode_rom(ucode_rom), m_cpu(m_config, HOST_XTAL_HZ) {
  assert(os_rom.size() == 0x8000);
  assert(ucode_rom.size() == 0x20000);

  // Power-on leaves RAM in whatever state the last cycle left it; checks use
  // that to prove the firmware's own clear loops did the work.
  m_ext_ram.fill(0xa5);

  m_cpu.set_now(&m_now);
  m_cpu.set_bus(*this);
  m_cpu.start_device();

  for (esp_unit &unit : m_esp)
    unit.start();

  for (offs_t addr = 0x0080; addr <= 0x00ff; ++addr)
    write_byte(addr, 0xa5);
}

cpu_t::state cpu_t::save() const {
  state saved;
  saved.pc = m_pc.w.l;
  saved.ppc = m_ppc.w.l;
  saved.sp = m_s.w.l;
  saved.x = m_x.w.l;
  saved.d = m_d.w.l;
  saved.cc = m_cc;
  saved.ram_ctrl = m_ram_ctrl;
  saved.tcsr = m_tcsr;
  saved.pending_tcsr = m_pending_tcsr;
  saved.p3csr = m_p3csr;
  saved.counter = m_counter.w.l;
  for (int index = 0; index < 3; ++index)
    saved.output_compare[index] = m_output_compare[index].w.l;
  saved.input_capture = m_input_capture;
  saved.pending_isf_clear = m_pending_isf_clear;
  return saved;
}

void cpu_t::load(const state &saved) {
  m_pc.w.l = saved.pc;
  m_ppc.w.l = saved.ppc;
  m_s.w.l = saved.sp;
  m_x.w.l = saved.x;
  m_d.w.l = saved.d;
  m_cc = saved.cc;
  m_ram_ctrl = saved.ram_ctrl;
  m_tcsr = saved.tcsr;
  m_pending_tcsr = saved.pending_tcsr;
  m_p3csr = saved.p3csr;
  m_counter.w.l = saved.counter;
  for (int index = 0; index < 3; ++index)
    m_output_compare[index].w.l = saved.output_compare[index];
  m_input_capture = saved.input_capture;
  m_pending_isf_clear = saved.pending_isf_clear;
}

board::snapshot board::save() const {
  snapshot saved;
  saved.cpu = m_cpu.save();
  saved.now = m_now;
  saved.cycles = m_cycles;
  saved.esp_clocks = m_esp_clocks;
  saved.ocf_target = m_ocf_target;
  saved.ocf_armed = m_ocf_armed;
  saved.latch = m_latch;
  saved.ext_ram = m_ext_ram;
  for (offs_t addr = 0; addr < 0x80; ++addr)
    saved.internal_ram[addr] = peek(offs_t(0x0080 + addr));
  return saved;
}

void board::restore(const snapshot &saved) {
  m_ext_ram = saved.ext_ram;
  for (offs_t addr = 0; addr < 0x80; ++addr)
    write_byte(offs_t(0x0080 + addr), saved.internal_ram[addr]);
  m_cpu.load(saved.cpu);
  m_now = saved.now;
  m_cycles = saved.cycles;
  m_esp_clocks = saved.esp_clocks;
  m_ocf_target = saved.ocf_target;
  m_ocf_armed = saved.ocf_armed;
  m_latch = saved.latch;
  // The ESP cores themselves are not restored: a recall rewrites the
  // instruction memory, clears the GPRs and clears the delay memory.
  drive_halt_pins();
}

void board::drive_halt_pins() {
  for (int index = 0; index < ESP_COUNT; ++index)
    m_esp[index].set_halt(esp_halted(index));
}

void board::advance_esps(s64 e_cycles) {
  m_esp_clocks += e_cycles * ESP_CLOCKS_PER_E_CYCLE;
  while (m_esp_clocks >= ESP_CLOCKS_PER_INSTRUCTION) {
    m_esp_clocks -= ESP_CLOCKS_PER_INSTRUCTION;
    for (esp_unit &unit : m_esp) {
      if (unit.executable())
        unit.step();
    }
  }
}

s64 board::run(s64 cycles) {
  assert(cycles >= 0);

  s64 const start = m_cycles;
  while ((m_cycles - start) < cycles) {
    m_cpu.step(1);
    s64 const used = m_cpu.cycles_used();
    assert(used >= 0);

    m_cycles += used;
    m_now += time_of_cycles(used);

    record_ocf_entry();
    m_cpu.run_timers();
    advance_esps(used);
  }
  return m_cycles - start;
}

s64 board::call(u16 addr, s64 cycles_budget) {
  // RTS pulls the return address high byte first, so it sits at sp+1.
  static constexpr u16 sentinel = 0xe7e7;
  offs_t const sp = m_cpu.sp();
  write_byte(sp + 1, u8(sentinel >> 8));
  write_byte(sp + 2, u8(sentinel & 0xff));
  m_cpu.set_pc(addr);

  s64 const start = m_cycles;
  while ((m_cycles - start) < cycles_budget) {
    run(1);
    if (m_cpu.pc() == sentinel)
      return m_cycles - start;
  }
  return -1;
}

s64 board::call_preserving(u16 addr, s64 cycles_budget) {
  u16 const pc = m_cpu.pc();
  u16 const sp = m_cpu.sp();
  u16 const x = m_cpu.x();
  u16 const d = m_cpu.d();
  u8 const cc = m_cpu.cc();
  u8 const saved_hi = peek(offs_t(sp + 1));
  u8 const saved_lo = peek(offs_t(sp + 2));

  s64 const took = call(addr, cycles_budget);

  write_byte(offs_t(sp + 1), saved_hi);
  write_byte(offs_t(sp + 2), saved_lo);
  m_cpu.set_pc(pc);
  m_cpu.set_sp(sp);
  m_cpu.set_x(x);
  m_cpu.set_d(d);
  m_cpu.set_cc(cc);
  return took;
}

void board::record_ocf_entry() {
  // Count entries into the compare vector rather than the flag: the flag is what
  // the firmware re-arms, and the vector is what the board can see.
  if (m_cpu.pc() == m_ocf_target) {
    if (!m_ocf_armed) {
      m_ocf_armed = true;
      m_ocf_entries.push_back(m_cycles);
    }
  } else {
    m_ocf_armed = false;
  }
}

void board::trace(std::vector<bus_event> &log, offs_t addr, u8 data, bool read) {
  if (m_tracing)
    log.push_back(bus_event{m_cycles, addr, data, m_cpu.ppc(), read, esp_halt_bits()});
}

u8 board::peek(offs_t addr) const {
  addr &= 0xffff;

  if (const address_map_entry *entry = m_cpu.internal_entry(addr))
    return entry->has_ram() ? entry->read(addr) : 0xff;

  if (addr == LATCH_ADDR)
    return m_latch;

  if ((addr >= ROM_WINDOW_START) && (addr <= ROM_WINDOW_END))
    return m_ucode_rom[(offs_t(rom_bank()) << 13) | (addr - ROM_WINDOW_START)];

  if ((addr >= EXT_RAM_START) && (addr <= EXT_RAM_END))
    return m_ext_ram[addr - EXT_RAM_START];

  if (addr >= OS_ROM_START)
    return m_os_rom[addr - OS_ROM_START];

  return 0xff;
}

u8 board::esp_read(int index, offs_t offset) {
  assert((index >= 0) && (index < ESP_COUNT));
  assert(offset < ESP_WINDOW_SIZE);
  return m_esp[index].read(offset);
}

void board::esp_write(int index, offs_t offset, u8 data) {
  assert((index >= 0) && (index < ESP_COUNT));
  assert(offset < ESP_WINDOW_SIZE);
  m_esp[index].write(offset, data, esp_halted(index));
  trace(m_esp_log, ESP_WINDOW_BASE + index * ESP_WINDOW_STRIDE + offset, data, false);
}

u8 board::read_byte(offs_t addr) {
  addr &= 0xffff;

  if (const address_map_entry *entry = m_cpu.internal_entry(addr))
    return entry->read(addr);

  if (addr == LATCH_ADDR)
    return m_latch;

  if ((addr >= ESP_SPAN_START) && (addr < ESP_SPAN_END)) {
    int const index = int((addr - ESP_WINDOW_BASE) / ESP_WINDOW_STRIDE);
    offs_t const offset = (addr - ESP_WINDOW_BASE) % ESP_WINDOW_STRIDE;
    if ((index < ESP_COUNT) && (offset < ESP_WINDOW_SIZE))
      return esp_read(index, offset);
  }

  if ((addr >= ROM_WINDOW_START) && (addr <= ROM_WINDOW_END))
    return m_ucode_rom[(offs_t(rom_bank()) << 13) | (addr - ROM_WINDOW_START)];

  if ((addr >= EXT_RAM_START) && (addr <= EXT_RAM_END))
    return m_ext_ram[addr - EXT_RAM_START];

  if (addr >= OS_ROM_START)
    return m_os_rom[addr - OS_ROM_START];

  ++m_unmapped_count;
  trace(m_unmapped_log, addr, 0xff, true);
  return 0xff;
}

void board::write_byte(offs_t addr, u8 data) {
  addr &= 0xffff;

  if (const address_map_entry *entry = m_cpu.internal_entry(addr)) {
    entry->write(addr, data);
    return;
  }

  if (addr == LATCH_ADDR) {
    m_latch = data;
    drive_halt_pins();
    trace(m_latch_log, addr, data, false);
    return;
  }

  if ((addr >= ESP_SPAN_START) && (addr < ESP_SPAN_END)) {
    int const index = int((addr - ESP_WINDOW_BASE) / ESP_WINDOW_STRIDE);
    offs_t const offset = (addr - ESP_WINDOW_BASE) % ESP_WINDOW_STRIDE;
    if ((index < ESP_COUNT) && (offset < ESP_WINDOW_SIZE)) {
      esp_write(index, offset, data);
      return;
    }
  }

  // The ROM window and the OS ROM are read-only; a write to either is dropped,
  // as the 27C010's /WE is not wired to the bus there.
  if ((addr >= ROM_WINDOW_START) && (addr <= ROM_WINDOW_END))
    return;

  if ((addr >= EXT_RAM_START) && (addr <= EXT_RAM_END)) {
    m_ext_ram[addr - EXT_RAM_START] = data;
    return;
  }

  if (addr >= OS_ROM_START)
    return;

  ++m_unmapped_count;
  trace(m_unmapped_log, addr, data, false);
}

} // namespace dp4
