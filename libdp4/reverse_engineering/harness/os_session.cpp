// license:BSD-3-Clause
// copyright-holders:libdp4 harness

#include "os_session.h"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace dp4 {
namespace {

u16 peek16(const board &bus, offs_t addr) {
  return u16((u16(bus.peek(addr)) << 8) | bus.peek(offs_t(addr + 1)));
}

void poke16(board &bus, offs_t addr, u16 value) {
  bus.write_byte(addr, u8(value >> 8));
  bus.write_byte(offs_t(addr + 1), u8(value & 0xff));
}

std::vector<u8> read_file(const std::string &path, size_t expected) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file) {
    std::fprintf(stderr, "cannot open %s\n", path.c_str());
    std::exit(1);
  }
  std::vector<u8> data;
  u8 buffer[4096];
  size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) != 0)
    data.insert(data.end(), buffer, buffer + got);
  std::fclose(file);
  if ((expected != 0) && (data.size() != expected)) {
    std::fprintf(stderr, "%s: %zu bytes, expected %zu\n", path.c_str(), data.size(), expected);
    std::exit(1);
  }
  return data;
}

// Budgets are wall-clock guards only: every routine below returns in a few
// hundred thousand E cycles, and a miss means the OS state machine moved.
constexpr s64 RECALL_CALL_BUDGET = 4'000'000;
constexpr s64 RECALL_LOAD_BUDGET = 4'000'000;
constexpr s64 PARAM_CALL_BUDGET = 4'000'000;
// Each load stage returns inside this; $C200 is the long one (it walks the whole
// stream through the host port) and the others are a few thousand E cycles.
constexpr s64 LOAD_CALL_BUDGET = 8'000'000;
constexpr s64 STEP_CHUNK = (E_CLOCK_HZ * 10) / 1'000;
// Boot is out of its default-unit loads by ~3.1 s; the panel flow that the
// verified recall sequence comes from runs to 4 s before it touches $BA.
constexpr s64 BOOT_SETTLE_CYCLES = (E_CLOCK_HZ * 4);

// Host-window selects that carry a GPR word to write_reg(): the three latch bytes
// and the two select writes.
constexpr u8 SELECT_GPR_LATCH_HIGH = 0x00;
constexpr u8 SELECT_GPR_LATCH_MID = 0x01;
constexpr u8 SELECT_GPR_LATCH_LOW = 0x02;

} // namespace

int32_t memsiz_from_log(std::vector<esp_host_write> const &writes) {
  u32 latch = 0;
  int32_t memsiz = 0;
  for (esp_host_write const &write : writes) {
    switch (write.offset) {
    case SELECT_GPR_LATCH_HIGH:
      latch = (latch & 0x00ffffu) | (u32(write.data) << 16);
      break;
    case SELECT_GPR_LATCH_MID:
      latch = (latch & 0xff00ffu) | (u32(write.data) << 8);
      break;
    case SELECT_GPR_LATCH_LOW:
      latch = (latch & 0xffff00u) | u32(write.data);
      break;
    case 0xa0: /* GPR write select */
    case 0xe0: /* GPR and instruction write select */
      if (write.data == 0xf4)
        memsiz = int32_t(latch);
      break;
    default:
      break;
    }
  }
  return memsiz;
}

rom_images load_rom_images(std::string const &firmware_dir) {
  rom_images images;
  images.os = read_file(firmware_dir + "/os_8000.bin", 0x8000);
  images.ucode = read_file(firmware_dir + "/ucode.bin", 0x20000);
  return images;
}

esp_state capture_esp_state(esp_unit &unit) {
  es5510_device &device = unit.device();
  esp_state state;
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot)
    state.instruction[slot] = unit.instruction(slot);
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg)
    state.gpr[reg] = device.read_reg(u8(reg));
  for (int index = 0; index < int(state.special.size()); ++index)
    state.special[index] = device.read_reg(u8(0xea + index));
  state.dram.resize(es5510_device::DRAM_SIZE);
  for (u32 addr = 0; addr < es5510_device::DRAM_SIZE; ++addr)
    state.dram[addr] = device._dram(int(addr));
  return state;
}

