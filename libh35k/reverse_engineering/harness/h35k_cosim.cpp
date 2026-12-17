#include "h35k_cosim.h"

#include "board.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

struct h35k_cosim {
  H35kBoard *board = nullptr;
  std::string nvram_save_path;
  std::string rom_dir;
  bool instant_host = false;
  int boot_program = 0;
};

void h35k_cosim_config_default(h35k_cosim_config *config) {
  if (!config)
    return;
  std::memset(config, 0, sizeof(*config));
  config->socket_map[0] = -1;
  config->socket_map[1] = 0;
  config->socket_map[2] = 1;
  config->socket_map[3] = 2;
  config->bio_phase = 0;
  config->bio_width = 4;
  config->nmi_period_samples = 0;
  config->da_left_is_pa5 = 1;
  config->instant_host = 0;
  config->rom_dir = "reverse_engineering/firmware";
}

h35k_cosim *h35k_cosim_create(const h35k_cosim_config *config) {
  h35k_cosim_config defaults;
  h35k_cosim_config_default(&defaults);
  const h35k_cosim_config &cfg = config ? *config : defaults;

  H35kParams params;
  for (int i = 0; i < 4; i++)
    params.socket_map[i] = cfg.socket_map[i];
  params.bio_phase = cfg.bio_phase;
  params.bio_width = cfg.bio_width;
  params.nmi_period_samples = cfg.nmi_period_samples;
  params.da_left_is_pa5 = cfg.da_left_is_pa5;
  params.instant_host = cfg.instant_host;
  params.instant_host_frame_io = cfg.instant_host_frame_io != 0;
  params.delay_pages = cfg.delay_pages;

  auto *wrapped = new h35k_cosim;
  wrapped->instant_host = cfg.instant_host != 0;
  wrapped->boot_program = cfg.boot_program;
  wrapped->rom_dir = cfg.rom_dir ? cfg.rom_dir : "";
  wrapped->board = new H35kBoard(params);
  if (!cfg.rom_dir || !wrapped->board->load_roms(cfg.rom_dir)) {
    delete wrapped->board;
    delete wrapped;
    return nullptr;
  }
  if (cfg.nvram_path)
    wrapped->board->load_nvram(cfg.nvram_path);
  if (cfg.nvram_save_path)
    wrapped->nvram_save_path = cfg.nvram_save_path;
  return wrapped;
}

void h35k_cosim_destroy(h35k_cosim *cosim) {
  if (!cosim)
    return;
  if (!cosim->nvram_save_path.empty())
    cosim->board->save_nvram(cosim->nvram_save_path);
  delete cosim->board;
  delete cosim;
}

int h35k_cosim_reset(h35k_cosim *cosim) {
  if (!cosim)
    return -1;
  cosim->board->reset();
  return 0;
}

int h35k_cosim_run(h35k_cosim *cosim, const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                   int16_t *out_r, size_t frames) {
  if (!cosim)
    return -1;
  cosim->board->run_samples(in_l, in_r, out_l, out_r, frames);
  return 0;
}

int h35k_cosim_write_access_trace(h35k_cosim *cosim, const char *path, int samples) {
  if (!cosim || !path || samples <= 0)
    return -1;
  return cosim->board->write_access_trace(path, samples) ? 0 : -1;
}

void h35k_cosim_clear_da_events(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_da_events();
}

int h35k_cosim_rate_mode(const h35k_cosim *cosim) { return cosim ? cosim->board->rate_mode() : -1; }
int h35k_cosim_mailbox(const h35k_cosim *cosim, int index) {
  return cosim && index >= 0 && index < 3 ? cosim->board->mailbox(index) : -1;
}
size_t h35k_cosim_host_mailbox_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->host_mailbox_log().size() : 0;
}
int h35k_cosim_host_mailbox(const h35k_cosim *cosim, size_t index, int64_t *frame, int *mailbox,
                            uint16_t *value) {
  if (!cosim || index >= cosim->board->host_mailbox_log().size())
    return -1;
  const H35kHostMailbox &m = cosim->board->host_mailbox_log()[index];
  if (frame)
    *frame = m.sample;
  if (mailbox)
    *mailbox = m.mailbox;
  if (value)
    *value = m.value;
  return 0;
}
uint64_t h35k_cosim_firq_resets(const h35k_cosim *cosim) {
  return cosim ? cosim->board->firq_resets() : 0;
}
int h35k_cosim_synth_word(const h35k_cosim *cosim, int synth) {
  return cosim && (synth == 0 || synth == 1) ? cosim->board->synth_word(synth) : -1;
}

