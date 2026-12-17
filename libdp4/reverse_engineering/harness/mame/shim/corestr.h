// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Stand-in for MAME's src/lib/util/corestr.h. Provides only the two formatting
// helpers the extracted ES5510 core uses.

#ifndef HARNESS_MAME_SHIM_CORESTR_H
#define HARNESS_MAME_SHIM_CORESTR_H

#pragma once

#include <cstdarg>
#include <cstdio>
#include <ostream>
#include <string>

namespace util {

inline std::string string_format(const char *fmt, ...)
{
	char buffer[256];
	va_list args;
	va_start(args, fmt);
	std::vsnprintf(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	return buffer;
}

// MAME forwards these to std::format; the ES5510 call sites are plain printf
// specifiers and one runtime format string, so vsnprintf covers them.
inline void stream_format(std::ostream &stream, const char *fmt, ...)
{
	char buffer[256];
	va_list args;
	va_start(args, fmt);
	std::vsnprintf(buffer, sizeof(buffer), fmt, args);
	va_end(args);
	stream << buffer;
}

} // namespace util

#endif // HARNESS_MAME_SHIM_CORESTR_H
