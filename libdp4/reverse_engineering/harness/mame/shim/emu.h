// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Stand-in for MAME's src/emu/emu.h. Carries only the framework surface the
// extracted ES5510 and m6800/m6801 cores touch: fixed-width aliases, the
// bit/format/int helpers, a device base class with no scheduler or save
// states, a timer the board drives by hand, a one-space memory model that
// forwards to a board bus, and a recorder for the CPU's internal address map.
// See ../README.md for what the cores would need before they can join a full
// machine.

#ifndef HARNESS_MAME_SHIM_EMU_H
#define HARNESS_MAME_SHIM_EMU_H

#pragma once

#include <algorithm>
#include <cassert>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "corestr.h"

#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define LSB_FIRST 1
#endif

using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using offs_t = u32;
using device_type = u32;

class device_t;
class address_map;

#define ATTR_COLD

// MAME takes the matching function signature as the saved state's name.
#define NAME(x) #x, x

// MAME's address-map syntax passes the member pointer and its name; the object
// is the map's device.
#define FUNC(x) &x, #x

// No self-referencing device regions exist in this layer.
#define DEVICE_SELF nullptr

enum endianness_t
{
	ENDIANNESS_LITTLE,
	ENDIANNESS_BIG
};

enum : int
{
	CLEAR_LINE = 0,
	ASSERT_LINE = 1
};

enum : int
{
	STATE_GENPC = 0,
	STATE_GENPCBASE = 1,
	STATE_GENFLAGS = 2,

	AS_PROGRAM = 0,
	AS_OPCODES = 1
};

// MAME parks the fixed lines at the top of the input line space so they cannot
// collide with the numbered IRQ lines.
enum : int
{
	MAX_INPUT_LINES = 32,
	INPUT_LINE_NMI = MAX_INPUT_LINES - 3,
	INPUT_LINE_RESET = MAX_INPUT_LINES - 2,
	INPUT_LINE_HALT = MAX_INPUT_LINES - 1
};

enum : int
{
	SUSPEND_REASON_HALT = 0,
	SUSPEND_REASON_RESET = 1,
	SUSPEND_REASON_SPIN = 2,
	SUSPEND_REASON_TRIGGER = 3,
	SUSPEND_REASON_DISABLE = 4,
	SUSPEND_REASON_CLOCK = 5
};

// Same contract as MAME's util::bitmask.h.
template <typename T, typename U>
constexpr bool BIT(T val, U bitnum) noexcept
{
	return ((val >> bitnum) & 1) != 0;
}

// Same as MAME's src/osd/eminline.h generic path.
constexpr int64_t mul_32x32(int32_t a, int32_t b) noexcept
{
	return int64_t(a) * int64_t(b);
}

// Same layout as MAME's src/emu/emucore.h.
union PAIR
{
#ifdef LSB_FIRST
	struct { u8 l,h,h2,h3; } b;
	struct { u16 l,h; } w;
	struct { s8 l,h,h2,h3; } sb;
	struct { s16 l,h; } sw;
#else
	struct { u8 h3,h2,h,l; } b;
	struct { s8 h3,h2,h,l; } sb;
	struct { u16 h,l; } w;
	struct { s16 h,l; } sw;
#endif
	u32 d;
	s32 sd;
};

[[noreturn]] inline void fatalerror(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	std::vfprintf(stderr, fmt, args);
	va_end(args);
	std::abort();
}

inline void osd_printf_error(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	std::vfprintf(stderr, fmt, args);
	va_end(args);
}

inline void logerror(const char *fmt, ...)
{
	// MAME compiles this to a no-op unless the build enables error logging.
	(void)fmt;
}

// Device types are only tags; nothing in this layer instantiates by type.
#define DECLARE_DEVICE_TYPE(dev_type, class_name) static constexpr u32 dev_type = 0;
#define DEFINE_DEVICE_TYPE(dev_type, class_name, shortname, fullname)

// only needed so m6808_cpu_device::device_validity_check() has a parameter
class validity_checker
{
public:
	int placeholder = 0;
};

// ======================> attotime

// MAME keeps seconds plus 2^-30 second ticks. This layer only adds durations
// up and compares them, so a nanosecond count does the job: one SCI bit period
// at the DP/4's 2 MHz E clock is 500 ns exactly, and a nanosecond count covers
// 292 years of emulated time.
class attotime
{
public:
	constexpr attotime() = default;

