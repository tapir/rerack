// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The recorder's device adapter for effects that occupy more than one ESP unit. The
// OS on the harness board computes the host writes of every unit its class occupies;
// each unit's writes are replayed into its own fresh core and esp_chain runs the
// serial links between them.

#include "dp4_firmware_multi.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <vector>

#include "esp_chain.h"
#include "esp_replay.h"
#include "os_session.h"

using namespace dp4;

namespace {

constexpr char const *k_default_firmware = "../firmware";

char const *firmware_dir() {
  char const *const dir = std::getenv("DP4_FIRMWARE_DIR");
  return (dir != nullptr) ? dir : k_default_firmware;
}

// The OS image and the booted board, as dp4_firmware.cpp keeps them for the
// single-unit path: a session starts from a restored snapshot, not from a boot.
struct shared_harness {
  rom_images roms;
  board::snapshot booted;
  bool booted_once = false;

  // The first caller's directory is the one booted; every later one restores the
  // snapshot, so a second name has nothing to add.
  bool prepare(char const *dir) {
    if (booted_once) {
      return true;
    }
    roms = load_rom_images(dir);
    if ((roms.os.size() != 0x8000) || (roms.ucode.size() != 0x20000)) {
      std::fprintf(stderr, "dp4: no DP/4 image under %s (set DP4_FIRMWARE_DIR)\n", dir);
      return false;
    }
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

// A knob's value in a unit's 34-byte value array; a two-byte value is big-endian.
void store_value(os_session &session, int unit, unsigned offset, unsigned bytes, int value) {
  unsigned const word = unsigned(value);
  if (bytes == 2u) {
    u8 const data[2] = {u8((word >> 8) & 0xffu), u8(word & 0xffu)};
    session.set_value(unit, int(offset), std::span<const u8>(data, 2));
  } else {
    u8 const data = u8(word & 0xffu);
    session.set_value(unit, int(offset), std::span<const u8>(&data, 1));
  }
}

// The 24-bit GPR value the OS wrote, sign-extended.
int32_t signed_word(s32 value) {
  int32_t const word = value & 0x00ffffff;
  return (word & 0x00800000) != 0 ? word - 0x01000000 : word;
}

// The value array's algorithm byte is the one record a send-all must leave alone:
// sending it would reload the unit.
constexpr int VM_SELECTOR_OFFSET = 0;

// Every parameter record's value offset in one unit's list, the algorithm selector
// excluded.
std::vector<int> record_offsets(os_session &session, int unit) {
  std::vector<int> offsets;
  for (int index = 0; index < session.parameter_count(unit); ++index) {
    int const offset = session.parameter_value_offset(unit, index);
    if (offset != VM_SELECTOR_OFFSET)
      offsets.push_back(offset);
  }
  return offsets;
}

// What a recall leaves for the chain: the session that computed the writes, the units
// the class occupies in unit order, and each unit's own host-write log.
struct chain_recall {
  std::unique_ptr<os_session> session;
  std::vector<int> units;
  std::vector<std::vector<esp_host_write>> logs;
  std::vector<std::array<u8, VM_VALUE_BYTES>> preset_values;
};

// The recorder's open() sequence, shared by the adapter and rest_dump: recall the preset,
// stage every value through the OS's own send-all, and hand each unit's writes to a fresh
// core. A send-all runs twice because the first stages its words from the load's zeroed
// mixer gains; the second hands the declick ramp a record that already holds its target,
// which is where the ramp settles.
bool recall_chain(char const *name, char const *dir, unsigned preset, unsigned preset_class,
                  unsigned units, std::span<dp4_knob_value const> values, chain_recall *out) {
  shared_harness &harness = shared();
  if (!harness.prepare(dir)) {
    return false;
  }
  out->session.reset(new os_session(harness.roms.os, harness.roms.ucode));
  out->session->restore(harness.booted);

  if (!out->session->recall(u8(preset), u8(preset_class), 0, -1)) {
    std::fprintf(stderr, "dp4: %s: the OS did not finish loading preset %u class %u\n", name,
                 preset, preset_class);
    return false;
  }
  u8 const mask = out->session->unit_mask();
  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    if ((mask >> unit) & 1u)
      out->units.push_back(unit);
  }
  if (out->units.size() != size_t(units)) {
    std::fprintf(stderr, "dp4: %s: preset %u class %u occupies %zu units, not %u\n", name, preset,
                 preset_class, out->units.size(), units);
    return false;
  }
  for (int unit : out->units)
    out->preset_values.push_back(out->session->values(unit));

  for (dp4_knob_value const &value : values) {
    if (value.unit >= out->units.size()) {
      std::fprintf(stderr, "dp4: %s: a value belongs to unit %u of %zu\n", name, value.unit,
                   out->units.size());
      return false;
    }
    store_value(*out->session, out->units[value.unit], value.offset, value.bytes, value.value);
  }
  // The units keep running: the OS's unit task takes a unit held across a declick for one
  // that needs loading, flags its record, and the mixer op then suppresses the very writes
  // the send stages. One settle per pass, not per unit, for the same reason.
  for (int pass = 0; pass < 2; ++pass) {
    for (int unit : out->units)
      out->session->apply_all(unit);
    out->session->settle_ramps(out->units.front());
  }

  for (int unit : out->units)
    out->logs.push_back(out->session->host_writes(unit));
  return true;
}

} // namespace

struct dp4_multi_unit {
  dp4_effect const *effect = nullptr;
  std::unique_ptr<os_session> session;
  std::unique_ptr<esp_chain> chain;
  std::vector<int> units;      // the ESP units the class occupies, in unit order
  std::vector<int32_t> knob;   // one value per knob of the description
  std::vector<size_t> applied; // host writes already applied to each core
};

extern "C" dp4_multi_unit *dp4_multi_unit_open(const dp4_effect *effect) {
  if (effect == nullptr) {
    std::fprintf(stderr, "dp4: the firmware adapter was given no effect\n");
    return nullptr;
  }
  char const *const broken = dp4_effect_check(effect);
  if (broken != nullptr) {
    std::fprintf(stderr, "dp4: %s describes itself badly: %s\n", effect->name, broken);
    return nullptr;
  }
  if (effect->units < 2u) {
    std::fprintf(stderr, "dp4: %s occupies one unit; the single-unit adapter drives it\n",
                 effect->name);
    return nullptr;
  }

  std::unique_ptr<dp4_multi_unit> instance(new dp4_multi_unit);
  instance->effect = effect;
  instance->knob.resize(effect->knobs);
  std::vector<dp4_knob_value> values;
  values.reserve(effect->knobs);
  for (unsigned knob = 0; knob < effect->knobs; ++knob) {
    dp4_knob const &record = effect->knob[knob];
    instance->knob[knob] = record.def;
    // One 34-byte value array per unit: a knob's default goes into the array of the
    // unit it names.
    unsigned const which = dp4_knob_unit(effect, knob);
    if (which >= effect->units) {
      std::fprintf(stderr, "dp4: %s: knob %u belongs to unit %u of %u\n", effect->name, knob, which,
                   effect->units);
      return nullptr;
    }
    values.push_back(dp4_knob_value{which, record.offset, record.bytes, record.def});
  }

  chain_recall recall;
  if (!recall_chain(effect->name, firmware_dir(), effect->preset, effect->preset_class,
                    effect->units, std::span<dp4_knob_value const>(values), &recall)) {
    return nullptr;
  }
  instance->session = std::move(recall.session);
  instance->units = std::move(recall.units);

  // A multi-unit algorithm is loaded as consecutive algorithm numbers, one per unit:
  // 43/44 for 3.3 sec DDL 2U, 36/37 for Pitch Shift 2U, 32..35 for the Vocoder.
  for (size_t index = 0; index < instance->units.size(); ++index) {
    unsigned const algorithm = unsigned(instance->session->algorithm(instance->units[index]));
    if (algorithm != (effect->algorithm + index)) {
      std::fprintf(stderr, "dp4: %s: preset %u class %u loads algorithm %u onto unit %c, not %u\n",
                   effect->name, effect->preset, effect->preset_class, algorithm,
                   'A' + instance->units[index], effect->algorithm + unsigned(index));
      return nullptr;
    }
  }

  instance->chain.reset(new esp_chain(esp_chain::effect_rule(instance->units)));
  instance->chain->load(recall.logs);
  instance->applied.reserve(recall.logs.size());
  for (std::vector<esp_host_write> const &log : recall.logs)
    instance->applied.push_back(log.size());

  if (!instance->chain->executable()) {
    std::fprintf(stderr, "dp4: %s: a replayed image has no END the core can stop on\n",
                 effect->name);
    return nullptr;
  }
  return instance.release();
}

extern "C" int dp4_multi_unit_set_knob(dp4_multi_unit *instance, unsigned knob, int value) {
  if ((instance == nullptr) || (knob >= instance->effect->knobs)) {
    return -1;
  }
  dp4_knob const &record = instance->effect->knob[knob];
  int const clamped = dp4_knob_clamp(&record, value);
  instance->knob[knob] = clamped;

  // The knob's value goes into the array of the unit it names. Which unit's GPRs the
  // words land in is the program's business, not the adapter's: a program's op byte
  // bits 7..6 route its write to unit + 1..3, so one record can write several units'
  // windows.
  unsigned const which = dp4_knob_unit(instance->effect, knob);
  if (which >= instance->units.size()) {
    return -1;
  }
  int const owner = instance->units[which];
  store_value(*instance->session, owner, record.offset, record.bytes, clamped);
  if (instance->session->parameter_for_offset(owner, int(record.offset)) == 0) {
    std::fprintf(stderr, "dp4: %s: unit %c has no parameter record for value offset %u\n",
                 instance->effect->name, 'A' + owner, record.offset);
    return -1;
  }

  // Every unit's every record, as the single-unit adapter sends them: two records can
  // write one GPR, so the whole set decides which write wins, and the words have to be a
  // function of the knob vector alone. Twice, so the mixer ramps settle on the staged
  // words, and the mixer records once more afterwards so their declick leaves the words
  // the records themselves computed. One settle per pass, not per unit: the OS's unit task
  // takes a unit whose declick runs too long for one that needs loading, and a record
  // flagged that way suppresses the very mixer writes the send stages.
  std::vector<std::vector<int>> offsets;
  for (int unit : instance->units)
    offsets.push_back(record_offsets(*instance->session, unit));
  for (int pass = 0; pass < 2; ++pass) {
    for (size_t index = 0; index < instance->units.size(); ++index) {
      for (int const offset : offsets[index])
        instance->session->send_param(instance->units[index], offset);
    }
    instance->session->settle_ramps(instance->units.front());
  }
  for (size_t index = 0; index < instance->units.size(); ++index) {
    for (int const offset : offsets[index]) {
      if ((offset == VM_VOLUME) || (offset == VM_MIX))
        instance->session->send_param(instance->units[index], offset);
    }
  }
  instance->session->settle_ramps(instance->units.front());

  for (size_t index = 0; index < instance->units.size(); ++index) {
    std::vector<esp_host_write> const live = instance->session->host_writes(instance->units[index]);
    if (live.size() < instance->applied[index]) {
      return -1;
    }
    instance->chain->apply(index,
                           std::span<const esp_host_write>(live.data() + instance->applied[index],
                                                           live.size() - instance->applied[index]));
    instance->applied[index] = live.size();
  }
  return 0;
}

extern "C" int dp4_multi_unit_words(dp4_multi_unit *instance, int32_t *words) {
  if ((instance == nullptr) || (words == nullptr)) {
    return -1;
  }
  dp4_effect const &effect = *instance->effect;
  for (unsigned index = 0; index < effect.word_count; ++index) {
    dp4_word_ref const &ref = effect.word_ref[index];
    if (ref.unit >= instance->units.size()) {
      return -1;
    }
    words[index] = signed_word(instance->chain->core(ref.unit).gpr(int(ref.gpr)));
  }
  return 0;
}

extern "C" int dp4_multi_unit_frame(dp4_multi_unit *instance, int32_t left, int32_t right,
                                    int32_t *out_left, int32_t *out_right) {
  if ((instance == nullptr) || (out_left == nullptr) || (out_right == nullptr)) {
    return -1;
  }
  auto const clamp = [](int32_t sample) {
    return s16(sample > 0x7fff ? 0x7fff : sample < -0x8000 ? -0x8000 : sample);
  };
  instance->chain->frame(clamp(left), clamp(right));
  *out_left = instance->chain->left();
  *out_right = instance->chain->right();
  return 0;
}

extern "C" void dp4_multi_unit_close(dp4_multi_unit *instance) { delete instance; }

extern "C" int dp4_multi_unit_rest(unsigned preset, unsigned preset_class, unsigned units,
                                   const char *firmware, const dp4_knob_value *values,
                                   unsigned value_count, dp4_multi_rest *out, unsigned capacity) {
  if ((out == nullptr) || (units == 0u) || (units > capacity) ||
      ((values == nullptr) && (value_count != 0u))) {
    return -1;
  }
  char const *const dir = (firmware != nullptr) ? firmware : firmware_dir();
  chain_recall recall;
  if (!recall_chain("rest_dump", dir, preset, preset_class, units,
                    std::span<dp4_knob_value const>(values, value_count), &recall)) {
    return -1;
  }

  esp_chain chain(esp_chain::effect_rule(recall.units));
  chain.load(recall.logs);
  if (!chain.executable()) {
    std::fprintf(stderr, "rest_dump: a replayed image has no END the core can stop on\n");
    return -1;
  }
  for (size_t index = 0; index < recall.units.size(); ++index) {
    dp4_multi_rest &rest = out[index];
    int const unit = recall.units[index];
    rest.unit = unit;
    rest.algorithm = recall.session->algorithm(unit);
    rest.memsiz = memsiz_from_log(recall.logs[index]);
    std::memcpy(rest.values, recall.preset_values[index].data(), VM_VALUE_BYTES);
    for (int at = 0; at < 0x3c; ++at)
      rest.record[at] = recall.session->bus().peek(vm_unit_record(unit) + offs_t(at));
    rest.state = chain.core(index).state();
  }
  return int(recall.units.size());
}
