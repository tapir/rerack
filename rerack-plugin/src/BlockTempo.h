#pragma once

#include "ChainGraph.h"
#include "NumberText.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

// A block's tempo: it follows the rack's, or keeps one of its own. An Own BPM is saved with the
// project and the presets but is no host parameter, so a DAW cannot automate it.
inline constexpr double kBpmMin = 20.0;
inline constexpr double kBpmMax = 300.0;

struct BlockTempo
{
    bool own = false;
    double bpm = 120.0; // the Own BPM; unused while the block follows
};

// The tempo a block runs at: the rack's tempo from the top bar, or its own.
inline double tempoOf (const BlockTempo& tempo, double rackBpm)
{
    return tempo.own ? std::clamp (tempo.bpm, kBpmMin, kBpmMax) : rackBpm;
}

// "90" or "90.5": the BPM as the chip and the fields show it.
inline std::string formatBpm (double bpm)
{
    char text[32];
    formatNumber (text, sizeof (text), "%.2f", bpm);

    std::string result = text;
    while (! result.empty() && result.back() == '0')
        result.pop_back();

    if (! result.empty() && result.back() == '.')
        result.pop_back();

    return result;
}

// The tempo of each slot, as the state and the preset files hold them.
struct TempoSettings
{
    std::array<BlockTempo, kBlockSlots> slots {};

    bool any() const
    {
        for (const BlockTempo& slot : slots)
            if (slot.own)
                return true;

        return false;
    }
};

// The tempo of every slot: Follow by default, one BPM per slot that left. The editor writes it and
// the audio thread reads it, so each slot is one atomic; NaN is Follow.
class BlockTempos
{
    static_assert (std::atomic<double>::is_always_lock_free,
                   "the audio thread reads a slot's tempo without a lock");

public:
    BlockTempos() { clear(); }

    void clear() noexcept
    {
        for (std::atomic<double>& slot : slots)
            slot.store (std::numeric_limits<double>::quiet_NaN(), std::memory_order_relaxed);
    }

    BlockTempo at (int slot) const noexcept
    {
        if (slot < 0 || slot >= kBlockSlots)
            return {};

        const double bpm = slots[(std::size_t) slot].load (std::memory_order_acquire);
        return std::isfinite (bpm) ? BlockTempo { true, bpm } : BlockTempo {};
    }

    void set (int slot, const BlockTempo& tempo) noexcept
    {
        if (slot < 0 || slot >= kBlockSlots)
            return;

        const double stored = tempo.own ? std::clamp (tempo.bpm, kBpmMin, kBpmMax)
                                        : std::numeric_limits<double>::quiet_NaN();
        slots[(std::size_t) slot].store (stored, std::memory_order_release);
    }

private:
    std::array<std::atomic<double>, kBlockSlots> slots;
};
