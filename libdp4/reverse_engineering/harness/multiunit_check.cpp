// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The multi-unit chain checked against the OS's own cores and against what the
// algorithms are supposed to do: the three multi-unit algorithm groups load onto the
// units their class occupies, their setup words are the OS's, two fresh opens agree,
// and a synthetic click or tone comes out with the delay, pitch and sidebands the
// algorithm names promise.
//
// The wiring esp_chain::frame() applies has no silicon behind it. What the check can
// do is show which reading makes every program of the three groups meaningful, so it
// runs the same input through each candidate rule and prints what comes out.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "dp4_base.h"
#include "dp4_firmware.h"
#include "dp4_firmware_multi.h"
#include "esp_chain.h"
#include "esp_replay.h"
#include "os_session.h"

namespace {

using namespace dp4;

int g_failures = 0;

bool check(bool ok, const std::string &what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok)
    ++g_failures;
  return ok;
}

std::string format(char const *fmt, ...) __attribute__((format(printf, 1, 2)));

std::string format(char const *fmt, ...) {
  char buffer[512];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  return buffer;
}

// The device's sample rate: one pass is one sample.
constexpr double k_rate = DP4_DEVICE_RATE_MHZ / 1000.0;
constexpr double k_pi = 3.14159265358979323846;

// The 24-bit GPR value the OS wrote, sign-extended.
int32_t signed_word(s32 value) {
  int32_t const word = value & 0x00ffffff;
  return (word & 0x00800000) != 0 ? word - 0x01000000 : word;
}

// ---------------------------------------------------------------- descriptions
// The three multi-unit groups. The knob offsets, widths, windows and defaults are
// the firmware's own (reverse_engineering/firmware/algparams.txt); the setup words
// are the GPRs those knobs' programs write, in the unit each program writes them to.

dp4_knob const k_ddl_knobs[] = {
    {"Mix", 0, 127, 64, 0, 33, 1},
    {"Volume", 0, 127, 127, 0, 32, 1},
    {"3.3 Sec Delay Time ms", 0, 3668, 3668, 0, 1, 2},
    {"3.3 Sec DelayRegen", 0, 127, 8, 0, 3, 1},
    {"3.3 Sec DelayMode", 0, 3, 0, 0, 10, 1},
    {"Pan", -128, 127, 0, 0, 4, 1},
    {"Delay Regen Damping", 0, 127, 13, 0, 5, 1},
};

dp4_word_ref const k_ddl_words[] = {{0, 0x33}, {0, 0x35}, {0, 0x01},
                                    {0, 0x0e}, {1, 0x33}, {1, 0x01}};

dp4_knob const k_pitch_knobs[] = {
    {"Mix", 0, 127, 64, 0, 33, 1},
    {"Volume", 0, 127, 127, 0, 32, 1},
    {"PitchShifter Vc1Semi", -12, 12, 0, 0, 1, 1},
    {"PitchShifter Vc1Fine", -127, 127, -9, 0, 2, 1},
    {"PitchShifter Vc1Level", 0, 127, 127, 0, 3, 1},
    {"Pan", -128, 127, -127, 0, 4, 1},
    {"PitchShifter Vc2Semi", -12, 12, 0, 0, 5, 1},
    {"PitchShifter Vc2Fine", -127, 127, 9, 0, 6, 1},
    {"PitchShifter Vc2Level", 0, 127, 127, 0, 7, 1},
    {"Pan", -128, 127, 127, 0, 8, 1},
    {"PitchShifterLFORate", 0, 99, 13, 0, 10, 1},
    {"Width", 0, 99, 0, 0, 11, 1},
};

// Every knob program of algorithm 36 has op byte bits 7..6 set, so the words land in
// unit B: the pitch shifter's own GPRs are the second unit's.
dp4_word_ref const k_pitch_words[] = {{1, 0x60}, {1, 0x63}, {1, 0x71},
                                      {1, 0x73}, {1, 0x74}, {1, 0x90}};

