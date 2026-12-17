// Experiment CLI for the H3500 co-simulation.
#include "h35k_cosim.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr size_t kMidiEditBytes = 12;

constexpr size_t midi_byte_frame(size_t byte) {
  return (byte * 44100 * 10 + 31249) / 31250;
}

struct Edit {
  size_t frame;
  int parameter;
  int value;
};

struct Options {
  std::string rom_dir = "reverse_engineering/firmware";
  std::string nvram;
  std::string save_nvram;
  int program = 0;
  int boot_program = 0;
  double boot_seconds = 10.0;
  double settle_seconds = 2.0;
  size_t samples = 0;
  std::string signal = "none";
  int gain = 20000;
  int delay_word = -1;
  int prefill_delay = -1;
  bool report_delay = false;
  int delay_pages = 0;
  bool trace = false;
  std::string access_trace;
  int trace_samples = 3;
  std::string firmware_trace;
  int bio_phase = 0;
  int bio_width = 4;
  int nmi_period = -1;
  std::vector<Edit> edits;
};

void usage(const char *argv0) {
  std::printf("usage: %s [options]\n", argv0);
  std::printf("  --rom-dir DIR        firmware directory (default reverse_engineering/firmware)\n");
  std::printf("  --nvram FILE         8 KiB NVRAM image to load\n");
  std::printf("  --save-nvram FILE    write NVRAM image at exit\n");
  std::printf("  --program N          select program N through the OS before the final boot\n");
  std::printf("  --boot-program N     with blank NVRAM, the program to power up on, 0..123\n");
  std::printf("  --boot-seconds S     boot timeout (default 10)\n");
  std::printf("  --settle-seconds S   run after boot before audio (default 2)\n");
  std::printf("  --samples N          audio frames to run\n");
  std::printf("  --signal NAME        none, impulse, sine, noise (default none)\n");
  std::printf("  --gain N             signal amplitude (default 20000)\n");
  std::printf("  --delay-word HEX     write DSP3 delay words $4C/$5E and glide rate $40\n");
  std::printf("  --prefill-delay HEX  fill delay memory before the run\n");
  std::printf("  --report-delay       count nonzero delay words after the run\n");
  std::printf("  --delay-pages N      delay memory in 64 K pages: 1 base, 16 = 1 Miword card, 64 large\n");
  std::printf("  --trace              print host/DSP PCs every simulated second\n");
  std::printf("  --access-trace FILE  write a global-bus access trace after the settle\n");
  std::printf("  --trace-samples N    samples the access trace covers (default 3)\n");
  std::printf("  --firmware-trace CSV capture input, DSP ports, host words and D/A events without patches\n");
  std::printf("  --bio-phase N       BIO start tick (0..103; default 0)\n");
  std::printf("  --bio-width N       BIO active interval in ticks (1..104; default 4)\n");
  std::printf("  --nmi-period N      frames per timekeeper tick (0 disables; default 64)\n");
  std::printf("  --edit NRPN VALUE   send a MIDI edit from frame 0 of the firmware trace\n");
  std::printf("  --edit-at F N V    send a MIDI edit from frame F (repeatable, in order)\n");
}

bool read_int(const char *text, int low, int high, int &value) {
  if (!text)
    return false;
  const std::string_view input(text);
  const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
  return result.ec == std::errc{} && result.ptr == input.data() + input.size() && value >= low &&
         value <= high;
}

