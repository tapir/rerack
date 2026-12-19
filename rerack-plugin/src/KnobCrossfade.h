#pragma once

#include "EffectEngine.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

class KnobCrossfade
{
public:
    // A knob's curve is 15 ms at sampleRate, the rate of the frames render() is given; maxFrames is
    // the longest block one render call covers. A block whose alignment fades over longer gives
    // alignFrames, the length of that curve.
    void prepare (double sampleRate, int maxFrames, std::size_t alignFrames = 0)
    {
        const auto frames = static_cast<std::size_t> (std::max (2L, std::lround (0.015 * sampleRate)));
        const auto capacity = std::max (frames, static_cast<std::size_t> (std::max (0, maxFrames)));
        oldLeft.resize (capacity);
        oldRight.resize (capacity);
        fillCurve (knobWeight, frames);
        fillCurve (alignWeight, alignFrames > frames ? alignFrames : 0);
        reset();
    }

    void reset()
    {
        alignFade = false;
        position = knobWeight.size();
    }

    bool active() const { return position < curve().size(); }
    int remaining() const { return (int) (curve().size() - position); }

    // Fades from the live engine's state as it is now, which the shadow carries on from, to what
    // the caller does to the live engine next.
    void startAlign (IEngine& live, IEngine& shadow)
    {
        live.snapshotTo (shadow);
        alignFade = ! alignWeight.empty();
        position = 0;
    }

    template <typename SnapshotPath>
    bool update (IEngine& live, IEngine& shadow, const int* values, double beatMs, bool enabled,
                 SnapshotPath snapshotPath, bool inputChanged = false)
    {
        // Let an active fade finish even if De-pop is switched off mid-fade.
        if (active() || (! inputChanged && ! live.hasUpdate (values, beatMs)))
            return false;

        if (enabled && live.isValid())
        {
            live.snapshotTo (shadow);
            snapshotPath();
            alignFade = false;
            position = 0;
        }

        live.update (values, beatMs);
        return true;
    }

    // Fades the block's output along the curve, from the shadow engine's output to the live one's.
    // The live render comes last, so it reads the input the old one did.
    template <typename RenderLive, typename RenderOld>
    void render (float* outLeft, float* outRight, int frames, RenderLive renderLive,
                 RenderOld renderOld)
    {
        const auto count = static_cast<int> (
            std::min (static_cast<std::size_t> (frames), curve().size() - position));

        if (count > 0)
        {
            std::copy_n (outLeft, count, oldLeft.begin());
            std::copy_n (outRight, count, oldRight.begin());
            renderOld (oldLeft.data(), oldRight.data(), count);
        }

        // The exact path sees the same DSP block boundaries even when the fade ends mid-block.
        renderLive (outLeft, outRight, frames);

        for (int i = 0; i < count; ++i, ++position)
        {
            const auto index = static_cast<std::size_t> (i);

            if (position == 0)
            {
                outLeft[i] = oldLeft[0];
                outRight[i] = oldRight[0];
            }
            else if (position + 1 < curve().size())
            {
                const float weight = curve()[position];
                outLeft[i] += weight * (oldLeft[index] - outLeft[i]);
                outRight[i] += weight * (oldRight[index] - outRight[i]);
            }
        }
    }

private:
    static void fillCurve (std::vector<float>& weight, std::size_t frames)
    {
        constexpr double pi = 3.14159265358979323846;
        weight.resize (frames);
        for (std::size_t i = 0; i < frames; ++i)
            weight[i] = static_cast<float> (0.5 + 0.5 * std::cos (pi * double (i) / double (frames - 1)));
    }

    const std::vector<float>& curve() const { return alignFade ? alignWeight : knobWeight; }

    std::vector<float> knobWeight, alignWeight;
    std::vector<float> oldLeft, oldRight;
    std::size_t position = 0;
    bool alignFade = false;
};