dp4_knob const k_vocoder_knobs[] = {
    {"Mix", 0, 127, 127, 0, 33, 1},
    {"Volume", 0, 127, 127, 0, 32, 1},
    {"Vocoder Speech Gain", -48, 48, 8, 0, 1, 1},
    {"VocoderSibilance Lev", 0, 127, 0, 0, 2, 1},
    {"VocoderResponsTime", 0, 2, 1, 0, 3, 1},
    {"Vocoder Pre-emphasis", 0, 127, 64, 0, 4, 1},
};

dp4_word_ref const k_vocoder_words[] = {{0, 0xa1}, {0, 0xa0}, {0, 0xa2},
                                        {1, 0xa1}, {2, 0xa1}, {3, 0xa1}};

dp4_effect const k_ddl = {
    .name = "delay_2u",
    .algorithm = 43,
    .preset = 50,
    .preset_class = 1,
    .units = 2,
    .segment = 0,
    .knobs = unsigned(sizeof(k_ddl_knobs) / sizeof(k_ddl_knobs[0])),
    .knob = k_ddl_knobs,
    .knob_unit = nullptr,
    .word_ref = k_ddl_words,
    .word_count = unsigned(sizeof(k_ddl_words) / sizeof(k_ddl_words[0])),
    .setup = nullptr,
    .rejects = nullptr,
    .open = nullptr,
    .set_knob = nullptr,
    .split = nullptr,
    .f32 = nullptr,
    .interleaved = nullptr,
    .frame = nullptr,
    .close = nullptr,
};

dp4_effect const k_pitch = {
    .name = "pitch_shift_2u",
    .algorithm = 36,
    .preset = 51,
    .preset_class = 1,
    .units = 2,
    .segment = 0,
    .knobs = unsigned(sizeof(k_pitch_knobs) / sizeof(k_pitch_knobs[0])),
    .knob = k_pitch_knobs,
    .knob_unit = nullptr,
    .word_ref = k_pitch_words,
    .word_count = unsigned(sizeof(k_pitch_words) / sizeof(k_pitch_words[0])),
    .setup = nullptr,
    .rejects = nullptr,
    .open = nullptr,
    .set_knob = nullptr,
    .split = nullptr,
    .f32 = nullptr,
    .interleaved = nullptr,
    .frame = nullptr,
    .close = nullptr,
};

dp4_effect const k_vocoder = {
    .name = "vocoder",
    .algorithm = 32,
    .preset = 61,
    .preset_class = 3,
    .units = 4,
    .segment = 0,
    .knobs = unsigned(sizeof(k_vocoder_knobs) / sizeof(k_vocoder_knobs[0])),
    .knob = k_vocoder_knobs,
    .knob_unit = nullptr,
    .word_ref = k_vocoder_words,
    .word_count = unsigned(sizeof(k_vocoder_words) / sizeof(k_vocoder_words[0])),
    .setup = nullptr,
    .rejects = nullptr,
    .open = nullptr,
    .set_knob = nullptr,
    .split = nullptr,
    .f32 = nullptr,
    .interleaved = nullptr,
    .frame = nullptr,
    .close = nullptr,
};

// ---------------------------------------------------------------- measurements

// The loudest frame at or after `from`, which is where a delayed click comes back:
// the dry path of a half-wet mix answers inside a few frames and must not win.
long loudest_frame(std::vector<std::pair<s16, s16>> const &out, size_t from) {
  long loudest = -1;
  int peak = 0;
  for (size_t frame = from; frame < out.size(); ++frame) {
    int const level = std::max(std::abs(int(out[frame].first)), std::abs(int(out[frame].second)));
    if (level > peak) {
      peak = level;
      loudest = long(frame);
    }
  }
  return loudest;
}

// Magnitude of one frequency over the tail of a signal, by the DFT sum at that bin.
double tone_magnitude(std::vector<double> const &signal, double frequency) {
  double re = 0;
  double im = 0;
  for (size_t index = 0; index < signal.size(); ++index) {
    double const phase = (2.0 * k_pi * frequency * double(index)) / k_rate;
    re += signal[index] * std::cos(phase);
    im -= signal[index] * std::sin(phase);
  }
  return std::sqrt((re * re) + (im * im)) / double(signal.size());
}

