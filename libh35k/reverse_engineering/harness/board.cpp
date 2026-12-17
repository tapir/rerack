// H3500 board model: 6809 host, three TMS32010 DSPs and the global bus.
#include "board.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace {

// The I/O and D/A logs only grow until a client clears them; the cap bounds a
// recorder that never reads them.
constexpr size_t kEventLogLimit = size_t{1} << 22;
constexpr size_t kContentionLogLimit = 1024;

std::vector<uint8_t> read_file(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    throw std::runtime_error("cannot open " + path);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

uint16_t be16(const std::vector<uint8_t> &v, size_t at) {
  return static_cast<uint16_t>((v[at] << 8) | v[at + 1]);
}

// The two cards the ROM's messages name, and the base board every other count
// leaves alone.
uint32_t delay_word_mask(int pages) {
  switch (pages) {
  case 16:
    return 0xFFFFF; // 16 pages, 1 M words
  case 64:
    return 0x3FFFFF; // the large board's modeled 4 M words
  default:
    return 0xFFFF;
  }
}

} // namespace

Host6809::Host6809(const machine_config &cfg, H35kBoard *board)
    : mc6809e_device(cfg, "host", nullptr, 0), m_board(board) {}

uint8_t Host6809::read8(int, uint16_t addr) { return m_board->read8(addr); }

void Host6809::write8(int, uint16_t addr, uint8_t value) { m_board->write8(addr, value); }

void Host6809::debugger_instruction_hook(u32 pc) {
  m_board->host_instruction(static_cast<uint16_t>(pc));
}

H35kDsp::H35kDsp(const machine_config &cfg, H35kBoard *board, int index)
    : tms320c10_device(cfg, "dsp", nullptr, 0), m_board(board), m_index(index) {}

uint8_t H35kDsp::read8(int space, uint16_t addr) {
  return static_cast<uint8_t>(read16(space, addr));
}

void H35kDsp::write8(int space, uint16_t addr, uint8_t value) { write16(space, addr, value); }

void H35kDsp::debugger_instruction_hook(u32 pc) {
  if (m_board && m_board->m_dsp_hook)
    m_board->m_dsp_hook(m_board->m_dsp_hook_user, m_index, static_cast<uint16_t>(pc),
                        m_board->instruction_tick(m_index));
}

uint16_t H35kDsp::read16(int space, uint16_t addr) {
  const bool opcode_fetch = (space & 0x1000) != 0;
  const int sp = space & 0x0FFF;
  if (sp == AS_IO)
    return m_board->dsp_read(m_index, sp, addr);
  if (sp == AS_DATA)
    return addr < 0x90 ? data[addr] : 0;
  if (opcode_fetch) {
    m_pc = addr;
    m_last_opcode = addr < 0x800 ? boot[addr & 0x1F] : prog[addr & 0x0FFF];
  }
  if (addr < 0x800)
    return boot[addr & 0x1F];
  return prog[addr & 0x0FFF];
}

void H35kDsp::write16(int space, uint16_t addr, uint16_t value) {
  const int sp = space & 0x0FFF;
  if (sp == AS_IO) {
    m_board->dsp_write(m_index, sp, addr, value);
    return;
  }
  if (sp == AS_DATA) {
    if (addr < 0x90)
      data[addr] = value;
    return;
  }
  if (addr >= 0x800)
    prog[addr & 0x0FFF] = value;
}

int H35kDsp::bio_read() { return m_board->dsp_bio(m_index); }

bool H35kDsp::next_is_io() const {
  const uint16_t pc = *m_state_pc16 & 0x0FFF;
  const uint16_t opcode = pc < 0x800 ? boot[pc & 0x1F] : prog[pc];
  return (opcode & 0xF000) == 0x4000;
}

int H35kDsp::branch_penalty(int used_cycles) const {
  const uint8_t op = static_cast<uint8_t>(m_last_opcode >> 8);
  if (op < 0xF4 || op == 0xF8 || op == 0xF9)
    return 0;
  return used_cycles == 1 ? 1 : 0;
}

H35kBoard::H35kBoard(const H35kParams &params) : m_params(params) {
  m_rom1.resize(0x10000);
  m_rom2.resize(0x40000);
  m_rom3.resize(0x40000);
  m_rom4.resize(0x20000);
  m_nvram.assign(0x2000, 0xFF);
  m_delay_mask = delay_word_mask(params.delay_pages);
  m_delay_small_base = m_delay_mask > 0xFFFF ? m_delay_mask + 1 : 0;
  m_delay.assign(delay_size(), 0);
  m_host = std::make_unique<Host6809>(m_cfg, this);
  for (int i = 0; i < 3; i++)
    m_dsp[i] = std::make_unique<H35kDsp>(m_cfg, this, i + 1);
  m_host->start();
  for (auto &dsp : m_dsp)
    dsp->start();
}

H35kBoard::~H35kBoard() {
  if (m_host_trace)
    std::fclose(m_host_trace);
}

// A parameter word with no DSP-select bits reaches every DSP: 119's programs
// store the host data at the host address's data word without testing a mask.
static int word_targets(uint16_t index) {
  const int mask = (index >> 8) & 0x07;
  return mask != 0 ? mask : 0x07;
}

bool H35kBoard::load_roms(const std::string &dir) {
  try {
    m_rom1 = read_file(dir + "/OPSYS_2.17_ROM1.U53");
    m_rom2 = read_file(dir + "/H3500_1.0_ROM2.U252");
    m_rom3 = read_file(dir + "/215031-A_5D00_ROM3-22.U253");
    m_rom4 = read_file(dir + "/215033-A_A500_ROM4.U251");
    for (int i = 0; i < 3; i++) {
      char name[32];
      std::snprintf(name, sizeof(name), "/boot_pel%d.bin", i + 1);
      auto prom = read_file(dir + name);
      if (prom.size() != 64)
        throw std::runtime_error("bad boot PROM size");
      for (int w = 0; w < 32; w++)
        m_dsp[i]->boot[w] = be16(prom, static_cast<size_t>(w) * 2);
    }
  } catch (const std::exception &e) {
    m_last_error = e.what();
    return false;
  }
  if (m_rom1.size() != 0x10000 || m_rom2.size() != 0x40000 || m_rom3.size() != 0x40000 ||
      m_rom4.size() != 0x20000) {
    m_last_error = "unexpected ROM size";
    return false;
  }
  return true;
}

bool H35kBoard::load_nvram(const std::string &path) {
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return false;
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), {});
  if (data.size() != 0x2000)
    return false;
  m_nvram = std::move(data);
  return true;
}

bool H35kBoard::save_nvram(const std::string &path) const {
  std::ofstream out(path, std::ios::binary);
  if (!out)
    return false;
  out.write(reinterpret_cast<const char *>(m_nvram.data()), m_nvram.size());
  return static_cast<bool>(out);
}

