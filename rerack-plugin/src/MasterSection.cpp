#include "MasterSection.h"

#include <algorithm>
#include <cmath>

void MasterSection::prepare (double hostRate, int maxFrames)
{
    glideFrames = std::max (1, (int) std::lround (hostRate * kGlideSeconds));
    dryLeft.assign ((std::size_t) std::max (1, maxFrames), 0.0f);
    dryRight.assign (dryLeft.size(), 0.0f);
    setSettings (settings, false);
}

void MasterSection::setSettings (const StereoStrip& next, bool glide) noexcept
{
    for (std::size_t ch = 0; ch < gains.size(); ++ch)
        if (! glide || settings.channels[ch] != next.channels[ch])
            gains[ch].set (next.channels[ch], glide, glideFrames);
    settings = next;
}

void MasterSection::process (ChainPlan* plan, float* left, float* right, int frames,
                             MeterSide& inputMeter) noexcept
{
    if (plan == nullptr)
        return;

    const int capacity = (int) dryLeft.size();

    for (int start = 0; start < frames; start += capacity)
    {
        const int count = std::min (capacity, frames - start);
        float* const chunkLeft = left + start;
        float* const chunkRight = right + start;

        for (int i = 0; i < count; ++i)
        {
            chunkLeft[i] *= nextGain (gains[0].input);
            chunkRight[i] *= nextGain (gains[1].input);
        }

        inputMeter.note (peakOf (chunkLeft, count), peakOf (chunkRight, count));

        std::copy_n (chunkLeft, count, dryLeft.data());
        std::copy_n (chunkRight, count, dryRight.data());
        plan->delayDry (dryLeft.data(), dryRight.data(), count);
        plan->process (chunkLeft, chunkRight, count);

        for (std::size_t ch = 0; ch < gains.size(); ++ch)
        {
            float* const chunk = ch == 0 ? chunkLeft : chunkRight;
            const auto& original = ch == 0 ? dryLeft : dryRight;
            for (int i = 0; i < count; ++i)
            {
                const float wet = nextGain (gains[ch].wet);
                const float dry = nextGain (gains[ch].dry);
                // A muted wet path may contain non-finite samples.
                chunk[i] = (wet != 0.0f ? wet * chunk[i] : 0.0f) + dry * original[(std::size_t) i];
            }
        }
    }
}
