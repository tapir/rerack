// H3500 board model: 6809 host, three TMS32010 DSPs and the global bus.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "emu.h"
#include "m6809.h"
#include "tms320c1x.h"

struct H35kParams {
  // Which effect ROM sits in each of the four sockets (0=ROM2, 1=ROM3, 2=ROM4,
  // -1=empty). Socket 0 is selected by bank bits 5..4 == 0.
  int socket_map[4] = {-1, 0, 1, 2};

  int bio_phase = 0;
  int bio_width = 4;

  int nmi_period_samples = 0;
  int status_parity_invert = 0;

  int timestamp_in_out = 1;
  int timestamp_tbl = 2;

  int da_left_is_pa5 = 1;
  int synth_count_up = 1; // 1: period = 4096 - W counts of CLK1; 0: period = W
  int midi_channel = 0;
  // Delay memory in 64 K-word pages: 1 base RAM, 16 HS322, 64 HS396.
  int delay_pages = 1;
  int instant_host = 0; // 1: the 6809 runs between frames only
  bool instant_host_frame_io = false;
};

struct BusAccess {
  int64_t tick;
  int sample;
  int tick_in_sample;
  int dsp;
  uint16_t pc;
  int port;
  bool read;
  uint16_t value;
  uint16_t delay_addr_before;
  uint16_t delay_addr_after;
};

struct H35kHostWord {
  int64_t sample;
  uint16_t index;
  uint16_t value;
  int polls;
  bool timed_out;
  int taken_by_dsp;
  int64_t taken_sample;
};

struct H35kHostMailbox {
  int64_t sample; // the frame at whose start the write reached the mailbox
  int mailbox;    // 0..2: mailboxes 1..3
  uint16_t value;
};

struct H35kDaEvent {
  int64_t tick_eighths;
  int channel;
  int16_t word;
};

struct H35kMdacWrite {
  int64_t sample;
  uint16_t select;
  uint8_t code;
};

class H35kBoard;

class Host6809 : public mc6809e_device {
public:
  Host6809(const machine_config &cfg, H35kBoard *board);
  uint8_t read8(int space, uint16_t addr) override;
  void write8(int space, uint16_t addr, uint8_t value) override;
  uint16_t pc() const { return m_pc.w; }
  uint16_t s() const { return m_s.w; }
  void set_pc(uint16_t v) { m_pc.w = v; }
  void set_s(uint16_t v) { m_s.w = v; }
  void debugger_instruction_hook(u32 pc) override;
  void set_input(int line, int state) { execute_set_input(line, state); }

private:
  H35kBoard *m_board;
};

class H35kDsp : public tms320c10_device {
public:
  H35kDsp(const machine_config &cfg, H35kBoard *board, int index);
  uint8_t read8(int space, uint16_t addr) override;
  void write8(int space, uint16_t addr, uint8_t value) override;
  uint16_t read16(int space, uint16_t addr) override;
  void write16(int space, uint16_t addr, uint16_t value) override;
  int bio_read() override;

  int index() const { return m_index; }
  uint16_t pc() const { return m_pc; }
  void set_pc(uint16_t v) {
    if (m_state_pc16)
      *m_state_pc16 = v;
    m_pc = v;
  }
  void set_ar0(uint16_t v) {
    if (m_state_ar0)
      *m_state_ar0 = v;
  }
  void clear_pc() { m_pc = 0; }
  bool next_is_io() const;
  int branch_penalty(int used_cycles) const;
  void debugger_instruction_hook(u32 pc) override;

  std::array<uint16_t, 32> boot{};
  std::array<uint16_t, 4096> prog{};
  std::array<uint16_t, 256> data{};

private:
  H35kBoard *m_board;
  int m_index;
  uint16_t m_pc = 0;
  uint16_t m_last_opcode = 0;
};

class H35kBoard {
public:
  explicit H35kBoard(const H35kParams &params);
  ~H35kBoard();

  bool load_roms(const std::string &dir);
  bool load_nvram(const std::string &path);
  bool save_nvram(const std::string &path) const;
  bool nvram_blank() const { return m_nvram[8] == 0xFF && m_nvram[9] == 0xFF; }
  void set_nvram(const std::vector<uint8_t> &image) { m_nvram = image; }

  void reset();
  void run_samples(const int16_t *in_l, const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                   size_t frames);
  bool write_access_trace(const std::string &path, int samples);
  bool run_until_main(int max_samples);

  uint8_t read8(uint16_t addr);
  void write8(uint16_t addr, uint8_t value);
  uint16_t dsp_read(int dsp, int space, uint16_t addr);
  void dsp_write(int dsp, int space, uint16_t addr, uint16_t value);
  int dsp_bio(int dsp);

