// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The recorder's device adapter. The DP/4 OS image on the harness board computes
// every ESP host write; a fresh ES5510 core replays them and runs the audio, so
// the OS and the audio never interleave. One implementation serves every
// algorithm, driven only by the dp4_effect description.

#include "dp4_firmware.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "dp4_firmware_multi.h"
#include "esp_replay.h"
#include "os_session.h"

using namespace dp4;

namespace {

constexpr char const *k_default_firmware = "../firmware";

char const *firmware_dir() {
  char const *const dir = std::getenv("DP4_FIRMWARE_DIR");
  return (dir != nullptr) ? dir : k_default_firmware;
}

// The OS image and the booted board are the same for every effect, so a session
// starts from a restored snapshot instead of the four-second boot. The snapshot is
// determinism-checked by dp4_firmware_check: a restored session and a freshly
// booted one produce the same host writes.
struct shared_harness {
  rom_images roms;
  board::snapshot booted;
  bool loaded = false;
  bool booted_once = false;

  bool prepare() {
    if (booted_once) {
      return true;
    }
    roms = load_rom_images(firmware_dir());
    if ((roms.os.size() != 0x8000) || (roms.ucode.size() != 0x20000)) {
      std::fprintf(stderr, "dp4: no DP/4 image under %s (set DP4_FIRMWARE_DIR)\n", firmware_dir());
      return false;
    }
    loaded = true;
    os_session session(roms.os, roms.ucode);
    if (!session.boot()) {
      std::fprintf(stderr, "dp4: the OS never reached its idle loop\n");
      return false;
    }
    booted = session.save();
    booted_once = true;
    return true;
  }
};

shared_harness &shared() {
  static shared_harness instance;
  return instance;
}

// A knob's value in the unit's 34-byte value array; a two-byte value is
// big-endian there.
void store_knob(os_session &session, int unit, dp4_knob const &knob, int value) {
  unsigned const word = unsigned(value);
  if (knob.bytes == 2u) {
    u8 const bytes[2] = {u8((word >> 8) & 0xffu), u8(word & 0xffu)};
    session.set_value(unit, int(knob.offset), std::span<const u8>(bytes, 2));
  } else {
    u8 const byte = u8(word & 0xffu);
    session.set_value(unit, int(knob.offset), std::span<const u8>(&byte, 1));
  }
}

// The 24-bit GPR value the OS wrote, sign-extended.
int32_t signed_word(s32 value) {
  int32_t const word = value & 0x00ffffff;
  return (word & 0x00800000) != 0 ? word - 0x01000000 : word;
}

} // namespace

struct dp4_firmware {
  dp4_effect const *effect = nullptr;
  std::unique_ptr<os_session> session;
  std::unique_ptr<esp_replay> replay;
  std::vector<int32_t> values;
  int unit = 0;
  size_t applied = 0; // host writes already applied to the replay
  // An effect whose algorithms span several units runs on a chain of cores instead,
  // which is a separate translation unit: dp4_firmware_multi.cpp.
  dp4_multi_unit *multi = nullptr;
};

// The unit's value-array bytes the mixer records read (tests/dp4_effect.h: the
// algorithm number at 0, Volume at 32, Mix at 33).
constexpr int MIXER_VOLUME = 32;
constexpr int MIXER_MIX = 33;

extern "C" dp4_firmware *dp4_firmware_generic_open(dp4_effect const *effect) {
  if (effect == nullptr) {
    std::fprintf(stderr, "dp4: the firmware adapter was given no effect\n");
    return nullptr;
  }
  char const *const broken = dp4_effect_check(effect);
  if (broken != nullptr) {
    std::fprintf(stderr, "dp4: %s describes itself badly: %s\n", effect->name, broken);
    return nullptr;
  }
  if (effect->units > 1u) {
    dp4_multi_unit *const chain = dp4_multi_unit_open(effect);
    if (chain == nullptr)
      return nullptr;
    std::unique_ptr<dp4_firmware> firmware(new dp4_firmware);
    firmware->effect = effect;
    firmware->multi = chain;
    return firmware.release();
  }

  shared_harness &harness = shared();
  if (!harness.prepare()) {
    return nullptr;
  }

  std::unique_ptr<dp4_firmware> firmware(new dp4_firmware);
  firmware->effect = effect;
  firmware->session.reset(new os_session(harness.roms.os, harness.roms.ucode));
  firmware->session->restore(harness.booted);

  // DP4_EFFECT_SELECT loads the algorithm through the OS's own selector, so the
  // description's preset_class carries nothing and the algorithm is the input.
  bool const selected = effect->preset == DP4_EFFECT_SELECT;
  if (!firmware->session->recall(
          u8(effect->preset), selected ? u8(effect->algorithm) : u8(effect->preset_class), 0, -1)) {
    if (selected) {
      std::fprintf(stderr, "dp4: %s: the OS did not load algorithm %u through its selector\n",
                   effect->name, effect->algorithm);
    } else {
      std::fprintf(stderr, "dp4: %s: the OS did not finish loading preset %u class %u\n",
                   effect->name, effect->preset, effect->preset_class);
    }
    return nullptr;
  }
  int const unit = firmware->session->release().unit;
  if (unit < 0) {
    std::fprintf(stderr, "dp4: %s: the load's HALT release was not seen\n", effect->name);
    return nullptr;
  }
  firmware->unit = unit;
  unsigned const algorithm = unsigned(firmware->session->algorithm(unit));
  if (algorithm != effect->algorithm) {
    std::fprintf(stderr, "dp4: %s: preset %u class %u loads algorithm %u, not %u\n", effect->name,
                 effect->preset, effect->preset_class, algorithm, effect->algorithm);
    return nullptr;
  }

  // Every knob at the table's default through the OS's own send-all path, then the
  // OS's level ramps, so the staged words are settled before the first pass. The
  // unit is held meanwhile, so every write lands on a core that has run nothing.
  firmware->session->hold(unit);
  firmware->values.resize(effect->knobs);
  for (unsigned knob = 0; knob < effect->knobs; ++knob) {
    firmware->values[knob] = effect->knob[knob].def;
    store_knob(*firmware->session, unit, effect->knob[knob], effect->knob[knob].def);
  }
  // The send-all runs twice: the first pass stages the words from the load's zeroed
  // mixer gains, and the second hands the ramp a record that already holds its
  // target, which is the state the ramp settles on exactly.
  for (int pass = 0; pass < 2; ++pass) {
    firmware->session->apply_all(unit);
    firmware->session->settle_ramps(unit);
  }
  firmware->session->resume(unit);

  firmware->replay.reset(new esp_replay);
  std::vector<esp_host_write> const writes = firmware->session->host_writes(unit);
  firmware->replay->load(writes);
  firmware->applied = writes.size();
  if (!firmware->replay->executable()) {
    std::fprintf(stderr, "dp4: %s: the replayed image has no END the core can stop on\n",
                 effect->name);
    return nullptr;
  }
  return firmware.release();
}