size_t h35k_cosim_bus_access_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->bus_log().size() : 0;
}

int h35k_cosim_bus_access(const h35k_cosim *cosim, size_t i, int64_t *tick, int *dsp,
                         uint16_t *pc, int *port, int *read, uint16_t *value,
                         uint16_t *delay_before, uint16_t *delay_after) {
  if (!cosim || i >= cosim->board->bus_log().size())
    return -1;
  const BusAccess &a = cosim->board->bus_log()[i];
  if (tick)
    *tick = a.tick;
  if (dsp)
    *dsp = a.dsp;
  if (pc)
    *pc = a.pc;
  if (port)
    *port = a.port;
  if (read)
    *read = a.read ? 1 : 0;
  if (value)
    *value = a.value;
  if (delay_before)
    *delay_before = a.delay_addr_before;
  if (delay_after)
    *delay_after = a.delay_addr_after;
  return 0;
}

void h35k_cosim_clear_bus_accesses(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_bus_log();
}

void h35k_cosim_clear_conversions(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_conversions();
}

size_t h35k_cosim_conversion_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->conversions().size() : 0;
}

int h35k_cosim_conversion(const h35k_cosim *cosim, size_t index, int64_t *tick_eighths,
                          int *channel, int16_t *word) {
  if (!cosim || index >= cosim->board->conversions().size())
    return -1;
  const H35kDaEvent &e = cosim->board->conversions()[index];
  if (tick_eighths)
    *tick_eighths = e.tick_eighths;
  if (channel)
    *channel = e.channel;
  if (word)
    *word = e.word;
  return 0;
}

size_t h35k_cosim_da_event_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->da_events().size() : 0;
}

int h35k_cosim_da_event(const h35k_cosim *cosim, size_t index, int64_t *tick, int *channel,
                        int16_t *word) {
  if (!cosim || index >= cosim->board->da_events().size())
    return -1;
  const H35kDaEvent &e = cosim->board->da_events()[index];
  if (tick)
    *tick = e.tick_eighths;
  if (channel)
    *channel = e.channel;
  if (word)
    *word = e.word;
  return 0;
}

int h35k_cosim_boot(h35k_cosim *cosim, int max_samples) {
  if (!cosim)
    return -1;
  H35kBoard &board = *cosim->board;
  if (cosim->boot_program > 0 && board.nvram_blank()) {
    static std::map<std::pair<std::string, int>, std::vector<uint8_t>> images;
    const auto key = std::make_pair(cosim->rom_dir, cosim->boot_program);
    auto found = images.find(key);
    if (found == images.end()) {
      if (!board.run_until_main(max_samples) ||
          h35k_cosim_load_program(cosim, cosim->boot_program) < 0)
        return -1;
      found = images.emplace(key, board.nvram()).first;
    }
    board.reset();
    board.set_nvram(found->second);
  }
  return board.run_until_main(max_samples) ? 0 : -1;
}

uint16_t h35k_cosim_dsp_data(const h35k_cosim *cosim, int dsp, int addr) {
  return cosim ? cosim->board->dsp_data(dsp, addr) : 0;
}

void h35k_cosim_set_dsp_data(h35k_cosim *cosim, int dsp, int addr, uint16_t value) {
  if (cosim)
    cosim->board->set_dsp_data(dsp, addr, value);
}

void h35k_cosim_set_dsp_program(h35k_cosim *cosim, int dsp, int addr, uint16_t value) {
  if (cosim)
    cosim->board->set_dsp_program(dsp, addr, value);
}

void h35k_cosim_set_dsp_pc(h35k_cosim *cosim, int dsp, uint16_t pc) {
  if (cosim)
    cosim->board->set_dsp_pc(dsp, pc);
}

void h35k_cosim_set_delay_word(h35k_cosim *cosim, int addr, uint16_t value) {
  if (cosim && addr >= 0 && addr < 65536 * h35k_cosim_delay_pages(cosim))
    cosim->board->set_delay_word(static_cast<uint32_t>(addr), value);
}