  void set_input(int16_t left, int16_t right);
  void get_output(int16_t &left, int16_t &right) const;
  const std::string &lcd_text() const { return m_lcd_text; }
  const std::vector<BusAccess> &bus_log() const { return m_bus_log; }
  void clear_bus_log() { m_bus_log.clear(); }
  void clear_da_events() { m_da_events.clear(); }
  void clear_conversions() { m_conversions.clear(); }
  const std::vector<H35kDaEvent> &conversions() const { return m_conversions; }
  const std::vector<H35kHostWord> &host_words() const { return m_host_words; }
  void clear_host_words() { m_host_words.clear(); }
  const std::vector<H35kMdacWrite> &mdac_writes() const { return m_mdac_writes; }
  void clear_mdac_writes() { m_mdac_writes.clear(); }
  const std::vector<H35kDaEvent> &da_events() const { return m_da_events; }
  int rate_mode() const { return m_rate_mode; }
  int synth_word(int synth) const { return m_synth_w[synth]; }
  uint64_t firq_resets() const { return m_firq_resets; }
  uint16_t mailbox(int index) const { return m_mailbox[index]; }
  const std::vector<H35kHostMailbox> &host_mailbox_log() const { return m_host_mailbox_log; }
  const std::vector<std::string> &contention() const { return m_contention; }
  size_t contention_count() const { return m_contention_count; }
  void clear_contention() {
    m_contention.clear();
    m_contention_count = 0;
    m_delay_contention = 0;
  }
  uint64_t delay_contention() const { return m_delay_contention; }
  uint64_t sample_index() const { return m_sample; }
  // A write the memory has not cycled in yet counts as stored.
  uint16_t delay_word_at(uint32_t offset) const {
    return m_delay_write_pending && offset == delay_offset() ? m_delay_input : m_delay[offset];
  }
  // `a` is an absolute address: page bits above the low 16 address one 64 K page.
  uint16_t delay_at(uint32_t a) const { return delay_word_at(a & m_delay_mask); }
  uint32_t delay_nonzero() const {
    uint32_t n = 0;
    for (uint32_t i = 0; i < m_delay.size(); i++)
      n += delay_word_at(i) != 0;
    return n;
  }
  // The page word's bit 12 selects the base board's own 64 K bank in place of the
  // card's pages. Without a card every access is that one bank.
  uint32_t delay_offset() const {
    return m_delay_small ? m_delay_small_base + (m_delay_addr & 0xFFFF)
                         : m_delay_addr & m_delay_mask;
  }
  uint32_t delay_size() const {
    return m_delay_small_base != 0 ? m_delay_small_base + 0x10000 : 0x10000;
  }
  uint16_t delay_small_at(uint32_t low) const {
    return delay_word_at(m_delay_small_base + (low & 0xFFFF));
  }
  uint16_t delay_address() const { return static_cast<uint16_t>(m_delay_addr); }
  int delay_pages() const { return static_cast<int>((m_delay_mask + 1) >> 16); }
  int delay_page() const { return static_cast<int>(m_delay_addr >> 16); }
  int delay_small() const { return m_delay_small ? 1 : 0; }
  uint32_t delay_words() const { return static_cast<uint32_t>(m_delay.size()); }
  int64_t synth_next_edge(int synth) const { return m_synth_next_edge[synth & 1]; }
  bool da_need(int da) const { return m_da_need[da & 1]; }
  uint16_t da_latch(int da) const { return m_da_latch[da & 1]; }
  uint16_t da_converter(int da) const { return m_da_converter[da & 1]; }
  uint16_t dsp_data(int dsp, int addr) const;
  uint16_t host_ram(uint16_t addr) const;
  void set_host_trace(const char *path);
  void host_instruction(uint16_t pc);
  size_t settle(int max_frames);
  int64_t instruction_tick(int dsp) const { return m_instr_start[dsp]; }
  void note_host_bus_access();
  void delay_fill(uint16_t v) {
    m_delay.assign(m_delay.size(), v);
    m_delay_fetch = m_delay_latch = v;
  }
  // The other board's memory as it stands once its write in flight has landed,
  // replacing this board's own, a write in flight included. A copy needs the same
  // capacities: between different ones it does nothing, as the work bank and the
  // card's pages would not line up.
  void copy_delay_from(const H35kBoard &other) {
    if (m_delay.size() != other.m_delay.size())
      return;
    m_delay = other.m_delay;
    m_delay_small = other.m_delay_small;
    m_delay_write_pending = false;
    if (other.m_delay_write_pending)
      m_delay[other.delay_offset()] = other.m_delay_input;
    m_delay_fetch = m_delay_latch = m_delay[delay_offset()];
  }
  void set_delay_word(uint32_t addr, uint16_t v) { m_delay[addr & m_delay_mask] = v; }
  void set_dsp_data(int dsp, int addr, uint16_t v);
  void set_dsp_program(int dsp, int addr, uint16_t v);
  void set_dsp_pc(int dsp, uint16_t pc);
  void set_mailbox(int index, uint16_t v);
  void set_atomic_host(bool enable);
  void reset_da_phase();
  bool patch_rom_byte(int rom, size_t offset, uint8_t expected, uint8_t value);
  void set_lfsr(uint8_t b0, uint8_t b1, uint8_t b2);
  void set_dsp_freeze(uint8_t mask);
  uint64_t dsp_steps(int i) const { return m_dsp_steps[i]; }
  using DspHook = void (*)(void *user, int dsp, uint16_t pc, int64_t tick);
  void set_dsp_hook(DspHook hook, void *user) {
    m_dsp_hook = hook;
    m_dsp_hook_user = user;
  }
  using GlobalHook = void (*)(void *user, int dsp, int port, uint16_t word, int64_t tick_eighths);
  void set_global_hook(GlobalHook hook, void *user) {
    m_global_hook = hook;
    m_global_hook_user = user;
  }
  uint16_t dsp_program(int dsp, int addr) const;
  void midi_push(const uint8_t *bytes, size_t count);
  void midi_push_sync(const uint8_t *bytes, size_t count);
  void key_press(int row, int col, int down);
  void key_click(int row, int col);
  void key_click_sync(int row, int col);
  void set_panel_tick_injection(bool enable) { m_panel_tick_injection = enable; }
  void wheel_turn(int detents);
  bool wheel_pending() const { return !m_wheel_steps.empty(); }

