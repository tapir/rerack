#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <string_view>
#include <locale.h>

// A host sets the locale of the process, and where it writes numbers with a comma printf gives
// "70,5" and strtod stops at the point of "70.5". Every number this plugin reads from text or
// writes as text goes through these two, which use a point in any locale.
namespace numbertext
{
// The calling thread reads and writes numbers as the "C" locale does while one of these lives.
class ScopedCLocale
{
public:
    ScopedCLocale() noexcept : previous (uselocale (cLocale())) {}
    ~ScopedCLocale() { uselocale (previous); }

    ScopedCLocale (const ScopedCLocale&) = delete;
    ScopedCLocale& operator= (const ScopedCLocale&) = delete;

private:
    // No locale object leaves uselocale with nothing to switch to, and the thread's own stays.
    static locale_t cLocale() noexcept
    {
        struct Owned
        {
            locale_t handle = newlocale (LC_ALL_MASK, "C", (locale_t) 0);

            ~Owned()
            {
                if (handle != (locale_t) 0)
                    freelocale (handle);
            }
        };

        static const Owned locale;
        return locale.handle;
    }

    locale_t previous;
};
} // namespace numbertext

// strtod with a point for the decimal mark.
inline double parseNumber (const char* text, char** end = nullptr) noexcept
{
    const numbertext::ScopedCLocale guard;
    return std::strtod (text, end);
}

inline double parseField (const char* text, std::string_view unit) noexcept
{
    if (! text)
        return std::nan ("");

    char* end = nullptr;
    const double value = parseNumber (text, &end);
    if (end == text || ! std::isfinite (value))
        return std::nan ("");

    constexpr auto space = " \t\r\n";
    const std::string_view suffix (end);
    const auto start = suffix.find_first_not_of (space);
    if (start != suffix.npos && suffix.substr (start, suffix.find_last_not_of (space) - start + 1) != unit)
        return std::nan ("");
    return value;
}

// snprintf with a point for the decimal mark.
#if defined(__GNUC__)
__attribute__ ((format (printf, 3, 4)))
#endif
inline int formatNumber (char* text, std::size_t size, const char* format, ...) noexcept
{
    const numbertext::ScopedCLocale guard;

    va_list arguments;
    va_start (arguments, format);
    const int length = std::vsnprintf (text, size, format, arguments);
    va_end (arguments);
    return length;
}