void H35kBoard::reset() {
  m_ram.fill(0);
  m_host_slot_tick = 0;
  m_host_stall_until = 0;
  m_host_polls_since_word = 0;
  m_last_poll_timeout = false;
  m_main_loop_entries = 0;
  for (auto &v : m_tick_access)
    v.clear();
  m_bank = 0;
  m_host_addr = 0;
  m_host_data = 0;
  m_host_byte_hi = 0;
  m_port0_hi = 0;
  m_status = 0;
  m_nmi_armed = false;
  m_main_loop_seen = false;
  m_dsp_reset = false;
  m_bio_hold = false;
  m_key_row = 0;
  std::memset(m_keys, 0, sizeof(m_keys));
  std::memset(m_key_release, 0, sizeof(m_key_release));
  m_wheel_phase = 0;
  m_wheel_plan = 0;
  m_wheel_steps.clear();
  m_panel_tick_injection = false;
  std::memset(m_lcd_chars, ' ', sizeof(m_lcd_chars));
  m_lcd_cursor = 0;
  m_lcd_text.clear();
  m_midi_fifo.clear();
  m_host->set_input(M6809_IRQ_LINE, CLEAR_LINE);
  m_host_words.clear();
  m_mdac_writes.clear();
  m_da_events.clear();
  m_host_queue.clear();
  m_host_word_serial = 0;
  m_host_applied_serial = 0;
  m_instant_ready = false;
  m_atomic_host = false;
  m_restore_lfsr = false;
  m_nmi_origin = 0;
  m_dsp_freeze_mask = 0;
  std::memset(m_host_data_touched, 0, sizeof(m_host_data_touched));
  std::memset(m_host_data_last, 0, sizeof(m_host_data_last));
  m_mdac_select = 0;
  m_mdac_select_valid = false;
  m_last_word_pending = false;
  m_last_word_targets = 0;
  m_last_word_taken = 0;
  m_last_word_wait = 0;
  m_rate_mode = 0;
  m_conversions.clear();
  m_synth_w[0] = m_synth_w[1] = 0x0CC0;
  m_synth_next_edge[0] = m_synth_next_edge[1] = 0;
  m_sample_clock_next = 0;
  m_da_need[0] = m_da_need[1] = false;
  m_da_latch[0] = m_da_latch[1] = 0;
  m_da_converter[0] = m_da_converter[1] = 0;
  m_feedback_code[0] = m_feedback_code[1] = 0;
  m_status_flags = 0;
  m_firq = false;
  m_firq_resets = 0;
  m_host_mailbox_log.clear();
  m_firq_service = false;
  m_instant_boot = false;
  m_host->set_input(M6809_FIRQ_LINE, CLEAR_LINE);
  m_mailbox_hi = 0;
  m_global_latch = 0;
  m_delay.assign(delay_size(), 0);
  m_delay_addr = 0;
  m_delay_small = false;
  m_delay_cycle = INT64_MIN;
  m_delay_fetch = 0;
  m_delay_latch = 0;
  m_delay_input = 0;
  m_delay_write_pending = false;
  m_delay_read_tick = INT64_MIN;
  m_delay_read_dsp = 0;
  m_delay_read_value = 0;
  m_in_l = m_in_r = 0;
  m_out_l = m_out_r = 0;
  m_mailbox[0] = m_mailbox[1] = m_mailbox[2] = 0;
  m_sample = 0;
  m_tick = 0;
  m_dsp_steps[0] = m_dsp_steps[1] = m_dsp_steps[2] = 0;
  m_bus_log.clear();
  clear_contention();

  // Program RAM past a load's image starts at rest: several programs keep lines
  // and workspaces there and read them before writing them.
  for (auto &dsp : m_dsp) {
    dsp->prog.fill(0);
    dsp->data.fill(0);
    dsp->reset();
    dsp->clear_pc();
  }
  m_host->reset();
  for (int i = 0; i < 4; i++) {
    m_next_tick[i] = i;
    m_instr_start[i] = 0;
  }
}

uint8_t H35kBoard::rom_read(int rom, size_t offset) const {
  const std::vector<uint8_t> *r = nullptr;
  switch (rom) {
  case 0:
    r = &m_rom1;
    break;
  case 1:
    r = &m_rom2;
    break;
  case 2:
    r = &m_rom3;
    break;
  case 3:
    r = &m_rom4;
    break;
  default:
    return 0xFF;
  }
  return offset < r->size() ? (*r)[offset] : 0xFF;
}

uint8_t H35kBoard::read8(uint16_t addr) {
  if (addr >= 0x8000) {
    if (addr < 0x8400) {
      switch (addr) {
      case 0x8052:
        return m_bank;
      case 0x8053:
        note_host_bus_access();
        if (m_params.instant_host && m_instant_ready)
          return static_cast<uint8_t>(0x43 | (m_status & 0x80));
        m_host_polls_since_word++;
        if (m_host_polls_since_word >= 255)
          m_last_poll_timeout = true;
        return static_cast<uint8_t>((m_status & 0x41) | 0x02 | (m_status & 0x80));
      case 0x8056: {
        uint8_t value = 0xFF;
        static constexpr uint8_t kColumnBit[4] = {0x01, 0x02, 0x10, 0x20};
        for (int row = 0; row < 6; row++) {
          if ((m_key_row & (1u << row)) == 0)
            continue;
          for (int col = 0; col < 4; col++) {
            if (m_keys[row][col] != 0)
              value &= static_cast<uint8_t>(~kColumnBit[col]);
          }
        }
        return static_cast<uint8_t>((value & 0x3F) | (m_wheel_phase << 6));
      }
      case 0x8060:
      case 0x8061:
        return 0x00;
      case 0x8300: {
        uint8_t st = 0x02; // TDRE
        if (!m_midi_fifo.empty())
          st |= 0x81; // RDRF and IRQ
        return st;
      }
      case 0x8301: {
        if (m_midi_fifo.empty())
          return 0;
        const uint8_t b = m_midi_fifo.front();
        m_midi_fifo.erase(m_midi_fifo.begin());
        m_host->set_input(M6809_IRQ_LINE, m_midi_fifo.empty() ? CLEAR_LINE : ASSERT_LINE);
        return b;
      }
      // A global-bus read latches the word, which the host reads back at $8050.
      case 0x8002:
      case 0x8004:
      case 0x8006: {
        note_host_bus_access();
        const int mailbox = (addr - 0x8002) >> 1;
        m_global_latch = m_mailbox[mailbox];
        if (m_global_hook)
          m_global_hook(m_global_hook_user, 0, mailbox + 1, m_global_latch,
                        static_cast<int64_t>(m_tick) * 8);
        return 0xFF;
      }
      case 0x8050:
        return static_cast<uint8_t>(m_global_latch >> 8);
      case 0x8051:
        return static_cast<uint8_t>(m_global_latch);
      default:
        return 0xFF;
      }
    }
    return rom_read(0, static_cast<size_t>(addr - 0x8000));
  }
  if (addr >= 0x6000)
    return m_ram[addr - 0x6000];
  if (addr >= 0x4000)
    return m_ram[addr & 0x1FFF];

  const uint8_t bank = m_bank;
  if (bank & 0x80) {
    switch (bank & 0x70) {
    case 0x00: {
      const uint16_t off = addr & 0x1FFF;
      return (off & 1) == 0 ? static_cast<uint8_t>(m_host_addr >> 8)
                            : static_cast<uint8_t>(m_host_data >> 8);
    }
    case 0x20:
      return m_nvram[addr & 0x1FFF];
    case 0x40:
      return m_ram[addr & 0x1FFF];
    case 0x60:
      return rom_read(0, static_cast<size_t>(bank & 0x0F) * 0x4000 + (addr & 0x3FFF));
    default:
      return 0xFF;
    }
  }

  const int socket = (bank >> 4) & 0x03;
  const int page = bank & 0x0F;
  const int rom = m_params.socket_map[socket];
  if (rom < 0)
    return 0xFF;
  size_t offset = static_cast<size_t>(page) * 0x4000 + (addr & 0x3FFF);
  if (rom == 3 && page >= 8)
    offset -= 0x20000;
  return rom_read(rom + 1, offset);
}

