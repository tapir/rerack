// Minimal stand-ins for the MAME device framework used by the vendored 6809 and
// TMS320C1x cores. Only the interfaces those files actually reference exist.
#pragma once

#include <array>
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iterator>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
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

#ifndef LSB_FIRST
#define LSB_FIRST 1
#endif

enum { ENDIANNESS_BIG = 0, ENDIANNESS_LITTLE = 1 };

union PAIR {
  u32 d;
  struct {
    u8 l, h;
  } b;
  struct {
    u16 l, h;
  } w;
};

union PAIR16 {
  u16 w;
  struct {
    u8 l, h;
  } b;
};

enum {
  AS_PROGRAM = 0,
  AS_DATA = 1,
  AS_IO = 2,
  AS_OPCODES = 3,
};

enum {
  STATE_GENPC = 0x100,
  STATE_GENPCBASE = 0x101,
  STATE_GENFLAGS = 0x102,
};

enum { CLEAR_LINE = 0, ASSERT_LINE = 1 };
enum { INPUT_LINE_NMI = 2, INPUT_LINE_RESET = 3 };

#define ATTR_COLD
#define ATTR_FORCE_INLINE
#define UNEXPECTED(x) (x)
#define NAME(x) #x
#define FUNC(x) &x
#define BIT(x, y) (((x) >> (y)) & 1)
#define DECLARE_DEVICE_TYPE(NAME_, TYPE_) static constexpr int NAME_ = 0;
#define DEFINE_DEVICE_TYPE(...)

template <typename T> constexpr T make_bitmask(unsigned bits) {
  return bits >= sizeof(T) * 8 ? static_cast<T>(~static_cast<T>(0))
                               : static_cast<T>((static_cast<T>(1) << bits) - 1);
}

template <typename... Args> inline void logerror(const char *, Args...) {}
template <typename... Args> inline void logerror(const char *) {}
template <typename... Args> inline void popmessage(const char *, Args...) {}
template <typename... Args> inline void osd_printf_debug(const char *, Args...) {}

[[noreturn]] inline void fatalerror(const char *format, ...) {
  char buffer[512];
  va_list args;
  va_start(args, format);
  std::vsnprintf(buffer, sizeof(buffer), format, args);
  va_end(args);
  throw std::runtime_error(buffer);
}

namespace util {
class disasm_interface;
}

class address_space_config;
class machine_config {};

class device_memory_interface {
public:
  using space_config_vector = std::vector<std::pair<int, const address_space_config *>>;
};
class address_map {
public:
  class entry {
  public:
    void ram() {}
    template <typename... Args> entry &operator()(Args...) { return *this; }
  };
  entry operator()(int, int) { return {}; }
};
class device_t;

class device_type {
public:
  constexpr device_type() = default;
  constexpr device_type(int) {}
};

class address_map_constructor {
public:
  address_map_constructor() = default;
  template <typename F, typename O> address_map_constructor(F, O *) {}
};

class address_space_config {
public:
  address_space_config() = default;
  address_space_config(const char *, int, int, int) {}
  address_space_config(const char *, int, int, int, int) {}
  address_space_config(const char *, int, int, int, int, const address_map_constructor &) {}
};

using space_config_vector = std::vector<std::pair<int, const address_space_config *>>;

class attotime {};

inline u64 attotime_to_clocks(const attotime &) { return 0; }

class machine_t {
public:
  const char *describe_context() const { return ""; }
  attotime time() const { return {}; }
};

class device_state_entry {
public:
  explicit device_state_entry(int index = 0) : m_index(index) {}
  int index() const { return m_index; }

private:
  int m_index;
};

class state_entry_ref {
public:
  state_entry_ref &callimport() { return *this; }
  state_entry_ref &noshow() { return *this; }
  state_entry_ref &formatstr(const char *) { return *this; }
  state_entry_ref &mask(u32) { return *this; }
};

class devcb_read_line {
public:
  devcb_read_line(device_t &owner, int) : m_owner(&owner) {}
  int operator()() const;
  bool isunset() const { return false; }
  struct binder {
    template <typename F> void set(F) {}
  };
  binder bind() { return {}; }

private:
  device_t *m_owner;
};

class devcb_write_line {
public:
  devcb_write_line(device_t &, int = 0) {}
  void operator()(int) const {}
  bool isunset() const { return false; }
  struct binder {
    template <typename F> void set(F) {}
  };
  binder bind() { return {}; }
};

class devcb_read8 {
public:
  devcb_read8(device_t &, int = 0) {}
  u8 operator()(u16) const { return 0; }
  bool isunset() const { return true; }
  struct binder {
    template <typename F> void set(F) {}
  };
  binder bind() { return {}; }
};

class device_t {
public:
  device_t(const machine_config &, const char *, device_t *, u32) {}
  virtual ~device_t() = default;