  Host6809 &host() { return *m_host; }
  H35kDsp &dsp(int i) { return *m_dsp[i]; }
  const H35kParams &params() const { return m_params; }
  const std::vector<uint8_t> &nvram() const { return m_nvram; }
  bool main_loop_seen() const { return m_main_loop_seen; }
  const std::string &last_error() const { return m_last_error; }

  // Match a DSP's program RAM against the DSP-program segments in the ROMs.
  int loaded_tag(int dsp) const;

private:
  friend class Host6809;
  friend class H35kDsp;

  void step_cores_until(int64_t tick_limit, bool run_host = true);
  bool run_host_until_idle(int max_instructions);
  void apply_queued_host_word();
  void note_access(int dsp, int port, bool read, uint16_t value, uint16_t before = 0,
                   uint16_t after = 0);
  void run_delay_cycles(int64_t tick);
  int64_t access_tick(int dsp, int kind) const;
  void lcd_write(uint16_t addr, uint8_t value);
  void write_port0(uint16_t word, int64_t tick_eighths, int64_t delay_tick);
  int synth_period(int synth) const;
  void advance_synths_to(int64_t tick_eighths);
  void clock_das(int source, int64_t tick_eighths);
  void set_firq();
  void reset_firq();
  void host_mailbox_write(int mailbox, uint16_t value);
  void log_host_mailbox(int mailbox, uint16_t value);

  H35kParams m_params;
  std::vector<uint8_t> m_rom1, m_rom2, m_rom3, m_rom4;
  std::vector<uint8_t> m_nvram;
  std::array<uint8_t, 8192> m_ram{};

  uint8_t m_bank = 0;
  uint16_t m_host_addr = 0;
  uint16_t m_host_data = 0;
  uint8_t m_host_byte_hi = 0;
  uint8_t m_port0_hi = 0;
  uint8_t m_status = 0;
  bool m_nmi_armed = false;
  bool m_main_loop_seen = false;
  uint64_t m_main_loop_entries = 0; // instruction starts at $855B
  std::string m_last_error;

  bool m_dsp_reset = false;
  bool m_bio_hold = false;

  uint8_t m_key_row = 0;
  uint8_t m_keys[6][4] = {};
  uint64_t m_key_release[6][4] = {};
  uint8_t m_wheel_phase = 0;
  uint8_t m_wheel_plan = 0;
  bool m_panel_tick_injection = false;
  std::vector<int8_t> m_wheel_steps;
  char m_lcd_chars[2][40] = {};
  int m_lcd_cursor = 0;
  std::string m_lcd_text;

  std::vector<uint8_t> m_midi_fifo;

