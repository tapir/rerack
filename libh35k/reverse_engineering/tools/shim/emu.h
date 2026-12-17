// Minimal stand-ins for the MAME headers used by the vendored disassemblers.
// Only the types and helpers those files actually reference are provided.
#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using s8 = std::int8_t;
using s16 = std::int16_t;
using s32 = std::int32_t;
using s64 = std::int64_t;
using offs_t = u32;

static constexpr u32 SUPPORTED = 0x80000000;
static constexpr u32 STEP_OUT = 0x40000000;
static constexpr u32 STEP_OVER = 0x20000000;
static constexpr u32 STEP_COND = 0x10000000;
static constexpr u32 OVERINSTMASK = 0x0c000000;
static constexpr u32 OVERINSTSHIFT = 26;
static constexpr u32 LENGTHMASK = 0x0000ffff;

namespace util {

class disasm_interface {
public:
  using u8 = std::uint8_t;
  using u16 = std::uint16_t;
  using u32 = std::uint32_t;
  using u64 = std::uint64_t;
  using s8 = std::int8_t;
  using s16 = std::int16_t;
  using s32 = std::int32_t;
  using s64 = std::int64_t;
  using offs_t = u32;

  static constexpr u32 SUPPORTED = 0x80000000;
  static constexpr u32 STEP_OUT = 0x40000000;
  static constexpr u32 STEP_OVER = 0x20000000;
  static constexpr u32 STEP_COND = 0x10000000;
  static constexpr u32 OVERINSTMASK = 0x0c000000;
  static constexpr u32 OVERINSTSHIFT = 26;
  static constexpr u32 LENGTHMASK = 0x0000ffff;

  static inline u32 step_over_extra(u32 x) { return x << OVERINSTSHIFT; }

  class data_buffer {
  public:
    virtual ~data_buffer() = default;
    virtual u8 r8(offs_t pc) const = 0;
    virtual u16 r16(offs_t pc) const = 0;
    virtual u32 r32(offs_t pc) const = 0;
    virtual u64 r64(offs_t pc) const = 0;
  };

  enum {
    NONLINEAR_PC = 0x00000001,
    PAGED = 0x00000002,
    PAGED2LEVEL = 0x00000006,
    INTERNAL_DECRYPTION = 0x00000008,
    SPLIT_DECRYPTION = 0x00000018
  };

  virtual ~disasm_interface() = default;

  virtual u32 interface_flags() const { return 0; }
  virtual u32 page_address_bits() const { throw std::runtime_error("page_address_bits"); }
  virtual u32 page2_address_bits() const { throw std::runtime_error("page2_address_bits"); }
  virtual offs_t pc_linear_to_real(offs_t pc) const { return pc; }
  virtual offs_t pc_real_to_linear(offs_t pc) const { return pc; }
  virtual u8 decrypt8(u8 value, offs_t, bool) const { return value; }
  virtual u16 decrypt16(u16 value, offs_t, bool) const { return value; }
  virtual u32 decrypt32(u32 value, offs_t, bool) const { return value; }
  virtual u64 decrypt64(u64 value, offs_t, bool) const { return value; }

  virtual u32 opcode_alignment() const = 0;
  virtual offs_t disassemble(std::ostream &stream, offs_t pc, const data_buffer &opcodes,
                             const data_buffer &params) = 0;
};

template <typename... Args> std::string string_format(const char *format, Args... args) {
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wformat-security"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-security"
#endif
  int const length = std::snprintf(nullptr, 0, format, args...);
  if (length < 0)
    throw std::runtime_error("format error");
  std::string result(static_cast<std::size_t>(length), '\0');
  std::snprintf(result.data(), result.size() + 1, format, args...);
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
  return result;
}

template <typename... Args>
void stream_format(std::ostream &stream, const char *format, Args... args) {
  stream << string_format(format, args...);
}

} // namespace util

template <typename... Args> void osd_printf_debug(const char *, Args...) {}
