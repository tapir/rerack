// clang-format off
#include "emu.h"
#include "6x09dasm.h"
// clang-format on

#include "dasm_common.h"

#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace {

class byte_buffer : public util::disasm_interface::data_buffer {
public:
  byte_buffer(const std::vector<std::uint8_t> &data, std::uint32_t base)
      : m_data(data), m_base(base) {}

  u8 r8(offs_t address) const override {
    if (address < m_base)
      return 0;
    std::size_t const index = address - m_base;
    return index < m_data.size() ? m_data[index] : 0;
  }

  u16 r16(offs_t address) const override {
    return (static_cast<u16>(r8(address)) << 8) | r8(address + 1);
  }

  u32 r32(offs_t address) const override {
    return (static_cast<u32>(r16(address)) << 16) | r16(address + 2);
  }

  u64 r64(offs_t address) const override {
    u64 value = 0;
    for (int i = 0; i < 4; ++i)
      value |= static_cast<u64>(r16(address + i * 2)) << (16 * (3 - i));
    return value;
  }

private:
  const std::vector<std::uint8_t> &m_data;
  std::uint32_t m_base;
};

void usage() {
  std::fprintf(stderr, "usage: m6809-dasm [--origin ADDR] [--start OFFSET] [--count BYTES] FILE\n");
}

} // namespace

int main(int argc, char **argv) {
  unsigned long origin = 0;
  unsigned long start = 0;
  unsigned long count = 0;
  bool have_count = false;
  const char *path = nullptr;

  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--origin") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], origin)) {
        std::fprintf(stderr, "m6809-dasm: invalid --origin value\n");
        return 2;
      }
    } else if (std::strcmp(argv[i], "--start") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], start)) {
        std::fprintf(stderr, "m6809-dasm: invalid --start value\n");
        return 2;
      }
    } else if (std::strcmp(argv[i], "--count") == 0 && i + 1 < argc) {
      if (!parse_number(argv[++i], count)) {
        std::fprintf(stderr, "m6809-dasm: invalid --count value\n");
        return 2;
      }
      have_count = true;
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

  std::vector<std::uint8_t> data;
  std::string error;
  if (!read_file(path, data, error)) {
    std::fprintf(stderr, "m6809-dasm: %s\n", error.c_str());
    return 1;
  }

  if (origin > 0xfffffffful) {
    std::fprintf(stderr, "m6809-dasm: --origin does not fit in 32 bits\n");
    return 2;
  }
  if (start > data.size()) {
    std::fprintf(stderr, "m6809-dasm: --start is beyond the end of the file\n");
    return 2;
  }

  std::size_t const available = data.size() - start;
  std::size_t const limit = have_count ? (count < available ? count : available) : available;

  byte_buffer buffer(data, static_cast<std::uint32_t>(origin));
  m6809_disassembler disassembler;

  for (std::size_t offset = 0; offset < limit;) {
    offs_t const pc = static_cast<offs_t>(origin + start + offset);
    std::ostringstream text;
    offs_t const result = disassembler.disassemble(text, pc, buffer, buffer);
    std::size_t length = result & LENGTHMASK;
    if (length == 0)
      length = 1;
    if (offset + length > available)
      length = available - offset;

    std::printf("%04X: ", static_cast<unsigned>(pc & 0xffff));
    for (std::size_t i = 0; i < length; ++i)
      std::printf("%s%02X", i ? " " : "", data[start + offset + i]);
    std::printf("  %s\n", text.str().c_str());

    offset += length;
  }

  return 0;
}
