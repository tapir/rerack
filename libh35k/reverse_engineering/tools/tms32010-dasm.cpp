// clang-format off
#include "emu.h"
#include "tms320c1x_dasm.h"
// clang-format on

#include "dasm_common.h"

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {

class word_buffer : public util::disasm_interface::data_buffer {
public:
  word_buffer(const std::vector<std::uint16_t> &words, std::uint32_t base)
      : m_words(words), m_base(base) {}

  u8 r8(offs_t address) const override { return static_cast<u8>(r16(address) & 0xff); }

  u16 r16(offs_t address) const override {
    if (address < m_base)
      return 0;
    std::size_t const index = address - m_base;
    return index < m_words.size() ? m_words[index] : 0;
  }

  u32 r32(offs_t address) const override {
    return (static_cast<u32>(r16(address)) << 16) | r16(address + 1);
  }

  u64 r64(offs_t address) const override {
    u64 value = 0;
    for (int i = 0; i < 4; ++i)
      value |= static_cast<u64>(r16(address + i)) << (16 * (3 - i));
    return value;
  }

private:
  const std::vector<std::uint16_t> &m_words;
  std::uint32_t m_base;
};

void usage() {
  std::fprintf(
      stderr,
      "usage: tms32010-dasm [--le] [--start WORDADDR] [--count N] [--origin WORDADDR] FILE\n");
}

} // namespace

int main(int argc, char **argv) {
  bool little_endian = false;
  bool have_start = false;
  bool have_count = false;
  unsigned long start = 0;
  unsigned long count = 0;
  unsigned long origin = 0;
  const char *path = nullptr;

  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--le") == 0)
      little_endian = true;
    else if (std::strcmp(argv[i], "--start") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], start)) {
        std::fprintf(stderr, "tms32010-dasm: invalid --start value\n");
        return 2;
      }
      have_start = true;
    } else if (std::strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], count)) {
        std::fprintf(stderr, "tms32010-dasm: invalid --count value\n");
        return 2;
      }
      have_count = true;
    } else if (std::strcmp(argv[i], "--origin") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], origin)) {
        std::fprintf(stderr, "tms32010-dasm: invalid --origin value\n");
        return 2;
      }
    } else if (std::strcmp(argv[i], "--help") == 0) {
      usage();
      return 0;
    } else if (argv[i][0] == '-') {
      usage();
      return 2;
    } else if (path) {
      usage();
      return 2;
    } else
      path = argv[i];
  }

  if (!path) {
    usage();
    return 2;
  }

  std::vector<std::uint8_t> bytes;
  std::string error;
  if (!read_file(path, bytes, error)) {
    std::fprintf(stderr, "tms32010-dasm: %s\n", error.c_str());
    return 1;
  }
  if (bytes.size() % 2 != 0) {
    std::fprintf(stderr, "tms32010-dasm: %s has an odd number of bytes\n", path);
    return 1;
  }

  std::vector<std::uint16_t> words(bytes.size() / 2);
  for (std::size_t i = 0; i < words.size(); ++i) {
    std::uint16_t const hi = bytes[i * 2];
    std::uint16_t const lo = bytes[i * 2 + 1];
    words[i] = little_endian ? static_cast<std::uint16_t>(hi | (lo << 8))
                             : static_cast<std::uint16_t>((hi << 8) | lo);
  }

  unsigned long const first = have_start ? start : origin;
  if (first < origin) {
    std::fprintf(stderr, "tms32010-dasm: --start precedes --origin\n");
    return 2;
  }
  std::size_t const first_index = first - origin;
  if (first_index > words.size()) {
    std::fprintf(stderr, "tms32010-dasm: --start is beyond the end of the file\n");
    return 2;
  }

  std::size_t const available = words.size() - first_index;
  std::size_t const limit = have_count ? (count < available ? count : available) : available;

  word_buffer buffer(words, static_cast<std::uint32_t>(origin));
  tms320c1x_disassembler disassembler;

  for (std::size_t offset = 0; offset < limit;) {
    offs_t const pc = static_cast<offs_t>(first + offset);
    std::ostringstream text;
    offs_t const result = disassembler.disassemble(text, pc, buffer, buffer);
    std::size_t length = result & LENGTHMASK;
    if (length == 0)
      length = 1;
    if (offset + length > available)
      length = available - offset;

    std::printf("%04X: ", static_cast<unsigned>(pc));
    for (std::size_t i = 0; i < length; ++i)
      std::printf("%s%04X", i ? " " : "", words[first_index + offset + i]);
    std::printf("  %s\n", text.str().c_str());

    offset += length;
  }

  return 0;
}
