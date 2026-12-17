// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Standalone stand-in for MAME's src/tools/unidasm.cpp covering the two
// architectures this workspace lists, in the output format the generators parse
// and diff against the full tool.

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// MAME headers expect the framework header first; the extracted disassemblers are
// kept as they are upstream and rely on that order.
#include "emu.h"

#include "6800dasm.h"
#include "es5510d.h"

namespace {

// The low half of a disassemble() return value holds the instruction length.
constexpr u32 k_length_mask = 0xffff;

struct options {
  const char *filename = nullptr;
  std::unique_ptr<util::disasm_interface> disasm;
  offs_t basepc = 0;
  bool lower = false;
};

struct listing_line {
  offs_t pc;
  offs_t size;
  std::string text;
};

// A read past the end of the file sees zeros, so a file that stops inside its last
// instruction still lists.
class listing_buffer : public util::disasm_interface::data_buffer {
public:
  listing_buffer(const std::vector<u8> &bytes, offs_t base) : m_bytes(bytes), m_base(base) {}

  u8 r8(offs_t pc) const override { return byte(pc, 0); }
  u16 r16(offs_t pc) const override { return word(pc, 2); }
  u32 r32(offs_t pc) const override { return word(pc, 4); }
  u64 r64(offs_t pc) const override { return word(pc, 8); }

private:
  u64 word(offs_t pc, u32 count) const {
    u64 value = 0;
    for (u32 index = 0; index != count; ++index)
      value = (value << 8) | byte(pc, index);
    return value;
  }

  u8 byte(offs_t pc, u32 offset) const {
    if (pc < m_base)
      return 0;
    const auto at = std::size_t(pc - m_base) + offset;
    return at < m_bytes.size() ? m_bytes[at] : 0;
  }

  const std::vector<u8> &m_bytes;
  offs_t m_base;
};

bool same_name(const char *given, const char *want) {
  for (; *given != '\0' && *want != '\0'; ++given, ++want)
    if (std::tolower(static_cast<unsigned char>(*given)) != *want)
      return false;
  return *given == '\0' && *want == '\0';
}

std::unique_ptr<util::disasm_interface> make_disassembler(const char *arch) {
  if (same_name(arch, "hd6301"))
    return std::make_unique<m680x_disassembler>(6301);
  if (same_name(arch, "es5510"))
    return std::make_unique<es5510_disassembler>();
  return nullptr;
}

// -basepc is hex, with the radix prefix optional.
bool parse_hex(const char *text, offs_t &value) {
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    text += 2;
  char *end = nullptr;
  const unsigned long long parsed = std::strtoull(text, &end, 16);
  if (end == text || *end != '\0' || parsed > 0xffffffffull)
    return false;
  value = offs_t(parsed);
  return true;
}

bool read_file(const char *path, std::vector<u8> &bytes) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    return false;
  std::array<char, 4096> chunk{};
  while (file) {
    file.read(chunk.data(), std::streamsize(chunk.size()));
    bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + file.gcount());
  }
  return file.eof();
}

int usage(const char *program) {
  std::printf("Usage: %s <filename> -arch <hd6301|es5510> [-basepc <pc>] [-lower]\n", program);
  return 1;
}

int disassemble_file(const options &opts) {
  std::vector<u8> bytes;
  if (!read_file(opts.filename, bytes)) {
    std::fprintf(stderr, "Error reading file '%s'\n", opts.filename);
    return 1;
  }
  if (bytes.empty() || (bytes.size() > 0xffffffffull - opts.basepc)) {
    std::fprintf(stderr, "File '%s' is empty or past the 32-bit pc space\n", opts.filename);
    return 1;
  }

  util::disasm_interface &disasm = *opts.disasm;
  const offs_t length = offs_t(bytes.size());
  // The pc column spans the file's own address range, and a pc that runs off the
  // end wraps inside it.
  const u64 limit = u64(opts.basepc) + length;
  const int bits = std::bit_width(limit - 1);
  const u64 pc_mask = bits >= 32 ? 0xffffffffull : (u64(1) << bits) - 1;
  const int digits = (std::bit_width(pc_mask) + 3) / 4;

  const listing_buffer buffer(bytes, opts.basepc);
  std::vector<listing_line> lines;
  offs_t pc = opts.basepc;
  for (u64 done = 0; done < length;) {
    std::ostringstream stream;
    const offs_t size = disasm.disassemble(stream, pc, buffer, buffer) & k_length_mask;
    lines.push_back({pc, size, stream.str()});
    pc = offs_t((u64(pc) + size) & pc_mask);
    done += size;
  }

  offs_t widest = 0;
  for (const listing_line &line : lines)
    widest = std::max(widest, line.size);
  const int raw_width = int(widest) * 3 - 1;

  std::string listing;
  for (const listing_line &line : lines) {
    std::string raw;
    offs_t at = line.pc;
    for (offs_t index = 0; index != line.size; ++index) {
      if (index != 0)
        raw += ' ';
      raw += string_format("%02x", buffer.r8(at));
      at = offs_t((u64(at) + 1) & pc_mask);
    }
    listing += string_format("%0*x: %-*s  %s\n", digits, line.pc, raw_width, raw.c_str(),
                             line.text.c_str());
  }
  if (opts.lower)
    for (char &c : listing)
      c = char(std::tolower(static_cast<unsigned char>(c)));

  const bool failed = (std::fwrite(listing.data(), 1, listing.size(), stdout) != listing.size()) ||
                      (std::fflush(stdout) != 0);
  if (failed) {
    std::fprintf(stderr, "Error writing the listing\n");
    return 1;
  }
  return 0;
}

} // namespace

int main(int argc, char *argv[]) {
  options opts;
  for (int arg = 1; arg < argc; ++arg) {
    const std::string_view given(argv[arg]);
    if (given.size() > 1 && given[0] == '-') {
      if (given == "-arch") {
        if ((++arg == argc) || ((opts.disasm = make_disassembler(argv[arg])) == nullptr))
          return usage(argv[0]);
      } else if (given == "-basepc") {
        if ((++arg == argc) || !parse_hex(argv[arg], opts.basepc))
          return usage(argv[0]);
      } else if (given == "-lower") {
        opts.lower = true;
      } else {
        return usage(argv[0]);
      }
    } else if (opts.filename == nullptr) {
      opts.filename = argv[arg];
    } else {
      return usage(argv[0]);
    }
  }

  if ((opts.filename == nullptr) || (opts.disasm == nullptr))
    return usage(argv[0]);
  return disassemble_file(opts);
}
