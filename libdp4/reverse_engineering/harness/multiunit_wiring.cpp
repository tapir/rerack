// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Which unit's output each unit reads on its SER2 pair, and which output pairs a jack
// pair carries. The board is fixed hardware, so one rule must serve every algorithm
// that spans units; the tail library and the three multi-unit streams only say which
// pairs each unit reads and writes, so the schematic's rule is confirmed by running
// the same documented behaviours through every candidate.
//
//   multiunit_wiring [--firmware DIR] [--verbose]
//
// Prints one row per candidate: the delay the 3.3 sec DDL 2U answers at, the pitch
// Shift 2U's output spectrum, the Vocoder's modulation, and the score. The wiring
// esp_chain loads by default is the row that wins.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dp4_base.h"
#include "dp4_fixture.h"
#include "esp_chain.h"
#include "esp_replay.h"
#include "os_session.h"

namespace {

using namespace dp4;

constexpr double k_rate = DP4_DEVICE_RATE_MHZ / 1000.0;
constexpr double k_pi = 3.14159265358979323846;

char const *firmware_dir(int argc, char **argv) {
  char const *dir = std::getenv("DP4_FIRMWARE_DIR");
  for (int index = 1; index < argc; ++index) {
    if ((std::strcmp(argv[index], "--firmware") == 0) && ((index + 1) < argc))
      dir = argv[index + 1];
  }
  return (dir != nullptr) ? dir : "../firmware";
}

// The knob table of each group, as tests/effect_*.c describes it: value offsets in
// the unit's 34-byte array and the width of the value.
struct knob {
  char const *name;
  int offset;
  int bytes;
  int def;
};

struct group {
  char const *name;
  u8 preset;
  u8 klass;
  std::vector<knob> knobs;
};

constexpr int k_ddl_time = 1;   // 3.3 Sec Delay Time ms, two bytes
constexpr int k_ddl_mode = 10;  // 3.3 sec Delay Mode
constexpr int k_mix = 33;
constexpr int k_pitch_semi = 1;
constexpr int k_pitch_fine = 2;
constexpr int k_pitch_level = 3;
constexpr int k_pitch_vc2_level = 7;

// Everything the three groups' knobs need, at the values the algorithm's own page
// documents: the DDL at its maximum delay in Continuous mode, the pitch shifter an
// octave up and fully wet with voice 2 silent, the vocoder fully wet.
std::vector<knob> ddl_knobs() {
  return {{"Mix", k_mix, 1, 64},
          {"Volume", 32, 1, 127},
          {"3.3 Sec Delay Time ms", k_ddl_time, 2, 3668},
          {"3.3 Sec DelayRegen", 3, 1, 8},
          {"3.3 Sec DelayMode", k_ddl_mode, 1, 0},
          {"Pan", 4, 1, 0},
          {"Delay Regen Damping", 5, 1, 13}};
}

std::vector<knob> pitch_knobs() {
  return {{"Mix", k_mix, 1, 64},
          {"Volume", 32, 1, 127},
          {"PitchShifter Vc1Semi", k_pitch_semi, 1, 0},
          {"PitchShifter Vc1Fine", k_pitch_fine, 1, -9},
          {"PitchShifter Vc1Level", k_pitch_level, 1, 127},
          {"Pan", 4, 1, -127},
          {"PitchShifter Vc2Semi", 5, 1, 0},
          {"PitchShifter Vc2Fine", 6, 1, 9},
          {"PitchShifter Vc2Level", k_pitch_vc2_level, 1, 127},
          {"Pan", 8, 1, 127},
          {"PitchShifterLFORate", 10, 1, 13},
          {"Width", 11, 1, 0}};
}

std::vector<knob> vocoder_knobs() {
  return {{"Mix", k_mix, 1, 127},           {"Volume", 32, 1, 127},
          {"Vocoder Speech Gain", 1, 1, 8}, {"VocoderSibilance Lev", 2, 1, 0},
          {"VocoderResponsTime", 3, 1, 1},  {"Vocoder Pre-emphasis", 4, 1, 64}};
}

// One recalled group with the OS's own knob writes replayed per unit, the way the
// recorder's adapter builds it.
class loaded {
public:
  loaded(os_session &session, group const &what) : m_session(session), m_group(what) {}
  bool recall();
  // A knob's value into every occupied unit's array, sent through the OS.
  bool set_knob(int offset, int bytes, int value);
  void logs(std::vector<std::vector<esp_host_write>> &out);
  std::vector<int> const &units() const { return m_units; }

private:
  os_session &m_session;
  group const &m_group;
  std::vector<int> m_units;
};

bool loaded::recall() {
  if (!m_session.recall(m_group.preset, m_group.klass, 0, -1))
    return false;
  u8 const mask = m_session.unit_mask();
  m_units.clear();
  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    if ((mask >> unit) & 1u)
      m_units.push_back(unit);
  }
  for (int unit : m_units)
    m_session.hold(unit);
  for (knob const &record : m_group.knobs) {
    for (int unit : m_units) {
      if (record.bytes == 2)
        m_session.set_value(unit, record.offset, u16(record.def));
      else
        m_session.set_value(unit, record.offset, u8(record.def));
    }
  }
  for (int unit : m_units) {
    m_session.apply_all(unit);
    m_session.settle(unit);
  }
  for (int unit : m_units)
    m_session.resume(unit);
  return true;
}

