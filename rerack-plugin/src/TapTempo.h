#pragma once

#include <array>
#include <cstddef>

// Averages the last four tap intervals into a BPM. A gap over two seconds, or a tap that does not
// come after the last one, starts a new count with that tap.
class TapTempo
{
public:
    static constexpr double kResetSeconds = 2.0;
    static constexpr int kIntervals = 4;

    // The BPM after a tap at `seconds` on a monotonic clock, or 0 while that tap is the first.
    double tap (double seconds)
    {
        if (taps > 0 && (seconds <= last || seconds - last > kResetSeconds))
            taps = 0;

        if (taps > 0)
            intervals[(std::size_t) ((taps - 1) % kIntervals)] = seconds - last;

        last = seconds;
        ++taps;
        if (taps < 2)
            return 0.0;

        const int count = taps - 1 < kIntervals ? taps - 1 : kIntervals;
        double sum = 0.0;
        for (int i = 0; i < count; ++i)
            sum += intervals[(std::size_t) i];

        return 60.0 * count / sum;
    }

private:
    std::array<double, kIntervals> intervals {};
    double last = 0.0;
    int taps = 0;
};