void H35kBoard::write8(uint16_t addr, uint8_t value) {
  if (addr >= 0x8000 && addr < 0x8400) {
    switch (addr) {
    case 0x8052:
      m_bank = value;
      return;
    case 0x8057:
      m_key_row = value;
      break;
    case 0x8060:
      lcd_write(addr, value);
      return;
    case 0x8061:
      return;
    case 0x8062:
      lcd_write(addr, value);
      return;
    case 0x80A2: {
      const bool new_reset = (value == 0);
      if (new_reset && !m_dsp_reset) {
        m_dsp_reset = true;
        for (int i = 0; i < 3; i++) {
          m_dsp[i]->reset();
          m_next_tick[i + 1] = static_cast<int64_t>(m_tick) + i;
        }
      } else if (!new_reset && m_dsp_reset) {
        m_dsp_reset = false;
        for (int i = 0; i < 3; i++)
          m_next_tick[i + 1] = static_cast<int64_t>(m_tick) + i;
      }
      break;
    }
    case 0x80A3:
      m_bio_hold = (value != 0);
      break;
    case 0x80A7:
      m_nmi_armed = (value != 0);
      break;
    case 0x80A4:
      advance_synths_to(static_cast<int64_t>(m_tick) * 8);
      m_rate_mode = (m_rate_mode & 1) | (value ? 2 : 0);
      break;
    case 0x80A5:
      advance_synths_to(static_cast<int64_t>(m_tick) * 8);
      m_rate_mode = (m_rate_mode & 2) | (value ? 1 : 0);
      break;
    case 0x8000:
      m_port0_hi = value;
      break;
    case 0x8002:
    case 0x8004:
    case 0x8006:
      m_mailbox_hi = value;
      break;
    case 0x8003:
    case 0x8005:
    case 0x8007:
      host_mailbox_write((addr - 0x8003) >> 1, static_cast<uint16_t>((m_mailbox_hi << 8) | value));
      break;
    case 0x8055:
      reset_firq();
      break;
    case 0x8001: {
      int64_t at = static_cast<int64_t>(m_tick) * 8;
      // Atomic controls are visible to a synthesizer edge at the frame boundary.
      if (m_params.instant_host && m_instant_ready)
        --at;
      const auto word = static_cast<uint16_t>((m_port0_hi << 8) | value);
      write_port0(word, at, static_cast<int64_t>(m_tick));
      if (m_global_hook && (word & 0xE000) == 0x2000)
        m_global_hook(m_global_hook_user, 0, 0, word, at);
      break;
    }
    case 0x8020:
      if (m_mdac_select_valid) {
        m_mdac_writes.push_back({static_cast<int64_t>(m_sample), m_mdac_select, value});
        if (m_mdac_select == 4 || m_mdac_select == 5)
          m_feedback_code[m_mdac_select - 4] = value;
        m_mdac_select_valid = false;
      }
      break;
    case 0x8022:
      m_mdac_select = 0;
      m_mdac_select_valid = true;
      break;
    case 0x8024:
      m_mdac_select = 1;
      m_mdac_select_valid = true;
      break;
    case 0x8036:
      m_mdac_select = 2;
      m_mdac_select_valid = true;
      break;
    case 0x8023:
      m_mdac_select = 3;
      m_mdac_select_valid = true;
      break;
    case 0x8025:
      m_mdac_select = 4;
      m_mdac_select_valid = true;
      break;
    case 0x8027:
      m_mdac_select = 5;
      m_mdac_select_valid = true;
      break;
    case 0x8026:
      m_mdac_select = 6;
      m_mdac_select_valid = true;
      break;
    case 0x8033:
      m_mdac_select = 7;
      m_mdac_select_valid = true;
      break;
    default:
      break;
    }
    return;
  }
  if (addr >= 0x8400)
    return;
  if (addr >= 0x6000) {
    m_ram[addr - 0x6000] = value;
    return;
  }
  if (addr >= 0x4000) {
    m_ram[addr & 0x1FFF] = value;
    return;
  }

  const uint8_t bank = m_bank;
  if (bank & 0x80) {
    switch (bank & 0x70) {
    case 0x00: {
      note_host_bus_access();
      const uint16_t off = addr & 0x1FFF;
      if ((off & 1) == 0) {
        m_host_byte_hi = value;
      } else {
        const uint16_t index = static_cast<uint16_t>(((bank & 0x0F) << 12) | ((off >> 1) & 0x0FFF));
        const uint16_t data = static_cast<uint16_t>((m_host_byte_hi << 8) | value);
        // A word at or above $1000 loads program RAM only while $80A3 holds the
        // DSPs for a load; running programs take it as a host word (123's page).
        const int load_dsp = index >> 12;
        const bool loading = m_bio_hold;
        if (m_params.instant_host && m_instant_ready) {
          if (index >= 0x1000 && (loading || load_dsp > 3)) {
            const int dsp = load_dsp;
            if (dsp >= 1 && dsp <= 3) {
              m_dsp[dsp - 1]->prog[index & 0x0FFF] = data;
              m_dsp[dsp - 1]->data[0] = static_cast<uint16_t>(dsp);
              m_dsp[dsp - 1]->data[2] = 0x000F;
            }
          } else if (index != 0 && (index >= 0x1000 || (index & 0x0800) == 0)) {
            if (m_atomic_host) {
              const int mask = word_targets(index);
              const int a = index & 0xFF;
              for (int d = 0; d < 3; d++) {
                if ((mask & (1 << d)) && a < 0x90) {
                  m_dsp[d]->data[a] = data;
                  m_host_data_touched[d][a] = true;
                }
              }
              m_host_words.push_back({static_cast<int64_t>(m_sample), index, data, 0, false, mask,
                                      static_cast<int64_t>(m_sample)});
              m_host_applied_serial++;
            } else {
              m_host_queue.push_back({index, data});
            }
          }
          m_host_word_serial++;
          return;
        }
        m_host_addr = index;
        m_host_data = data;
        if (m_host_addr != 0) {
          m_host_words.push_back({static_cast<int64_t>(m_sample), m_host_addr, m_host_data,
                                  m_host_polls_since_word, m_last_poll_timeout, 0, -1});
          m_host_polls_since_word = 0;
          m_last_poll_timeout = false;
        }
        if (m_host_addr != 0 && m_host_addr < 0x1000) {
          const int mask = word_targets(m_host_addr);
          for (int d = 0; d < 3; d++) {
            if (mask & (1 << d))
              m_host_data_touched[d][m_host_addr & 0xFF] = true;
          }
        }
        m_status &= ~0x41; // the pair writes address and data registers together
      }
      return;
    }
    case 0x20:
      m_nvram[addr & 0x1FFF] = value;
      return;
    case 0x40:
      m_ram[addr & 0x1FFF] = value;
      return;
    default:
      return;
    }
  }
  // Effect ROM pages are read-only.
}

