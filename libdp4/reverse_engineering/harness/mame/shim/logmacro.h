// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Stand-in for MAME's src/emu/logmacro.h. Debug logging is compiled but never
// emitted: the arguments are still evaluated by the compiler, so the helper
// functions they call are not left unused.

#ifndef HARNESS_MAME_SHIM_LOGMACRO_H
#define HARNESS_MAME_SHIM_LOGMACRO_H

#pragma once

#ifndef VERBOSE
#define VERBOSE 0
#endif

#ifndef LOG_GENERAL
#define LOG_GENERAL (1U << 0)
#endif

namespace harness_log {

template <typename... T>
inline void discard(T &&...) noexcept
{
}

} // namespace harness_log

#define LOGMASKED(mask, ...) do { if (VERBOSE & (mask)) harness_log::discard(__VA_ARGS__); } while (false)

#define LOG(...) LOGMASKED(LOG_GENERAL, __VA_ARGS__)

#endif // HARNESS_MAME_SHIM_LOGMACRO_H
