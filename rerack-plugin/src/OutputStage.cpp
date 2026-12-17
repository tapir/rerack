#include "OutputStage.h"

#include <algorithm>
#include <cmath>

namespace
{
bool allFinite (const float* samples, int frames) noexcept
{
    bool finite = true;
    for (int i = 0; i < frames; ++i)
        finite = finite && std::isfinite (samples[i]);

    return finite;
}
} // namespace

bool zeroNonFinite (float* samples, int frames) noexcept
{
    bool wrote = false;
    for (int i = 0; i < frames; ++i)
    {
        if (! std::isfinite (samples[i]))
        {
            samples[i] = 0.0f;
            wrote = true;
        }
    }

    return wrote;
}

void OutputStage::prepare (double hostRate)
{
    lookaheadFrames = std::max (1, (int) std::lround (hostRate * kLookaheadSeconds));
    fadeFrames = std::max (1, (int) std::lround (hostRate * kFadeSeconds));
    releaseStep = 1.0 - std::exp (-1.0 / (kReleaseSeconds * hostRate));

    const std::size_t window = (std::size_t) lookaheadFrames + 1;
    delayLeft.assign ((std::size_t) lookaheadFrames, 0.0f);
    delayRight.assign ((std::size_t) lookaheadFrames, 0.0f);
    // One more than the window: the new index goes in before the oldest expires.
    minValues.assign (window + 1, 1.0f);
    minIndices.assign (window + 1, 0);
    averageRing.assign (window, 1.0f);

    reset();
}

void OutputStage::reset() noexcept
{
    std::fill (delayLeft.begin(), delayLeft.end(), 0.0f);
    std::fill (delayRight.begin(), delayRight.end(), 0.0f);
    std::fill (averageRing.begin(), averageRing.end(), 1.0f);

    delayPosition = 0;
    minHead = 0;
    minCount = 0;
    frameIndex = 0;
    averageSum = (double) averageRing.size();
    averagePosition = 0;
    gain = 1.0;
    fadePosition = fadeFrames;
}

bool OutputStage::process (float* left, float* right, int frames, bool limit) noexcept
{
    if (! allFinite (left, frames) || ! allFinite (right, frames))
    {
        std::fill_n (left, frames, 0.0f);
        std::fill_n (right, frames, 0.0f);
        reset();
        fadePosition = 0;
        return true;
    }

    if (limit)
        limitFrames (left, right, frames);

    for (int i = 0; i < frames && fadePosition < fadeFrames; ++i, ++fadePosition)
    {
        const float fade = (float) fadePosition / (float) fadeFrames;
        left[i] *= fade;
        right[i] *= fade;
    }

    return false;
}

void OutputStage::limitFrames (float* left, float* right, int frames) noexcept
{
    const int window = lookaheadFrames + 1;
    const int capacity = window + 1;

    for (int i = 0; i < frames; ++i)
    {
        const float peak = std::max (std::abs (left[i]), std::abs (right[i]));
        const float needed = peak > kCeiling ? kCeiling / peak : 1.0f;

        while (minCount > 0)
        {
            const int back = (minHead + minCount - 1) % capacity;
            if (minValues[(std::size_t) back] < needed)
                break;

            --minCount;
        }

        const int slot = (minHead + minCount) % capacity;
        minValues[(std::size_t) slot] = needed;
        minIndices[(std::size_t) slot] = frameIndex;
        ++minCount;

        if (minIndices[(std::size_t) minHead] + window <= frameIndex)
        {
            minHead = (minHead + 1) % capacity;
            --minCount;
        }

        const float floorGain = minValues[(std::size_t) minHead];
        float& ring = averageRing[(std::size_t) averagePosition];
        averageSum += (double) floorGain - (double) ring;
        ring = floorGain;
        averagePosition = (averagePosition + 1) % window;

        gain = std::min (averageSum / (double) window, gain + (1.0 - gain) * releaseStep);
        const float applied = (float) gain;

        const std::size_t at = (std::size_t) delayPosition;
        const float outLeft = delayLeft[at] * applied;
        const float outRight = delayRight[at] * applied;
        delayLeft[at] = left[i];
        delayRight[at] = right[i];
        delayPosition = (delayPosition + 1) % lookaheadFrames;

        // Rounding can leave a product a ulp over the ceiling.
        left[i] = std::clamp (outLeft, -kCeiling, kCeiling);
        right[i] = std::clamp (outRight, -kCeiling, kCeiling);
        ++frameIndex;
    }
}