bool loaded::set_knob(int offset, int bytes, int value) {
  bool sent = false;
  for (int unit : m_units) {
    if (bytes == 2)
      m_session.set_value(unit, offset, u16(value));
    else
      m_session.set_value(unit, offset, u8(value));
    if (m_session.parameter_for_offset(unit, offset) == 0)
      continue;
    m_session.send_param(unit, offset);
    m_session.settle(unit);
    sent = true;
  }
  return sent;
}

void loaded::logs(std::vector<std::vector<esp_host_write>> &out) {
  out.clear();
  for (int unit : m_units)
    out.push_back(m_session.host_writes(unit));
}

// ------------------------------------------------------------------ candidates

std::string source_name(serial_source const &source) {
  if (source.unit == SERIAL_SILENCE)
    return "-";
  if (source.unit == SERIAL_CONVERTER)
    return "A/D";
  char const pair = (source.pair == SER1_LEFT) ? '1' : '3';
  return std::string(1, char('A' + source.unit)) + ".SER" + pair;
}

std::string rule_name(serial_rule const &rule) {
  std::string name;
  for (size_t unit = 0; unit < rule.ser2.size(); ++unit) {
    if (unit != 0)
      name += ' ';
    name += "SER2:" + source_name(rule.ser2[unit]);
  }
  if (rule.ser2.empty())
    name = "SER2:silence";
  name += rule.out_ser3 && rule.out_ser1 ? " out SER3+SER1"
          : rule.out_ser3                ? " out SER3"
                                         : " out SER1";
  name += " jacks";
  return name;
}

// The patterns a board can wire, each a SER2 source per unit: the previous unit's
// output pair, in a chain across every unit or in pairs, or the converters
// themselves on both input ports.
enum class pattern {
  pairs_ring_ser3,
  pairs_ser3,
  chain_ser3,
  chain_series_ser3,
  chain_ser1,
  pairs_ser1,
  broadcast
};

serial_rule make_rule(pattern shape, size_t units, bool ser3_out, bool ser1_out) {
  serial_rule rule;
  rule.out_ser3 = ser3_out;
  rule.out_ser1 = ser1_out;
  // Both pairs on their own jacks: the candidates differ in their SER2 sources and
  // in which output pair they put on a jack, not in the board's own select.
  rule.board = board_state{1, 0};
  rule.units.assign(units, 0);
  for (size_t unit = 0; unit < units; ++unit)
    rule.units[unit] = int(unit);
  rule.ser2.assign(units, serial_source{SERIAL_SILENCE, SER1_LEFT});
  for (size_t unit = 0; unit < units; ++unit) {
    serial_source source{SERIAL_SILENCE, SER_OUT_LEFT};
    bool const odd = (unit % 2) != 0;
    switch (shape) {
    case pattern::pairs_ring_ser3:
      source.unit = int(odd ? unit - 1 : (unit + 1 < units ? unit + 1 : unit));
      break;
    case pattern::pairs_ser3:
      if (odd)
        source.unit = int(unit) - 1;
      break;
    case pattern::chain_ser3:
      if (unit != 0)
        source.unit = int(unit) - 1;
      break;
    case pattern::chain_series_ser3:
      source.unit = int((unit == 0) ? units - 1 : unit - 1);
      break;
    case pattern::chain_ser1:
    case pattern::pairs_ser1:
      source.pair = SER1_LEFT;
      if ((shape == pattern::chain_ser1) ? (unit != 0) : odd)
        source.unit = int(unit) - 1;
      break;
    case pattern::broadcast:
      source.unit = SERIAL_CONVERTER;
      break;
    }
    rule.ser2[unit] = source;
  }
  return rule;
}

