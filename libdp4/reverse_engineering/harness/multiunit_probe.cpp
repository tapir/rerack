// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// What one recall loads onto the units a class occupies: every unit record, the
// value arrays, the parameter lists, the host control writes and the loaded
// instruction image of each unit. A diagnostic tool, not a check: the evidence it
// prints is the input to the multi-unit recorder's wiring.
//
//   multiunit_probe [--firmware DIR] [--out DIR] [--preset N --class C [--variant V]]
//
// Without --preset it runs the three multi-unit groups: preset 50 class 1 (3.3 sec
// DDL 2U), 51 class 1 (Pitch Shift 2U) and 61 class 3 (Vocoder).

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <string>
#include <utility>
#include <vector>

#include "os_session.h"

#include "es5510d.h"

namespace {

using namespace dp4;

char const *g_out = nullptr;

std::string image_path(int unit, int algorithm, char const *suffix) {
  char name[128];
  std::snprintf(name, sizeof(name), "%s/unit%c_alg%02d%s", g_out, 'A' + unit, algorithm, suffix);
  return name;
}

bool write_image(int unit, int algorithm, esp_unit &esp) {
  std::string const path = image_path(unit, algorithm, ".bin");
  FILE *file = std::fopen(path.c_str(), "wb");
  if (file == nullptr)
    return false;
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot) {
    for (u8 byte : instruction_bytes(esp.instruction(slot)))
      std::fputc(byte, file);
  }
  std::fclose(file);
  return true;
}

void write_listing(int unit, int algorithm, esp_unit &esp) {
  std::string const path = image_path(unit, algorithm, ".asm");
  std::ofstream file(path);
  if (!file)
    return;
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot) {
    file << std::hex << std::setw(3) << std::setfill('0') << slot * 6 << ": ";
    es5510_disassembler::describe(file, esp.instruction(slot), 0, false);
    file << '\n';
  }
}

// Host-window writes that configure a unit rather than load it: the halt enable,
// the host control sequences and the serial control. The DRAM test in the load
// writes $1F and $12 thousands of times, so the values are collected, not listed.
void print_control_writes(const std::vector<esp_host_write> &writes) {
  std::vector<std::pair<u8, u8>> seen;
  std::vector<size_t> counts;
  for (size_t index = 0; index < writes.size(); ++index) {
    u8 const offset = writes[index].offset;
    if ((offset == 0x1f) && (writes[index].data != 0x7e))
      continue; // the load's memory test walks this register
    if ((offset != 0x12) && (offset != 0x14) && (offset != 0x18) && (offset != 0x1a) &&
        (offset != 0x1c) && (offset != 0x1f))
      continue;
    std::pair<u8, u8> const value(offset, writes[index].data);
    size_t at = 0;
    while ((at < seen.size()) && (seen[at] != value))
      ++at;
    if (at == seen.size()) {
      seen.push_back(value);
      counts.push_back(1);
    } else {
      ++counts[at];
    }
  }
  for (size_t at = 0; at < seen.size(); ++at)
    std::printf("     control $%02X = $%02X x%zu\n", seen[at].first, seen[at].second, counts[at]);
}

void print_parameters(os_session &session, int unit) {
  int const count = session.parameter_count(unit);
  std::printf("     %d parameter records:", count);
  for (int index = 0; index < count; ++index) {
    std::printf(" [%d] $%04X off %d", index, session.parameter_record(unit, index),
                session.parameter_value_offset(unit, index));
  }
  std::printf("\n");
}

void print_unmapped(os_session &session) {
  std::vector<std::pair<u8, u8>> seen;
  std::vector<size_t> counts;
  for (bus_event const &event : session.bus().unmapped_accesses()) {
    if (event.read || (event.addr >= 0x1000))
      continue;
    std::pair<u8, u8> const value(u8(event.addr & 0xff), event.data);
    size_t at = 0;
    while ((at < seen.size()) && (seen[at] != value))
      ++at;
    if (at == seen.size()) {
      seen.push_back(value);
      counts.push_back(1);
    } else {
      ++counts[at];
    }
  }
  for (size_t at = 0; at < seen.size(); ++at)
    std::printf("    unmapped $%04X = $%02X x%zu\n", 0x1800 + seen[at].first, seen[at].second,
                counts[at]);
}

