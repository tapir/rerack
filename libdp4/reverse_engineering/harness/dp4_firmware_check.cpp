// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The recorder's device adapter, checked against the firmware itself. The effect
// description here is synthetic - Rumble Filter's knob table as the manual prints
// it - because the real per-effect descriptions belong to the test framework; what
// it proves is the adapter: the staged words are the ones the OS's own parameter
// code wrote, a knob turn moves the same words through the OS, and the audio is
// live, repeatable and reacts to a turn on the next frame.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "dp4_firmware.h"
#include "esp_replay.h"
#include "os_session.h"

namespace {

using namespace dp4;

int g_failures = 0;

bool check(bool ok, std::string const &what) {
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

// Rumble Filter (algorithm 55) as the manual's page prints it: the two filter
// corners, the gain in dB, and the Mix/Volume every effect has.
constexpr dp4_knob k_knobs[] = {
    {"HighPass Fc", 0, 43, 15, 0, 1, 1},   {"LowPass Fc", 0, 29, 29, 0, 2, 1},
    {"FilterGaindB", -48, 48, 2, 0, 3, 1}, {"Volume", 0, 127, 127, 0, 32, 1},
    {"Mix", 0, 127, 127, 0, 33, 1},
};

constexpr dp4_word_ref k_words[] = {{0, 0x67}, {0, 0x57}, {0, 0xa0}, {0, 0x7c}, {0, 0x7d}};

constexpr char const *k_word_names[] = {"GPR $67", "GPR $57", "GPR $A0", "GPR $7C", "GPR $7D"};

constexpr unsigned k_word_count = unsigned(sizeof k_words / sizeof k_words[0]);

const dp4_effect k_effect = {
    .name = "rumble_filter",
    .algorithm = 55,
    .preset = 87,
    .preset_class = 0,
    .units = 1,
    .segment = 0,
    .knobs = unsigned(sizeof k_knobs / sizeof k_knobs[0]),
    .knob = k_knobs,
    .knob_unit = nullptr,
    .word_ref = k_words,
    .word_count = k_word_count,
    // The native side is the test framework's; the firmware adapter reads only the
    // OS-side fields above.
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

// The same knob vector through the OS, with the session in the open: what the OS
// board's own core holds is the reference the adapter's replay has to match.
struct reference {
  bool ok = false;
  int32_t words[k_word_count] = {};
  int unit = 0;
  std::vector<esp_host_write> writes;
  long steady_writes = 0;
};

int32_t sign_extend(s32 value) {
  int32_t const word = value & 0x00ffffff;
  return (word & 0x00800000) != 0 ? word - 0x01000000 : word;
}

struct turn {
  unsigned knob;
  int value;
};

reference run_reference(rom_images const &roms, std::span<const turn> history) {
  // The adapter's own history, step for step: defaults through the send-all, then
  // one single-knob send per recorded turn, settling after each.
  reference result;
  os_session session(roms.os, roms.ucode);
  if (!session.boot())
    return result;
  if (!session.recall(u8(k_effect.preset), u8(k_effect.preset_class), 0, -1))
    return result;
  result.unit = session.release().unit;
  if (result.unit < 0)
    return result;
  int const unit = result.unit;

  // Exactly the adapter's own sequence: hold the unit, send every knob from the
  // value array, let the OS's level ramps settle, then release.
  session.hold(unit);
  for (unsigned knob = 0; knob < k_effect.knobs; ++knob) {
    u8 const byte = u8(unsigned(k_knobs[knob].def) & 0xffu);
    session.set_value(unit, int(k_knobs[knob].offset), std::span<const u8>(&byte, 1));
  }
  session.apply_all(unit);
  session.settle(unit);
  for (turn const &step : history) {
    u8 const byte = u8(unsigned(step.value) & 0xffu);
    session.set_value(unit, int(k_knobs[step.knob].offset), std::span<const u8>(&byte, 1));
    session.send_param(unit, int(k_knobs[step.knob].offset));
    session.settle(unit);
  }
  session.resume(unit);

  for (unsigned index = 0; index < k_word_count; ++index)
    result.words[index] =
        sign_extend(session.bus().esp(unit).device().read_reg(u8(k_words[index].gpr)));
  result.writes = session.host_writes(unit);

  // Correction from the device owner: in steady state the OS makes no host write
  // at all once the level ramps have settled.
  size_t const mark = session.bus().esp_writes().size();
  session.bus().run_msec(200);
  result.steady_writes = long(session.bus().esp_writes().size() - mark);
  result.ok = true;
  return result;
}

// One pass per frame on the adapter, with the recorder's own generated signal.
void run_frames(dp4_firmware *firmware, int frames, std::vector<int32_t> *out_left,
                std::vector<int32_t> *out_right) {
  for (int index = 0; index < frames; ++index) {
    s16 const in = s16((index % 64) < 32 ? 8000 : -8000);
    int32_t left = 0;
    int32_t right = 0;
    if (dp4_firmware_generic_frame(firmware, in, in, &left, &right) != 0)
      return;
    out_left->push_back(left);
    out_right->push_back(right);
  }
}

bool same_words(int32_t const *a, int32_t const *b) {
  for (unsigned index = 0; index < k_word_count; ++index)
    if (a[index] != b[index])
      return false;
  return true;
}

void print_words(char const *what, int32_t const *words) {
  std::printf("   %-22s", what);
  for (unsigned index = 0; index < k_word_count; ++index)
    std::printf(" %s=%06x", k_word_names[index], unsigned(words[index]) & 0x00ffffffu);
  std::printf("\n");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc > 1)
    setenv("DP4_FIRMWARE_DIR", argv[1], 1);

  std::printf("# Rumble Filter, algorithm %u, preset %u class %u\n", k_effect.algorithm,
              k_effect.preset, k_effect.preset_class);
  check(dp4_effect_check(&k_effect) == nullptr, "the synthetic description holds");

  int32_t defaults[5];
  dp4_effect_defaults(&k_effect, defaults);

  // The OS's own core is the reference for the staged words.
  rom_images const roms = load_rom_images(
      std::getenv("DP4_FIRMWARE_DIR") != nullptr ? std::getenv("DP4_FIRMWARE_DIR") : "../firmware");
  reference const reference_words = run_reference(roms, std::span<const turn>());
  if (!check(reference_words.ok, "the reference session loads the preset"))
    return 1;
  print_words("OS unit 0", reference_words.words);
  check(reference_words.steady_writes == 0,
        format("the OS makes no host write in 200 ms of steady state (%ld)",
               reference_words.steady_writes));

  dp4_firmware *first = dp4_firmware_generic_open(&k_effect);
  if (!check(first != nullptr, "open() loads the effect and releases the unit"))
    return 1;
  int32_t words[k_word_count] = {};
  check(dp4_firmware_generic_words(first, words) == 0, "words() reads the staged words");
  print_words("adapter", words);
  check(same_words(words, reference_words.words),
        "open()'s words are exactly what the OS wrote for the same knob vector");

  // Each knob turn, checked against a reference session that repeats the same
  // history through the OS.
  static constexpr turn k_turns[] = {{0, 0}, {4, 0}, {3, 0}};
  static constexpr char const *k_turn_names[] = {"HighPass Fc=min", "Mix=0", "Volume=0"};
  // Which turns may move each word: $67 follows HighPass Fc, and $7C/$7D are the
  // modulation destinations Mix and Volume both land in. $57 and $A0 follow none
  // of these three knobs.
  static constexpr unsigned k_word_turns[k_word_count] = {1u << 0, 0u, 0u, (1u << 1) | (1u << 2),
                                                          (1u << 1) | (1u << 2)};
  turn history[8] = {};
  int32_t previous[k_word_count];
  std::memcpy(previous, words, sizeof previous);
  for (unsigned index = 0; index < unsigned(sizeof k_turns / sizeof k_turns[0]); ++index) {
    history[index] = k_turns[index];
    bool const turned_ok =
        dp4_firmware_generic_set_knob(first, k_turns[index].knob, k_turns[index].value) == 0;
    check(turned_ok, format("set_knob() turns %s", k_turn_names[index]));
    int32_t now[k_word_count] = {};
    check(dp4_firmware_generic_words(first, now) == 0, "words() after the turn");
    print_words(k_turn_names[index], now);
    if (k_turns[index].knob == 3)
      check(now[3] == 0 && now[4] == 0, "Volume=0 mutes both wet and dry gains");

    bool only_its_own = true;
    int changed = 0;
    for (unsigned word = 0; word < k_word_count; ++word) {
      if (now[word] == previous[word]) {
        continue;
      }
      ++changed;
      only_its_own = only_its_own && ((k_word_turns[word] >> index) & 1u) != 0u;
    }
    check(changed > 0, format("the turn changes %d staged words", changed));
    check(only_its_own, "the turn only moves the words that knob reaches");

    reference const expected = run_reference(roms, std::span<const turn>(history, index + 1));
    check(expected.ok && same_words(now, expected.words),
          "the OS writes the same words for that turn");
    std::memcpy(previous, now, sizeof previous);
  }
  dp4_firmware_generic_close(first);

  // Audio: live, and the same from two fresh sessions.
  std::vector<int32_t> left_a;
  std::vector<int32_t> right_a;
  dp4_firmware *a = dp4_firmware_generic_open(&k_effect);
  if (!check(a != nullptr, "second open()"))
    return 1;
  run_frames(a, 256, &left_a, &right_a);
  dp4_firmware_generic_close(a);

  long nonzero = 0;
  int32_t peak = 0;
  for (size_t index = 0; index < left_a.size(); ++index) {
    nonzero += (left_a[index] != 0) || (right_a[index] != 0) ? 1 : 0;
    int32_t const magnitude = left_a[index] < 0 ? -left_a[index] : left_a[index];
    peak = magnitude > peak ? magnitude : peak;
  }
  check(!left_a.empty() && nonzero > 0,
        format("the audio is live: %ld of %zu frames nonzero, peak %d", nonzero, left_a.size(),
               peak));
  std::printf("   first outputs: %d/%d %d/%d %d/%d\n", left_a[0], right_a[0], left_a[1], right_a[1],
              left_a[2], right_a[2]);

  std::vector<int32_t> left_b;
  std::vector<int32_t> right_b;
  dp4_firmware *b = dp4_firmware_generic_open(&k_effect);
  if (!check(b != nullptr, "third open()"))
    return 1;
  run_frames(b, 256, &left_b, &right_b);
  dp4_firmware_generic_close(b);
  check((left_a == left_b) && (right_a == right_b),
        "two fresh sessions produce the same 256 frames");

  // A turn mid-run changes the audio from the frame after it.
  std::vector<int32_t> left_turn;
  std::vector<int32_t> right_turn;
  dp4_firmware *turning = dp4_firmware_generic_open(&k_effect);
  if (!check(turning != nullptr, "open() for the mid-run turn"))
    return 1;
  run_frames(turning, 128, &left_turn, &right_turn);
  check(dp4_firmware_generic_set_knob(turning, 2, k_knobs[2].max) == 0,
        "a turn lands between frames");
  run_frames(turning, 128, &left_turn, &right_turn);
  dp4_firmware_generic_close(turning);
  bool late_differs = false;
  for (size_t index = 128; index < left_turn.size(); ++index)
    late_differs = late_differs || (left_turn[index] != left_a[index]);
  check(left_turn.size() == left_a.size(), "the turned run covers the same frames");
  check(late_differs, "the turn changes the output from the next frame");

  // Determinism of the staged words across a fresh open.
  dp4_firmware *again = dp4_firmware_generic_open(&k_effect);
  if (!check(again != nullptr, "open() for the determinism check"))
    return 1;
  int32_t again_words[k_word_count] = {};
  check((dp4_firmware_generic_words(again, again_words) == 0) && same_words(again_words, words),
        "a fresh open stages the same words");
  dp4_firmware_generic_close(again);

  // A multi-unit effect goes to the chain of cores instead, and one whose class
  // occupies a single unit is refused there rather than recorded as one.
  dp4_effect multi = k_effect;
  multi.units = 2u;
  check(dp4_firmware_generic_open(&multi) == nullptr,
        "a two-unit effect with a one-unit preset is refused by the chain");

  std::printf(g_failures == 0 ? "firmware: all checks passed\n" : "firmware: %d checks failed\n",
              g_failures);
  return g_failures == 0 ? 0 : 1;
}