bool parse_args(int argc, char **argv, Options &o) {
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    auto next = [&]() -> const char * { return i + 1 < argc ? argv[++i] : nullptr; };
    if (a == "--help" || a == "-h") {
      usage(argv[0]);
      std::exit(0);
    } else if (a == "--rom-dir") {
      const char *v = next();
      if (!v)
        return false;
      o.rom_dir = v;
    } else if (a == "--nvram") {
      const char *v = next();
      if (!v)
        return false;
      o.nvram = v;
    } else if (a == "--save-nvram") {
      const char *v = next();
      if (!v)
        return false;
      o.save_nvram = v;
    } else if (a == "--program") {
      const char *v = next();
      if (!v)
        return false;
      o.program = std::atoi(v);
    } else if (a == "--boot-program") {
      if (!read_int(next(), 0, 123, o.boot_program))
        return false;
    } else if (a == "--boot-seconds") {
      const char *v = next();
      if (!v)
        return false;
      o.boot_seconds = std::atof(v);
    } else if (a == "--settle-seconds") {
      const char *v = next();
      if (!v)
        return false;
      o.settle_seconds = std::atof(v);
    } else if (a == "--samples") {
      const char *v = next();
      if (!v)
        return false;
      o.samples = static_cast<size_t>(std::strtoull(v, nullptr, 0));
    } else if (a == "--signal") {
      const char *v = next();
      if (!v)
        return false;
      o.signal = v;
    } else if (a == "--gain") {
      const char *v = next();
      if (!v)
        return false;
      o.gain = std::atoi(v);
    } else if (a == "--delay-word") {
      const char *v = next();
      if (!v)
        return false;
      o.delay_word = static_cast<int>(std::strtol(v, nullptr, 16));
    } else if (a == "--prefill-delay") {
      const char *v = next();
      if (!v)
        return false;
      o.prefill_delay = static_cast<int>(std::strtol(v, nullptr, 16));
    } else if (a == "--report-delay") {
      o.report_delay = true;
    } else if (a == "--delay-pages") {
      if (!read_int(next(), 1, 64, o.delay_pages) ||
          (o.delay_pages != 1 && o.delay_pages != 16 && o.delay_pages != 64))
        return false;
    } else if (a == "--trace") {
      o.trace = true;
    } else if (a == "--access-trace") {
      const char *v = next();
      if (!v)
        return false;
      o.access_trace = v;
    } else if (a == "--trace-samples") {
      const char *v = next();
      if (!v)
        return false;
      o.trace_samples = std::atoi(v);
    } else if (a == "--firmware-trace") {
      const char *v = next();
      if (!v || !*v)
        return false;
      o.firmware_trace = v;
    } else if (a == "--bio-phase") {
      if (!read_int(next(), 0, 103, o.bio_phase))
        return false;
    } else if (a == "--bio-width") {
      if (!read_int(next(), 1, 104, o.bio_width))
        return false;
    } else if (a == "--nmi-period") {
      if (!read_int(next(), 0, 44100, o.nmi_period))
        return false;
    } else if (a == "--edit" || a == "--edit-at") {
      Edit edit{};
      int frame = 0;
      if ((a == "--edit-at" && !read_int(next(), 0, 2147483647, frame)) ||
          !read_int(next(), 0, 16383, edit.parameter) || !read_int(next(), -8192, 8191, edit.value))
        return false;
      edit.frame = static_cast<size_t>(frame);
      if (!o.edits.empty() && edit.frame <= o.edits.back().frame + midi_byte_frame(kMidiEditBytes - 1))
        return false;
      o.edits.push_back(edit);
    } else {
      std::fprintf(stderr, "unknown option %s\n", a.c_str());
      return false;
    }
  }
  if (o.firmware_trace.empty())
    return o.edits.empty();
  if (!o.edits.empty() && o.edits.back().frame + midi_byte_frame(kMidiEditBytes - 1) >= o.samples)
    return false;
  return o.delay_word < 0 && o.prefill_delay < 0 && o.access_trace.empty() &&
         (o.nvram.empty() ? (o.program >= 1 && o.program <= 127) : o.program == 0);
}

int run_seconds(h35k_cosim *cosim, double seconds, bool trace) {
  const int frames = static_cast<int>(seconds * 44100.0);
  std::vector<int16_t> out_l(4410), out_r(4410);
  int done = 0;
  while (done < frames) {
    const int chunk = std::min<int>(4410, frames - done);
    if (h35k_cosim_run(cosim, nullptr, nullptr, out_l.data(), out_r.data(), chunk) != 0)
      return -1;
    done += chunk;
    if (trace && done % 44100 == 0)
      std::printf("  t=%d s host_pc=%04X dsp=%04X/%04X/%04X\n", done / 44100,
                  h35k_cosim_host_pc(cosim), h35k_cosim_dsp_pc(cosim, 1),
                  h35k_cosim_dsp_pc(cosim, 2), h35k_cosim_dsp_pc(cosim, 3));
  }
  return 0;
}