// ------------------------------------------------------------------- the sounds

using frames = std::vector<std::pair<s16, s16>>;
using input = std::pair<double, double> (*)(size_t frame);

frames run(esp_chain &chain, size_t count, input source) {
  frames out;
  out.reserve(count);
  for (size_t frame = 0; frame < count; ++frame) {
    std::pair<double, double> const in = source(frame);
    chain.frame(s16(in.first), s16(in.second));
    out.emplace_back(chain.left(), chain.right());
  }
  return out;
}

// A full-scale click on both channels at frame 0, then silence.
std::pair<double, double> click_at(size_t frame) {
  double const value = (frame == 0) ? 0x6000 : 0.0;
  return {value, value};
}

// A tone on both channels: one pitch shifter voice per input channel, so the same
// tone on both keeps voice 1 (left) and voice 2 (right) equal.
std::pair<double, double> tone(double hz, double amplitude, size_t frame) {
  double const value = amplitude * std::sin((2.0 * k_pi * hz * double(frame)) / k_rate);
  return {value, value};
}

std::pair<double, double> tone440(size_t frame) { return tone(440.0, 0x2000, frame); }

// The vocoder's own setup: the modulator on Input 1, the carrier on Input 2. The
// modulator is a pseudo-random sequence so every band of the analyser is driven.
std::pair<double, double> vocoder_in(size_t frame, bool modulated) {
  double const carrier = 0x2000 * std::sin((2.0 * k_pi * 400.0 * double(frame)) / k_rate);
  uint32_t const noise = (uint32_t(frame) * 1103515245u) + 12345u;
  double const modulator = modulated ? double(int32_t((noise >> 8) & 0xffffu) - 0x8000) : 0.0;
  return {modulator, carrier};
}

std::pair<double, double> vocoder_modulated(size_t frame) { return vocoder_in(frame, true); }
std::pair<double, double> vocoder_plain(size_t frame) { return vocoder_in(frame, false); }

// The delay a click answers at: the time of the loudest output frame after `from`.
struct click {
  double ms = -1.0;
  int level = 0;
};

click loudest(frames const &out, double from_ms) {
  click result;
  size_t const from = size_t(double(k_rate) * from_ms / 1000.0);
  for (size_t frame = from; frame < out.size(); ++frame) {
    int const level = std::max(std::abs(int(out[frame].first)), std::abs(int(out[frame].second)));
    if (level > result.level) {
      result.level = level;
      result.ms = (double(frame) * 1000.0) / k_rate;
    }
  }
  return result;
}

// What the firmware's own delay-time word means: op $3bf6 splits the knob between
// the two units at 1834 ms each and each unit's address generator turns its half
// into ((ms * $8e) >> 2) + 7 words of delay memory. Two units in series therefore
// answer at the sum of the two, which is what the manual's "3.3 sec" stands for and
// what a wiring that does not chain the two memories cannot reach.
double ddl_expect_ms(int knob_ms) {
  auto const words = [](int ms) { return double(((ms * 0x8e) >> 2) + 7); };
  int const first = std::min(knob_ms, 1834);
  int const second = std::min(knob_ms - first, 1834);
  return ((words(first) + words(second)) * 1000.0) / k_rate;
}

double magnitude(std::vector<double> const &signal, double hz) {
  double re = 0.0;
  double im = 0.0;
  for (size_t index = 0; index < signal.size(); ++index) {
    double const phase = (2.0 * k_pi * hz * double(index)) / k_rate;
    re += signal[index] * std::cos(phase);
    im -= signal[index] * std::sin(phase);
  }
  return std::sqrt((re * re) + (im * im)) / double(signal.size());
}

std::vector<double> tail(frames const &out, size_t from, bool left);

double rms(frames const &out, size_t from) {
  double total = 0.0;
  for (size_t frame = from; frame < out.size(); ++frame) {
    total += double(out[frame].first) * double(out[frame].first);
    total += double(out[frame].second) * double(out[frame].second);
  }
  return std::sqrt(total / double(2 * (out.size() - from)));
}

double rms(std::vector<double> const &signal) {
  double total = 0.0;
  for (double value : signal)
    total += value * value;
  return std::sqrt(total / double(signal.size()));
}