// Which unit's window each parameter record's program writes, and into which GPR:
// the op byte's bits 7..6 add a unit offset to the record's own unit, which is how
// one unit's knobs reach another unit's GPRs.
void print_knob_routing(os_session &session, int unit) {
  int const count = session.parameter_count(unit);
  for (int index = 0; index < count; ++index) {
    int const offset = session.parameter_value_offset(unit, index);
    u8 const cc = session.bus().cpu().cc();
    session.bus().cpu().set_cc(u8(cc | 0x10)); // the tick reuses the direct page
    std::vector<esp_host_write> const sent = session.send_param(unit, offset);
    session.bus().cpu().set_cc(cc);
    if (sent.empty())
      continue;
    std::printf("     record %2d (value offset %2d) writes %zu host words:", index, offset,
                sent.size());
    for (esp_host_write const &write : sent) {
      if (write.offset >= 0xa0)
        std::printf(" gpr$%02X=$%02X", unsigned(write.offset - 0xa0), unsigned(write.data));
    }
    std::printf("\n");
  }
}

void dump_group(os_session &session, u8 preset, u8 klass, u8 variant) {
  std::printf("### preset %u class %u variant %u\n", preset, klass, variant);
  if (!session.recall(preset, klass, variant, -1)) {
    std::printf("    the recall did not finish\n");
    return;
  }
  std::printf("    unit mask $%02X\n", session.unit_mask());
  print_unmapped(session);

  for (int unit = 0; unit < ESP_COUNT; ++unit) {
    offs_t const record = vm_unit_record(unit);
    esp_unit &esp = session.bus().esp(unit);
    int const algorithm = session.algorithm(unit);
    std::printf("  unit %c: flags $%02X algorithm %d descriptor $%02X%02X list $%04X count %d\n",
                'A' + unit, session.unit_flags(unit), algorithm,
                session.bus().peek(record + VM_UNIT_DESCRIPTOR),
                session.bus().peek(record + VM_UNIT_DESCRIPTOR + 1),
                u16(u16(session.bus().peek(record + VM_UNIT_PARAM_LIST)) << 8) |
                    session.bus().peek(record + VM_UNIT_PARAM_LIST + 1),
                session.parameter_count(unit));
    std::printf("     values $%04X index %d tail variant %d mask bit $%02X window $%04X\n",
                session.values_pointer(unit), session.bus().peek(record + VM_UNIT_INDEX),
                session.bus().peek(record + 0x22), session.bus().peek(record + 0x23),
                session.window(unit));
    std::printf("     ends %d period %d halted %d log %zu writes\n", esp.ends(), esp.period(),
                esp.halted() ? 1 : 0, session.writes(unit).size());
    std::array<u8, VM_VALUE_BYTES> const values = session.values(unit);
    std::printf("     values:");
    for (int offset = 0; offset < VM_VALUE_BYTES; ++offset)
      std::printf(" %02X", values[size_t(offset)]);
    std::printf("\n");
    print_parameters(session, unit);
    print_control_writes(session.writes(unit));
    std::printf("     slots 79..85:");
    for (int slot = 79; slot < 86; ++slot)
      std::printf(" %012llx", (unsigned long long)esp.instruction(slot));
    std::printf("\n");
    print_knob_routing(session, unit);
    if (g_out != nullptr) {
      write_image(unit, algorithm, esp);
      write_listing(unit, algorithm, esp);
    }
  }
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  std::string firmware = "../firmware";
  std::string out;
  int preset = -1;
  int klass = 1;
  int variant = 0;
  for (int index = 1; index < argc; ++index) {
    if ((std::strcmp(argv[index], "--firmware") == 0) && (index + 1 < argc))
      firmware = argv[++index];
    else if ((std::strcmp(argv[index], "--out") == 0) && (index + 1 < argc))
      out = argv[++index];
    else if ((std::strcmp(argv[index], "--preset") == 0) && (index + 1 < argc))
      preset = std::atoi(argv[++index]);
    else if ((std::strcmp(argv[index], "--class") == 0) && (index + 1 < argc))
      klass = std::atoi(argv[++index]);
    else if ((std::strcmp(argv[index], "--variant") == 0) && (index + 1 < argc))
      variant = std::atoi(argv[++index]);
    else
      firmware = argv[index];
  }
  if (!out.empty())
    g_out = out.c_str();

  rom_images const roms = load_rom_images(firmware);
  os_session session(roms.os, roms.ucode);
  if (!session.boot()) {
    std::fprintf(stderr, "the OS never reached its idle loop\n");
    return 1;
  }
  if (preset >= 0) {
    dump_group(session, u8(preset), u8(klass), u8(variant));
  } else {
    // One booted session per group: a recall replaces the units' programs and
    // leaves the OS in place, and the booted snapshot is what each group starts
    // from so no group inherits the one before it.
    struct group {
      u8 preset;
      u8 klass;
      u8 variant;
    };
    board::snapshot const booted = session.save();
    static group const groups[] = {{50, 1, 0}, {51, 1, 0}, {61, 3, 0}};
    for (group const &item : groups) {
      session.restore(booted);
      dump_group(session, item.preset, item.klass, item.variant);
    }
  }
  return 0;
}