	static constexpr attotime from_ticks(s64 ticks) { attotime t; t.m_ticks = ticks; return t; }
	static constexpr attotime from_hz(u32 hz) { return from_ticks(hz ? s64(1'000'000'000) / s64(hz) : s64(0)); }
	static constexpr attotime from_msec(s64 msec) { return from_ticks(msec * 1'000'000); }
	static constexpr attotime from_usec(s64 usec) { return from_ticks(usec * 1'000); }

	static const attotime never;
	static const attotime zero;

	constexpr s64 as_ticks() const { return m_ticks; }
	constexpr u32 as_hz() const { return m_ticks ? u32(1'000'000'000 / m_ticks) : 0; }
	constexpr bool is_never() const { return m_ticks == never_ticks; }

	constexpr attotime &operator+=(const attotime &that) { if (!is_never() && !that.is_never()) m_ticks += that.m_ticks; return *this; }
	constexpr attotime &operator-=(const attotime &that) { if (!is_never() && !that.is_never()) m_ticks -= that.m_ticks; return *this; }
	constexpr attotime &operator*=(s64 factor) { if (!is_never()) m_ticks *= factor; return *this; }

	friend constexpr attotime operator+(attotime lhs, const attotime &rhs) { return lhs += rhs; }
	friend constexpr attotime operator-(attotime lhs, const attotime &rhs) { return lhs -= rhs; }
	friend constexpr attotime operator*(attotime lhs, s64 rhs) { return lhs *= rhs; }
	friend constexpr bool operator==(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks == rhs.m_ticks; }
	friend constexpr bool operator!=(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks != rhs.m_ticks; }
	friend constexpr bool operator<(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks < rhs.m_ticks; }
	friend constexpr bool operator<=(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks <= rhs.m_ticks; }
	friend constexpr bool operator>(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks > rhs.m_ticks; }
	friend constexpr bool operator>=(const attotime &lhs, const attotime &rhs) { return lhs.m_ticks >= rhs.m_ticks; }

private:
	static constexpr s64 never_ticks = std::numeric_limits<s64>::min();
	s64 m_ticks = 0;
};

inline const attotime attotime::never = attotime::from_ticks(std::numeric_limits<s64>::min());
inline const attotime attotime::zero = attotime::from_ticks(0);

// ======================> emu_timer

// MAME's scheduler owns this. Here the board advances a shared clock and asks
// the device which timers came due, so a timer only has to know when it fires.
class emu_timer
{
public:
	using callback_type = std::function<void (s32)>;

	emu_timer(callback_type callback, const attotime *now) : m_callback(std::move(callback)), m_now(now) {}

	void adjust(const attotime &duration, s32 param = 0, const attotime &period = attotime::zero)
	{
		m_param = param;
		m_period = period;
		m_expire = duration.is_never() ? attotime::never : *m_now + duration;
	}

	bool enabled() const { return !m_expire.is_never(); }
	attotime expire() const { return m_expire; }
	attotime remaining() const { return m_expire.is_never() ? attotime::never : m_expire - *m_now; }

	// Fires once when due and returns true when the callback ran.
	bool trigger(const attotime &now)
	{
		if (m_expire.is_never() || m_expire > now)
			return false;
		if (m_period == attotime::zero)
			m_expire = attotime::never;
		else
			m_expire += m_period;
		m_callback(m_param);
		return true;
	}

private:
	callback_type m_callback;
	const attotime *m_now;
	attotime m_expire = attotime::never;
	attotime m_period = attotime::zero;
	s32 m_param = 0;
};

#define TIMER_CALLBACK_MEMBER(name) void name(s32 param)

// ======================> memory_region

class memory_region
{
public:
	memory_region(const char *name, u32 bytes) : m_name(name), m_data(bytes) {}

	const char *name() const { return m_name; }
	u32 bytes() const { return u32(m_data.size()); }
	u8 &as_u8(offs_t offset = 0) { return m_data[offset]; }

private:
	const char *m_name;
	std::vector<u8> m_data;
};

// MAME hands a device's shared RAM to the machine so another device can read
// it. Here only the CPU's own map uses it, so it owns the storage.
template <typename T>
class required_shared_ptr
{
public:
	required_shared_ptr(device_t &, const char *) {}

	void allocate(size_t count) { m_data.assign(count, T{}); }
	T *buffer() { return m_data.data(); }

	T &operator[](size_t index) { return m_data[index]; }

private:
	std::vector<T> m_data;
};

// ======================> streams for device_nvram_interface

namespace util {

class read_stream
{
public:
	virtual ~read_stream() = default;
	virtual std::error_condition read(void *buffer, size_t length, size_t &actual) = 0;
};

class write_stream
{
public:
	virtual ~write_stream() = default;
	virtual std::error_condition write(const void *buffer, size_t length, size_t &actual) = 0;
};

// MAME's corefile.h helpers; ADL finds them from a util:: stream argument.
inline std::tuple<std::error_condition, size_t> read(read_stream &file, void *buffer, size_t length)
{
	size_t actual = 0;
	auto err = file.read(buffer, length, actual);
	return std::make_tuple(err, actual);
}

inline std::tuple<std::error_condition, size_t> write(write_stream &file, const void *buffer, size_t length)
{
	size_t actual = 0;
	auto err = file.write(buffer, length, actual);
	return std::make_tuple(err, actual);
}

} // namespace util

namespace util {

// Same as MAME's src/lib/util/coretmpl.h.
template <typename T, typename U>
constexpr std::make_signed_t<T> sext(T value, U width) noexcept
{
	return std::make_signed_t<T>(value << (8 * sizeof(value) - width)) >> (8 * sizeof(value) - width);
}

class disasm_interface
{
public:
	using offs_t = u32;

	// MAME's src/lib/util/disasmintf.h return-value flags.
	static constexpr u32 SUPPORTED    = 0x80000000;
	static constexpr u32 STEP_OUT     = 0x40000000;
	static constexpr u32 STEP_OVER    = 0x20000000;
	static constexpr u32 STEP_COND    = 0x10000000;

	class data_buffer
	{
	public:
		virtual ~data_buffer() = default;

		virtual u8 r8(offs_t offset) const = 0;
		virtual u16 r16(offs_t offset) const = 0;
		virtual u32 r32(offs_t offset) const = 0;
		virtual u64 r64(offs_t offset) const = 0;
	};

	virtual ~disasm_interface() = default;

	virtual u32 opcode_alignment() const = 0;
	virtual offs_t disassemble(std::ostream &stream, offs_t pc, const data_buffer &opcodes, const data_buffer &params) = 0;
};

} // namespace util

using util::string_format;

// ======================> device_base

// A data member keeps -Wmaybe-uninitialized quiet when these are passed by
// reference out of a partially constructed object.
class machine_config
{
public:
	int placeholder = 0;
};

class machine_t
{
public:
	// What MAME answers for a plain memory access; only debugger read-watch
	// breakpoints set it.
	bool side_effects_disabled() const { return false; }
};

class address_space
{
public:
	int placeholder = 0;
};

class address_map_constructor
{
public:
	address_map_constructor() = default;

	template <typename C, typename O>
	address_map_constructor(void (C::*method)(address_map &), const char *, O *object)
		: m_build([object, method](address_map &map) { (static_cast<C *>(object)->*method)(map); })
	{
	}

	void operator()(address_map &map) { if (m_build) m_build(map); }

private:
	std::function<void (address_map &)> m_build;
};

class address_space_config
{
public:
	address_space_config() = default;
	address_space_config(const char *, endianness_t, u8, u8, s8, address_map_constructor internal = address_map_constructor())
		: m_internal_map(std::move(internal))
	{
	}

	// MAME's memory system installs this ahead of the driver's map; the harness
	// hands it to the board instead.
	address_map_constructor &internal_map() const { return const_cast<address_map_constructor &>(m_internal_map); }

private:
	address_map_constructor m_internal_map;
};

class device_state_entry
{
public:
	device_state_entry(int index = 0) : m_index(index) {}

	int index() const { return m_index; }
	device_state_entry &noshow() { return *this; }
	device_state_entry &formatstr(const char *) { return *this; }

private:
	int m_index;
};

class device_nvram_interface
{
public:
	device_nvram_interface(const machine_config &, device_t &) {}
	virtual ~device_nvram_interface() = default;

	void nvram_enable_backup(bool enable) { m_nvram_backup_enabled = enable; }
	bool nvram_backup_enabled() const { return m_nvram_backup_enabled; }

protected:
	virtual void nvram_default() = 0;
	virtual bool nvram_read(util::read_stream &file) = 0;
	virtual bool nvram_write(util::write_stream &file) = 0;

private:
	bool m_nvram_backup_enabled = false;
};

class device_t
{
public:
	virtual ~device_t() = default;

	// The harness drives the lifecycle calls the scheduler would make. The
	// internal address map is built before device_start(), as MAME's memory
	// system builds it before the device starts.
	void start_device()
	{
		device_install_map();
		device_start();
		device_reset();
	}

	// Clock the SCI bit timer is measured against, and the board-owned instant
	// timers count from. Both must be set before start_device().
	void set_now(const attotime *now) { m_now = now; }

	const attotime &now() const { return *m_now; }
	u32 clock() const { return m_clock; }

	// MAME's diexec.h: cycles are converted through the device's own clock
	// divider, so an E-cycle at 2 MHz measures 500 ns from an 8 MHz clock.
	attotime cycles_to_attotime(u64 cycles) const { return clocks_to_attotime(execute_clocks_of(cycles)); }
	attotime clocks_to_attotime(u64 clocks) const { return attotime::from_hz(m_clock) * s64(clocks); }

	machine_t &machine() { return m_machine; }
	memory_region *memregion(const char *) const { return nullptr; }

	bool suspended(int) const { return m_suspended; }
	bool configured() const { return false; }

	// Fires every timer that came due and reports how many callbacks ran.
	int run_timers()
	{
		int fired = 0;
		for (auto &timer : m_timers)
			while (timer->trigger(*m_now))
				++fired;
		return fired;
	}

protected:
	void set_clock(u32 clock) { m_clock = clock; }

	virtual void device_start() {}
	virtual void device_reset() {}
	virtual void device_install_map() {}
	virtual void device_validity_check(validity_checker &) const {}
	virtual void state_string_export(const device_state_entry &, std::string &) const {}
	virtual u64 execute_clocks_of(u64 cycles) const { return cycles; }

	void suspend(int, bool state) { m_suspended = state; }

	emu_timer *timer_alloc(emu_timer::callback_type callback)
	{
		m_timers.push_back(std::make_unique<emu_timer>(std::move(callback), m_now));
		return m_timers.back().get();
	}

	template <typename C>
	emu_timer *timer_alloc(void (C::*callback)(s32), const char *, C *object)
	{
		return timer_alloc([object, callback](s32 param) { (object->*callback)(param); });
	}

	template <typename T>
	device_state_entry state_add(int index, const char *, T &)
	{
		return device_state_entry(index);
	}

	template <typename T>
	void save_item(const char *, T &)
	{
	}

	template <typename T>
	void save_pointer(const char *, T &, size_t)
	{
	}

	void standard_irq_callback(int, u16) {}
	void debugger_wait_hook() {}
	void debugger_instruction_hook(u16) {}

	u32 m_clock = 0;

private:
	const attotime *m_now = nullptr;
	machine_t m_machine;
	bool m_suspended = false;
	std::vector<std::unique_ptr<emu_timer>> m_timers;
};

// ======================> address map

// MAME compiles these into a decode tree. The harness keeps the entries and
// consults them for the ranges a CPU owns: on-chip registers and internal RAM,
// which is how MAME's internal map takes priority over the driver's map.
class address_map_entry
{
public:
	address_map_entry(device_t &device, offs_t start, offs_t end) : m_device(device), m_start(start), m_end(end) {}

	offs_t start() const { return m_start; }
	offs_t end() const { return m_end; }
	bool matches(offs_t addr) const { return (addr >= m_start) && (addr <= m_end); }
	bool readable() const { return (m_shared != nullptr) || bool(m_read); }
	bool has_ram() const { return m_shared != nullptr; }

	template <typename C1, typename C2>
	address_map_entry &rw(u8 (C1::*r)(), const char *, void (C2::*w)(u8), const char *)
	{
		m_read = [device = &m_device, r] { return (static_cast<C1 &>(*device).*r)(); };
		m_write = [device = &m_device, w](u8 data) { (static_cast<C2 &>(*device).*w)(data); };
		return *this;
	}

	template <typename C>
	address_map_entry &r(u8 (C::*r)(), const char *)
	{
		m_read = [device = &m_device, r] { return (static_cast<C &>(*device).*r)(); };
		return *this;
	}

	template <typename C>
	address_map_entry &w(void (C::*w)(u8), const char *)
	{
		m_write = [device = &m_device, w](u8 data) { (static_cast<C &>(*device).*w)(data); };
		return *this;
	}

	address_map_entry &ram() { return *this; }
	address_map_entry &rom() { return *this; }
	address_map_entry &region(const char *, offs_t) { return *this; }

	template <typename Ptr>
	address_map_entry &share(Ptr &target)
	{
		target.allocate(m_end - m_start + 1);
		m_shared = target.buffer();
		return *this;
	}

	address_map_entry &share(const char *) { return *this; }

	u8 read(offs_t addr) const
	{
		if (m_shared)
			return m_shared[addr - m_start];
		if (m_read)
			return m_read();
		return 0xff;
	}

	void write(offs_t addr, u8 data) const
	{
		if (m_shared)
			m_shared[addr - m_start] = data;
		else if (m_write)
			m_write(data);
	}

private:
	device_t &m_device;
	offs_t m_start;
	offs_t m_end;
	std::function<u8 ()> m_read;
	std::function<void (u8)> m_write;
	u8 *m_shared = nullptr;
};

class address_map
{
public:
	explicit address_map(device_t &device) : m_device(device) {}

	address_map_entry &operator()(offs_t start, offs_t end)
	{
		m_entries.emplace_back(m_device, start, end);
		return m_entries.back();
	}

	device_t &device() { return m_device; }
	std::vector<address_map_entry> &entries() { return m_entries; }

private:
	device_t &m_device;
	std::vector<address_map_entry> m_entries;
};

// ======================> memory access through the board bus

// The extracted cores reach memory through MAME's address spaces. The board is
// the only address space here, so read_byte/write_byte forward to it.
class device_bus
{
public:
	virtual ~device_bus() = default;

	virtual u8 read_byte(offs_t addr) = 0;
	virtual void write_byte(offs_t addr, u8 data) = 0;
};

template <int AddrWidth, int AddrShift, endianness_t Endianness>
class address_space_cache
{
public:
	void bind(device_bus &bus) { m_bus = &bus; }

	u8 read_byte(offs_t addr) const { return m_bus->read_byte(addr); }
	u16 read_word(offs_t addr) const { return u16((u16(read_byte(addr)) << 8) | read_byte(addr + 1)); }

private:
	device_bus *m_bus = nullptr;
};

template <int AddrWidth, int AddrShift, endianness_t Endianness>
class address_space_specific
{
public:
	void bind(device_bus &bus) { m_bus = &bus; }

	u8 read_byte(offs_t addr) const { return m_bus->read_byte(addr); }
	void write_byte(offs_t addr, u8 data) { m_bus->write_byte(addr, data); }

private:
	device_bus *m_bus = nullptr;
};

template <int AddrWidth, int AddrShift, int AddrMask, endianness_t Endianness>
class memory_access
{
public:
	using cache = address_space_cache<AddrWidth, AddrShift, Endianness>;
	using specific = address_space_specific<AddrWidth, AddrShift, Endianness>;
};

class device_memory_interface
{
public:
	using space_config_vector = std::vector<std::pair<int, address_space_config const *>>;
};

class address_space_installer
{
public:
	address_space_installer() = default;
	explicit address_space_installer(device_bus *bus) : m_bus(bus) {}

	template <typename Cache> void cache(Cache &target) { if (m_bus) target.bind(*m_bus); }
	template <typename Specific> void specific(Specific &target) { if (m_bus) target.bind(*m_bus); }
	void install_ram(offs_t, offs_t, void *) {}
	void install_rom(offs_t, offs_t, void *) {}

private:
	device_bus *m_bus = nullptr;
};

class cpu_device : public device_t, public device_memory_interface
{
public:
	cpu_device(const machine_config &, int, const char *, device_t *, u32 clock)
	{
		set_clock(clock);
	}

	virtual ~cpu_device() = default;

	// The harness replaces execute_run()'s scheduler with an explicit step.
	void step(int count)
	{
		m_step_count = count;
		*m_icount = count;
		execute_run();
	}

	// Cycles the last step() consumed. execute_run() stops once the count is
	// used up, so what is left over is non-positive and the difference is what
	// the instruction, its interrupt entry and any waited cycles cost.
	int cycles_used() const { return m_icount ? m_step_count - int(*m_icount) : 0; }

	void set_bus(device_bus &bus)
	{
		m_installer = address_space_installer(&bus);
	}

	// The CPU's own map: on-chip registers and internal RAM.
	const address_map_entry *internal_entry(offs_t addr) const
	{
		for (auto &entry : m_internal_entries)
			if (entry.matches(addr))
				return &entry;
		return nullptr;
	}

protected:
	void device_install_map() override
	{
		address_map map(*this);
		for (auto &space_config : memory_space_config())
			if (space_config.second)
				space_config.second->internal_map()(map);
		m_internal_entries = std::move(map.entries());
	}

	virtual void execute_run() = 0;
	virtual void execute_set_input(int, int) {}
	virtual space_config_vector memory_space_config() const { return space_config_vector(); }
	virtual u64 execute_clocks_to_cycles(u64 clocks) const noexcept { return clocks; }
	virtual u64 execute_cycles_to_clocks(u64 cycles) const noexcept { return cycles; }
	virtual u32 execute_min_cycles() const noexcept { return 1; }
	virtual u32 execute_max_cycles() const noexcept { return 1; }
	virtual bool execute_input_edge_triggered(int) const noexcept { return false; }
	virtual std::unique_ptr<util::disasm_interface> create_disassembler() { return nullptr; }

	u64 execute_clocks_of(u64 cycles) const override { return execute_cycles_to_clocks(cycles); }

	void set_icountptr(int &icount) { m_icount = &icount; }

	address_space_installer &space(int) { return m_installer; }

	bool has_space(int) const { return false; }
	bool has_configured_map(int) const { return false; }

private:
	int *m_icount = nullptr;
	int m_step_count = 0;
	address_space_installer m_installer;
	std::vector<address_map_entry> m_internal_entries;
};

// ======================> device callbacks

// MAME resolves these against the machine's inputs or the wired-up device. The
// harness has neither: an input callback returns its configured default, which
// is how an idle serial line reads as the mark level, and an output callback
// keeps the last value it was handed so the board can inspect the port.
template <int N> class devcb_read8_array;
template <int N> class devcb_write8_array;

class devcb_read8
{
public:
	devcb_read8() = default;
	explicit devcb_read8(device_t &, u8 default_value = 0) : m_default(default_value) {}

	template <int N> using array = devcb_read8_array<N>;

	devcb_read8 &bind() { return *this; }
	void set_value(u8 value) { m_value = value; }

	u8 operator()() const { return m_value.value_or(m_default); }

private:
	u8 m_default = 0;
	std::optional<u8> m_value;
};

class devcb_write8
{
public:
	devcb_write8() = default;
	explicit devcb_write8(device_t &) {}

	template <int N> using array = devcb_write8_array<N>;

	devcb_write8 &bind() { return *this; }

	void operator()(offs_t, u8 data, u8) { m_value = data; }

	// What the last write put on the port, for board wiring.
	std::optional<u8> value() const { return m_value; }

private:
	std::optional<u8> m_value;
};

class devcb_write_line
{
public:
	devcb_write_line() = default;
	explicit devcb_write_line(device_t &) {}

	devcb_write_line &bind() { return *this; }

	void operator()(int state) { m_state = state; }

	int state() const { return m_state; }

private:
	int m_state = CLEAR_LINE;
};

template <int N>
class devcb_read8_array
{
public:
	devcb_read8_array(device_t &device, u8 default_value = 0)
	{
		for (auto &pin : m_pins)
			pin = devcb_read8(device, default_value);
	}

	devcb_read8 &operator[](int index) { return m_pins[index]; }
	devcb_read8 &operator[](size_t index) { return m_pins[index]; }

private:
	devcb_read8 m_pins[N];
};

template <int N>
class devcb_write8_array
{
public:
	explicit devcb_write8_array(device_t &) {}

	devcb_write8 &operator[](int index) { return m_pins[index]; }
	devcb_write8 &operator[](size_t index) { return m_pins[index]; }

private:
	devcb_write8 m_pins[N];
};

#endif // HARNESS_MAME_SHIM_EMU_H