os_session::os_session(std::span<const u8> os_rom, std::span<const u8> ucode_rom)
    : m_board(os_rom, ucode_rom) {
  // Every host-window access has to be in the log from reset on: the loader
  // writes the same slots twice, and a replay needs the whole history.
  m_board.set_tracing(true);
}

std::vector<esp_host_write> os_session::collect(int unit, size_t from) const {
  std::vector<esp_host_write> writes;
  auto const &log = m_board.esp_writes();
  for (size_t index = from; index < log.size(); ++index) {
    if ((index >= m_boot_epoch) && (index < m_restore_from))
      continue;
    bus_event const &event = log[index];
    if (event.read)
      continue;
    int const target = int((event.addr - ESP_WINDOW_BASE) / ESP_WINDOW_STRIDE);
    if (target != unit)
      continue;
    writes.push_back(
        esp_host_write{u8(event.addr & 0xff), event.data, ((event.halt_bits >> unit) & 1) != 0});
  }
  return writes;
}

bool os_session::units_loaded(size_t *count) {
  size_t loaded = 0;
  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    esp_unit &esp = m_board.esp(unit);
    if (((unit_flags(unit) & (VM_FLAG_LOADING | VM_FLAG_HALTED)) != 0) ||
        m_board.esp_halted(unit) || (esp.ends() == 0))
      continue;
    ++loaded;
  }
  if (count)
    *count = loaded;
  return loaded == size_t(ESP_COUNT);
}

bool os_session::boot(s64 *cycles) {
  s64 const start = m_board.cycles();
  bool ready = false;
  // The OS needs ~3.1 s to load its four default units; the budget is only a
  // guard, and it settles in its idle loop by 4 s.
  while (!ready && ((m_board.cycles() - start) < (E_CLOCK_HZ * 4))) {
    m_board.run(STEP_CHUNK);
    ready = units_loaded(nullptr);
  }
  if (ready && ((m_board.cycles() - start) < BOOT_SETTLE_CYCLES))
    m_board.run(BOOT_SETTLE_CYCLES - (m_board.cycles() - start));
  if (cycles)
    *cycles = m_board.cycles() - start;
  return ready;
}

bool os_session::recall_loaded(u8 mask, const std::array<int, ESP_COUNT> &ends_before) {
  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    if (((mask >> unit) & 1) == 0)
      continue;
    esp_unit &esp = m_board.esp(unit);
    if ((unit_flags(unit) & (VM_FLAG_LOADING | VM_FLAG_HALTED)) != 0)
      return false;
    if (m_board.esp_halted(unit))
      return false;
    // One completed pass is the proof the program runs: a load that lost its
    // END leaves a unit the board refuses to advance.
    if (esp.ends() <= ends_before[unit])
      return false;
  }
  return true;
}

void os_session::restore_latch(u8 saved) {
  // $870C leaves the ROM bank in $94 and $92, so put the bank back. The HALT
  // bits stay as the routine left them: the load stages are what set and clear
  // them.
  u8 const latch = u8((m_board.latch() & 0xf0) | (saved & 0x0f));
  m_board.write_byte(OS_BANK_MIRROR, u8(latch & 0x0f));
  m_board.write_byte(OS_LATCH_MIRROR, latch);
  m_board.write_byte(LATCH_ADDR, latch);
}