bool capture_firmware(h35k_cosim *cosim, const Options &o, const std::vector<int16_t> &in_l,
                      const std::vector<int16_t> &in_r, std::vector<int16_t> &out_l,
                      std::vector<int16_t> &out_r, int nmi_period) {
  constexpr int64_t frame_time = 104 * 8;
  const auto start = static_cast<int64_t>(h35k_cosim_sample_index(cosim));
  std::ofstream out(o.firmware_trace);
  if (!out)
    return false;
  out << "# unmodified ROM, cycle-model trace; program=" << o.program
      << ",algorithm=" << h35k_cosim_host_ram(cosim, 0x600A)
      << ",rate_mode=" << h35k_cosim_rate_mode(cosim) << ",bio_phase=" << o.bio_phase
      << ",bio_width=" << o.bio_width << ",nmi_period_frames=" << nmi_period
      << ",start_frame=" << start << '\n';
  out << "tick_eighths,event,unit,address,value,pc,delay_before,delay_after\n";
  const auto emit = [&](int64_t tick, const char *event, int unit, int address, int value,
                        int pc = 0, int delay_before = -1, int delay_after = -1) {
    out << tick << ',' << event << ',' << unit << ',' << address << ',' << value << ',' << pc
        << ',' << delay_before << ',' << delay_after << '\n';
  };
  size_t edit = 0, byte = 0;
  const auto next_midi_frame = [&] { return o.edits[edit].frame + midi_byte_frame(byte); };
  for (size_t frame = 0; frame < in_l.size();) {
    if (edit < o.edits.size() && frame == next_midi_frame()) {
      const unsigned parameter = static_cast<unsigned>(o.edits[edit].parameter);
      const unsigned data = static_cast<unsigned>(o.edits[edit].value) & 0x3FFFu;
      const std::array<uint8_t, kMidiEditBytes> midi = {
          0xB0, 99, static_cast<uint8_t>(parameter >> 7), 0xB0, 98,
          static_cast<uint8_t>(parameter & 127u), 0xB0, 6, static_cast<uint8_t>(data >> 7), 0xB0,
          38, static_cast<uint8_t>(data & 127u)};
      if (h35k_cosim_midi(cosim, &midi[byte], 1) != 0)
        return false;
      emit(static_cast<int64_t>(frame) * frame_time, "midi", 0, 0, midi[byte]);
      if (++byte == midi.size()) {
        byte = 0;
        ++edit;
      }
    }
    // Bound each slice below the board's in-memory trace limits.
    size_t count = std::min<size_t>(512, in_l.size() - frame);
    if (edit < o.edits.size())
      count = std::min(count, next_midi_frame() - frame);
    h35k_cosim_clear_bus_accesses(cosim);
    h35k_cosim_clear_host_words(cosim);
    h35k_cosim_clear_mdac(cosim);
    h35k_cosim_clear_da_events(cosim);
    h35k_cosim_clear_conversions(cosim);
    if (h35k_cosim_run(cosim, in_l.data() + frame, in_r.data() + frame, out_l.data() + frame,
                       out_r.data() + frame, count) != 0)
      return false;
    for (size_t i = frame; i < frame + count; ++i) {
      const auto t = static_cast<int64_t>(i) * frame_time;
      emit(t, "input", 0, 0, in_l[i]);
      emit(t, "input", 1, 0, in_r[i]);
    }
    for (size_t i = 0; i < h35k_cosim_bus_access_count(cosim); ++i) {
      int64_t tick;
      int dsp, port, read;
      uint16_t pc, word, delay_before, delay_after;
      if (h35k_cosim_bus_access(cosim, i, &tick, &dsp, &pc, &port, &read, &word, &delay_before,
                               &delay_after) != 0)
        return false;
      const bool delay_access = port == 4 || (port == 7 && !read);
      emit(tick * 8 - start * frame_time, read ? "dsp_in" : "dsp_out", dsp, port, word, pc,
           delay_access ? delay_before : -1, delay_access ? delay_after : -1);
    }
    for (size_t i = 0; i < h35k_cosim_host_word_count(cosim); ++i) {
      int64_t sample;
      uint16_t address, word;
      if (h35k_cosim_host_word(cosim, i, &sample, &address, &word) != 0)
        return false;
      emit((sample - start) * frame_time, "host_word", 0, address, word);
    }
    for (size_t i = 0; i < h35k_cosim_mdac_count(cosim); ++i) {
      int64_t sample;
      int select;
      uint8_t code;
      if (h35k_cosim_mdac(cosim, i, &sample, &select, &code) != 0)
        return false;
      emit((sample - start) * frame_time, "mdac", 0, select, code);
    }
    for (size_t i = 0; i < h35k_cosim_da_event_count(cosim); ++i) {
      int64_t time;
      int channel;
      int16_t word;
      if (h35k_cosim_da_event(cosim, i, &time, &channel, &word) != 0)
        return false;
      emit(time - start * frame_time, "dac_write", channel, 0, word);
    }
    for (size_t i = 0; i < h35k_cosim_conversion_count(cosim); ++i) {
      int64_t time;
      int channel;
      int16_t word;
      if (h35k_cosim_conversion(cosim, i, &time, &channel, &word) != 0)
        return false;
      emit(time - start * frame_time, "conversion", channel, 0, word);
    }
    if (!out)
      return false;
    frame += count;
  }
  out.close();
  return static_cast<bool>(out);
}

} // namespace