void H35kBoard::lcd_write(uint16_t addr, uint8_t value) {
  if (addr == 0x8060) {
    if (value & 0x80) {
      m_lcd_cursor = value & 0x7F;
    } else if (value == 0x01) {
      std::memset(m_lcd_chars, ' ', sizeof(m_lcd_chars));
      m_lcd_cursor = 0;
    } else if (value == 0x02) {
      m_lcd_cursor = 0;
    }
    return;
  }
  if (addr != 0x8062)
    return;
  int row = 0;
  int col = m_lcd_cursor;
  if (col >= 0x40) {
    row = 1;
    col -= 0x40;
  }
  if (col < 40)
    m_lcd_chars[row][col] = static_cast<char>(value);
  m_lcd_cursor = (m_lcd_cursor + 1) & 0x7F;
  m_lcd_text.assign(m_lcd_chars[0], 40);
  while (!m_lcd_text.empty() && m_lcd_text.back() == ' ')
    m_lcd_text.pop_back();
  m_lcd_text.push_back('\n');
  std::string second(m_lcd_chars[1], 40);
  while (!second.empty() && second.back() == ' ')
    second.pop_back();
  m_lcd_text += second;
}

uint16_t H35kBoard::dsp_read(int dsp_index, int space, uint16_t addr) {
  if (space != AS_IO)
    return 0xFFFF;
  const int port = addr & 7;
  const int64_t at = access_tick(dsp_index, 0);
  const uint16_t delay_before = static_cast<uint16_t>(m_delay_addr);
  uint16_t delay_after = delay_before;
  switch (port) {
  case 0: {
    advance_synths_to(at * 8);
    uint16_t s = 0;
    const int64_t sample_start = static_cast<int64_t>(m_sample) * 104;
    int parity = static_cast<int>((at - sample_start) & 1);
    if (m_params.status_parity_invert)
      parity ^= 1;
    if (m_firq)
      s |= 0x0002;
    // Bit 3 is the OUT-5 D/A flag, bit 2 the OUT-6 D/A flag.
    if (m_da_need[0])
      s |= 0x0008;
    if (m_da_need[1])
      s |= 0x0004;
    if (parity)
      s |= 0x8000;
    if (!m_params.instant_host) {
      constexpr unsigned flag_bit[] = {10, 0, 9, 8, 13, 11, 14, 12};
      for (unsigned q = 0; q < std::size(flag_bit); ++q) {
        if ((m_status_flags & (1u << q)) != 0)
          s |= static_cast<uint16_t>(1u << flag_bit[q]);
      }
    }
    note_access(dsp_index, port, true, s, delay_before, delay_after);
    return s;
  }
  case 1:
  case 2:
  case 3:
    note_access(dsp_index, port, true, m_mailbox[port - 1], delay_before, delay_after);
    return m_mailbox[port - 1];
  case 4: {
    // Two DSPs reading the delay data on one tick share one bus cycle: both
    // latch the same word and the address steps once (Multi-Shift relies on it).
    const int64_t io_tick = access_tick(dsp_index, 1);
    if (io_tick == m_delay_read_tick && dsp_index != m_delay_read_dsp) {
      note_access(dsp_index, port, true, m_delay_read_value, delay_before, delay_after);
      return m_delay_read_value;
    }
    run_delay_cycles(io_tick);
    const uint16_t v = m_delay_latch;
    m_delay_addr = (m_delay_addr + 1) & m_delay_mask;
    m_delay_read_tick = io_tick;
    m_delay_read_dsp = dsp_index;
    m_delay_read_value = v;
    delay_after = static_cast<uint16_t>(m_delay_addr);
    note_access(dsp_index, port, true, v, delay_before, delay_after);
    return v;
  }
  case 5:
    m_status |= 0x40;
    note_access(dsp_index, port, true, m_host_addr, delay_before, delay_after);
    return m_host_addr;
  case 6:
    m_status |= 0x01;
    if (!m_host_words.empty()) {
      H35kHostWord &w = m_host_words.back();
      if (w.index == m_host_addr && w.taken_by_dsp == 0) {
        w.taken_by_dsp = dsp_index;
        w.taken_sample = static_cast<int64_t>(m_sample);
      }
    }
    if (m_last_word_pending && (m_host_addr >= 0x1000 || (m_host_addr & 0x0800) == 0)) {
      m_last_word_taken |= static_cast<uint8_t>(1u << (dsp_index - 1));
      if ((m_last_word_taken & m_last_word_targets) == m_last_word_targets)
        m_last_word_pending = false;
    }
    note_access(dsp_index, port, true, m_host_data, delay_before, delay_after);
    return m_host_data;
  case 7: {
    // The feedback MDAC sums the channel's converter output into the A/D
    // input; the model is an ideal one: code/256 of the word the converter
    // holds when the DSP reads the A/D, no filters, the sum saturated.
    advance_synths_to(at * 8);
    const int64_t sample_start = static_cast<int64_t>(m_sample) * 104;
    const int phase = static_cast<int>((at - sample_start) % 104);
    const int ch = phase < 52 ? 1 : 0;
    const int da = (ch == 0) == (m_params.da_left_is_pa5 != 0) ? 0 : 1;
    const int32_t sum =
        static_cast<int32_t>(static_cast<int16_t>(m_da_converter[da])) * m_feedback_code[ch] +
        static_cast<int32_t>(ch == 1 ? m_in_r : m_in_l) * 256;
    const int32_t scaled = sum >> 8;
    const uint16_t v = static_cast<uint16_t>(static_cast<int16_t>(scaled > 32767    ? 32767
                                                                  : scaled < -32768 ? -32768
                                                                                    : scaled));
    note_access(dsp_index, port, true, v, delay_before, delay_after);
    return v;
  }
  default:
    return 0xFFFF;
  }
}

void H35kBoard::dsp_write(int dsp_index, int space, uint16_t addr, uint16_t value) {
  if (space != AS_IO)
    return;
  const int port = addr & 7;
  const uint16_t delay_before = static_cast<uint16_t>(m_delay_addr);
  uint16_t delay_after = delay_before;
  if (port != 4 && port != 7)
    note_access(dsp_index, port, false, value, delay_before, delay_after);
  switch (port) {
  case 0:
    if ((value & 0xE000) == 0xC000)
      set_firq();
    else
      write_port0(value, access_tick(dsp_index, 1) * 8, access_tick(dsp_index, 1));
    break;
  case 1:
  case 2:
  case 3:
    m_mailbox[port - 1] = value;
    if (m_global_hook)
      m_global_hook(m_global_hook_user, dsp_index, port, value, access_tick(dsp_index, 1) * 8);
    break;
  case 4:
    run_delay_cycles(access_tick(dsp_index, 1));
    m_delay_input = value;
    m_delay_write_pending = true;
    note_access(dsp_index, port, false, value, delay_before, delay_after);
    break;
  case 5:
  case 6: {
    const int da = port == 5 ? 0 : 1;
    const int ch = (da == 0) == (m_params.da_left_is_pa5 != 0) ? 0 : 1;
    advance_synths_to(access_tick(dsp_index, 1) * 8);
    m_da_need[da] = false;
    m_da_latch[da] = value;
    if (m_da_events.size() < kEventLogLimit)
      m_da_events.push_back({access_tick(dsp_index, 1) * 8, ch, static_cast<int16_t>(value)});
    if (ch == 0)
      m_out_l = static_cast<int16_t>(value);
    else
      m_out_r = static_cast<int16_t>(value);
    break;
  }
  case 7:
    run_delay_cycles(access_tick(dsp_index, 1));
    // The counter's high stages are the card's page latch, which an address
    // write leaves alone; the base board has only these 16.
    m_delay_addr = ((m_delay_addr & ~0xFFFFu) | value) & m_delay_mask;
    delay_after = static_cast<uint16_t>(m_delay_addr);
    note_access(dsp_index, port, false, value, delay_before, delay_after);
    break;
  default:
    break;
  }
}