void h35k_cosim_copy_delay(h35k_cosim *dst, const h35k_cosim *src) {
  if (dst && src)
    dst->board->copy_delay_from(*src->board);
}

void h35k_cosim_set_mailbox(h35k_cosim *cosim, int index, uint16_t value) {
  if (cosim)
    cosim->board->set_mailbox(index, value);
}

void h35k_cosim_set_atomic_host(h35k_cosim *cosim, int enable) {
  if (cosim)
    cosim->board->set_atomic_host(enable != 0);
}

void h35k_cosim_reset_da_phase(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->reset_da_phase();
}

int h35k_cosim_patch_rom_byte(h35k_cosim *cosim, int rom, size_t offset, uint8_t expected,
                             uint8_t value) {
  return cosim && cosim->board->patch_rom_byte(rom, offset, expected, value) ? 0 : -1;
}

void h35k_cosim_set_lfsr(h35k_cosim *cosim, uint8_t b0, uint8_t b1, uint8_t b2) {
  if (cosim)
    cosim->board->set_lfsr(b0, b1, b2);
}

void h35k_cosim_set_dsp_freeze(h35k_cosim *cosim, unsigned mask) {
  if (cosim)
    cosim->board->set_dsp_freeze(static_cast<uint8_t>(mask));
}

uint16_t h35k_cosim_host_ram(const h35k_cosim *cosim, uint16_t addr) {
  return cosim ? cosim->board->host_ram(addr) : 0;
}

void h35k_cosim_host_trace(h35k_cosim *cosim, const char *path) {
  if (cosim)
    cosim->board->set_host_trace(path);
}

uint16_t h35k_cosim_delay_word(const h35k_cosim *cosim, int addr) {
  if (!cosim || addr < 0 || addr >= 65536 * h35k_cosim_delay_pages(cosim))
    return 0;
  return cosim->board->delay_at(static_cast<uint32_t>(addr));
}

uint16_t h35k_cosim_delay_address(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_address() : 0;
}

int h35k_cosim_delay_pages(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_pages() : 0;
}

int h35k_cosim_delay_page(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_page() : 0;
}

int h35k_cosim_delay_small(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_small() : 0;
}

uint16_t h35k_cosim_delay_small_word(const h35k_cosim *cosim, int low) {
  if (!cosim || low < 0 || low > 0xFFFF)
    return 0;
  return cosim->board->delay_small_at(static_cast<uint32_t>(low));
}

int h35k_cosim_delay_words(const h35k_cosim *cosim) {
  return cosim ? static_cast<int>(cosim->board->delay_words()) : 0;
}

int64_t h35k_cosim_synth_next_edge(const h35k_cosim *cosim, int synth) {
  return cosim ? cosim->board->synth_next_edge(synth) : 0;
}

int h35k_cosim_da_need(const h35k_cosim *cosim, int da) {
  return cosim && cosim->board->da_need(da) ? 1 : 0;
}

uint16_t h35k_cosim_da_latch(const h35k_cosim *cosim, int da) {
  return cosim ? cosim->board->da_latch(da) : 0;
}

uint16_t h35k_cosim_da_converter(const h35k_cosim *cosim, int da) {
  return cosim ? cosim->board->da_converter(da) : 0;
}

size_t h35k_cosim_host_word_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->host_words().size() : 0;
}

int h35k_cosim_host_word(const h35k_cosim *cosim, size_t index, int64_t *frame,
                         uint16_t *word_index, uint16_t *value) {
  if (!cosim || index >= cosim->board->host_words().size())
    return -1;
  const H35kHostWord &w = cosim->board->host_words()[index];
  if (frame)
    *frame = w.sample;
  if (word_index)
    *word_index = w.index;
  if (value)
    *value = w.value;
  return 0;
}

void h35k_cosim_clear_host_words(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_host_words();
}

size_t h35k_cosim_mdac_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->mdac_writes().size() : 0;
}

int h35k_cosim_mdac(const h35k_cosim *cosim, size_t index, int64_t *frame, int *select,
                    uint8_t *code) {
  if (!cosim || index >= cosim->board->mdac_writes().size())
    return -1;
  const H35kMdacWrite &w = cosim->board->mdac_writes()[index];
  if (frame)
    *frame = w.sample;
  if (select)
    *select = w.select;
  if (code)
    *code = w.code;
  return 0;
}

