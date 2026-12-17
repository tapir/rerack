// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// What the OS itself holds after a factory-preset recall, for the preset export
// to compare its own decode against: every unit record, the config record, the
// config value array, each unit's staged mixer words and the board's own select and
// HALT pins. One JSON object per preset on stdout.
//
//   factory_preset_dump <class> [variant] [firmware-dir]
//
// The records are the OS's own RAM, read back with no help from the library.

#include <cstdio>
#include <cstdlib>
#include <string>

#include "hd6303_board.h"
#include "os_session.h"

namespace {

using namespace dp4;

constexpr offs_t CONFIG_RECORD = 0x51fd;
constexpr offs_t CONFIG_VALUES = 0x48db;
constexpr int CONFIG_BYTES = 167;
constexpr offs_t UNIT_MIX_WORDS = 0x12;
constexpr offs_t UNIT_LEVEL_WORDS = 0x1a;

void print_bytes(const board &bus, offs_t base, int count) {
  for (int index = 0; index < count; ++index)
    std::printf("%02x", unsigned(bus.peek(base + offs_t(index))));
}

void print_record(const board &bus, offs_t record, int index) {
  std::printf("\"unit%d\":{\"index\":%u,\"flags\":%u,\"preset\":%u,\"class\":%u,"
              "\"algorithm\":%u,\"param_list\":%u,\"param_count\":%u,\"window\":%u,"
              "\"tail\":%u,\"mask\":%u,\"values\":\"",
              index, unsigned(bus.peek(record + 0x21)), unsigned(bus.peek(record)),
              unsigned(bus.peek(record + 2)), unsigned(bus.peek(record + 3)),
              unsigned(bus.peek(record + 6)),
              unsigned(bus.peek(record + 9)) << 8 | unsigned(bus.peek(record + 10)),
              unsigned(bus.peek(record + 0x0b)),
              unsigned(bus.peek(record + 0x24)) << 8 | unsigned(bus.peek(record + 0x25)),
              unsigned(bus.peek(record + 0x22)), unsigned(bus.peek(record + 0x23)));
  offs_t const values = offs_t(bus.peek(record + 0x1e)) << 8 | bus.peek(record + 0x1f);
  print_bytes(bus, values, VM_VALUE_BYTES);
  std::printf("\",\"unit_level\":%u,\"mix\":\"", unsigned(bus.peek(record + 0x32)));
  print_bytes(bus, record + UNIT_MIX_WORDS, 8);
  std::printf("\",\"level\":\"");
  print_bytes(bus, record + UNIT_LEVEL_WORDS, 4);
  std::printf("\"}");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <class> [variant] [firmware-dir]\n", argv[0]);
    return 1;
  }
  u8 const klass = u8(std::strtol(argv[1], nullptr, 0));
  u8 const variant = (argc > 2) ? u8(std::strtol(argv[2], nullptr, 0)) : 0;
  std::string const firmware = (argc > 3) ? argv[3] : "../firmware";

  rom_images const images = load_rom_images(firmware);
  if (images.os.size() != 0x8000 || images.ucode.size() != 0x20000) {
    std::fprintf(stderr, "%s holds no verified firmware\n", firmware.c_str());
    return 1;
  }

  os_session session(images.os, images.ucode);
  if (!session.boot())
    return 1;
  board::snapshot const after_boot = session.save();

  for (int preset = 50; preset < 100; ++preset) {
    session.restore(after_boot);
    if (!session.recall(u8(preset), klass, variant))
      continue;
    board const &bus = session.bus();

    // The board's own select after the recall: port 1 bits 2/3 are ESPSEL1/2 and the
    // latch's high nibble is HALT1..4 (schematic sheet 2, U32/U57).
    std::printf("{\"class\":%u,\"variant\":%u,\"preset\":%d,\"mask\":%u,\"port1\":%u,"
                "\"latch\":%u,",
                klass, variant, preset, unsigned(session.unit_mask()),
                unsigned(session.bus().cpu().port1()), unsigned(session.bus().latch()));
    for (int unit = 0; unit < ESP_COUNT; ++unit) {
      if (unit != 0)
        std::printf(",");
      print_record(bus, offs_t(VM_UNIT_RECORD) + offs_t(unit) * VM_UNIT_STRIDE, unit);
    }
    std::printf(",\"config\":{\"flags\":%u,\"algorithm\":%u,\"param_list\":%u,"
                "\"param_count\":%u,\"tail\":%u,\"values\":\"",
                unsigned(bus.peek(CONFIG_RECORD)), unsigned(bus.peek(CONFIG_RECORD + 6)),
                unsigned(bus.peek(CONFIG_RECORD + 9)) << 8 | unsigned(bus.peek(CONFIG_RECORD + 10)),
                unsigned(bus.peek(CONFIG_RECORD + 0x0b)), unsigned(bus.peek(CONFIG_RECORD + 0x22)));
    print_bytes(bus, CONFIG_VALUES, CONFIG_BYTES);
    std::printf("\"}}\n");
  }
  return 0;
}
