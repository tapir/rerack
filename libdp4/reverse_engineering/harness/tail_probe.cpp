// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The serial-I/O tail library, driven: one window's seven instructions in slots
// 79..85 of a fresh core, initialised the way the OS's bring-up does, with every
// GPR the tail reads reloaded before each frame. Prints what each frame puts on
// SER1 and SER3 and what it leaves in the delay line, so the Python model in
// reverse_engineering/tail_windows.py can be checked against the corrected core.
//
//   tail_probe [window] [firmware-dir]
//
// `window` 0..13 selects one window, -1 (the default) runs all of them.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "esp_replay.h"
#include "esp_stream.h"

namespace {

using namespace dp4;

constexpr int TAIL_FIRST_SLOT = 79;
constexpr int WINDOW_SLOTS = 7;
constexpr int WINDOW_COUNT = 14;
constexpr int FRAMES = 6;

// Serial channels, from esp_chain.h's numbering.
constexpr int SER0L = 0;
constexpr int SER0R = 1;
constexpr int SER1L = 2;
constexpr int SER1R = 3;
constexpr int SER2L = 4;
constexpr int SER2R = 5;
constexpr int SER3L = 6;
constexpr int SER3R = 7;

// The script both this probe and reverse_engineering/tail_windows.py run: one
// source moves per frame, so each input is pinned to each output, and the frame
// after a pulse shows the tail's one-frame state.
struct frame_input {
  s16 ser0l;
  s16 ser0r;
  s16 ser2l;
  s16 ser2r;
  s32 wet_left;
  s32 wet_right;
};

constexpr frame_input SCRIPT[] = {
    {0x1000, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0},        {0, 0, 0x2000, 0, 0, 0},
    {0, 0, 0, 0x3000, 0, 0}, {0, 0, 0, 0, 0x040000, 0}, {0, 0, 0, 0, 0, 0x080000},
};

constexpr s32 GAIN_AMOUNT = 0x200000; // r7b, the config's pair amount
constexpr s32 GAIN_WET = 0x300000;    // r7c
constexpr s32 GAIN_DRY = 0x180000;    // r7d

std::vector<u8> read_file(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr)
    return {};
  std::vector<u8> data;
  std::array<u8, 4096> buffer{};
  size_t got = 0;
  while ((got = std::fread(buffer.data(), 1, buffer.size(), file)) != 0)
    data.insert(data.end(), buffer.begin(), buffer.begin() + long(got));
  std::fclose(file);
  return data;
}

void push_instruction(std::vector<esp_host_write> &log, std::array<u8, 6> bytes, int slot) {
  for (int index = 0; index < 6; ++index)
    log.push_back({u8(0x03 + index), bytes[size_t(index)], false});
  log.push_back({0xc0, u8(slot), false});
}

void push_gpr(std::vector<esp_host_write> &log, int reg, s32 value) {
  log.push_back({0, u8(u32(value) >> 16), false});
  log.push_back({1, u8(u32(value) >> 8), false});
  log.push_back({2, u8(u32(value)), false});
  log.push_back({0xa0, u8(reg), false});
}

// What the OS's bring-up leaves in the memory-control registers: MEMSIZ $0000FF,
// DLENGTH and DBASE all ones, the table bases and SIGREG zero.
std::vector<esp_host_write> bring_up() {
  std::vector<esp_host_write> log;
  push_gpr(log, 0xf4, 0x0000ff); // MEMSIZ
  push_gpr(log, 0xf5, 0xffffff); // DLENGTH
  push_gpr(log, 0xf6, 0x000000); // ABASE
  push_gpr(log, 0xf7, 0x000000); // BBASE
  push_gpr(log, 0xf8, 0xffffff); // DBASE
  push_gpr(log, 0xf9, 0x000000); // SIGREG
  return log;
}

void trace_window(esp_replay &replay, int window) {
  es5510_device &device = replay.device();
  frame_input const in = SCRIPT[0];
  std::vector<esp_host_write> gprs;
  push_gpr(gprs, 0x7b, GAIN_AMOUNT);
  push_gpr(gprs, 0x7c, GAIN_WET);
  push_gpr(gprs, 0x7d, GAIN_DRY);
  push_gpr(gprs, 0x7e, 0x001000);
  push_gpr(gprs, 0x7f, 0x000800);
  push_gpr(gprs, 0x82, in.wet_left);
  push_gpr(gprs, 0x83, in.wet_right);
  replay.apply(gprs);
  device.ser_w(SER2L, in.ser2l);
  device.ser_w(SER2R, in.ser2r);
  device.ser_w(SER0L, in.ser0l);
  device.ser_w(SER0R, in.ser0r);
  std::printf("win %d instr:", window);
  for (int slot = 79; slot <= 85; ++slot)
    std::printf(" %012llx", (unsigned long long)replay.unit().instruction(slot));
  std::printf(" ser0=%d r7e=%d\n", int(device.ser_r(0)), int(device.read_reg(0x7e)));
  for (int step = 0; step < 86; ++step) {
    int const slot = step;
    replay.unit().step();
    if ((slot >= 79) && (slot <= 88))
      std::printf("win %d slot %d s1 %d %d s3 %d %d r7e=%d r80=%d r81=%d\n", window, slot,
                  int(device.ser_r(SER1L)), int(device.ser_r(SER1R)), int(device.ser_r(SER3L)),
                  int(device.ser_r(SER3R)), int(device.read_reg(0x7e)), int(device.read_reg(0x80)),
                  int(device.read_reg(0x81)));
  }
}