bool os_session::recall(u8 preset, u8 klass, u8 variant, int capture_unit) {
  if (preset == RECALL_SELECT_ALGORITHM) {
    // No factory preset carries some algorithms at all, and the keyed ones only
    // occur in two-unit presets, so a one-unit preset is recalled onto unit A and
    // the algorithm then chosen with the OS's own selector.
    if (!recall(RECALL_BASE_PRESET, 0, 0, -1))
      return false;
    return select_algorithm(0, klass);
  }

  m_release = esp_release{};
  m_release.unit = capture_unit;

  m_board.write_byte(OS_PRESET_NUMBER, preset);
  m_board.write_byte(OS_PRESET_CLASS, klass);
  m_board.write_byte(OS_PRESET_VARIANT, variant);

  // $8A48 is what the front panel calls: it stages the preset record into the
  // unit records and their value arrays, and halts every unit it occupies. The
  // OS's own unit tasks then dispatch, load, send every parameter and release.
  if (m_board.call_preserving(OS_PRESET_RECALL, RECALL_CALL_BUDGET) < 0)
    return false;

  u8 const mask = unit_mask();
  if (mask == 0)
    return false;

  size_t const mark = log_size();
  for (int unit = 0; unit < ESP_COUNT; ++unit)
    m_recall_from[unit] = mark;

  if (capture_unit < 0) {
    for (int unit = 0; unit < ESP_COUNT; ++unit)
      if ((mask >> unit) & 1) {
        capture_unit = unit;
        m_release.unit = unit;
        break;
      }
  }

  std::array<int, ESP_COUNT> ends_before{};
  for (int unit = 0; unit < ESP_COUNT; ++unit)
    ends_before[unit] = m_board.esp(unit).ends();

  s64 const start = m_board.cycles();
  bool loaded = false;
  while (!loaded && ((m_board.cycles() - start) < RECALL_LOAD_BUDGET)) {
    // The store at $866E is the instant a unit goes back to its core: stop on
    // the instruction itself, so the core is still exactly what the load built.
    if ((capture_unit >= 0) && !m_release.captured && (m_board.cpu().pc() == OS_RELEASE_HALT)) {
      u8 const a = u8(m_board.cpu().d() >> 8);
      if (((a >> (4 + capture_unit)) & 1) == 0) {
        m_release.captured = true;
        m_release.cycle = m_board.cycles();
        m_release.latch = m_board.latch();
        m_release.writes = collect(capture_unit, 0);
        m_release.state = capture_esp_state(m_board.esp(capture_unit));
      }
    }
    m_board.run(1);
    loaded = recall_loaded(mask, ends_before);
  }

  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    m_load[unit] = collect(unit, 0);
    m_recall[unit] = collect(unit, m_recall_from[unit]);
  }

  if (!m_release.captured) {
    m_release = esp_release{};
    m_release.unit = capture_unit;
  }
  return loaded;
}

bool os_session::select_algorithm(int unit, u8 algorithm) {
  if ((unit < 0) || (unit >= ESP_COUNT))
    return false;
  offs_t const record = vm_unit_record(unit);

  if (m_board.call_preserving(OS_HALT_UNITS, LOAD_CALL_BUDGET) < 0)
    return false;

  // The panel's own selector edit, one knob detent at a time. The record's
  // program is a single end, so it writes the algorithm byte and sends no ESP
  // word: the unit keeps running the algorithm it was loaded with.
  offs_t const values = values_pointer(unit);
  offs_t const selector = parameter_for_offset(unit, VM_ALGORITHM);
  if ((values == 0) || (selector == 0))
    return false;
  for (int turn = 0; turn < 0x100; ++turn) {
    u8 const current = m_board.peek(values);
    if (current == algorithm)
      break;
    // The edit's own frame: the unit whose parameter record and value byte it
    // serves, one detent up or down.
    m_board.write_byte(OS_CURRENT_UNIT, u8(unit));
    poke16(m_board, OS_VALUE_ARRAY_POINTER, u16(values));
    poke16(m_board, OS_PARAM_VALUE_POINTER, u16(values));
    poke16(m_board, OS_PARAM_RECORD_POINTER, u16(selector));
    m_board.write_byte(OS_EDIT_DIRECTION, (current < algorithm) ? 1 : 0);
    m_board.write_byte(OS_EDIT_STEP_SIZE, 1);
    if (m_board.call_preserving(OS_EDIT_STEP, PARAM_CALL_BUDGET) < 0)
      return false;
  }
  if (m_board.peek(values) != algorithm)
    return false;

  if (m_board.call_preserving(OS_SET_ALGORITHM, LOAD_CALL_BUDGET,
                              {.x = u16(record), .d = algorithm}) < 0)
    return false;
  // $8BB9 takes these two from the new descriptor at $8C21..$8C2F; a selector
  // change stages no preset record, so they come from the same place here.
  offs_t const descriptor = peek16(m_board, record + VM_UNIT_DESCRIPTOR);
  poke16(m_board, record + VM_UNIT_PARAM_LIST, peek16(m_board, descriptor + VM_DESCRIPTOR_LIST));
  m_board.write_byte(record + VM_UNIT_PARAM_COUNT, m_board.peek(descriptor + VM_DESCRIPTOR_COUNT));

  // The stages $8878's task body runs for a unit it loads.
  if (m_board.call_preserving(OS_LOAD_STREAM, LOAD_CALL_BUDGET, {.x = u16(record)}) < 0)
    return false;
  if (m_board.call_preserving(OS_LOAD_TAIL, LOAD_CALL_BUDGET, {.x = u16(record)}) < 0)
    return false;
  apply_all(unit);
  if (m_board.call_preserving(OS_LOAD_TABLE, LOAD_CALL_BUDGET, {.x = u16(record)}) < 0)
    return false;

  // The unit is still held, so its core is exactly what the HALT release hands
  // over once released.
  m_release = esp_release{};
  m_release.captured = true;
  m_release.unit = unit;
  m_release.cycle = m_board.cycles();
  m_release.latch = m_board.latch();
  m_release.writes = collect(unit, 0);
  m_release.state = capture_esp_state(m_board.esp(unit));

  if (m_board.call_preserving(OS_RELEASE_UNITS, LOAD_CALL_BUDGET) < 0)
    return false;
  for (int index = 0; index < ESP_COUNT; ++index) {
    m_load[index] = collect(index, 0);
    m_recall[index] = collect(index, m_recall_from[index]);
  }
  return true;
}