extern "C" int dp4_firmware_generic_set_knob(dp4_firmware *firmware, unsigned knob, int value) {
  if ((firmware == nullptr) || (knob >= firmware->effect->knobs)) {
    return -1;
  }
  if (firmware->multi != nullptr) {
    return dp4_multi_unit_set_knob(firmware->multi, knob, value);
  }
  dp4_knob const &record = firmware->effect->knob[knob];
  int const clamped = dp4_knob_clamp(&record, value);
  firmware->values[knob] = clamped;
  store_knob(*firmware->session, firmware->unit, record, clamped);

  int const unit = firmware->unit;
  std::vector<int> offsets;
  bool known = false;
  for (int index = 0; index < firmware->session->parameter_count(unit); ++index) {
    int const offset = firmware->session->parameter_value_offset(unit, index);
    known = known || offset == int(record.offset);
    if (offset != 0) { // the algorithm selector's record would reload the unit
      offsets.push_back(offset);
    }
  }
  if (!known) {
    std::fprintf(stderr, "dp4: %s: the unit has no parameter record for value offset %u\n",
                 firmware->effect->name, record.offset);
    return -1;
  }
  // Send every knob's record, not just the changed one: two records can write the
  // same GPR (large_room_rev's msLevel pair both write $8e) and only the whole set
  // decides which write wins. Twice, so the mixer ramps settle on the staged words.
  for (int pass = 0; pass < 2; ++pass) {
    for (int const offset : offsets) {
      firmware->session->send_param(unit, offset);
    }
    firmware->session->settle_ramps(unit);
  }
  // The two mixer records stage GPR $7c/$7d, the gains the kernel's dry and wet
  // paths carry, and the OS's declick ramp quantises them to $c0 steps while it
  // slews. Sending them once more, after every other record has had its declick,
  // leaves the words the records themselves computed.
  for (int const offset : offsets) {
    if (offset == MIXER_VOLUME || offset == MIXER_MIX) {
      firmware->session->send_param(unit, offset);
    }
  }
  firmware->session->settle_ramps(unit);

  std::vector<esp_host_write> const live = firmware->session->host_writes(unit);
  if (live.size() < firmware->applied) {
    return -1;
  }
  firmware->replay->apply(std::span<const esp_host_write>(live.data() + firmware->applied,
                                                          live.size() - firmware->applied));
  firmware->applied = live.size();
  return 0;
}

extern "C" int dp4_firmware_generic_words(dp4_firmware *firmware, int32_t *words) {
  if ((firmware == nullptr) || (words == nullptr)) {
    return -1;
  }
  if (firmware->multi != nullptr) {
    return dp4_multi_unit_words(firmware->multi, words);
  }
  dp4_effect const &effect = *firmware->effect;
  for (unsigned index = 0; index < effect.word_count; ++index) {
    dp4_word_ref const &ref = effect.word_ref[index];
    if (ref.unit != 0u) {
      return -1; // open() hands a multi-unit effect to the chain, so nothing reaches this
    }
    words[index] = signed_word(firmware->replay->gpr(int(ref.gpr)));
  }
  return 0;
}

extern "C" int dp4_firmware_generic_frame(dp4_firmware *firmware, int32_t left, int32_t right,
                                          int32_t *out_left, int32_t *out_right) {
  if ((firmware == nullptr) || (out_left == nullptr) || (out_right == nullptr)) {
    return -1;
  }
  if (firmware->multi != nullptr) {
    return dp4_multi_unit_frame(firmware->multi, left, right, out_left, out_right);
  }
  auto const clamp = [](int32_t sample) {
    return s16(sample > 0x7fff ? 0x7fff : sample < -0x8000 ? -0x8000 : sample);
  };
  firmware->replay->frame(clamp(left), clamp(right));
  *out_left = firmware->replay->left();
  *out_right = firmware->replay->right();
  return 0;
}

extern "C" void dp4_firmware_generic_close(dp4_firmware *firmware) {
  if (firmware == nullptr)
    return;
  dp4_multi_unit_close(firmware->multi);
  delete firmware;
}