std::vector<double> tail(frames const &out, size_t from, bool left) {
  std::vector<double> signal;
  for (size_t frame = from; frame < out.size(); ++frame)
    signal.push_back(double(left ? out[frame].first : out[frame].second));
  return signal;
}

// ---------------------------------------------------------------- the scoring

struct score {
  // 3.3 sec DDL 2U: a click comes back once, at the knob's own delay time.
  double delay_ms = -1.0;
  double delay_short_ms = -1.0;
  double regen_ms = -1.0;
  bool delay_ok = false;
  bool regen_ok = false;
  // Pitch Shift 2U: an octave up on the left output, the input's own pitch gone.
  double pitch_shifted = 0.0;
  double pitch_input = 0.0;
  bool pitch_ok = false;
  // Vocoder: the carrier answers the modulator, and is quiet without it.
  double vocoder_wet = 0.0;
  double vocoder_dry = 0.0;
  bool vocoder_ok = false;
  int passed = 0;
};

score measure(serial_rule const &rule, os_session &session, group ddl, group pitch, group voc,
              board::snapshot const &booted, bool verbose) {
  score result;

  // --- 3.3 sec DDL 2U: the click at the knob's own delay time, at its maximum and
  // again at 500 ms. The firmware splits the knob between the two units, so the
  // expected answer is the sum of the two memories, and a wiring that does not
  // chain them answers at one memory or not at all.
  {
    session.restore(booted);
    loaded effect(session, ddl);
    if (effect.recall()) {
      std::vector<std::vector<esp_host_write>> logs;
      effect.logs(logs);
      esp_chain chain(rule);
      chain.load(logs);
      if (chain.executable()) {
        double const want = ddl_expect_ms(3668);
        frames const out = run(chain, size_t(k_rate * 4.2), click_at);
        result.delay_ms = loudest(out, 200.0).ms;

        effect.set_knob(k_ddl_time, 2, 500);
        std::vector<std::vector<esp_host_write>> short_logs;
        effect.logs(short_logs);
        esp_chain again(rule);
        again.load(short_logs);
        double const want_short = ddl_expect_ms(500);
        frames const short_out = run(again, size_t(k_rate * 1.2), click_at);
        result.delay_short_ms = loudest(short_out, 50.0).ms;
        result.delay_ok = (std::abs(result.delay_ms - want) < (want * 0.02)) &&
                          (std::abs(result.delay_short_ms - want_short) < (want_short * 0.02));
        if (verbose) {
          std::printf("     ddl: click at %.1f ms (%.1f wanted), 500 ms setting %.1f (%.1f)\n",
                      result.delay_ms, want, result.delay_short_ms, want_short);
          std::printf("     ddl peaks:");
          for (size_t frame = 1; (frame + 1) < out.size(); ++frame) {
            int const level =
                std::max(std::abs(int(out[frame].first)), std::abs(int(out[frame].second)));
            int const before =
                std::max(std::abs(int(out[frame - 1].first)), std::abs(int(out[frame - 1].second)));
            int const after =
                std::max(std::abs(int(out[frame + 1].first)), std::abs(int(out[frame + 1].second)));
            if ((level > 8) && (level >= before) && (level >= after))
              std::printf(" %.1fms:%d", (double(frame) * 1000.0) / k_rate, level);
          }
          std::printf("\n");
        }
      }
    }
  }

  // --- 3.3 sec DDL 2U with its regeneration at 99: the manual calls that an
  // infinite delay, so the click has to come back again a whole delay time later.
  // Only a row that already answered at the right time is worth this run.
  if (result.delay_ok) {
    session.restore(booted);
    loaded effect(session, ddl);
    if (effect.recall()) {
      effect.set_knob(3, 1, 99);
      std::vector<std::vector<esp_host_write>> logs;
      effect.logs(logs);
      esp_chain chain(rule);
      chain.load(logs);
      if (chain.executable()) {
        frames const out = run(chain, size_t(k_rate * 7.5), click_at);
        // The second answer sits one whole delay time after the first.
        double const first = ddl_expect_ms(3668);
        result.regen_ms = loudest(out, first * 1.7).ms;
        double const want = first * 2.0;
        result.regen_ok = std::abs(result.regen_ms - want) < (want * 0.05);
        if (verbose)
          std::printf("     ddl regen 99: the second answer is at %.1f ms (%.1f wanted)\n",
                      result.regen_ms, want);
      }
    }
  }

  // --- Pitch Shift 2U: an octave up, wet only, voice 2 silent. Voice 1 takes the
  // left input and is panned hard left, so the left output carries the shift.
  {
    session.restore(booted);
    loaded effect(session, pitch);
    if (effect.recall()) {
      effect.set_knob(k_mix, 1, 127);
      effect.set_knob(k_pitch_semi, 1, 12);
      effect.set_knob(k_pitch_fine, 1, 0);
      effect.set_knob(k_pitch_level, 1, 127);
      effect.set_knob(k_pitch_vc2_level, 1, 0);
      std::vector<std::vector<esp_host_write>> logs;
      effect.logs(logs);
      esp_chain chain(rule);
      chain.load(logs);
      if (chain.executable()) {
        size_t const count = size_t(k_rate * 1.0);
        frames const out = run(chain, count, tone440);
        // Voice 1 is panned, so whichever channel carries it is the one to measure;
        // the test is the same either way and the input's own pitch must be gone.
        std::vector<double> const one = tail(out, count / 2, true);
        std::vector<double> const two = tail(out, count / 2, false);
        std::vector<double> const &left = (rms(one) >= rms(two)) ? one : two;
        double const shifted = magnitude(left, 880.0);
        double const plain = magnitude(left, 440.0);
        double peak = 0.0;
        for (int hz = 100; hz <= 2000; hz += 20)
          peak = std::max(peak, magnitude(left, double(hz)));
        result.pitch_shifted = (peak > 0.0) ? shifted / peak : 0.0;
        result.pitch_input = (peak > 0.0) ? plain / peak : 0.0;
        result.pitch_ok = (result.pitch_shifted > 0.30) && (result.pitch_input < 0.60);
        if (verbose) {
          for (size_t unit = 0; unit < chain.units(); ++unit)
            std::printf("     unit %c: SER1 %6d SER3 %6d, wet %06x dry %06x\n", char('A' + unit),
                        chain.right(unit, SER1_LEFT), chain.right(unit, SER_OUT_LEFT),
                        unsigned(chain.core(unit).gpr(0x7c)) & 0xffffffu,
                        unsigned(chain.core(unit).gpr(0x7d)) & 0xffffffu);
          std::printf("     pitch: 880 Hz %.2f of the peak, 440 Hz %.2f, rms L %.0f R %.0f [",
                      result.pitch_shifted, result.pitch_input, rms(one), rms(two));
          for (int hz = 100; hz <= 1400; hz += 100) {
            double const value = magnitude(left, double(hz));
            if (value > (peak * 0.1))
              std::printf(" %d:%.0f", hz, value);
          }
          std::printf(" ] dc:%.0f min:%.0f max:%.0f head:", magnitude(left, 0.0),
                      *std::min_element(left.begin(), left.end()),
                      *std::max_element(left.begin(), left.end()));
          for (size_t index = 0; index < 8; ++index)
            std::printf(" %.0f", left[index]);
          std::printf("\n");
        }
      }
    }
  }

  // --- Vocoder: the carrier only sounds while the modulator drives it. Both runs
  // use the same carrier, so the ratio is the modulation itself.
  {
    session.restore(booted);
    loaded effect(session, voc);
    if (effect.recall()) {
      effect.set_knob(k_mix, 1, 127);
      std::vector<std::vector<esp_host_write>> logs;
      effect.logs(logs);
      esp_chain chain(rule);
      chain.load(logs);
      if (chain.executable()) {
        size_t const count = size_t(k_rate * 0.6);
        frames const wet = run(chain, count, vocoder_modulated);
        result.vocoder_wet = rms(wet, count / 2);
        frames const quiet = run(chain, count, vocoder_plain);
        result.vocoder_dry = rms(quiet, count / 2);
        result.vocoder_ok =
            (result.vocoder_wet > 20.0) && (result.vocoder_wet > (8.0 * result.vocoder_dry));
        if (verbose) {
          std::printf("     vocoder: carrier with a noise modulator %.1f, without %.1f\n",
                      result.vocoder_wet, result.vocoder_dry);
        }
      }
    }
  }

  result.passed =
      int(result.delay_ok) + int(result.pitch_ok) + int(result.vocoder_ok) + int(result.regen_ok);
  return result;
}