void os_session::restore(const board::snapshot &state) {
  m_board.restore(state);
  m_restore_from = log_size();
  m_release = esp_release{};
  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    m_load[unit].clear();
    m_recall[unit].clear();
    m_recall_from[unit] = 0;
  }
}

void os_session::hold(int unit) {
  u8 const latch = u8(m_board.latch() | (0x10u << unit));
  m_board.write_byte(OS_LATCH_MIRROR, latch);
  m_board.write_byte(LATCH_ADDR, latch);
  m_board.esp_write(unit, 0x1f, 0x7e);
}

void os_session::resume(int unit) {
  u8 const latch = u8(m_board.latch() & ~(0x10u << unit));
  m_board.write_byte(OS_LATCH_MIRROR, latch);
  m_board.write_byte(LATCH_ADDR, latch);
}

s64 os_session::settle(int /*unit*/, s64 quiet_cycles, s64 budget_cycles) {
  s64 const start = m_board.cycles();
  s64 last = start;
  size_t seen = log_size();
  while (true) {
    m_board.run(STEP_CHUNK);
    size_t const now = log_size();
    if (now != seen) {
      seen = now;
      last = m_board.cycles();
    } else if ((m_board.cycles() - last) >= quiet_cycles) {
      return m_board.cycles() - start;
    }
    if ((m_board.cycles() - start) >= budget_cycles)
      return -1;
  }
}