std::vector<std::pair<s16, s16>> run(dp4_multi_unit *instance, size_t frames,
                                     std::vector<std::pair<s16, s16>> const &in) {
  std::vector<std::pair<s16, s16>> out;
  out.reserve(frames);
  for (size_t frame = 0; frame < frames; ++frame) {
    int32_t const left = frame < in.size() ? in[frame].first : 0;
    int32_t const right = frame < in.size() ? in[frame].second : 0;
    int32_t out_left = 0;
    int32_t out_right = 0;
    if (dp4_multi_unit_frame(instance, left, right, &out_left, &out_right) != 0)
      break;
    out.emplace_back(s16(out_left), s16(out_right));
  }
  return out;
}

// --------------------------------------------------------------- the three runs

void check_words(dp4_effect const &effect, dp4_multi_unit *instance,
                 std::vector<std::array<s32, ESP_GPR_SLOTS>> const &board_gprs,
                 std::vector<int> const &units) {
  std::vector<int32_t> words(effect.word_count, 0);
  if (!check(dp4_multi_unit_words(instance, words.data()) == 0,
             format("%s: words() reports the setup words", effect.name)))
    return;
  int const count = int(words.size());
  std::printf("     %s words:", effect.name);
  for (int index = 0; index < count; ++index)
    std::printf(" %06x", unsigned(words[size_t(index)]) & 0xffffffu);
  std::printf("\n");

  bool same = true;
  for (unsigned index = 0; index < effect.word_count; ++index) {
    dp4_word_ref const &ref = effect.word_ref[index];
    int32_t const os = signed_word(board_gprs.at(ref.unit)[ref.gpr]);
    if (os != words[index]) {
      same = false;
      std::printf("     word %u (unit %c GPR $%02X): replay %06x, OS %06x\n", index,
                  'A' + units[ref.unit], ref.gpr, unsigned(words[index]) & 0xffffffu,
                  unsigned(os) & 0xffffffu);
    }
  }
  check(same, format("%s: every setup word equals the OS board's own GPR", effect.name));
}

void check_determinism(dp4_effect const &effect) {
  std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> first(dp4_multi_unit_open(&effect),
                                                                    dp4_multi_unit_close);
  std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> second(dp4_multi_unit_open(&effect),
                                                                     dp4_multi_unit_close);
  if (!check((first != nullptr) && (second != nullptr), format("%s: two fresh opens", effect.name)))
    return;
  std::vector<int32_t> a(effect.word_count, 0);
  std::vector<int32_t> b(effect.word_count, 0);
  dp4_multi_unit_words(first.get(), a.data());
  dp4_multi_unit_words(second.get(), b.data());
  check(a == b, format("%s: both opens report the same setup words", effect.name));

  std::vector<std::pair<s16, s16>> const in(512, {0, 0});
  std::vector<std::pair<s16, s16>> const out_a = run(first.get(), 512, in);
  std::vector<std::pair<s16, s16>> const out_b = run(second.get(), 512, in);
  check(out_a == out_b, format("%s: 512 silent frames are identical in both", effect.name));
}

// What the firmware's own delay words mean: op $3bf6 splits the knob at 1834 ms per
// unit and each unit's address generator turns its half into ((ms * $8e) >> 2) + 7
// words of delay memory, so the two memories in series answer at the sum.
double ddl_expect_ms(int knob_ms) {
  auto const words = [](int ms) { return double(((ms * 0x8e) >> 2) + 7); };
  int const first = std::min(knob_ms, 1834);
  int const second = std::min(knob_ms - first, 1834);
  return ((words(first) + words(second)) * 1000.0) / k_rate;
}