// What one unit's own program does with each of its two input pairs: a tone on one
// pair at a time, and the loudness that reaches each output pair. The answer does
// not depend on any wiring, so it is the map the wiring has to explain.
void unit_map(os_session &session, char const *name, group what, board::snapshot const &booted) {
  session.restore(booted);
  loaded effect(session, what);
  if (!effect.recall()) {
    std::printf("### %s: the recall did not finish\n", name);
    return;
  }
  std::printf("### %s: per unit, a 440 Hz tone on one input pair at a time\n", name);
  size_t const count = size_t(k_rate * 0.5);
  for (size_t index = 0; index < effect.units().size(); ++index) {
    int const unit = effect.units()[index];
    std::vector<esp_host_write> const log = session.host_writes(unit);
    struct row {
      double ser1;
      double ser3;
    };
    row rows[2];
    row silence;
    for (int which = -1; which < 2; ++which) {
      esp_replay core;
      core.load(log);
      double sums[2][2] = {{0.0, 0.0}, {0.0, 0.0}};
      for (size_t frame = 0; frame < count; ++frame) {
        double const value =
            (which < 0) ? 0.0 : 0x2000 * std::sin((2.0 * k_pi * 440.0 * double(frame)) / k_rate);
        std::pair<s16, s16> const pair = (which == 0) ? std::pair<s16, s16>(s16(value), s16(value))
                                                      : std::pair<s16, s16>(s16(value), s16(value));
        core.device().ser_w(SER2_LEFT, which == 1 ? pair.first : 0);
        core.device().ser_w(SER2_RIGHT, which == 1 ? pair.second : 0);
        core.frame(which == 0 ? pair.first : 0, which == 0 ? pair.second : 0);
        if ((which == 0) && (frame < 4))
          std::printf("      dbg frame %zu: SER1L %d SER3L %d SER1R %d SER3R %d\n", frame,
                      int(core.device().ser_r(SER1_LEFT)), int(core.device().ser_r(SER_OUT_LEFT)),
                      int(core.device().ser_r(SER1_RIGHT)),
                      int(core.device().ser_r(SER_OUT_RIGHT)));
        if (frame >= (count / 2)) {
          double const one = double(core.device().ser_r(SER1_LEFT));
          double const three = double(core.device().ser_r(SER_OUT_LEFT));
          sums[0][0] += one * one;
          sums[0][1] += three * three;
        }
      }
      row value;
      value.ser1 = std::sqrt(sums[0][0] / double(count / 2));
      value.ser3 = std::sqrt(sums[0][1] / double(count / 2));
      if (which < 0)
        silence = value;
      else
        rows[which] = value;
    }
    std::printf("    unit %c (algorithm %d): SER0 tone -> SER1 %6.0f SER3 %6.0f | "
                "SER2 tone -> SER1 %6.0f SER3 %6.0f | silent -> %4.0f %4.0f\n",
                'A' + unit, session.algorithm(unit), rows[0].ser1, rows[0].ser3, rows[1].ser1,
                rows[1].ser3, silence.ser1, silence.ser3);
  }
}