void os_session::settle_ramps(int unit) {
  // The four-unit Vocoder writes for 360 ms before the 300 ms quiet window.
  if (settle(unit, (E_CLOCK_HZ * 300) / 1'000, E_CLOCK_HZ) < 0) {
    std::fprintf(stderr, "dp4: mixer ramps did not settle for unit %d\n", unit);
    std::exit(1);
  }
}

void os_session::sweep_mixers() {
  // Only a bypassed or killed unit has a word to reach: a normal unit's live words
  // are already its staged ones, and $C7EC steps past an equal pair and back, so
  // sweeping it would only oscillate around the target.
  u8 mask = 0;
  for (int unit = 0; unit < ESP_COUNT; ++unit)
    if ((unit_flags(unit) & 0x80) != 0)
      mask = u8(mask | (1u << unit));
  if (mask == 0)
    return;
  // A sweep moves a word by $00C0, so a full-scale kill needs 10923 of them.
  constexpr int SWEEP_LIMIT = 12000;
  for (int sweep = 0; sweep < SWEEP_LIMIT; ++sweep) {
    std::array<s32, 2 * ESP_COUNT> before{};
    for (int unit = 0; unit < ESP_COUNT; ++unit) {
      before[size_t(2 * unit)] = m_board.esp(unit).device().read_reg(0x7c);
      before[size_t(2 * unit) + 1] = m_board.esp(unit).device().read_reg(0x7d);
    }
    m_board.write_byte(OS_DECLICK_MASK, mask);
    if (m_board.call_preserving(OS_MIXER_SWEEP, LOAD_CALL_BUDGET) < 0) {
      std::fprintf(stderr, "dp4: mixer sweep timed out\n");
      std::exit(1);
    }
    bool moved = false;
    for (int unit = 0; unit < ESP_COUNT; ++unit) {
      moved = moved || (before[size_t(2 * unit)] != m_board.esp(unit).device().read_reg(0x7c)) ||
              (before[size_t(2 * unit) + 1] != m_board.esp(unit).device().read_reg(0x7d));
    }
    if (!moved)
      return;
  }
}

int os_session::algorithm(int unit) const {
  return m_board.peek(values_pointer(unit) + VM_ALGORITHM);
}

offs_t os_session::window(int unit) const {
  return peek16(m_board, vm_unit_record(unit) + VM_UNIT_WINDOW);
}

offs_t os_session::values_pointer(int unit) const {
  return peek16(m_board, vm_unit_record(unit) + VM_UNIT_VALUES);
}

std::array<u8, VM_VALUE_BYTES> os_session::values(int unit) const {
  offs_t const base = values_pointer(unit);
  std::array<u8, VM_VALUE_BYTES> array{};
  for (int offset = 0; offset < VM_VALUE_BYTES; ++offset)
    array[offset] = m_board.peek(offs_t(base + offset));
  return array;
}

int os_session::parameter_count(int unit) const {
  return m_board.peek(vm_unit_record(unit) + VM_UNIT_PARAM_COUNT);
}

offs_t os_session::parameter_record(int unit, int index) const {
  offs_t const list = peek16(m_board, vm_unit_record(unit) + VM_UNIT_PARAM_LIST);
  return peek16(m_board, offs_t(list + 2 * index));
}

int os_session::parameter_value_offset(int unit, int index) const {
  offs_t const record = parameter_record(unit, index);
  return record ? peek16(m_board, offs_t(record + VM_PARAM_VALUE_OFFSET)) : -1;
}

offs_t os_session::parameter_for_offset(int unit, int value_offset) const {
  for (int index = 0; index < parameter_count(unit); ++index) {
    if (parameter_value_offset(unit, index) == value_offset)
      return parameter_record(unit, index);
  }
  return 0;
}

void os_session::set_value(int unit, int offset, std::span<const u8> bytes) {
  offs_t const base = values_pointer(unit);
  for (size_t index = 0; index < bytes.size(); ++index)
    m_board.write_byte(offs_t(base + offset + int(index)), bytes[index]);
}

void os_session::set_value(int unit, int offset, u16 value) {
  u8 const bytes[2] = {u8(value >> 8), u8(value & 0xff)};
  set_value(unit, offset, std::span<const u8>(bytes, 2));
}

std::vector<esp_host_write> os_session::apply_all(int unit) {
  u8 const latch = m_board.latch();
  size_t const from = log_size();
  if (m_board.call_preserving(OS_SEND_ALL_PARAMS, PARAM_CALL_BUDGET,
                              {.d = u16(vm_unit_record(unit))}) < 0) {
    std::fprintf(stderr, "dp4: unit %d parameter load timed out\n", unit);
    std::exit(1);
  }
  restore_latch(latch);
  return collect(unit, from);
}

std::vector<esp_host_write> os_session::send_param(int unit, int value_offset) {
  offs_t const record = parameter_for_offset(unit, value_offset);
  if (record == 0)
    return {};

  m_board.write_byte(OS_CURRENT_UNIT, u8(unit));
  poke16(m_board, OS_PARAM_VALUE_POINTER, u16(values_pointer(unit) + offs_t(value_offset)));
  poke16(m_board, OS_PARAM_RECORD_POINTER, u16(record));

  u8 const latch = m_board.latch();
  size_t const from = log_size();
  if (m_board.call_preserving(OS_SEND_ONE_PARAM, PARAM_CALL_BUDGET) < 0) {
    std::fprintf(stderr, "dp4: unit %d parameter %d timed out\n", unit, value_offset);
    std::exit(1);
  }
  restore_latch(latch);
  return collect(unit, from);
}

} // namespace dp4
