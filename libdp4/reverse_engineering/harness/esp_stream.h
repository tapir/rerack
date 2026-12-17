// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The DP/4's typed ESP load streams, replayed the way the OS loader at $C2CF
// replays them: every record becomes host writes into one ESP window, through
// the core's own host port.

#ifndef HARNESS_ESP_STREAM_H
#define HARNESS_ESP_STREAM_H

#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include "hd6303_board.h"

namespace dp4 {

// Instruction slots a load stream can address.
constexpr int ESP_STREAM_SLOTS = 0x100;

// One record's effect, in the order the loader issues it.
struct stream_write {
  u8 select;                      // value written to select $A0/$C0/$E0
  std::array<u8, 6> instruction;  // six instruction bytes, when the record has them
  bool has_instruction;
  std::array<u8, 3> gpr;          // three GPR bytes, when the record has them
  bool has_gpr;
};

struct stream_program {
  std::vector<stream_write> writes;

  // Instruction slots the stream addresses, whether or not the loader's normal
  // path would drop the write.
  std::array<std::array<u8, 6>, ESP_STREAM_SLOTS> image{};
  std::array<bool, ESP_STREAM_SLOTS> covered{};
};

// Walks the tagged grammar of OS $C2CF: $45 skips two bytes, $00 five, $01 is
// count/select plus nine-byte GPR+instruction records, $02 six-byte
// instructions, $03 three-byte GPR values, $04 four-byte indexed GPR values,
// $FF ends. Returns an empty program for a stream that does not parse.
stream_program parse_stream(std::span<const u8> stream);

// The canonical instruction image, six bytes per slot in slot order.
std::vector<std::array<u8, 6>> canonical_image(std::span<const u8> image);

// Holds every ESP in its halt state the way the firmware does before a load:
// the latch's high nibble, then a $1F write in each window ($8584 and $C8EC).
void halt_all_esps(board &board);

// Stores one instruction word by latching its six bytes at host offsets $03..$08
// and selecting slot $C0, which is what OS $C691 does.
void esp_write_slot(board &board, int index, int slot, u64 word);

// Replays the stream into one ESP through the host window and reads every
// written slot back through select $80, which is what the loader's read-back
// check does. Returns false when the read-back disagrees or the stream is
// malformed.
bool replay_stream(board &board, int index, std::span<const u8> stream,
                   stream_program *parsed = nullptr);

} // namespace dp4

#endif // HARNESS_ESP_STREAM_H
