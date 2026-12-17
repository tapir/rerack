// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// What the ROM's 1U factory presets hold and play: for every preset, the algorithm and
// value array of the unit the record loads and the audio that unit produces from a
// fixed input script. One JSON object per preset on stdout; the library check
// tests/dp4_preset_audio.c renders the same script through libdp4 and compares sample
// for sample.
//
//   preset_audio_dump [firmware-dir]
//
// A 1U record loads one unit and no config, so the unit's SER0 pair is the converters'
// and the audio leaves on its SER3 pair, which is what esp_replay reports.
//
// The script is `FRAMES` frames of noise with four impulses in it, the same for every
// preset, and both sides read it from here so neither can drift.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "esp_replay.h"
#include "hd6303_board.h"
#include "os_session.h"

namespace {

using namespace dp4;

// Frames the check compares: long enough for a window's one-frame dry path and a
// 3.3 sec delay's own memory, short enough for 50 presets.
constexpr int FRAMES = 600;
constexpr int IMPULSES[] = {0, 97, 211, 307};
constexpr s16 IMPULSE = 0x6000;
constexpr int NOISE = 0x2000;
// The ROM presets 50..99 of the first bank.
constexpr int PRESET_FIRST = 50;
constexpr int PRESET_COUNT = 50;
constexpr u8 PRESET_CLASS = 0;

std::vector<std::pair<s16, s16>> script() {
  std::vector<std::pair<s16, s16>> in;
  in.reserve(FRAMES);
  u32 noise = 0x12345678u;
  for (int frame = 0; frame < FRAMES; ++frame) {
    noise = (noise * 1103515245u) + 12345u;
    s16 const left = s16((int(noise >> 16) % (2 * NOISE + 1)) - NOISE);
    s16 const right = s16((int(noise >> 8) % (2 * NOISE + 1)) - NOISE);
    in.emplace_back(left, right);
  }
  for (int index = 0; index < int(sizeof IMPULSES / sizeof IMPULSES[0]); ++index) {
    in[IMPULSES[index]] =
        (index % 2) == 0 ? std::pair<s16, s16>(IMPULSE, 0) : std::pair<s16, s16>(0, IMPULSE);
  }
  return in;
}

void print_samples(std::vector<std::pair<s16, s16>> const &samples) {
  for (std::pair<s16, s16> const &sample : samples)
    std::printf("%04x%04x", u16(sample.first), u16(sample.second));
}

void print_hex(std::span<const u8> bytes) {
  for (u8 const byte : bytes)
    std::printf("%02x", unsigned(byte));
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::string const firmware = (argc > 1) ? argv[1] : "../firmware";

  rom_images const images = load_rom_images(firmware);
  if (images.os.size() != 0x8000 || images.ucode.size() != 0x20000) {
    std::fprintf(stderr, "%s holds no verified firmware\n", firmware.c_str());
    return 1;
  }
  std::vector<std::pair<s16, s16>> const in = script();

  os_session session(images.os, images.ucode);
  if (!session.boot())
    return 1;
  board::snapshot const after_boot = session.save();

  for (int preset = PRESET_FIRST; preset < PRESET_FIRST + PRESET_COUNT; ++preset) {
    session.restore(after_boot);
    if (!session.recall(u8(preset), PRESET_CLASS, 0)) {
      std::fprintf(stderr, "preset %d did not load\n", preset);
      return 1;
    }
    u8 const mask = session.unit_mask();
    if (mask != 1u) {
      std::fprintf(stderr, "preset %d occupies unit mask $%02x, not the first unit\n", preset,
                   unsigned(mask));
      return 1;
    }
    // The OS's own staging, twice, with a declick sweep between: the recorder's
    // recall_chain() does the same, and it is where the mixer words settle.
    for (int pass = 0; pass < 2; ++pass) {
      session.apply_all(0);
      session.settle_ramps(0);
    }
    // The load and the sends leave the mixer ramps where a fixed number of OS passes
    // put them, so run the OS's own sweep to completion: the words the device keeps.
    session.sweep_mixers();

    esp_replay replay;
    replay.load(session.host_writes(0));
    if (!replay.executable()) {
      std::fprintf(stderr, "preset %d: the replayed image has no END the core can stop on\n",
                   preset);
      return 1;
    }
    std::array<u8, VM_VALUE_BYTES> const values = session.values(0);
    std::printf("{\"preset\":%d,\"frames\":%d,\"algorithm\":%u,\"values\":\"", preset, FRAMES,
                unsigned(values[VM_ALGORITHM]));
    print_hex(values);
    std::printf("\",\"in\":\"");
    print_samples(in);
    std::printf("\",\"out\":\"");

    std::vector<std::pair<s16, s16>> out;
    out.reserve(FRAMES);
    for (std::pair<s16, s16> const &frame : in) {
      replay.frame(frame.first, frame.second);
      out.emplace_back(replay.left(), replay.right());
    }
    print_samples(out);
    std::printf("\"}\n");
  }
  return 0;
}