void run_window(stream_program const &tail, int window) {
  // The loader installs the window's seven instructions at slots 79..85 and every
  // GPR value the stream carries, which is why the tail runs with MEMSIZ, DLENGTH
  // and SIGREG set to the values below rather than the bring-up's.
  std::vector<esp_host_write> log;
  for (stream_write const &write : tail.writes) {
    if (write.has_gpr)
      push_gpr(log, write.select,
               s32((u32(write.gpr[0]) << 16) | (u32(write.gpr[1]) << 8) | u32(write.gpr[2])));
    if (!write.has_instruction)
      continue;
    if ((write.select < 7 * window) || (write.select >= 7 * window + WINDOW_SLOTS))
      continue;
    push_instruction(log, write.instruction, TAIL_FIRST_SLOT + (write.select - 7 * window));
  }
  (void)bring_up;

  esp_replay replay;
  replay.load(log);
  if (!replay.executable()) {
    std::printf("window %2d: not executable\n", window);
    return;
  }
  es5510_device &device = replay.device();

  if (getenv("TAIL_TRACE") != nullptr) {
    trace_window(replay, window);
    return;
  }

  for (int frame = 0; frame < FRAMES; ++frame) {
    frame_input const in = SCRIPT[frame];
    std::vector<esp_host_write> gprs;
    // A fresh core has every GPR zero and no kernel touches the tail's own
    // registers, so the frame only stages the gains and the two sources.
    push_gpr(gprs, 0x7a, 0);
    push_gpr(gprs, 0x7b, GAIN_AMOUNT);
    push_gpr(gprs, 0x7c, GAIN_WET);
    push_gpr(gprs, 0x7d, GAIN_DRY);
    // r7e and r7f are zero on the device: no kernel writes them, and the loader
    // clears every GPR it does not own.
    push_gpr(gprs, 0x82, in.wet_left);
    push_gpr(gprs, 0x83, in.wet_right);
    replay.apply(gprs);

    replay.device().ser_w(SER2L, in.ser2l);
    replay.device().ser_w(SER2R, in.ser2r);
    s32 const r80_before = device.read_reg(0x80);
    s32 const r7e_before = device.read_reg(0x7e);
    s32 const dbase_before = device.read_reg(0xf8);
    replay.frame(in.ser0l, in.ser0r);
    std::printf("win %2d f%d in %d %d s2 %d %d w %d %d s1 %d %d s3 %d %d d %d %d", window, frame,
                int(in.ser0l), int(in.ser0r), int(in.ser2l), int(in.ser2r), int(in.wet_left),
                int(in.wet_right), int(device.ser_r(SER1L)), int(device.ser_r(SER1R)),
                int(device.ser_r(SER3L)), int(device.ser_r(SER3R)),
                int(device._dram(int((u32(dbase_before) & 0x00ffff00) >> 8))),
                int(device._dram(int((u32(dbase_before) & 0x00ffff00) >> 8) - 1)));
    for (int reg : {0x78, 0x79, 0x7a, 0x80, 0x81, 0x86})
      std::printf(" r%02x=%d", reg, int(device.read_reg(u8(reg))));
    std::printf(" r80pre=%d r7epre=%d", int(r80_before), int(r7e_before));
    std::printf(" mem=%d/%d\n", int(device._dram(0)), int(device._dram((1u << 16) - 1)));
  }
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  int const window = (argc > 1) ? int(std::strtol(argv[1], nullptr, 0)) : -1;
  std::string const firmware = (argc > 2) ? argv[2] : "../firmware";

  std::vector<u8> const stream = read_file(firmware + "/esp/tail_library.stream.bin");
  if (stream.empty()) {
    std::fprintf(stderr, "%s/esp/tail_library.stream.bin is missing\n", firmware.c_str());
    return 1;
  }
  stream_program const tail = parse_stream(stream);

  for (int index = 0; index < WINDOW_COUNT; ++index) {
    if ((window >= 0) && (index != window))
      continue;
    run_window(tail, index);
  }
  return 0;
}