int H35kBoard::dsp_bio(int) {
  if (m_bio_hold)
    return ASSERT_LINE;
  const int phase = static_cast<int>(m_tick % 104);
  const int offset = (phase + 104 - m_params.bio_phase % 104) % 104;
  return offset < m_params.bio_width ? CLEAR_LINE : ASSERT_LINE;
}

int64_t H35kBoard::access_tick(int dsp, int kind) const {
  return m_instr_start[dsp] + (kind == 2 ? m_params.timestamp_tbl : m_params.timestamp_in_out);
}

// The memory runs one cycle every two ticks whether a DSP asks or not, each
// starting between an even tick and the odd one after it. A cycle takes the
// address counter as the strobes up to its even tick left it and either stores
// a pending write or fetches the word, which the output latch then holds from
// the next even tick on. A read therefore returns what the last finished cycle
// fetched, not the word at the address the counter holds now.
void H35kBoard::run_delay_cycles(int64_t tick) {
  const int64_t cycle = (tick - 1) >> 1;
  if (cycle > m_delay_cycle) {
    m_delay_latch = m_delay_fetch;
    if (m_delay_write_pending) {
      m_delay[delay_offset()] = m_delay_input;
      m_delay_write_pending = false;
    }
    m_delay_fetch = m_delay[delay_offset()];
    if (cycle > m_delay_cycle + 1)
      m_delay_latch = m_delay_fetch;
    m_delay_cycle = cycle;
  }
  if ((tick & 1) == 0)
    m_delay_latch = m_delay_fetch;
}

void H35kBoard::note_access(int dsp, int port, bool read, uint16_t value, uint16_t before,
                            uint16_t after) {
  const int64_t at = access_tick(dsp, 1);
  if (m_bus_log.size() < 200000)
    m_bus_log.push_back({at, static_cast<int>(m_sample), static_cast<int>(at - m_sample * 104), dsp,
                         m_dsp[dsp - 1]->pc(), port, read, value, before, after});
  const int slot = static_cast<int>(at % 104);
  for (auto &prev : m_tick_access[slot]) {
    if (prev.tick != at || prev.dsp == dsp)
      continue;
    // Status is a per-DSP flag register; the read and write decoders are separate.
    if (port == 0 || prev.port == 0 || read != prev.read)
      continue;
    if (read && prev.read && prev.port == port)
      continue;
    // PA7 (delay address) and PA4 (delay data) are separate registers.
    if ((port == 4 && prev.port == 7) || (port == 7 && prev.port == 4))
      continue;
    if ((port == 4 || port == 7) && (prev.port == 4 || prev.port == 7))
      m_delay_contention++;
    m_contention_count++;
    if (m_contention.size() < kContentionLogLimit) {
      char buf[128];
      std::snprintf(buf, sizeof(buf), "tick %lld: DSP%d %s PA%d and DSP%d %s PA%d", (long long)at,
                    prev.dsp, prev.read ? "IN" : "OUT", prev.port, dsp, read ? "IN" : "OUT", port);
      m_contention.push_back(buf);
    }
  }
  if (m_tick_access[slot].size() < 32)
    m_tick_access[slot].push_back({at, dsp, port, read, value});
}

void H35kBoard::set_input(int16_t left, int16_t right) {
  m_in_l = left;
  m_in_r = right;
}

void H35kBoard::get_output(int16_t &left, int16_t &right) const {
  left = m_out_l;
  right = m_out_r;
}

void H35kBoard::note_host_bus_access() {
  if (m_params.instant_host && m_instant_ready)
    return;
  if (m_tick >= static_cast<uint64_t>(m_host_slot_tick)) {
    m_host_slot_tick = (static_cast<int64_t>(m_tick) / 104 + 1) * 104;
  } else {
    m_host_stall_until = m_host_slot_tick;
    m_host_slot_tick += 104;
  }
}

void H35kBoard::step_cores_until(int64_t limit, bool run_host) {
  while (true) {
    int best = -1;
    int64_t best_tick = INT64_MAX;
    for (int i = 0; i < 4; i++) {
      if (i == 0 && !run_host)
        continue;
      if (i > 0 && (m_dsp_freeze_mask & (1u << (i - 1))) != 0)
        continue;
      if (m_next_tick[i] >= limit)
        continue;
      // An access on the frame boundary must see the new A/D input and latch state.
      if (i > 0 && (!m_params.instant_host || m_params.instant_host_frame_io) &&
          m_next_tick[i] + m_params.timestamp_in_out >= limit && m_dsp[i - 1]->next_is_io())
        continue;
      if (m_next_tick[i] < best_tick) {
        best_tick = m_next_tick[i];
        best = i;
      }
    }
    if (best < 0 || best_tick >= limit)
      break;
    m_tick = std::max(m_tick, static_cast<uint64_t>(best_tick));
    m_instr_start[best] = best_tick;
    if (best == 0) {
      if (m_instant_boot) {
        m_next_tick[0] = limit;
        continue;
      }
      const int used = m_host->run_instruction(1);
      m_next_tick[best] = best_tick + (used > 0 ? used : 1) * 4;
      if (m_next_tick[best] < m_host_stall_until)
        m_next_tick[best] = m_host_stall_until;
    } else {
      H35kDsp &d = *m_dsp[best - 1];
      if (m_dsp_reset) {
        m_next_tick[best] = limit;
        continue;
      }
      const int used = d.run_instruction(1);
      m_dsp_steps[best - 1]++;
      m_next_tick[best] = best_tick + (used > 0 ? used : 1) + d.branch_penalty(used);
    }
  }
}

void H35kBoard::run_samples(const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                            int16_t *out_r, size_t frames) {
  for (size_t f = 0; f < frames; f++) {
    for (int row = 0; row < 6; row++) {
      for (int col = 0; col < 4; col++) {
        if (m_key_release[row][col] != 0 && m_sample >= m_key_release[row][col]) {
          m_keys[row][col] = 0;
          m_key_release[row][col] = 0;
        }
      }
    }
    set_input(in_l ? in_l[f] : 0, in_r ? in_r[f] : 0);
    for (auto &v : m_tick_access)
      v.clear();

    const int64_t sample_start = static_cast<int64_t>(m_sample) * 104;
    const int64_t sample_end = sample_start + 104;
    const bool instant = m_params.instant_host && m_instant_ready;
    const int nmi_period =
        m_params.nmi_period_samples > 0 ? m_params.nmi_period_samples : (instant ? 44 : 0);
    const bool nmi = m_nmi_armed && (!m_params.instant_host || instant) && nmi_period > 0 &&
                     ((m_sample - m_nmi_origin) % static_cast<uint64_t>(nmi_period)) == 0;
    if (nmi && !m_wheel_steps.empty()) {
      m_wheel_phase = static_cast<uint8_t>(m_wheel_steps.front());
      m_wheel_steps.erase(m_wheel_steps.begin());
    }
    if (instant) {
      const bool firq = m_firq_service || m_instant_boot;
      m_firq_service = false;
      m_instant_boot = false;
      if (nmi || firq || !m_midi_fifo.empty()) {
        if (nmi) {
          m_host->set_input(INPUT_LINE_NMI, ASSERT_LINE);
          m_host->set_input(INPUT_LINE_NMI, CLEAR_LINE);
        }
        run_host_until_idle(20000000);
        m_tick = static_cast<uint64_t>(sample_start);
        m_next_tick[0] = sample_start;
        m_instr_start[0] = sample_start;
        m_host_stall_until = 0;
        m_host_slot_tick = sample_start;
      }
      apply_queued_host_word();
    } else if (nmi) {
      m_host->set_input(INPUT_LINE_NMI, ASSERT_LINE);
      m_host->set_input(INPUT_LINE_NMI, CLEAR_LINE);
    }

    step_cores_until(sample_end, !instant);
    advance_synths_to(sample_end * 8 - 1);

    m_tick = static_cast<uint64_t>(sample_end);
    if (out_l)
      out_l[f] = m_out_l;
    if (out_r)
      out_r[f] = m_out_r;
    m_sample++;
  }
}