// What a click through 3.3 sec DDL 2U comes back as. The two units are one delay
// line, so a click answers once, at the knob's own delay time, and the regeneration
// the manual calls infinite at 99 loops around both memories.
void check_delay_behaviour() {
  std::printf("## 3.3 sec DDL 2U behaviour\n");
  std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> instance(dp4_multi_unit_open(&k_ddl),
                                                                       dp4_multi_unit_close);
  if (!check(instance != nullptr, "the delay opens"))
    return;

  std::vector<std::pair<s16, s16>> const in(1, {0x6000, 0x6000});
  size_t const frames = size_t(k_rate * 4.2);
  std::vector<std::pair<s16, s16>> const out = run(instance.get(), frames, in);
  long const peak = loudest_frame(out, size_t(k_rate * 0.05));
  double const got = (peak < 0) ? -1.0 : (double(peak) * 1000.0) / k_rate;
  double const want = ddl_expect_ms(3668);
  std::printf("     delay time 3668 ms: the click comes back at %.1f ms (%.1f expected)\n", got,
              want);
  check(std::abs(got - want) < (want * 0.02), "the click answers at the knob's own delay time");

  // The half-time tap the first unit would add if both units' output pairs reached
  // the converters: it must not be there.
  size_t const half = size_t(k_rate * 1.55);
  bool half_tap = false;
  for (size_t frame = half; frame < size_t(k_rate * 1.8); ++frame)
    half_tap = half_tap || (std::abs(int(out[frame].first)) > 2000);
  check(!half_tap, "nothing comes back at the first unit's half of the delay time");

  // 500 ms, through the OS's own path.
  dp4_multi_unit_close(instance.release());
  instance.reset(dp4_multi_unit_open(&k_ddl));
  if (!check(instance != nullptr, "the delay opens again"))
    return;
  check(dp4_multi_unit_set_knob(instance.get(), 2, 500) == 0, "the delay knob takes 500 ms");
  std::vector<std::pair<s16, s16>> const short_out = run(instance.get(), size_t(k_rate * 1.2), in);
  long const short_peak = loudest_frame(short_out, size_t(k_rate * 0.05));
  double const short_got = (short_peak < 0) ? -1.0 : (double(short_peak) * 1000.0) / k_rate;
  double const short_want = ddl_expect_ms(500);
  std::printf("     delay time 500 ms: the click comes back at %.1f ms (%.1f expected)\n",
              short_got, short_want);
  check(std::abs(short_got - short_want) < (short_want * 0.02),
        "the knob's own scale holds at 500 ms too");

  // Delay Regen 99: the manual's infinite delay, so the click returns a whole delay
  // time later. That loop only closes if the second unit's output reaches the first
  // unit's link input as well.
  dp4_multi_unit_close(instance.release());
  instance.reset(dp4_multi_unit_open(&k_ddl));
  if (!check(instance != nullptr, "the delay opens a third time"))
    return;
  check(dp4_multi_unit_set_knob(instance.get(), 3, 99) == 0, "the regeneration takes 99");
  std::vector<std::pair<s16, s16>> const loop_out = run(instance.get(), size_t(k_rate * 7.5), in);
  long const again = loudest_frame(loop_out, size_t(k_rate * 5.6));
  double const again_ms = (again < 0) ? -1.0 : (double(again) * 1000.0) / k_rate;
  std::printf("     regeneration 99: the click comes back again at %.1f ms (%.1f expected)\n",
              again_ms, want * 2.0);
  check(std::abs(again_ms - (want * 2.0)) < (want * 0.05),
        "the regeneration loops around both memories");

  // The recorder's one adapter hands a multi-unit description to this chain, so the
  // same effect records through tests/dp4_record.h's entry points.
  dp4_firmware *recorder = dp4_firmware_generic_open(&k_ddl);
  if (check(recorder != nullptr, "the recorder's adapter opens the multi-unit effect")) {
    int32_t words[6] = {};
    check(dp4_firmware_generic_words(recorder, words) == 0, "it reports the setup words");
    int32_t loudest = 0;
    for (size_t frame = 0; frame < frames; ++frame) {
      int32_t const in = frame == 0 ? 0x6000 : 0;
      int32_t out_left = 0;
      int32_t out_right = 0;
      if (dp4_firmware_generic_frame(recorder, in, in, &out_left, &out_right) != 0)
        break;
      loudest = std::max(loudest, std::max(std::abs(out_left), std::abs(out_right)));
    }
    check(loudest > 1000, "and it runs audio through the chain of cores");
    dp4_firmware_generic_close(recorder);
  }
}

