// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The rest state of one algorithm as the OS leaves it, for a native effect's
// state_init: recall the factory preset the effect description names, force the
// knob defaults through the OS's own parameter path, settle, then read the ESP
// core the recorder replays into. JSON on stdout; reverse_engineering/gen_effect.py
// turns it into C constants.
//
//   rest_dump <preset> <class> [--firmware DIR] [--knobs OFFSET:BYTES:VALUE,...]
//                              [--unit N] [--algorithm N]
//
// The unit's 34-byte value array is written byte by byte the way the OS holds it,
// so a two-byte knob is stored big-endian and Volume/Mix stay at 32/33.
//
// A class that occupies more than one unit (2U..4U) dumps every unit the class
// occupies through the recorder's own adapter (dp4_firmware_multi.cpp), so the state
// is the one the multi-unit recorder hands the kernel: one entry per unit under
// "units", each with the image the loader installed and the knob defaults applied.
// Every --knobs entry goes into the value array of every occupied unit, which is how
// a per-band knob (the Vocoder's) is set on all four at once.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "dp4_firmware_multi.h"
#include "esp_replay.h"
#include "os_session.h"

namespace {

using namespace dp4;

constexpr int SPECIAL_FIRST = 0xea;
constexpr int UNIT_RECORD_BYTES = 0x3c;

struct knob {
  int offset;
  int bytes;
  int value;
};

// One unit's rest state as it is printed.
struct unit_dump {
  int algorithm = 0;
  int unit = 0;
  int32_t memsiz = 0;
  esp_state state;
  std::array<u8, UNIT_RECORD_BYTES> record{};
  std::array<u8, VM_VALUE_BYTES> values{};
};

void usage() {
  std::fprintf(stderr, "usage: rest_dump <preset> <class> [--firmware DIR] "
                       "[--knobs OFFSET:BYTES:VALUE,...]\n"
                       "                 [--unit N] [--algorithm N]\n");
}

// "1:1:15,2:1:29" -> the knob list.
bool parse_knobs(char const *text, std::vector<knob> *knobs) {
  while ((text != nullptr) && (*text != '\0')) {
    char *end = nullptr;
    int const offset = int(std::strtol(text, &end, 0));
    if ((end == text) || (*end != ':'))
      return false;
    int const bytes = int(std::strtol(end + 1, &end, 0));
    if ((*end != ':') || ((bytes != 1) && (bytes != 2)))
      return false;
    int const value = int(std::strtol(end + 1, &end, 0));
    knobs->push_back(knob{offset, bytes, value});
    if (*end == '\0')
      return true;
    if (*end != ',')
      return false;
    text = end + 1;
  }
  return true;
}

void print_runs(std::string const &pad, std::vector<s16> const &dram, bool last) {
  std::printf("%s\"delay\": [", pad.c_str());
  bool first = true;
  for (size_t at = 0; at < dram.size();) {
    if (dram[at] == 0) {
      ++at;
      continue;
    }
    size_t end = at;
    while ((end < dram.size()) && (dram[end] != 0))
      ++end;
    std::printf("%s\n%s    [%zu, [", first ? "" : ",", pad.c_str(), at);
    for (size_t index = at; index < end; ++index)
      std::printf("%s%d", (index == at) ? "" : ", ", dram[index]);
    std::printf("]]");
    first = false;
    at = end;
  }
  std::printf("%s]%s\n", first ? "" : ("\n" + pad).c_str(), last ? "" : ",");
}

// Everything the state_init needs from one unit, from the core the recorder replays
// into. `pad` is the JSON indentation of the enclosing object.
void print_unit(std::string const &pad, unit_dump const &dump, bool last) {
  esp_state const &state = dump.state;
  std::printf("%s\"algorithm\": %d,\n", pad.c_str(), dump.algorithm);
  std::printf("%s\"unit\": %d,\n", pad.c_str(), dump.unit);
  std::printf("%s\"memsiz\": %d,\n", pad.c_str(), int(dump.memsiz));
  std::printf("%s\"special\": {\n", pad.c_str());
  std::printf("%s  \"dlength\": %d,\n", pad.c_str(), int(state.special[245 - SPECIAL_FIRST]));
  std::printf("%s  \"abase\": %d,\n", pad.c_str(), int(state.special[246 - SPECIAL_FIRST]));
  std::printf("%s  \"bbase\": %d,\n", pad.c_str(), int(state.special[247 - SPECIAL_FIRST]));
  std::printf("%s  \"dbase\": %d,\n", pad.c_str(), int(state.special[248 - SPECIAL_FIRST]));
  std::printf("%s  \"sigreg\": %d,\n", pad.c_str(), int(state.special[249 - SPECIAL_FIRST]));
  std::printf("%s  \"ccr\": %d,\n", pad.c_str(), int(state.special[250 - SPECIAL_FIRST]));
  std::printf("%s  \"cmr\": %d\n", pad.c_str(), int(state.special[251 - SPECIAL_FIRST]));
  std::printf("%s},\n", pad.c_str());

  // The serial channels, the multiplier accumulator's two host-readable halves and
  // DIL, which is what a read of the MEMSIZ slot returns.
  std::printf("%s\"ser\": [%d, %d, %d, %d, %d, %d, %d, %d],\n", pad.c_str(),
              int(state.special[235 - SPECIAL_FIRST]), int(state.special[234 - SPECIAL_FIRST]),
              int(state.special[237 - SPECIAL_FIRST]), int(state.special[236 - SPECIAL_FIRST]),
              int(state.special[239 - SPECIAL_FIRST]), int(state.special[238 - SPECIAL_FIRST]),
              int(state.special[241 - SPECIAL_FIRST]), int(state.special[240 - SPECIAL_FIRST]));
  std::printf("%s\"mac\": [%d, %d],\n", pad.c_str(), int(state.special[242 - SPECIAL_FIRST]),
              int(state.special[243 - SPECIAL_FIRST]));
  std::printf("%s\"dil\": %d,\n", pad.c_str(), int(state.special[244 - SPECIAL_FIRST]) >> 8);

  // The unit record's own bytes: the mix ops read its flags and its +$32 taper
  // shift, so the setup math depends on them.
  std::printf("%s\"values\": [", pad.c_str());
  for (int at = 0; at < VM_VALUE_BYTES; ++at)
    std::printf("%s%d", (at == 0) ? "" : ", ", int(dump.values[size_t(at)]));
  std::printf("],\n");

  std::printf("%s\"record\": [", pad.c_str());
  for (int at = 0; at < UNIT_RECORD_BYTES; ++at) {
    std::printf("%s%d", (at == 0) ? "" : ", ", int(dump.record[size_t(at)]));
  }
  std::printf("],\n");

  std::printf("%s\"gpr\": [", pad.c_str());
  for (size_t reg = 0; reg < state.gpr.size(); ++reg)
    std::printf("%s\n%s  %d", (reg == 0) ? "" : ",", pad.c_str(), int(state.gpr[reg]));
  std::printf("\n%s],\n", pad.c_str());

  // The loaded program is the canonical image's own slots plus the OS's serial-I/O
  // tail window, so dump it up to the first END: one pass, the way the core runs it.
  int slots = 0;
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot) {
    if (((state.instruction[size_t(slot)] >> 12) & 0xf) == 0xf) {
      slots = slot + 1;
      break;
    }
  }
  std::printf("%s\"instructions\": [", pad.c_str());
  for (int slot = 0; slot < slots; ++slot) {
    auto const bytes = instruction_bytes(state.instruction[size_t(slot)]);
    std::printf("%s\n%s  \"", (slot == 0) ? "" : ",", pad.c_str());
    for (u8 byte : bytes)
      std::printf("%02x", byte);
    std::printf("\"");
  }
  std::printf("\n%s],\n", pad.c_str());

