// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// One OS session, from the command line: boot, recall a factory preset, replay
// the host writes into a fresh core and run audio through it.
//
//   dp4_session_probe <preset> <class> [variant] [frames]
//   dp4_session_probe <preset> <class> [variant] [frames] [firmware-dir]

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "esp_replay.h"
#include "esp_stream.h"
#include "os_session.h"

namespace {

using namespace dp4;

std::vector<u8> read_file(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return {};
  std::vector<u8> data;
  u8 buffer[4096];
  size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) != 0)
    data.insert(data.end(), buffer, buffer + got);
  std::fclose(file);
  return data;
}

// The workspace writes one canonical image per algorithm as
// firmware/esp/algNN_<name>.bin; find whichever name it used.
std::string canonical_path(const std::string &firmware, int algorithm) {
  char prefix[16];
  std::snprintf(prefix, sizeof(prefix), "alg%02d_", algorithm);
  std::string const directory = firmware + "/esp";
  std::error_code error;
  for (std::filesystem::directory_iterator it(directory, error), end; !error && (it != end);
       it.increment(error)) {
    std::string const name = it->path().filename().string();
    if ((name.rfind(prefix, 0) == 0) && (name.size() > 4) &&
        (name.compare(name.size() - 4, 4, ".bin") == 0) &&
        (name.find(".stream.") == std::string::npos))
      return it->path().string();
  }
  return {};
}

void report_writes(std::vector<esp_host_write> const &writes) {
  std::map<int, int> histogram;
  for (esp_host_write const &write : writes)
    histogram[write.offset]++;
  std::printf("   offsets:");
  for (auto const &[offset, count] : histogram)
    std::printf(" %02X x%d", offset, count);
  std::printf("\n");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s <preset> <class> [variant] [frames] [firmware-dir]\n", argv[0]);
    return 1;
  }

  u8 const preset = u8(std::strtol(argv[1], nullptr, 0));
  u8 const klass = u8(std::strtol(argv[2], nullptr, 0));
  u8 const variant = (argc > 3) ? u8(std::strtol(argv[3], nullptr, 0)) : 0;
  long const frames = (argc > 4) ? std::strtol(argv[4], nullptr, 0) : 256;
  std::string const firmware = (argc > 5) ? argv[5] : "../firmware";

  rom_images const roms = load_rom_images(firmware);
  os_session session(roms.os, roms.ucode);

  s64 boot_cycles = 0;
  if (!session.boot(&boot_cycles)) {
    std::fprintf(stderr, "the OS never reached its idle loop\n");
    return 1;
  }
  std::printf("boot: %lld E cycles (%.1f ms emulated)\n", (long long)boot_cycles,
              double(boot_cycles) * 1000.0 / double(E_CLOCK_HZ));
  for (int unit = 0; unit < ESP_COUNT; ++unit)
    std::printf("  unit %d: flags %02X algorithm %d window %03X values %04X passes %d\n", unit,
                session.unit_flags(unit), session.algorithm(unit), session.window(unit),
                session.values_pointer(unit), session.bus().esp(unit).ends());

  if (!session.recall(preset, klass, variant, -1)) {
    std::fprintf(stderr, "recall of preset %u class %u did not complete\n", preset, klass);
    return 1;
  }
  int const first = session.release().unit;
  std::printf("recall: preset %u class %u variant %u, unit mask %02X, unit %d, algorithm %d\n",
              preset, klass, variant, session.unit_mask(), first, session.algorithm(first));

  std::vector<esp_host_write> const &log = session.release().writes;
  std::vector<esp_host_write> const &own = session.load_writes(first);
  std::printf("  host writes: %zu from reset, %zu from this load, %zu with the HALT pin high\n",
              log.size(), own.size(),
              size_t(std::count_if(log.begin(), log.end(),
                                   [](esp_host_write const &w) { return w.halt; })));
  report_writes(own);

  int slots = 0;
  int gprs = 0;
  int special = 0;
  for (esp_host_write const &write : own) {
    if (((write.offset == 0xc0) || (write.offset == 0xe0)) && (write.data < ESP_INSTRUCTION_SLOTS))
      ++slots;
    if (((write.offset == 0xa0) || (write.offset == 0xe0)) && (write.data < ESP_GPR_SLOTS))
      ++gprs;
    if (((write.offset == 0xa0) || (write.offset == 0xe0)) && (write.data >= 0xea))
      ++special;
  }
  std::printf("  load stages: %d instruction-slot writes, %d GPR writes, %d host-register writes\n",
              slots, gprs, special);

  std::map<int, int> dadr;
  for (esp_host_write const &write : own)
    if ((write.offset == 0x0f) || (write.offset >= 0x14 && write.offset <= 0x1f))
      dadr[write.offset]++;
  if (!dadr.empty()) {
    std::printf("  control and DADR writes:");
    for (auto const &[offset, count] : dadr)
      std::printf(" %02X x%d", offset, count);
    std::printf("\n");
  }

  esp_replay replay;
  replay.load(log);
  std::printf("  core: executable %d, halted %d\n", replay.executable() ? 1 : 0, !replay.running());

  std::string const image = canonical_path(firmware, session.algorithm(first));
  if (!image.empty()) {
    std::vector<u8> const raw = read_file(image);
    std::vector<std::array<u8, 6>> const canonical = canonical_image(raw);
    int differ = 0;
    for (size_t slot = 0; slot < canonical.size(); ++slot) {
      std::array<u8, 6> const word = instruction_bytes(replay.unit().instruction(int(slot)));
      if (word != canonical[slot])
        ++differ;
    }
    std::printf("  canonical image %s: %zu words, %d differ\n", image.c_str(), canonical.size(),
                differ);
  } else {
    std::printf("  canonical image: none for algorithm %d\n", session.algorithm(first));
  }

  u64 hash = 0xcbf29ce484222325ull;
  long nonzero = 0;
  for (long frame = 0; frame < frames; ++frame) {
    u32 state = u32(frame) * 1'664'525u + 1'013'904'223u;
    state ^= state >> 15;
    state *= 2'246'822'519u;
    s16 const left = s16(state >> 16);
    state = state * 1'103'515'245u + 12'345u;
    s16 const right = s16(state >> 16);
    replay.frame(left, right);
    for (s16 const sample : {replay.left(), replay.right()}) {
      hash ^= u64(u16(sample));
      hash *= 0x100000001b3ull;
      nonzero += (sample != 0) ? 1 : 0;
    }
    if (frame < 8)
      std::printf("  frame %ld: in %6d/%6d out %6d/%6d\n", frame, left, right, replay.left(),
                  replay.right());
  }
  std::printf("  %ld frames: pass %d microinstructions, hash %016llx, %ld nonzero outputs\n",
              frames, replay.period(), (unsigned long long)hash, nonzero);
  std::printf("  GPRs: 7C %06x 82 %06x 83 %06x 80 %06x 81 %06x\n", replay.gpr(0x7c),
              replay.gpr(0x82), replay.gpr(0x83), replay.gpr(0x80), replay.gpr(0x81));
  return 0;
}