// A sine through Pitch Shift 2U: voice 1 an octave up, wet only. The second unit
// shifts; the first is the zero crossing detector the manual names, and its SER3 pair
// carries the detection stream the second unit reads.
void check_pitch_behaviour() {
  std::printf("## Pitch Shift 2U behaviour\n");
  std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> instance(
      dp4_multi_unit_open(&k_pitch), dp4_multi_unit_close);
  if (!check(instance != nullptr, "the pitch shifter opens"))
    return;

  check(dp4_multi_unit_set_knob(instance.get(), 0, 127) == 0, "the mix is fully wet");
  check(dp4_multi_unit_set_knob(instance.get(), 2, 12) == 0, "voice 1 is an octave up");
  check(dp4_multi_unit_set_knob(instance.get(), 3, 0) == 0, "voice 1 is not detuned");
  check(dp4_multi_unit_set_knob(instance.get(), 8, 0) == 0, "voice 2 is off");

  size_t const frames = size_t(k_rate * 1.0);
  std::vector<std::pair<s16, s16>> in(frames);
  for (size_t frame = 0; frame < frames; ++frame) {
    s16 const value = s16(0x2000 * std::sin(2.0 * k_pi * 440.0 * double(frame) / k_rate));
    in[frame] = {value, value};
  }
  std::vector<std::pair<s16, s16>> const out = run(instance.get(), frames, in);

  // Voice 1 is panned, so whichever channel carries it is the one to measure.
  std::vector<double> left;
  std::vector<double> right;
  for (size_t frame = frames / 2; frame < frames; ++frame) {
    left.push_back(double(out[frame].first));
    right.push_back(double(out[frame].second));
  }
  auto const rms = [](std::vector<double> const &signal) {
    double total = 0.0;
    for (double value : signal)
      total += value * value;
    return std::sqrt(total / double(signal.size()));
  };
  std::vector<double> const &heard = (rms(left) >= rms(right)) ? left : right;
  double const peak = std::max(tone_magnitude(heard, 880.0), tone_magnitude(heard, 440.0));
  double const shifted = tone_magnitude(heard, 880.0) / peak;
  double const plain = tone_magnitude(heard, 440.0) / peak;
  std::printf("     440 Hz in, voice 1 an octave up: 880 Hz is %.2f of the peak, 440 Hz %.2f\n",
              shifted, plain);
  check(shifted > 0.30, "the shifter answers an octave up");
  check(plain < 0.60, "the input's own pitch is gone from the wet output");
}

// The vocoder: the analyser's band envelope drives the carrier, so the carrier only
// sounds while the modulator drives it. A band-limited tone would leave every band's
// envelope at one level, which is why the modulator is a wide-band sequence.
std::pair<s16, s16> vocoder_in(size_t frame, bool modulated) {
  double const carrier = 0x2000 * std::sin(2.0 * k_pi * 400.0 * double(frame) / k_rate);
  u32 const noise = (u32(frame) * 1103515245u) + 12345u;
  double const modulator = modulated ? double(int32_t((noise >> 8) & 0xffffu) - 0x8000) : 0.0;
  return {s16(modulator), s16(carrier)};
}