// The FIRQ flip-flop holds the 6809's FIRQ line and DSP status bit 1 until the
// host resets it. The instant host services it at the next frame start.
void H35kBoard::set_firq() {
  if (m_firq)
    return;
  m_firq = true;
  m_host->set_input(M6809_FIRQ_LINE, ASSERT_LINE);
  if (m_params.instant_host && m_instant_ready)
    m_firq_service = true;
}

// The instant host sends its words one per frame after the handler has run, so
// the reset waits behind the words queued before it, as the 6809 waits for the
// DSPs to take each.
void H35kBoard::reset_firq() {
  m_host->set_input(M6809_FIRQ_LINE, CLEAR_LINE);
  if (m_params.instant_host && m_instant_ready && !m_host_queue.empty()) {
    QueuedWord reset{0, 0};
    reset.kind = kQueuedFirqReset;
    m_host_queue.push_back(reset);
    return;
  }
  m_firq = false;
  m_firq_resets++;
}

void H35kBoard::log_host_mailbox(int mailbox, uint16_t value) {
  if (m_host_mailbox_log.size() < kEventLogLimit)
    m_host_mailbox_log.push_back({static_cast<int64_t>(m_sample), mailbox, value});
}

void H35kBoard::host_mailbox_write(int mailbox, uint16_t value) {
  note_host_bus_access();
  if (m_params.instant_host && m_instant_ready && !m_host_queue.empty()) {
    QueuedWord write{static_cast<uint16_t>(mailbox), value};
    write.kind = kQueuedMailbox;
    m_host_queue.push_back(write);
    return;
  }
  m_mailbox[mailbox] = value;
  log_host_mailbox(mailbox, value);
}

// A write reaches the divide number register a moment later; the counter
// loads it at its next terminal count, so the period running now completes.
void H35kBoard::write_port0(uint16_t word, int64_t tick_eighths, int64_t delay_tick) {
  const uint8_t sub = (word >> 12) & 0x0F;
  if (sub == 2 || sub == 3) {
    advance_synths_to(tick_eighths);
    m_synth_w[sub - 2] = word & 0x0FFF;
  } else if ((word & 0xE000) == 0x8000) {
    const int q = (word >> 10) & 7;
    if (word & 1)
      m_status_flags |= static_cast<uint8_t>(1u << q);
    else
      m_status_flags &= static_cast<uint8_t>(~(1u << q));
  } else if ((word & 0xE000) == 0x0000 && m_delay_mask > 0xFFFF) {
    // U93 O0, WRITE DELAY PAGE, reaches only the expansion connector. GD12
    // picks the base board's own 64 K bank, which its always-enabled small
    // memory takes without a card; the rest of the word is the card's page.
    // Moving either reassigns the memory's address mid-cycle, so the cycle in
    // flight first lands its store where it started.
    run_delay_cycles(delay_tick);
    m_delay_small = (word & 0x1000) != 0;
    m_delay_addr = ((m_delay_addr & 0xFFFFu) | (static_cast<uint32_t>(word) << 16)) & m_delay_mask;
  }
}

int H35kBoard::synth_period(int synth) const {
  return m_params.synth_count_up ? 4096 - static_cast<int>(m_synth_w[synth])
                                 : static_cast<int>(m_synth_w[synth]);
}

// Source 0 and 1 are the synthesizers, 2 the 44.1 kHz sample clock. An edge
// moves each D/A it clocks from its input latch to the converter and sets the
// D/A's data-needed flag.
void H35kBoard::clock_das(int source, int64_t tick_eighths) {
  for (int da = 0; da < 2; da++) {
    const int clock = m_rate_mode == 0 ? 2 : m_rate_mode == 1 ? 1 : m_rate_mode == 2 ? da : -1;
    if (clock != source)
      continue;
    m_da_need[da] = true;
    m_da_converter[da] = m_da_latch[da];
    if (source != 2 && m_conversions.size() < kEventLogLimit) {
      const int ch = (da == 0) == (m_params.da_left_is_pa5 != 0) ? 0 : 1;
      m_conversions.push_back({tick_eighths, ch, static_cast<int16_t>(m_da_latch[da])});
    }
  }
}

void H35kBoard::advance_synths_to(int64_t tick_eighths) {
  for (;;) {
    int source = 2;
    int64_t next = m_sample_clock_next;
    for (int s = 0; s < 2; s++) {
      if (m_synth_next_edge[s] < next) {
        next = m_synth_next_edge[s];
        source = s;
      }
    }
    if (next > tick_eighths)
      return;
    clock_das(source, next);
    if (source == 2)
      m_sample_clock_next += 104 * 8;
    else
      m_synth_next_edge[source] += synth_period(source);
  }
}

bool H35kBoard::write_access_trace(const std::string &path, int samples) {
  m_bus_log.clear();
  run_samples(nullptr, nullptr, nullptr, nullptr, static_cast<size_t>(samples));
  std::ofstream out(path);
  if (!out)
    return false;
  out << "sample tick_in_sample dsp pc read port value delay_before delay_after\n";
  for (const auto &a : m_bus_log) {
    out << a.sample << ' ' << a.tick_in_sample << ' ' << a.dsp << ' ' << std::hex << a.pc
        << std::dec << ' ' << (a.read ? "IN" : "OUT") << ' ' << a.port << ' ' << std::hex << a.value
        << ' ' << a.delay_addr_before << ' ' << a.delay_addr_after << std::dec << '\n';
  }
  return true;
}

bool H35kBoard::run_until_main(int max_samples) {
  int16_t l = 0, r = 0;
  for (int i = 0; i < max_samples; i++) {
    run_samples(&l, &r, &l, &r, 1);
    const uint16_t pc = m_host->pc();
    if (pc >= 0x855B && pc <= 0x8577) {
      if (m_params.instant_host)
        m_instant_ready = true;
      return true;
    }
  }
  return false;
}

uint16_t H35kBoard::dsp_program(int dsp, int addr) const {
  if (dsp < 1 || dsp > 3 || addr < 0 || addr > 0xFFFF)
    return 0;
  return m_dsp[dsp - 1]->prog[static_cast<size_t>(addr) & 0x0FFF];
}

uint16_t H35kBoard::dsp_data(int dsp, int addr) const {
  if (dsp < 1 || dsp > 3 || addr < 0 || addr >= 0x90)
    return 0;
  return m_dsp[dsp - 1]->data[addr];
}