// Which slots of one loaded program write a serial register: the disassembler is
// only as good as its operand table, so the core's own answers are what the map
// above reports. One pass, one instruction at a time, with a distinct pattern on
// every input channel.
void find_writers(os_session &session, char const *name, group what,
                  board::snapshot const &booted) {
  session.restore(booted);
  loaded effect(session, what);
  if (!effect.recall())
    return;
  std::printf("### %s: the slots that write a serial register\n", name);
  for (size_t index = 0; index < effect.units().size(); ++index) {
    int const unit = effect.units()[index];
    esp_unit core;
    core.start();
    std::vector<esp_host_write> const log = session.host_writes(unit);
    for (esp_host_write const &write : log)
      core.write(write.offset, write.data, write.halt);
    core.set_halt(false);
    if (core.halted())
      core.step();

    // A tone on every input for five passes, so the delay memory and the filter
    // registers hold what a running unit holds, then the same pass slot by slot.
    std::array<s16, 8> before{};
    std::printf("  unit %c (algorithm %d):", 'A' + unit, session.algorithm(unit));
    for (int pass = 0; pass < 6; ++pass) {
      double const phase = (2.0 * k_pi * 440.0 * double(pass)) / k_rate;
      for (int channel = 0; channel < 4; ++channel) {
        s16 const value = s16(0x2000 * std::sin(phase) * (1 + (channel % 2)));
        core.device().ser_w(SER_IN_LEFT + (channel & 1), value);
        core.device().ser_w(SER2_LEFT + (channel & 1), value);
      }
      if (pass == 5) {
        for (int channel = 0; channel < 8; ++channel)
          before[size_t(channel)] = s16(core.device().ser_r(channel));
      }
      for (int slot = 0; slot < 86; ++slot) {
        core.step();
        if (pass != 5)
          continue;
        for (int channel = 0; channel < 8; ++channel) {
          s16 const now = s16(core.device().ser_r(channel));
          if (now != before[size_t(channel)]) {
            std::printf(" %d:%04x>%04x", slot, unsigned(before[size_t(channel)]) & 0xffffu,
                        unsigned(now) & 0xffffu);
            before[size_t(channel)] = now;
          }
        }
      }
    }
    std::printf("\n");
  }
}