  machine_t &machine() {
    static machine_t m;
    return m;
  }

  void start() { device_start(); }
  void reset() { device_reset(); }

  virtual u8 read8(int, u16) { return 0xff; }
  virtual void write8(int, u16, u8) {}
  virtual u16 read16(int, u16) { return 0xffff; }
  virtual void write16(int, u16, u16) {}
  virtual int bio_read() { return 1; }

  bool has_space(int space) const { return space != AS_OPCODES; }
  bool has_configured_map(int) const { return false; }

  class address_space_proxy {
  public:
    address_space_proxy(device_t *owner, int space) : m_owner(owner), m_space(space) {}
    template <typename C> void cache(C &c) {
      c.owner = m_owner;
      c.space = m_space;
    }
    template <typename C> void specific(C &c) {
      c.owner = m_owner;
      c.space = m_space;
    }

  private:
    device_t *m_owner;
    int m_space;
  };

  address_space_proxy space(int space) { return address_space_proxy(this, space); }

protected:
  virtual void device_start() {}
  virtual void device_reset() {}
  virtual void device_pre_save() {}
  virtual void device_post_load() {}

  uint16_t *m_state_pc16 = nullptr;
  uint16_t *m_state_ar0 = nullptr;

  template <typename T> void save_item(T &) {}
  template <typename T> void save_item(T *, std::size_t) {}
  template <typename T> void save_item(T *, std::size_t, std::size_t) {}
  template <typename T> state_entry_ref state_add(int id, const char *, T &val) {
    if constexpr (std::is_same_v<T, uint16_t>) {
      if (id == 1)
        m_state_pc16 = &val;
      else if (id == 7)
        m_state_ar0 = &val;
    }
    return {};
  }

  virtual void debugger_instruction_hook(u32) {}
  void debugger_exception_hook(int) {}
  void debugger_wait_hook() {}
  void standard_irq_callback(int, u32) {}
};

inline int devcb_read_line::operator()() const { return m_owner->bio_read(); }

class cpu_device : public device_t {
public:
  cpu_device(const machine_config &mconfig, device_type, const char *tag, device_t *owner,
             u32 clock)
      : device_t(mconfig, tag, owner, clock) {}

  virtual void execute_run() = 0;
  virtual void execute_set_input(int, int) {}
  virtual u32 execute_min_cycles() const noexcept { return 1; }
  virtual u32 execute_max_cycles() const noexcept { return 19; }
  virtual bool execute_input_edge_triggered(int) const noexcept { return false; }
  virtual u64 execute_clocks_to_cycles(u64 clocks) const noexcept { return clocks; }
  virtual u64 execute_cycles_to_clocks(u64 cycles) const noexcept { return cycles; }
  virtual space_config_vector memory_space_config() const { return {}; }
  virtual std::unique_ptr<util::disasm_interface> create_disassembler() { return nullptr; }
  virtual void state_import(const device_state_entry &) {}
  virtual void state_string_export(const device_state_entry &, std::string &) const {}

  int run_instruction(int budget) {
    assert(m_icount_ptr != nullptr);
    *m_icount_ptr = budget;
    execute_run();
    return budget - *m_icount_ptr;
  }

protected:
  void set_icountptr(int &icount) { m_icount_ptr = &icount; }

private:
  int *m_icount_ptr = nullptr;
};

template <int Width, int AddrShift, int BitShift, int Endian> class memory_access {
public:
  struct cache {
    device_t *owner = nullptr;
    int space = AS_PROGRAM;
    u8 read_byte(u32 address) { return owner->read8(space | 0x1000, static_cast<u16>(address)); }
    u16 read_word(u32 address) { return owner->read16(space | 0x1000, static_cast<u16>(address)); }
    void write_byte(u32 address, u8 value) {
      owner->write8(space | 0x1000, static_cast<u16>(address), value);
    }
    void write_word(u32 address, u16 value) {
      owner->write16(space | 0x1000, static_cast<u16>(address), value);
    }
  };

  struct specific {
    device_t *owner = nullptr;
    int space = AS_PROGRAM;
    u8 read_byte(u32 address) { return owner->read8(space, static_cast<u16>(address)); }
    u16 read_word(u32 address) { return owner->read16(space, static_cast<u16>(address)); }
    void write_byte(u32 address, u8 value) {
      owner->write8(space, static_cast<u16>(address), value);
    }
    void write_word(u32 address, u16 value) {
      owner->write16(space, static_cast<u16>(address), value);
    }
  };
};

namespace util {

template <typename T> constexpr T make_bitmask(unsigned bits) { return ::make_bitmask<T>(bits); }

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

template <typename... Args> std::string string_format(const char *format, Args... args) {
  return util::string_format(format, args...);
}