  std::vector<H35kHostWord> m_host_words;
  std::vector<H35kMdacWrite> m_mdac_writes;
  std::vector<H35kDaEvent> m_da_events;
  std::vector<H35kDaEvent> m_conversions; // synthesizer-clocked D/A conversions
  int m_rate_mode = 0;
  uint16_t m_synth_w[2] = {0x0CC0, 0x0CC0}; // divide numbers: 0 = left, 1 = right
  int64_t m_synth_next_edge[2] = {0, 0};    // next reload, absolute eighths of a DSP tick
  int64_t m_sample_clock_next = 0;          // next 44.1 kHz edge, eighths
  bool m_da_need[2] = {false, false}; // by D/A port: 0 = OUT5, 1 = OUT6
  uint16_t m_da_latch[2] = {0, 0};    // the word a DSP wrote, by D/A port
  uint16_t m_da_converter[2] = {0, 0}; // the word each converter holds, by D/A port
  uint8_t m_feedback_code[2] = {0, 0}; // the feedback MDACs, left and right
  uint8_t m_status_flags = 0; // U83 Q0..Q7
  bool m_firq = false;         // U80, set by a DSP's PEL FIRQ write, reset by the host at $8055
  uint64_t m_firq_resets = 0;
  std::vector<H35kHostMailbox> m_host_mailbox_log;
  bool m_firq_service = false; // instant host: the 6809 has not run since U80 was set
  bool m_instant_boot = false; // instant host: the boot reached the stored program's load
  uint8_t m_mailbox_hi = 0;      // the high byte of a host mailbox write
  uint16_t m_global_latch = 0;   // the word a host global-bus read latched, at $8050/$8051

  std::vector<uint16_t> m_delay;
  uint32_t m_delay_mask = 0xFFFF;
  uint32_t m_delay_small_base = 0; // the base bank's first word; 0 without a card
  uint32_t m_delay_addr = 0;
  bool m_delay_small = false; // the page word last written selected the base bank
  int64_t m_delay_cycle = INT64_MIN; // the last memory cycle begun, two ticks each
  uint16_t m_delay_fetch = 0;        // what that cycle fetched or stored
  uint16_t m_delay_latch = 0;        // the output latch a read returns
  uint16_t m_delay_input = 0;        // the input latch a write loads
  bool m_delay_write_pending = false;
  int64_t m_delay_read_tick = INT64_MIN;
  int m_delay_read_dsp = 0;
  uint16_t m_delay_read_value = 0;

  int16_t m_in_l = 0, m_in_r = 0;
  int16_t m_out_l = 0, m_out_r = 0;

  uint16_t m_mailbox[3] = {};

  machine_config m_cfg;
  std::unique_ptr<Host6809> m_host;
  std::unique_ptr<H35kDsp> m_dsp[3];
  int64_t m_next_tick[4] = {};
  int64_t m_instr_start[4] = {};

  uint64_t m_sample = 0;
  uint64_t m_tick = 0;
  uint64_t m_dsp_steps[3] = {};
  DspHook m_dsp_hook = nullptr;
  void *m_dsp_hook_user = nullptr;
  GlobalHook m_global_hook = nullptr;
  void *m_global_hook_user = nullptr;
  FILE *m_host_trace = nullptr;
  uint64_t m_host_word_serial = 0;
  uint64_t m_host_applied_serial = 0;
  bool m_instant_ready = false;
  bool m_atomic_host = false;
  bool m_restore_lfsr = false;
  uint8_t m_saved_lfsr[3] = {};
  uint64_t m_nmi_origin = 0;
  uint8_t m_dsp_freeze_mask = 0;
  bool m_host_data_touched[3][0x90] = {};
  uint16_t m_host_data_last[3][0x90] = {};
  uint16_t m_mdac_select = 0;
  bool m_mdac_select_valid = false;
  bool m_last_word_pending = false;
  uint8_t m_last_word_targets = 0;
  uint8_t m_last_word_taken = 0;
  int m_last_word_wait = 0;
  enum : uint8_t { kQueuedWord, kQueuedMailbox, kQueuedFirqReset };
  struct QueuedWord {
    uint16_t index; // a host word's index, or a mailbox number
    uint16_t value;
    uint8_t kind = kQueuedWord;
  };
  std::vector<QueuedWord> m_host_queue;
  int64_t m_host_slot_tick = 0;
  int64_t m_host_stall_until = 0;
  int m_host_polls_since_word = 0;
  bool m_last_poll_timeout = false;

  struct TickAccess {
    int64_t tick = 0;
    int dsp = 0;
    int port = 0;
    bool read = false;
    uint16_t value = 0;
  };
  std::array<std::vector<TickAccess>, 104> m_tick_access;

  std::vector<BusAccess> m_bus_log;
  std::vector<std::string> m_contention;
  size_t m_contention_count = 0;
  uint64_t m_delay_contention = 0;

  uint8_t rom_read(int rom, size_t offset) const;
};