void check_vocoder_behaviour() {
  std::printf("## Vocoder behaviour\n");
  std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> instance(
      dp4_multi_unit_open(&k_vocoder), dp4_multi_unit_close);
  if (!check(instance != nullptr, "the vocoder opens"))
    return;
  check(dp4_multi_unit_set_knob(instance.get(), 0, 127) == 0, "the mix is fully wet");

  size_t const frames = size_t(k_rate * 0.6);
  std::vector<std::pair<s16, s16>> in(frames);
  auto const level = [&](bool modulated) {
    for (size_t frame = 0; frame < frames; ++frame)
      in[frame] = vocoder_in(frame, modulated);
    std::vector<std::pair<s16, s16>> const out = run(instance.get(), frames, in);
    double total = 0.0;
    for (size_t frame = frames / 2; frame < frames; ++frame) {
      total += double(out[frame].first) * double(out[frame].first);
      total += double(out[frame].second) * double(out[frame].second);
    }
    return std::sqrt(total / double(2 * (frames - frames / 2)));
  };
  double const wet = level(true);
  double const dry = level(false);
  std::printf("     the carrier with a wide-band modulator %.1f, with silence on it %.1f\n", wet,
              dry);
  check(wet > 20.0, "the carrier comes through while the modulator drives it");
  check(wet > (8.0 * dry), "the carrier is gated by the modulator's band envelope");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  bool wide = false;
  std::string firmware = "../firmware";
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--wide") == 0)
      wide = true;
    else
      firmware = argv[index];
  }
  (void)wide;

  std::printf("# the three multi-unit groups\n");

  // The OS board's own cores, for the setup words.
  rom_images const roms = load_rom_images(firmware);
  os_session board(roms.os, roms.ucode);
  if (!check(board.boot(), "the harness OS boots")) {
    std::printf("multiunit: %d checks failed\n", g_failures);
    return 1;
  }

  for (dp4_effect const &effect : {k_ddl, k_pitch, k_vocoder}) {
    std::printf("## %s (algorithm %u, preset %u class %u, %u units)\n", effect.name,
                effect.algorithm, effect.preset, effect.preset_class, effect.units);
    std::unique_ptr<dp4_multi_unit, void (*)(dp4_multi_unit *)> instance(
        dp4_multi_unit_open(&effect), dp4_multi_unit_close);
    if (!check(instance != nullptr, format("%s: the adapter opens the effect", effect.name)))
      continue;

    // The same load on the board's own cores: recall, default knobs, settle.
    board.restore(board.save());
    if (!check(board.recall(u8(effect.preset), u8(effect.preset_class), 0, -1),
               format("%s: the OS board recalls the preset", effect.name)))
      continue;
    std::vector<int> units;
    u8 const mask = board.unit_mask();
    for (int unit = 0; unit < ESP_COUNT; ++unit) {
      if ((mask >> unit) & 1u)
        units.push_back(unit);
    }
    check(units.size() == size_t(effect.units),
          format("%s: the class occupies %zu units", effect.name, units.size()));
    for (int unit : units)
      board.hold(unit);
    for (unsigned knob = 0; knob < effect.knobs; ++knob) {
      dp4_knob const &record = effect.knob[knob];
      // The same unit the adapter stages the knob on: one value array per unit.
      int const unit = units[dp4_knob_unit(&effect, knob)];
      if (record.bytes == 2u)
        board.set_value(unit, int(record.offset), u16(record.def));
      else
        board.set_value(unit, int(record.offset), u8(record.def));
    }
    for (int unit : units) {
      board.apply_all(unit);
      board.settle(unit);
    }
    std::vector<std::array<s32, ESP_GPR_SLOTS>> board_gprs;
    for (int unit : units) {
      std::array<s32, ESP_GPR_SLOTS> gprs{};
      for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg)
        gprs[size_t(reg)] = board.bus().esp(unit).device().read_reg(u8(reg));
      board_gprs.push_back(gprs);
      std::printf("     unit %c: algorithm %d\n", 'A' + unit, board.algorithm(unit));
    }

    check_words(effect, instance.get(), board_gprs, units);
    check_determinism(effect);
  }

  check_delay_behaviour();
  check_pitch_behaviour();
  check_vocoder_behaviour();

  std::printf(g_failures == 0 ? "multiunit: all checks passed\n" : "multiunit: %d checks failed\n",
              g_failures);
  return g_failures == 0 ? 0 : 1;
}