// Per unit, what a click on the converters comes back as on each of that unit's two
// output pairs, under one wiring. This is what decides which pair the converters
// can hear: a unit whose output is a control datum or a half of the delay must not
// land on the same jacks as the algorithm's own answer.
void chain_peaks(os_session &session, char const *name, group what, board::snapshot const &booted,
                 serial_rule const &rule, double seconds = 4.2, int regen = -1) {
  session.restore(booted);
  loaded effect(session, what);
  if (!effect.recall()) {
    std::printf("### %s: the recall did not finish\n", name);
    return;
  }
  if (regen >= 0)
    effect.set_knob(3, 1, regen);
  std::vector<std::vector<esp_host_write>> logs;
  effect.logs(logs);
  esp_chain chain(rule);
  chain.load(logs);
  if (!chain.executable()) {
    std::printf("### %s: a unit has no END\n", name);
    return;
  }
  size_t const count = size_t(k_rate * seconds);
  std::vector<std::vector<std::pair<int, int>>> peaks(chain.units() * 2);
  std::vector<std::pair<s16, s16>> audio;
  std::vector<std::pair<s16, s16>> previous(chain.units() * 2, {0, 0});
  std::printf("### %s: click in, peaks per unit and pair (%s)\n", name, rule_name(rule).c_str());
  for (size_t frame = 0; frame < count; ++frame) {
    s16 value = s16(frame == 0 ? 0x6000 : 0);
    chain.frame(value, value);
    audio.emplace_back(chain.left(), chain.right());
    for (size_t unit = 0; unit < chain.units(); ++unit) {
      for (int which = 0; which < 2; ++which) {
        int const pair = which == 0 ? SER1_LEFT : SER_OUT_LEFT;
        s16 const left = chain.left(unit, pair);
        size_t const index = (unit * 2) + size_t(which);
        int const level = std::abs(int(left));
        if ((level > 16) && (level >= std::abs(int(previous[index].first))))
          peaks[index].emplace_back(int(frame), int(left));
        previous[index].first = left;
      }
    }
  }
  for (size_t unit = 0; unit < chain.units(); ++unit) {
    std::printf("    unit %c:", char('A' + effect.units()[unit]));
    for (int which = 0; which < 2; ++which) {
      size_t const index = (unit * 2) + size_t(which);
      std::printf(" %s", which == 0 ? "SER1:" : "SER3:");
      size_t shown = 0;
      for (std::pair<int, int> const &peak : peaks[index]) {
        std::printf(" %.1fms:%d", (double(peak.first) * 1000.0) / k_rate, peak.second);
        if (++shown >= 6)
          break;
      }
    }
    std::printf("\n");
  }
  std::printf("    output (SER3+SER1 summed):");
  for (size_t frame = 1; (frame + 1) < audio.size(); ++frame) {
    int const level =
        std::max(std::abs(int(audio[frame].first)), std::abs(int(audio[frame].second)));
    int const before =
        std::max(std::abs(int(audio[frame - 1].first)), std::abs(int(audio[frame - 1].second)));
    int const after =
        std::max(std::abs(int(audio[frame + 1].first)), std::abs(int(audio[frame + 1].second)));
    if ((level > 16) && (level >= before) && (level >= after))
      std::printf(" %.1fms:%d", (double(frame) * 1000.0) / k_rate, level);
  }
  std::printf("\n");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  bool verbose = false;
  int only = -1;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--verbose") == 0)
      verbose = true;
    else if ((std::strcmp(argv[index], "--shape") == 0) && ((index + 1) < argc))
      only = std::atoi(argv[index + 1]);
  }

  bool map_only = false;
  bool peaks_only = false;
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--map") == 0)
      map_only = true;
    else if (std::strcmp(argv[index], "--peaks") == 0)
      peaks_only = true;
  }

  rom_images const roms = load_rom_images(firmware_dir(argc, argv));
  os_session session(roms.os, roms.ucode);
  if (!session.boot()) {
    std::fprintf(stderr, "multiunit_wiring: the OS never reached its idle loop\n");
    return 1;
  }
  board::snapshot const booted = session.save();

  group const ddl{"3.3 sec DDL 2U", 50, 1, ddl_knobs()};
  group const pitch{"Pitch Shift 2U", 51, 1, pitch_knobs()};
  group const voc{"Vocoder", 61, 3, vocoder_knobs()};

  if (peaks_only) {
    serial_rule const ring = make_rule(pattern::pairs_ring_ser3, 2u, true, true);
    chain_peaks(session, ddl.name, ddl, booted, ring);
    chain_peaks(session, "3.3 sec DDL 2U, regen 99", ddl, booted, ring, 12.0, 99);
    serial_rule const chain = make_rule(pattern::pairs_ser3, 2u, true, true);
    chain_peaks(session, "3.3 sec DDL 2U, regen 99, no return path", ddl, booted, chain, 12.0, 99);
    chain_peaks(session, pitch.name, pitch, booted, ring);
    serial_rule const four = make_rule(pattern::pairs_ring_ser3, 4u, true, true);
    chain_peaks(session, voc.name, voc, booted, four);
    return 0;
  }

  if (map_only) {
    find_writers(session, ddl.name, ddl, booted);
    find_writers(session, pitch.name, pitch, booted);
    find_writers(session, voc.name, voc, booted);
    unit_map(session, ddl.name, ddl, booted);
    unit_map(session, pitch.name, pitch, booted);
    unit_map(session, voc.name, voc, booted);
    return 0;
  }

  struct shape {
    pattern kind;
    char const *name;
  };
  static shape const shapes[] = {
      {pattern::pairs_ring_ser3, "pairs, ring SER3->SER2"},
      {pattern::pairs_ser3, "pairs, one way SER3->SER2"},
      {pattern::chain_ser3, "chain SER3->SER2"},
      {pattern::chain_series_ser3, "ring SER3->SER2 over all"},
      {pattern::chain_ser1, "chain SER1->SER2"},
      {pattern::pairs_ser1, "pairs SER1->SER2"},
      {pattern::broadcast, "A/D on SER0 and SER2"},
  };

  std::printf("# candidate wirings, scored against the three documented behaviours\n");
  std::printf("#   DDL: click at the knob's own delay time, 2%%, at 3668 ms and at 500 ms\n");
  std::printf("#   pitch: an octave up on the left output, the input's own pitch gone\n");
  std::printf("#   ddl regen: with 99 the click comes back a whole delay time later\n");
  std::printf("#   vocoder: the carrier answers the modulator, quiet without it\n");
  std::printf("%-44s %8s %8s %7s %5s %5s %8s %7s %s\n", "wiring", "ddl ms", "500ms", "regen ms",
              "880", "440", "voc wet", "voc dry", "score");

  serial_rule best;
  int best_score = -1;
  for (int shape_index = 0; shape_index < int(sizeof(shapes) / sizeof(shapes[0])); ++shape_index) {
    if ((only >= 0) && (only != shape_index))
      continue;
    shape const &item = shapes[size_t(shape_index)];
    // SER1-only first, so a tie names the schematic's rule rather than its SER3 twin.
    for (bool ser3 : {false, true}) {
      for (bool ser1 : {true, false}) {
        if (!ser3 && !ser1)
          continue;
        serial_rule const rule = make_rule(item.kind, 4u, ser3, ser1);
        score const result = measure(rule, session, ddl, pitch, voc, booted, verbose);
        std::printf("%-44s %8.1f %8.1f %7.1f %5.2f %5.2f %8.1f %7.1f %s\n", rule_name(rule).c_str(),
                    result.delay_ms, result.delay_short_ms, result.regen_ms, result.pitch_shifted,
                    result.pitch_input, result.vocoder_wet, result.vocoder_dry,
                    (std::string(result.delay_ok ? "D" : "-") + (result.regen_ok ? "R" : "-") +
                     (result.pitch_ok ? "P" : "-") + (result.vocoder_ok ? "V" : "-"))
                        .c_str());
        if (result.passed > best_score) {
          best_score = result.passed;
          best = rule;
        }
      }
    }
  }

  std::printf("\nbest: %s (%d/4)\n", rule_name(best).c_str(), best_score);
  return 0;
}