void H35kBoard::set_dsp_data(int dsp, int addr, uint16_t v) {
  if (dsp < 1 || dsp > 3 || addr < 0 || addr >= 0x90)
    return;
  m_dsp[dsp - 1]->data[addr] = v;
}

void H35kBoard::set_dsp_program(int dsp, int addr, uint16_t v) {
  if (dsp < 1 || dsp > 3 || addr < 0 || addr > 0x0FFF)
    return;
  m_dsp[dsp - 1]->prog[static_cast<size_t>(addr)] = v;
}

void H35kBoard::set_dsp_pc(int dsp, uint16_t pc) {
  if (dsp < 1 || dsp > 3)
    return;
  m_dsp[dsp - 1]->set_pc(pc);
  m_next_tick[dsp] = static_cast<int64_t>(m_sample) * 104;
}

void H35kBoard::set_mailbox(int index, uint16_t v) {
  if (index < 0 || index >= 3)
    return;
  m_mailbox[index] = v;
}

void H35kBoard::set_atomic_host(bool enable) {
  m_atomic_host = enable;
  if (enable) {
    m_nmi_origin = m_sample;
    for (const auto &word : m_host_queue) {
      if (word.kind == kQueuedFirqReset) {
        m_firq = false;
        m_firq_resets++;
      } else if (word.kind == kQueuedMailbox) {
        m_mailbox[word.index] = word.value;
        log_host_mailbox(word.index, word.value);
      } else if (word.index != 0 && (word.index >= 0x1000 || (word.index & 0x0800) == 0)) {
        const int mask = word_targets(word.index);
        const int a = word.index & 0xFF;
        for (int d = 0; d < 3; d++) {
          if ((mask & (1 << d)) && a < 0x90) {
            m_dsp[d]->data[a] = word.value;
            m_host_data_touched[d][a] = true;
          }
        }
      }
    }
    m_host_queue.clear();
    m_last_word_pending = false;
    m_host_addr = 0;
    m_host_data = 0;
  } else {
    m_nmi_origin = 0;
  }
}

void H35kBoard::set_lfsr(uint8_t b0, uint8_t b1, uint8_t b2) {
  m_ram[0x1DC] = b0;
  m_ram[0x1DD] = b1;
  m_ram[0x1DE] = b2;
  m_restore_lfsr = false;
}

void H35kBoard::reset_da_phase() {
  const int64_t frame_start = static_cast<int64_t>(m_sample) * 832;
  m_synth_next_edge[0] = frame_start;
  m_synth_next_edge[1] = frame_start;
  m_da_need[0] = m_da_need[1] = false;
  m_da_latch[0] = m_da_latch[1] = 0;
  m_da_converter[0] = m_da_converter[1] = 0;
  m_dsp[0]->set_ar0(0);
  m_dsp[1]->set_ar0(0);
}

bool H35kBoard::patch_rom_byte(int rom, size_t offset, uint8_t expected, uint8_t value) {
  std::vector<uint8_t> *roms[] = {&m_rom1, &m_rom2, &m_rom3, &m_rom4};
  if (rom < 0 || static_cast<size_t>(rom) >= std::size(roms))
    return false;
  auto &bytes = *roms[rom];
  if (offset >= bytes.size() || bytes[offset] != expected)
    return false;
  bytes[offset] = value;
  return true;
}

void H35kBoard::set_dsp_freeze(uint8_t mask) {
  const uint8_t prev = m_dsp_freeze_mask;
  m_dsp_freeze_mask = mask & 0x07u;
  const int64_t now = static_cast<int64_t>(m_sample) * 104;
  for (int d = 0; d < 3; d++) {
    if ((prev & (1u << d)) != 0 && (m_dsp_freeze_mask & (1u << d)) == 0)
      m_next_tick[d + 1] = now;
  }
}

void H35kBoard::host_instruction(uint16_t pc) {
  // $A206 loads the program NVRAM names; the instant host runs that load in one
  // slice, as it runs a program change.
  if (pc == 0xA206 && m_params.instant_host && !m_instant_ready && !nvram_blank()) {
    m_instant_ready = true;
    m_instant_boot = true;
  }
  if (m_atomic_host && pc == 0x859C) {
    m_saved_lfsr[0] = m_ram[0x1DC];
    m_saved_lfsr[1] = m_ram[0x1DD];
    m_saved_lfsr[2] = m_ram[0x1DE];
    m_restore_lfsr = true;
  } else if (m_restore_lfsr && pc == 0x859F) {
    m_ram[0x1DC] = m_saved_lfsr[0];
    m_ram[0x1DD] = m_saved_lfsr[1];
    m_ram[0x1DE] = m_saved_lfsr[2];
    m_restore_lfsr = false;
  }
  if (pc == 0x855B) {
    m_main_loop_entries++;
    m_main_loop_seen = true;
  }
  if (m_host_trace)
    std::fprintf(m_host_trace, "%02X %04X\n", m_bank, pc);
}

void H35kBoard::set_host_trace(const char *path) {
  if (m_host_trace)
    std::fclose(m_host_trace);
  m_host_trace = path ? std::fopen(path, "w") : nullptr;
}

uint16_t H35kBoard::host_ram(uint16_t addr) const {
  if (addr < 0x4000 || addr > 0x7FFF)
    return 0;
  return m_ram[addr & 0x1FFF];
}

bool H35kBoard::run_host_until_idle(int max_instructions) {
  const int64_t saved_tick = static_cast<int64_t>(m_tick);
  const int64_t sample_start = static_cast<int64_t>(m_sample) * 104;
  m_tick = static_cast<uint64_t>(sample_start);
  uint64_t last_serial = m_host_word_serial;
  size_t last_mdac = m_mdac_writes.size();
  int idle_passes = 0;
  int64_t host_tick = sample_start;
  uint64_t last_main = m_main_loop_entries;

  for (int i = 0; i < max_instructions; i++) {
    m_instr_start[0] = host_tick;
    // $94E9 waits for the next 1 kHz NMI to publish the wheel snapshot. In
    // instant-host mode no sample clock runs during this slice, so deliver the
    // tick the real machine would deliver while the 6809 spins.
    const uint16_t wait_pc = m_host->pc();
    if (m_panel_tick_injection && wait_pc >= 0x94F0 && wait_pc <= 0x9507 && m_ram[0x172] != 0) {
      m_host->set_input(INPUT_LINE_NMI, ASSERT_LINE);
      m_host->set_input(INPUT_LINE_NMI, CLEAR_LINE);
    }
    const int used = m_host->run_instruction(1);
    host_tick += (used > 0 ? used : 1) * 4;
    if (m_main_loop_entries == last_main)
      continue;
    last_main = m_main_loop_entries;
    // $6082 is 0 while the OS MIDI ring holds a byte, $FF when it is empty.
    const bool quiet = m_midi_fifo.empty() && m_ram[0x82] == 0xFF &&
                       m_host_word_serial == last_serial && m_mdac_writes.size() == last_mdac;
    idle_passes = quiet ? idle_passes + 1 : 0;
    last_serial = m_host_word_serial;
    last_mdac = m_mdac_writes.size();
    if (idle_passes >= 2) {
      m_tick = static_cast<uint64_t>(saved_tick);
      return true;
    }
  }
  m_tick = static_cast<uint64_t>(saved_tick);
  return false;
}

