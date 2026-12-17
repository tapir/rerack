#pragma once

#include "ChainGraph.h"
#include "EffectCatalog.h"

#include <array>
#include <atomic>

inline constexpr float kMeterSilenceDb = -200.0f;
// The scale of a level that is not a unit's: the host's float, down to the floor of a 16-bit file.
inline constexpr int kMeterHost = -1;
inline constexpr float kMeterHostFloorDb = -96.0f;
inline constexpr float kMeterTopDb = 6.0f;
inline constexpr float kMeterFallDbPerSecond = 30.0f;
inline constexpr float kMeterHoldSeconds = 1.5f;

inline int unitResolutionBits (int unit)
{
    return getDevice (unit).resolutionBits;
}

// The level of the least significant bit of the unit's fixed point format, in dBFS.
float unitLsbDb (int unit);

// Where a level sits on a unit's scale, 0 at its floor and 1 at the top: the floor is six dB under
// the least significant bit, so a signal sinking into the resolution is still on the scale.
// kMeterHost has no such bit and a fixed floor.
float meterFraction (float db, int unit);

float peakToDb (float peak);

// The largest magnitude of the samples, NaN if any sample is, so a clip test sees it.
float peakOf (const float* samples, int frames) noexcept;

// What the audio thread publishes about one place in a block: the peak of each channel since the
// last take, and whether a sample ever reached full scale since the latch was cleared.
class MeterSide
{
public:
    MeterSide() noexcept { reset(); }

    void note (float left, float right) noexcept;
    float take (int channel) noexcept;
    bool clipped (std::size_t channel) const noexcept
    {
        return clips[channel].load (std::memory_order_relaxed);
    }
    bool clipped() const noexcept { return clipped (0) || clipped (1); }
    void clearClip() noexcept
    {
        for (auto& clip : clips)
            clip.store (false, std::memory_order_relaxed);
    }
    void reset() noexcept;

private:
    std::array<std::atomic<float>, 2> peaks;
    std::array<std::atomic<bool>, 2> clips;
};

// The meters of one block: what its effect receives and what the block passes on.
struct BlockMeter
{
    MeterSide in;
    MeterSide out;

    void reset() noexcept
    {
        in.reset();
        out.reset();
    }
};

// One channel's display: the level falls steadily from its peaks, and the hold stays at the highest
// peak for a while, then falls the same way.
struct PeakTrace
{
    float levelDb = kMeterSilenceDb;
    float holdDb = kMeterSilenceDb;
    float holdAge = 0.0f;

    // peak is the linear peak since the last update. Returns whether the trace moved.
    bool update (float peak, float seconds) noexcept;
};

struct SideView
{
    std::array<PeakTrace, 2> traces;
    std::array<bool, 2> clips {};
    bool clipped = false;
};

struct BlockView
{
    SideView in;
    SideView out;
};

// The meters of every slot, with the editor's traces of them. The audio thread writes the meters;
// the main thread polls them at the editor's frame rate.
class MeterBank
{
public:
    static constexpr int kIn = 0;
    static constexpr int kOut = 1;
    // The slot after the blocks' is the master section's: its In is what the chain receives and its
    // Out what the host gets.
    static constexpr int kMaster = kBlockSlots;

    BlockMeter* meter (int slot) noexcept { return &meters[(std::size_t) slot]; }
    const BlockView& view (int slot) const noexcept { return views[(std::size_t) slot]; }

    // Returns whether any trace or latch changed.
    bool poll (float seconds) noexcept;
    void reset (int slot) noexcept;
    void clear (int slot, int side) noexcept;

private:
    std::array<BlockMeter, kBlockSlots + 1> meters;
    std::array<BlockView, kBlockSlots + 1> views;
};