void h35k_cosim_clear_mdac(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_mdac_writes();
}

int h35k_cosim_settle(h35k_cosim *cosim, int max_frames) {
  if (!cosim || max_frames < 0)
    return -1;
  return static_cast<int>(cosim->board->settle(max_frames));
}

int h35k_cosim_load_program(h35k_cosim *cosim, int program) {
  if (!cosim || h35k_cosim_program_change(cosim, program) != 0)
    return -1;
  if (!cosim->instant_host) {
    std::vector<int16_t> scratch(4410);
    int left = 44100 * 3;
    while (left > 0) {
      const int n = left > 4410 ? 4410 : left;
      if (h35k_cosim_run(cosim, nullptr, nullptr, scratch.data(), scratch.data(), n) != 0)
        return -1;
      left -= n;
    }
  }
  return h35k_cosim_settle(cosim, 44100 * 5);
}

int h35k_cosim_send_word(h35k_cosim *cosim, int dsp, unsigned addr, uint16_t data) {
  if (!cosim || dsp < 1 || dsp > 3 || addr > 0xFF)
    return -1;
  H35kBoard &b = *cosim->board;
  const uint16_t index = static_cast<uint16_t>((1u << (dsp + 7)) | addr);
  const uint16_t off = static_cast<uint16_t>(index * 2);
  b.write8(0x8052, 0x80);
  b.write8(off, static_cast<uint8_t>(data >> 8));
  b.write8(static_cast<uint16_t>(off + 1), static_cast<uint8_t>(data));
  return 0;
}

int h35k_cosim_midi(h35k_cosim *cosim, const uint8_t *bytes, size_t count) {
  if (!cosim || (!bytes && count))
    return -1;
  cosim->board->midi_push(bytes, count);
  return 0;
}

int h35k_cosim_program_change(h35k_cosim *cosim, int program) {
  if (!cosim || program < 0 || program > 999)
    return -1;
  const uint8_t ch = static_cast<uint8_t>(cosim->board->params().midi_channel & 0x0F);
  if (program <= 127) {
    const uint8_t msg[2] = {static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(program)};
    cosim->board->midi_push(msg, 2);
    return 0;
  }
  // Bank select is parameter 8197; program change carries the last two digits.
  const int bank = program / 100;
  const int pc = program % 100;
  h35k_cosim_nrpn(cosim, 8197, bank);
  const uint8_t msg[2] = {static_cast<uint8_t>(0xC0 | ch), static_cast<uint8_t>(pc)};
  cosim->board->midi_push(msg, 2);
  return 0;
}

int h35k_cosim_nrpn(h35k_cosim *cosim, int parameter, int value) {
  if (!cosim || parameter < 0 || parameter > 16383 || value < -8192 || value > 8191)
    return -1;
  const uint8_t ch = static_cast<uint8_t>(0xB0 | (cosim->board->params().midi_channel & 0x0F));
  const uint16_t data = static_cast<uint16_t>(value) & 0x3FFF;
  const uint8_t msg[12] = {ch, 99, static_cast<uint8_t>((parameter >> 7) & 0x7F),
                           ch, 98, static_cast<uint8_t>(parameter & 0x7F),
                           ch, 6,  static_cast<uint8_t>((data >> 7) & 0x7F),
                           ch, 38, static_cast<uint8_t>(data & 0x7F)};
  cosim->board->midi_push_sync(msg, sizeof(msg));
  return 0;
}

int h35k_cosim_key(h35k_cosim *cosim, int row, int col, int down) {
  if (!cosim)
    return -1;
  cosim->board->key_press(row, col, down);
  return 0;
}

namespace {
struct KeyPosition {
  uint8_t row;
  uint8_t col;
};
constexpr int kPanelTickFrames = 30 * 44100 / 1000;
constexpr KeyPosition kKeyPositions[H35K_KEY_COUNT] = {
    {0, 2}, {3, 0}, {3, 2}, {3, 1}, {5, 0}, {5, 2}, {5, 1}, {4, 0}, {4, 2}, {4, 1}, {0, 0}, {0, 1},
    {0, 3}, {4, 3}, {3, 3}, {5, 3}, {2, 0}, {2, 2}, {2, 1}, {2, 3}, {1, 3}, {1, 0}, {1, 2}, {1, 1},
};
} // namespace