int main(int argc, char **argv) {
  Options o;
  if (!parse_args(argc, argv, o)) {
    usage(argv[0]);
    return 2;
  }

  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.rom_dir = o.rom_dir.c_str();
  cfg.bio_phase = o.bio_phase;
  cfg.bio_width = o.bio_width;
  cfg.nmi_period_samples = o.nmi_period >= 0 ? o.nmi_period : 64;
  cfg.nvram_path = o.nvram.empty() ? nullptr : o.nvram.c_str();
  cfg.nvram_save_path = o.save_nvram.empty() ? nullptr : o.save_nvram.c_str();
  cfg.delay_pages = o.delay_pages;
  cfg.boot_program = o.boot_program;

  h35k_cosim *cosim = h35k_cosim_create(&cfg);
  if (!cosim) {
    std::fprintf(stderr, "cannot create simulator (ROM path %s)\n", o.rom_dir.c_str());
    return 1;
  }

  h35k_cosim_reset(cosim);
  std::printf("Booting the OS ...\n");
  const int boot_max = static_cast<int>(o.boot_seconds * 44100.0);
  const int boot_rc = h35k_cosim_boot(cosim, boot_max);
  std::printf("  boot: %s at sample %llu, host PC %04X\n", boot_rc == 0 ? "main loop" : "TIMEOUT",
              (unsigned long long)h35k_cosim_sample_index(cosim), h35k_cosim_host_pc(cosim));
  std::printf("  LCD: \"%s\"\n", h35k_cosim_lcd_text(cosim));
  if (boot_rc != 0) {
    std::fprintf(stderr, "blocked: OS did not reach $855B (%s)\n", h35k_cosim_last_error(cosim));
    h35k_cosim_destroy(cosim);
    return 1;
  }

  if (o.program) {
    std::printf("Selecting program %d by MIDI program change ...\n", o.program);
    if (h35k_cosim_program_change(cosim, o.program) != 0) {
      std::fprintf(stderr, "MIDI program change failed\n");
      h35k_cosim_destroy(cosim);
      return 1;
    }
    if (run_seconds(cosim, 3.0, o.trace) != 0) {
      h35k_cosim_destroy(cosim);
      return 1;
    }
  }

  if (run_seconds(cosim, o.settle_seconds, o.trace) != 0) {
    h35k_cosim_destroy(cosim);
    return 1;
  }

  std::printf("DSP programs:");
  for (int d = 1; d <= 3; d++) {
    const int tag = h35k_cosim_loaded_tag(cosim, d);
    if (tag >= 0)
      std::printf(" DSP%d=$%04X", d, tag);
    else
      std::printf(" DSP%d=<no match>", d);
  }
  std::printf("\n  DSP PC=%04X/%04X/%04X  LCD=\"%s\"\n", h35k_cosim_dsp_pc(cosim, 1),
              h35k_cosim_dsp_pc(cosim, 2), h35k_cosim_dsp_pc(cosim, 3), h35k_cosim_lcd_text(cosim));
  std::printf("  delay memory: %d page(s) of 64 K words%s\n", h35k_cosim_delay_pages(cosim),
              h35k_cosim_delay_pages(cosim) > 1 ? " and the base board's 64 K bank" : "");

  if (!o.firmware_trace.empty() && o.program >= 100 && o.program <= 123 &&
      h35k_cosim_host_ram(cosim, 0x600A) != o.program) {
    std::fprintf(stderr, "program %d did not load\n", o.program);
    h35k_cosim_destroy(cosim);
    return 1;
  }

  if (!o.access_trace.empty()) {
    if (h35k_cosim_write_access_trace(cosim, o.access_trace.c_str(), o.trace_samples) != 0) {
      std::fprintf(stderr, "cannot write access trace %s\n", o.access_trace.c_str());
      h35k_cosim_destroy(cosim);
      return 1;
    }
    std::printf("Wrote %d-sample bus trace to %s\n", o.trace_samples, o.access_trace.c_str());
  }

  if (o.prefill_delay >= 0)
    h35k_cosim_delay_fill(cosim, static_cast<uint16_t>(o.prefill_delay));

  if (o.delay_word >= 0) {
    const uint16_t word = static_cast<uint16_t>(o.delay_word);
    h35k_cosim_send_word(cosim, 3, 0x40, 0x1999);
    run_seconds(cosim, 0.01, false);
    h35k_cosim_send_word(cosim, 3, 0x4C, word);
    run_seconds(cosim, 0.01, false);
    h35k_cosim_send_word(cosim, 3, 0x5E, word);
    run_seconds(cosim, 0.01, false);
    std::printf("  injected DSP3 delay word $%04X\n", word);
  }

  if (o.samples == 0)
    o.samples = !o.firmware_trace.empty() ? 2048u : o.signal == "none" ? 0u : 3u * 44100u;

  std::vector<int16_t> in_l(o.samples), in_r(o.samples), out_l(o.samples), out_r(o.samples);
  for (size_t i = 0; i < o.samples; i++) {
    int16_t v = 0;
    if (o.signal == "impulse")
      v = i == 1000 ? static_cast<int16_t>(o.gain) : 0;
    else if (o.signal == "sine")
      v = static_cast<int16_t>(o.gain *
                               std::sin(2.0 * 3.14159265358979323846 * 440.0 * i / 44100.0));
    else if (o.signal == "noise")
      v = static_cast<int16_t>((static_cast<uint32_t>(i * 1103515245u + 12345u) >> 16) % 4001 -
                               2000);
    in_l[i] = v;
    in_r[i] = v;
  }

  const size_t boot_contention = h35k_cosim_contention_count(cosim);
  const uint64_t boot_delay_contention = h35k_cosim_delay_contention(cosim);
  size_t audio_contention = 0;
  uint64_t audio_delay_contention = 0;
  if (o.samples) {
    h35k_cosim_clear_contention(cosim);
    const bool captured = o.firmware_trace.empty()
                              ? h35k_cosim_run(cosim, in_l.data(), in_r.data(), out_l.data(),
                                              out_r.data(), o.samples) == 0
                              : capture_firmware(cosim, o, in_l, in_r, out_l, out_r,
                                                 cfg.nmi_period_samples);
    if (!captured) {
      std::fprintf(stderr, "audio run or trace write failed\n");
      h35k_cosim_destroy(cosim);
      return 1;
    }
    int peak_l = 0, peak_r = 0, first = -1, nonzero = 0;
    double sumsq_l = 0.0, sumsq_r = 0.0;
    for (size_t i = 0; i < o.samples; i++) {
      const int al = std::abs(static_cast<int>(out_l[i]));
      const int ar = std::abs(static_cast<int>(out_r[i]));
      if (al > peak_l)
        peak_l = al;
      if (ar > peak_r)
        peak_r = ar;
      if (out_l[i] != 0 || out_r[i] != 0) {
        if (first < 0)
          first = static_cast<int>(i);
        nonzero++;
      }
      sumsq_l += static_cast<double>(out_l[i]) * out_l[i];
      sumsq_r += static_cast<double>(out_r[i]) * out_r[i];
    }
    std::printf(
        "Audio: %zu frames, peakL=%d peakR=%d first nonzero=%d nonzero=%d rmsL=%.1f rmsR=%.1f\n",
        o.samples, peak_l, peak_r, first, nonzero,
        std::sqrt(sumsq_l / static_cast<double>(o.samples)),
        std::sqrt(sumsq_r / static_cast<double>(o.samples)));
    audio_contention = h35k_cosim_contention_count(cosim);
    audio_delay_contention = h35k_cosim_delay_contention(cosim);
  }

  if (o.report_delay)
    std::printf("Delay memory: %u nonzero words of %d\n", h35k_cosim_delay_nonzero(cosim),
                h35k_cosim_delay_words(cosim));

  if (o.samples) {
    std::printf("Bus contention during audio: %zu event(s), delay-memory conflicts %llu\n",
                audio_contention, (unsigned long long)audio_delay_contention);
  } else {
    std::printf("Bus contention since boot: %zu event(s), delay-memory conflicts %llu\n",
                boot_contention, (unsigned long long)boot_delay_contention);
  }
  const size_t shown = o.samples ? audio_contention : boot_contention;
  for (size_t i = 0; i < shown && i < 5; i++)
    std::printf("  %s\n", h35k_cosim_contention_text(cosim, i));

  h35k_cosim_destroy(cosim);
  return 0;
}
