#include "LevelMeter.h"

#include <algorithm>
#include <cmath>

float unitLsbDb (int unit)
{
    return -20.0f * std::log10 (std::ldexp (1.0f, unitResolutionBits (unit) - 1));
}

float meterFraction (float db, int unit)
{
    const float floorDb = unit == kMeterHost ? kMeterHostFloorDb : unitLsbDb (unit) - 6.0f;
    return std::clamp ((db - floorDb) / (kMeterTopDb - floorDb), 0.0f, 1.0f);
}

float peakOf (const float* samples, int frames) noexcept
{
    float peak = 0.0f;
    for (int i = 0; i < frames; ++i)
    {
        const float magnitude = std::abs (samples[i]);
        peak = magnitude > peak || magnitude != magnitude ? magnitude : peak;
    }

    return peak;
}

float peakToDb (float peak)
{
    if (! (peak > 0.0f))
        return kMeterSilenceDb;

    return std::clamp (20.0f * std::log10 (peak), kMeterSilenceDb, 60.0f);
}

// The audio thread is the only writer of a peak and the editor the only one that takes it, so a
// plain load and store is enough: a store that lands after a take is the next interval's peak.
void MeterSide::note (float left, float right) noexcept
{
    const float values[2] { left, right };

    for (std::size_t channel = 0; channel < 2; ++channel)
    {
        // Not less than 1.0 also catches a NaN, which no comparison orders.
        if (! (values[channel] < 1.0f))
            clips[channel].store (true, std::memory_order_relaxed);

        if (values[channel] > peaks[channel].load (std::memory_order_relaxed))
            peaks[channel].store (values[channel], std::memory_order_relaxed);
    }
}

float MeterSide::take (int channel) noexcept
{
    return peaks[(std::size_t) channel].exchange (0.0f, std::memory_order_relaxed);
}

void MeterSide::reset() noexcept
{
    for (std::atomic<float>& peak : peaks)
        peak.store (0.0f, std::memory_order_relaxed);

    clearClip();
}

bool PeakTrace::update (float peak, float seconds) noexcept
{
    const float before = levelDb;
    const float heldBefore = holdDb;
    const float db = peakToDb (peak);
    const float fall = kMeterFallDbPerSecond * seconds;

    levelDb = std::max (db, std::max (levelDb - fall, kMeterSilenceDb));

    if (db >= holdDb)
    {
        holdDb = db;
        holdAge = 0.0f;
    }
    else
    {
        holdAge += seconds;
        if (holdAge >= kMeterHoldSeconds)
            holdDb = std::max (levelDb, std::max (holdDb - fall, kMeterSilenceDb));
    }

    return levelDb != before || holdDb != heldBefore;
}

bool MeterBank::poll (float seconds) noexcept
{
    bool changed = false;

    for (std::size_t slot = 0; slot < meters.size(); ++slot)
    {
        BlockMeter& meter = meters[slot];
        BlockView& view = views[slot];

        const std::array<std::pair<MeterSide*, SideView*>, 2> sides { { { &meter.in, &view.in },
                                                                       { &meter.out, &view.out } } };
        for (const auto& [side, shown] : sides)
        {
            for (int channel = 0; channel < 2; ++channel)
                changed = shown->traces[(std::size_t) channel].update (side->take (channel), seconds)
                          || changed;

            const std::array<bool, 2> clips { side->clipped (0), side->clipped (1) };
            changed = changed || clips != shown->clips;
            shown->clips = clips;
            shown->clipped = clips[0] || clips[1];
        }
    }

    return changed;
}

void MeterBank::reset (int slot) noexcept
{
    meters[(std::size_t) slot].reset();
    views[(std::size_t) slot] = BlockView {};
}

void MeterBank::clear (int slot, int side) noexcept
{
    MeterSide& meter = side == kIn ? meters[(std::size_t) slot].in : meters[(std::size_t) slot].out;
    SideView& shown = side == kIn ? views[(std::size_t) slot].in : views[(std::size_t) slot].out;

    meter.clearClip();
    shown.clips = {};
    shown.clipped = false;

    for (PeakTrace& trace : shown.traces)
    {
        trace.holdDb = trace.levelDb;
        trace.holdAge = 0.0f;
    }
}