  print_runs(pad, state.dram, last);
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 3) {
    usage();
    return 1;
  }
  u8 const preset = u8(std::strtol(argv[1], nullptr, 0));
  u8 const klass = u8(std::strtol(argv[2], nullptr, 0));
  std::string firmware = "../firmware";
  std::vector<knob> knobs;
  int want_unit = -1;
  int want_algorithm = -1;

  for (int arg = 3; arg < argc; ++arg) {
    std::string const option = argv[arg];
    if ((option == "--firmware") && (arg + 1 < argc)) {
      firmware = argv[++arg];
    } else if ((option == "--knobs") && (arg + 1 < argc)) {
      if (!parse_knobs(argv[++arg], &knobs)) {
        std::fprintf(stderr, "rest_dump: --knobs %s is not OFFSET:BYTES:VALUE,...\n", argv[arg]);
        return 1;
      }
    } else if ((option == "--unit") && (arg + 1 < argc)) {
      want_unit = int(std::strtol(argv[++arg], nullptr, 0));
    } else if ((option == "--algorithm") && (arg + 1 < argc)) {
      want_algorithm = int(std::strtol(argv[++arg], nullptr, 0));
    } else {
      usage();
      return 1;
    }
  }

  // The preset class is the unit count: class 0 is the 1U records, class 1 the 2U
  // ones and so on (EFFECTS.md, "Preset ROM map"). The selector path has no preset
  // record at all: its second argument is the algorithm, and it loads one unit.
  unsigned const units = (unsigned(preset) == DP4_EFFECT_SELECT) ? 1u : unsigned(klass) + 1u;
  if (units > 1u) {
    std::vector<dp4_knob_value> values;
    for (unsigned unit = 0; unit < units; ++unit) {
      for (knob const &entry : knobs)
        values.push_back(
            dp4_knob_value{unit, unsigned(entry.offset), unsigned(entry.bytes), entry.value});
    }
    std::array<dp4_multi_rest, ESP_COUNT> rest{};
    int const count = dp4_multi_unit_rest(preset, klass, units, firmware.c_str(), values.data(),
                                          unsigned(values.size()), rest.data(), ESP_COUNT);
    if (count != int(units)) {
      std::fprintf(stderr, "rest_dump: the dump reported %d units, not %u\n", count, units);
      return 1;
    }
    if (want_unit >= 0) {
      // A one-unit effect that shares its preset with another (Ducker & EQ): report the
      // unit its algorithm runs on in the shape a one-unit dump has.
      for (int index = 0; index < count; ++index) {
        if (rest[size_t(index)].unit != want_unit)
          continue;
        unit_dump dump;
        dump.algorithm = rest[size_t(index)].algorithm;
        dump.unit = rest[size_t(index)].unit;
        dump.memsiz = rest[size_t(index)].memsiz;
        std::memcpy(dump.values.data(), rest[size_t(index)].values, VM_VALUE_BYTES);
        dump.state = rest[size_t(index)].state;
        std::memcpy(dump.record.data(), rest[size_t(index)].record, UNIT_RECORD_BYTES);
        std::printf("{\n");
        std::printf("  \"preset\": %u,\n", unsigned(preset));
        std::printf("  \"class\": %u,\n", unsigned(klass));
        if ((want_algorithm >= 0) && (dump.algorithm != want_algorithm)) {
          std::fprintf(
              stderr, "rest_dump: preset %u class %u loads algorithm %d on unit %d, not %d\n",
              unsigned(preset), unsigned(klass), dump.algorithm, want_unit, want_algorithm);
          return 1;
        }
        print_unit("  ", dump, true);
        std::printf("}\n");
        return 0;
      }
      std::fprintf(stderr, "rest_dump: preset %u class %u does not load unit %d\n",
                   unsigned(preset), unsigned(klass), want_unit);
      return 1;
    }
    std::printf("{\n");
    std::printf("  \"preset\": %u,\n", unsigned(preset));
    std::printf("  \"class\": %u,\n", unsigned(klass));
    std::printf("  \"units\": [");
    for (int index = 0; index < count; ++index) {
      unit_dump dump;
      dump.algorithm = rest[size_t(index)].algorithm;
      dump.unit = rest[size_t(index)].unit;
      dump.memsiz = rest[size_t(index)].memsiz;
      std::memcpy(dump.values.data(), rest[size_t(index)].values, VM_VALUE_BYTES);
      dump.state = rest[size_t(index)].state;
      std::memcpy(dump.record.data(), rest[size_t(index)].record, UNIT_RECORD_BYTES);
      std::printf("%s\n    {\n", (index == 0) ? "" : ",");
      print_unit("      ", dump, true);
      std::printf("    }");
    }
    std::printf("\n  ]\n}\n");
    return 0;
  }

  rom_images const roms = load_rom_images(firmware);
  os_session session(roms.os, roms.ucode);
  if (!session.boot()) {
    std::fprintf(stderr, "rest_dump: the OS never reached its idle loop\n");
    return 1;
  }
  if (!session.recall(preset, klass, 0, -1)) {
    std::fprintf(stderr, "rest_dump: the OS did not finish loading preset %u class %u\n", preset,
                 klass);
    return 1;
  }
  int const released = session.release().unit;
  if (released < 0) {
    std::fprintf(stderr, "rest_dump: the load's HALT release was not seen\n");
    return 1;
  }
  int const unit = (want_unit >= 0) ? want_unit : released;
  if (unit != released) {
    std::fprintf(stderr, "rest_dump: preset %u class %u loads unit %d, not %d\n", preset, klass,
                 released, unit);
    return 1;
  }
  int const algorithm = session.algorithm(unit);
  if ((want_algorithm >= 0) && (algorithm != want_algorithm)) {
    std::fprintf(stderr, "rest_dump: preset %u class %u loads algorithm %d, not %d\n", preset,
                 klass, algorithm, want_algorithm);
    return 1;
  }

  // Every knob at its default through the OS's own send-all path, with the unit
  // held, exactly as the recorder's adapter does before its first frame.
  session.hold(unit);
  for (knob const &entry : knobs) {
    u16 const word = u16(unsigned(entry.value) & (entry.bytes == 2 ? 0xffffu : 0xffu));
    if (entry.bytes == 2) {
      session.set_value(unit, entry.offset, word);
    } else {
      session.set_value(unit, entry.offset, u8(word & 0xffu));
    }
  }
  session.apply_all(unit);
  session.settle(unit);
  session.resume(unit);

  esp_replay replay;
  std::vector<esp_host_write> const writes = session.host_writes(unit);
  replay.load(writes);
  if (!replay.executable()) {
    std::fprintf(stderr, "rest_dump: the replayed image has no END the core can stop on\n");
    return 1;
  }

  unit_dump dump;
  dump.algorithm = algorithm;
  dump.unit = unit;
  dump.memsiz = memsiz_from_log(writes);
  dump.state = replay.state();
  for (int at = 0; at < UNIT_RECORD_BYTES; ++at)
    dump.record[size_t(at)] = session.bus().peek(vm_unit_record(unit) + offs_t(at));

  std::printf("{\n");
  std::printf("  \"preset\": %u,\n", unsigned(preset));
  std::printf("  \"class\": %u,\n", unsigned(klass));
  print_unit("  ", dump, false);
  std::printf("  \"writes\": %zu\n", writes.size());
  std::printf("}\n");
  return 0;
}