int h35k_cosim_press(h35k_cosim *cosim, int key) {
  if (!cosim || key < 0 || key >= H35K_KEY_COUNT)
    return -1;
  const KeyPosition &p = kKeyPositions[key];
  if (cosim->instant_host)
    cosim->board->key_click_sync(p.row, p.col);
  else
    cosim->board->key_click(p.row, p.col);
  return 0;
}

int h35k_cosim_wheel(h35k_cosim *cosim, int detents) {
  if (!cosim)
    return -1;
  if (detents == 0)
    return 0;
  cosim->board->wheel_turn(detents);
  if (cosim->instant_host) {
    const int steps = (detents < 0 ? -detents : detents) * 3 + 4;
    int guard = steps * 44 + 4 * 44100;
    cosim->board->set_panel_tick_injection(true);
    while (cosim->board->wheel_pending() && guard-- > 0)
      h35k_cosim_run(cosim, nullptr, nullptr, nullptr, nullptr, 1);
    for (int i = 0; i < kPanelTickFrames; i++)
      h35k_cosim_run(cosim, nullptr, nullptr, nullptr, nullptr, 1);
    cosim->board->set_panel_tick_injection(false);
  }
  return 0;
}

const char *h35k_cosim_lcd_text(const h35k_cosim *cosim) {
  return cosim ? cosim->board->lcd_text().c_str() : "";
}

int h35k_cosim_loaded_tag(const h35k_cosim *cosim, int dsp) {
  return cosim && dsp >= 1 && dsp <= 3 ? cosim->board->loaded_tag(dsp - 1) : -1;
}

uint16_t h35k_cosim_dsp_pc(const h35k_cosim *cosim, int dsp) {
  return cosim && dsp >= 1 && dsp <= 3 ? cosim->board->dsp(dsp - 1).pc() : 0;
}

uint16_t h35k_cosim_host_pc(const h35k_cosim *cosim) {
  return cosim ? cosim->board->host().pc() : 0;
}

uint64_t h35k_cosim_sample_index(const h35k_cosim *cosim) {
  return cosim ? cosim->board->sample_index() : 0;
}

int h35k_cosim_main_loop_seen(const h35k_cosim *cosim) {
  return cosim ? cosim->board->main_loop_seen() : 0;
}

const char *h35k_cosim_last_error(const h35k_cosim *cosim) {
  return cosim ? cosim->board->last_error().c_str() : "no simulator";
}

void h35k_cosim_clear_contention(h35k_cosim *cosim) {
  if (cosim)
    cosim->board->clear_contention();
}

uint64_t h35k_cosim_delay_contention(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_contention() : 0;
}

size_t h35k_cosim_contention_count(const h35k_cosim *cosim) {
  return cosim ? cosim->board->contention_count() : 0;
}

const char *h35k_cosim_contention_text(const h35k_cosim *cosim, size_t index) {
  if (!cosim || index >= cosim->board->contention().size())
    return "";
  return cosim->board->contention()[index].c_str();
}

void h35k_cosim_delay_fill(h35k_cosim *cosim, uint16_t value) {
  if (cosim)
    cosim->board->delay_fill(value);
}

uint32_t h35k_cosim_delay_nonzero(const h35k_cosim *cosim) {
  return cosim ? cosim->board->delay_nonzero() : 0;
}

uint64_t h35k_cosim_dsp_steps(const h35k_cosim *cosim, int dsp) {
  return cosim && dsp >= 1 && dsp <= 3 ? cosim->board->dsp_steps(dsp - 1) : 0;
}

uint16_t h35k_cosim_dsp_program(const h35k_cosim *cosim, int dsp, int addr) {
  return cosim ? cosim->board->dsp_program(dsp, addr) : 0;
}

void h35k_cosim_set_dsp_hook(h35k_cosim *cosim, h35k_cosim_dsp_hook hook, void *user) {
  if (cosim)
    cosim->board->set_dsp_hook(hook, user);
}

void h35k_cosim_set_global_hook(h35k_cosim *cosim, h35k_cosim_global_hook hook, void *user) {
  if (cosim)
    cosim->board->set_global_hook(hook, user);
}