void H35kBoard::apply_queued_host_word() {
  if (m_host_queue.empty())
    return;
  for (int d = 0; d < 3; d++) {
    if (m_dsp[d]->pc() < 0x800)
      return;
  }
  if (m_last_word_pending) {
    if (++m_last_word_wait <= 65536)
      return;
    m_last_word_pending = false;
  }
  const QueuedWord word = m_host_queue.front();
  m_host_queue.erase(m_host_queue.begin());
  if (word.kind == kQueuedMailbox) {
    m_mailbox[word.index] = word.value;
    log_host_mailbox(word.index, word.value);
    return;
  }
  if (word.kind == kQueuedFirqReset) {
    m_firq = false;
    m_firq_resets++;
    return;
  }
  m_host_addr = word.index;
  m_host_data = word.value;
  m_status &= ~0x41;
  m_host_words.push_back({static_cast<int64_t>(m_sample), word.index, word.value, 0, false, 0, -1});
  m_host_applied_serial++;
  m_last_word_pending = true;
  m_last_word_targets = static_cast<uint8_t>(word_targets(word.index));
  m_last_word_taken = 0;
  m_last_word_wait = 0;
  const int mask = word_targets(word.index);
  const int addr = word.index & 0xFF;
  for (int d = 0; d < 3; d++) {
    if (mask & (1 << d))
      m_host_data_touched[d][addr] = true;
  }
}

size_t H35kBoard::settle(int max_frames) {
  constexpr int kSettleStableFrames = 64;
  if (max_frames <= 0)
    return 0;
  uint64_t last_applied = m_host_applied_serial;
  size_t last_log = m_host_words.size();
  int stable = 0;
  size_t used = 0;
  while (used < static_cast<size_t>(max_frames)) {
    run_samples(nullptr, nullptr, nullptr, nullptr, 1);
    used++;
    bool changed = m_host_applied_serial != last_applied || m_host_words.size() != last_log ||
                   !m_host_queue.empty() || m_last_word_pending || !m_midi_fifo.empty();
    last_applied = m_host_applied_serial;
    last_log = m_host_words.size();
    for (int d = 0; d < 3; d++) {
      for (int a = 0; a < 0x90; a++) {
        if (!m_host_data_touched[d][a])
          continue;
        if (m_dsp[d]->data[a] != m_host_data_last[d][a]) {
          m_host_data_last[d][a] = m_dsp[d]->data[a];
          changed = true;
        }
      }
    }
    stable = changed ? 0 : stable + 1;
    if (stable >= kSettleStableFrames)
      return used;
  }
  return used;
}

int H35kBoard::loaded_tag(int dsp) const {
  const std::vector<uint8_t> *roms[4] = {&m_rom1, &m_rom2, &m_rom3, &m_rom4};
  for (int r = 0; r < 4; r++) {
    const auto &rom = *roms[r];
    for (size_t page = 0; page < rom.size(); page += 0x4000) {
      if (page + 0x4000 > rom.size() || be16(rom, page) != 0xAA55)
        continue;
      size_t at = page;
      while (at + 8 <= page + 0x4000) {
        const uint16_t tag = be16(rom, at);
        const uint16_t len = be16(rom, at + 2);
        if (tag == 0xFFFF || len < 8 || at + len > page + 0x4000)
          break;
        if ((tag & 0x00F0) == 0x0010 && len >= 10 && be16(rom, at + 8) == 0x0800) {
          const size_t words = (len - 10) / 2;
          bool match = true;
          for (size_t i = 0; i < words; i++) {
            if (m_dsp[dsp]->prog[0x800 + i] != be16(rom, at + 10 + i * 2)) {
              match = false;
              break;
            }
          }
          if (match)
            return tag;
        }
        at += len;
      }
    }
  }
  return -1;
}

void H35kBoard::midi_push(const uint8_t *bytes, size_t count) {
  if (!bytes || count == 0)
    return;
  m_midi_fifo.insert(m_midi_fifo.end(), bytes, bytes + count);
  m_host->set_input(M6809_IRQ_LINE, ASSERT_LINE);
}

void H35kBoard::midi_push_sync(const uint8_t *bytes, size_t count) {
  if (!bytes || count == 0)
    return;
  if (!m_params.instant_host || !m_instant_ready) {
    midi_push(bytes, count);
    return;
  }
  for (size_t i = 0; i < count; i++) {
    m_midi_fifo.push_back(bytes[i]);
    m_host->set_input(M6809_IRQ_LINE, ASSERT_LINE);
    run_host_until_idle(20000000);
  }
}

void H35kBoard::key_press(int row, int col, int down) {
  if (row < 0 || row >= 6 || col < 0 || col >= 4)
    return;
  m_keys[row][col] = static_cast<uint8_t>(down != 0);
  m_key_release[row][col] = 0;
}

void H35kBoard::key_click(int row, int col) {
  if (row < 0 || row >= 6 || col < 0 || col >= 4)
    return;
  // Two panel scans (2 x 30 ms) with the key down, then the caller runs the
  // release frame; real-time mode has no other clock to schedule it.
  m_keys[row][col] = 1;
  m_key_release[row][col] = m_sample + 2 * 1320;
}

void H35kBoard::key_click_sync(int row, int col) {
  if (row < 0 || row >= 6 || col < 0 || col >= 4)
    return;
  static constexpr uint8_t kColumnBit[4] = {0x01, 0x02, 0x10, 0x20};
  auto seen = [this, row, col](bool down) {
    const uint8_t value = m_ram[0x04E + row];
    return ((value & kColumnBit[col]) == 0) == down;
  };
  auto tick = [this] {
    m_host->set_input(INPUT_LINE_NMI, ASSERT_LINE);
    m_host->set_input(INPUT_LINE_NMI, CLEAR_LINE);
    run_host_until_idle(20000000);
  };
  m_panel_tick_injection = true;
  m_keys[row][col] = 1;
  for (int i = 0; i < 40 && !seen(true); i++)
    tick();
  for (int i = 0; i < 30; i++)
    tick();
  m_keys[row][col] = 0;
  for (int i = 0; i < 40 && !seen(false); i++)
    tick();
  m_panel_tick_injection = false;
}

void H35kBoard::wheel_turn(int detents) {
  if (detents == 0)
    return;
  const int clicks = detents < 0 ? -detents : detents;
  auto push = [this](int phase) {
    m_wheel_steps.push_back(static_cast<int8_t>(phase));
    m_wheel_plan = static_cast<uint8_t>(phase);
  };
  // One idle sample clears $9473's latched direction ($6171) without a count.
  push(m_wheel_plan);
  switch (detents > 0 ? m_wheel_plan : m_wheel_plan + 4) {
  case 0:
    push(2);
    break;
  case 1:
    push(0);
    push(2);
    break;
  case 2:
    push(3);
    push(1);
    break;
  case 3:
    push(1);
    break;
  case 4:
    push(3);
    push(2);
    break;
  case 5:
    push(3);
    push(2);
    break;
  case 6:
    push(0);
    push(3);
    push(2);
    break;
  case 7:
    push(2);
    break;
  default:
    break;
  }
  // The decoder counts one step per 1<->2 phase change.
  int phase = m_wheel_plan;
  for (int i = 0; i < clicks; i++) {
    phase = phase == 1 ? 2 : 1;
    push(phase);
  }
  push(phase);
}
