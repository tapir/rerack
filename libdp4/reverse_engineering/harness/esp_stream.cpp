// license:BSD-3-Clause
// copyright-holders:libdp4 harness

#include "esp_stream.h"

namespace dp4 {

namespace {

constexpr u8 TAG_HEADER = 0x45;
constexpr u8 TAG_SKIP = 0x00;
constexpr u8 TAG_GPR_INSTRUCTION = 0x01;
constexpr u8 TAG_INSTRUCTION = 0x02;
constexpr u8 TAG_GPR = 0x03;
constexpr u8 TAG_INDEXED_GPR = 0x04;
constexpr u8 TAG_END = 0xff;

std::array<u8, 6> slice6(std::span<const u8> stream, size_t at) {
  return {stream[at],     stream[at + 1], stream[at + 2],
          stream[at + 3], stream[at + 4], stream[at + 5]};
}

std::array<u8, 3> slice3(std::span<const u8> stream, size_t at) {
  return {stream[at], stream[at + 1], stream[at + 2]};
}

} // namespace

stream_program parse_stream(std::span<const u8> stream) {
  stream_program program;
  size_t at = 0;

  while (at < stream.size()) {
    u8 const tag = stream[at];
    if (tag == TAG_END)
      return program;

    if (tag == TAG_HEADER) {
      at += 3;
      continue;
    }
    if (tag == TAG_SKIP) {
      at += 5;
      continue;
    }
    if ((tag < TAG_GPR_INSTRUCTION) || (tag > TAG_INDEXED_GPR))
      return program;

    if ((at + 3) > stream.size())
      return program;
    int const count = stream[at + 1];
    u8 select = stream[at + 2];

    if (tag == TAG_INDEXED_GPR) {
      size_t cursor = at + 3;
      for (int item = 0; item < count; ++item) {
        if ((cursor + 4) > stream.size())
          return program;
        stream_write write{stream[cursor], {}, false, slice3(stream, cursor + 1), true};
        program.writes.push_back(write);
        cursor += 4;
      }
      at = cursor;
      continue;
    }

    size_t width = 3;
    if (tag == TAG_GPR_INSTRUCTION)
      width = 9;
    else if (tag == TAG_INSTRUCTION)
      width = 6;
    else if (tag != TAG_GPR)
      return program;

    size_t cursor = at + 3;
    for (int item = 0; item < count; ++item) {
      if ((cursor + width) > stream.size())
        return program;

      stream_write write{select, {}, false, {}, false};
      if (tag == TAG_GPR_INSTRUCTION) {
        write.gpr = slice3(stream, cursor);
        write.instruction = slice6(stream, cursor + 3);
        write.has_gpr = true;
        write.has_instruction = true;
      } else if (tag == TAG_INSTRUCTION) {
        write.instruction = slice6(stream, cursor);
        write.has_instruction = true;
      } else {
        write.gpr = slice3(stream, cursor);
        write.has_gpr = true;
      }
      program.writes.push_back(write);

      // The select register is one byte, so every value maps onto the array.
      if (write.has_instruction) {
        program.image[select] = write.instruction;
        program.covered[select] = true;
      }

      cursor += width;
      ++select;
    }
    at = cursor;
  }

  return program;
}

std::vector<std::array<u8, 6>> canonical_image(std::span<const u8> image) {
  std::vector<std::array<u8, 6>> slots;
  for (size_t at = 0; (at + 6) <= image.size(); at += 6)
    slots.push_back(slice6(image, at));
  return slots;
}

void halt_all_esps(board &board) {
  board.write_byte(LATCH_ADDR, u8(board.latch() | 0xf0));
  for (int unit = 0; unit < ESP_COUNT; ++unit)
    board.esp_write(unit, 0x1f, 0x7e);
}

void esp_write_slot(board &board, int index, int slot, u64 word) {
  std::array<u8, 6> const bytes = instruction_bytes(word);
  for (offs_t offset = 0; offset < 6; ++offset)
    board.esp_write(index, 0x03 + offset, bytes[offset]);
  board.esp_write(index, 0xc0, u8(slot));
}

bool replay_stream(board &board, int index, std::span<const u8> stream, stream_program *parsed) {
  stream_program program = parse_stream(stream);
  if (program.writes.empty())
    return false;

  bool ok = true;
  std::array<u8, 3> gpr{};
  std::array<u8, 6> instruction{};

  for (stream_write const &write : program.writes) {
    if (write.has_gpr) {
      gpr = write.gpr;
      for (offs_t offset = 0; offset < 3; ++offset)
        board.esp_write(index, offset, gpr[offset]);
    }
    if (write.has_instruction) {
      instruction = write.instruction;
      for (offs_t offset = 0; offset < 6; ++offset)
        board.esp_write(index, 0x03 + offset, instruction[offset]);
    }

    u8 const select_register = write.has_instruction ? (write.has_gpr ? 0xe0 : 0xc0) : 0xa0;
    board.esp_write(index, select_register, write.select);

    // The loader reads every value back through the read select before it
    // accepts it; a special register has no readable image, so only the GPR and
    // instruction arrays are compared.
    if (write.select >= 0xc0)
      continue;
    board.esp_write(index, 0x80, write.select);
    if (write.has_instruction && (write.select < 0xa0)) {
      for (offs_t offset = 0; offset < 6; ++offset)
        ok = ok && (board.esp_read(index, 0x03 + offset) == instruction[offset]);
    }
    if (write.has_gpr) {
      for (offs_t offset = 0; offset < 3; ++offset)
        ok = ok && (board.esp_read(index, offset) == gpr[offset]);
    }
  }

  if (parsed)
    *parsed = std::move(program);
  return ok;
}

} // namespace dp4
