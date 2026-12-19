#include "EffectEngine.h"
#include "engine_defaults.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <vector>

namespace
{
using Signal = std::vector<float>;
struct Pair { Signal left, right; };
constexpr int frames = 65536;

bool verify (int unit, int index, double hostRate, int variant, const Signal& x, const Signal& y,
             const Signal& mean, const Signal& silence, bool& switchesLayout)
{
    const auto& device = getDevice (unit);
    const int native = deviceEffectIndex (unit, index);
    const auto& effect = device.effects[native];
    const auto context = getEngineContext (unit, hostRate);
    const auto rate = context.sample_rate;
    auto values = engineDefaults (effect);
    const rr_channels* initial = device.channels (native, values.data(), rate);
    if (variant >= 0)
    {
        const auto& knob = effect.knobs[variant / 2];
        values[static_cast<std::size_t> (variant / 2)] =
            engineRaw (knob, variant % 2 == 0 ? knob.min : knob.max);
        if (initial == device.channels (native, values.data(), rate))
            return true;
    }
    const rr_channels& info = *device.channels (native, values.data(), rate);
    switchesLayout |= initial->layout != info.layout;
    const bool monoInput = info.layout == RR_INPUT_MONO && info.supportedModes == RR_SINGLE_MODES;
    const bool stereoInput = info.layout == RR_INPUT_STEREO
        && info.supportedModes == (RR_MODE_STEREO | RR_SINGLE_MODES | RR_MODE_SWAP);
    const rr_input_mode fallback = monoInput ? RR_MODE_AVERAGE : RR_MODE_STEREO;
    bool ok = monoInput || stereoInput;
    ok = ok && effectiveWetMode (info, RR_MODE_NONE) == fallback;
    for (auto mode : { RR_MODE_STEREO, RR_MODE_AVERAGE, RR_MODE_LEFT, RR_MODE_RIGHT,
                       RR_MODE_SWAP })
    {
        rr_input_mode expected = mode;
        if (monoInput && (mode == RR_MODE_STEREO || mode == RR_MODE_SWAP))
            expected = RR_MODE_AVERAGE;
        ok = ok && effectiveWetMode (info, mode) == expected;
    }

    const auto render = [&] (const Signal& l, const Signal& r, rr_input_mode mode) {
        Pair result { Signal (frames), Signal (frames) };
        auto engine = createEffectEngine (unit, index);
        engine->prepare (context, values.data(), 500.0);
        ok = ok && engine->isValid();
        for (int i = 0; i < frames; i += 256)
            engine->process (l.data() + i, r.data() + i, result.left.data() + i,
                             result.right.data() + i, 256, mode);
        if (info.output == RR_OUT_MONO)
            ok = ok && result.left == result.right;
        if (info.output == RR_OUT_LEFT)
            ok = ok && result.right == silence;
        if (info.output == RR_OUT_RIGHT)
            ok = ok && result.left == silence;
        return result;
    };
    const auto same = [&] (const Pair& left, const Pair& right) {
        return left.left == right.left && left.right == right.right;
    };

    if (stereoInput)
    {
        const auto pair = render (x, y, RR_MODE_STEREO);
        ok = ok && same (pair, render (x, y, RR_MODE_NONE));
        const auto average = render (x, y, RR_MODE_AVERAGE);
        const auto left = render (x, y, RR_MODE_LEFT);
        const auto right = render (x, y, RR_MODE_RIGHT);
        const auto swapped = render (x, y, RR_MODE_SWAP);
        const auto meanRef = render (mean, mean, RR_MODE_STEREO);
        const auto swappedRef = render (y, x, RR_MODE_STEREO);
        ok = ok && same (average, meanRef)
                && same (left, render (x, x, RR_MODE_STEREO))
                && same (right, render (y, y, RR_MODE_STEREO))
                && same (swapped, swappedRef);

        switch (info.input)
        {
            case RR_IN_LEFT:
                ok = ok && same (pair, render (x, silence, RR_MODE_STEREO));
                break;
            case RR_IN_RIGHT:
                ok = ok && same (pair, render (silence, y, RR_MODE_STEREO));
                break;
            case RR_IN_DUAL:
            {
                const auto onlyLeft = render (x, silence, RR_MODE_STEREO);
                const auto onlyRight = render (silence, y, RR_MODE_STEREO);
                ok = ok && pair.left == onlyLeft.left && pair.right == onlyRight.right;
                break;
            }
            case RR_IN_AVERAGE:
            case RR_IN_SUM:
                ok = ok && same (pair, meanRef) && same (pair, swappedRef);
                break;
            case RR_IN_MONO:
                break;
            case RR_IN_FOLD:
            case RR_IN_STEREO:
            case RR_IN_ROLES:
            case RR_IN_HYBRID:
                if (pair.left != silence || pair.right != silence)
                {
                    const auto onlyLeft = render (x, silence, RR_MODE_STEREO);
                    const auto onlyRight = render (silence, y, RR_MODE_STEREO);
                    ok = ok && ! same (pair, onlyLeft) && ! same (pair, onlyRight);
                }
                break;
        }
    }
    else if (monoInput)
    {
        const auto average = render (x, y, RR_MODE_AVERAGE);
        ok = ok && same (average, render (mean, mean, RR_MODE_NONE));
        ok = ok && same (render (x, y, RR_MODE_NONE), average)
                && same (render (x, y, RR_MODE_STEREO), average)
                && same (render (x, y, RR_MODE_SWAP), average);
        ok = ok && same (render (x, y, RR_MODE_LEFT), render (x, x, RR_MODE_NONE))
                && same (render (x, y, RR_MODE_RIGHT), render (y, y, RR_MODE_NONE));
    }

    if (! ok)
        std::fprintf (stderr, "%s at %u: wet path contradicts %s\n", effect.key, rate, info.detail);
    return ok;
}
} // namespace

int main()
{
    Signal x (frames), y (frames), mean (frames), silence (frames);
    unsigned seed = 59;
    // Leave room for exact averaging before or after 16-bit input quantisation.
    const auto sample = [&] {
        seed = 1664525u * seed + 1013904223u;
        return static_cast<float> (static_cast<int> (seed >> 22) - 512) / 4096.0f;
    };
    for (std::size_t i = 0; i < x.size(); ++i)
    {
        x[i] = sample();
        y[i] = sample();
        mean[i] = (x[i] + y[i]) * 0.5f;
    }
    int failures = 0;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const auto& info = getEffectInfo (unit, effect);
            bool switches = false;
            for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0 })
                for (int variant = -1; variant < 2 * info.knobCount; ++variant)
                    failures += ! verify (unit, effect, rate, variant, x, y, mean, silence, switches);

            const std::string_view key = info.key;
            const bool dynamic = key == "h35k_sweptcombs" || key == "h35k_dualdigiplex"
                                 || key == "h35k_ultratap";
            if (switches != dynamic)
            {
                std::fprintf (stderr, "%s: unexpected input layout coverage\n", info.key);
                ++failures;
            }
        }
    std::printf ("channel_behavior_test: %d contradictions\n", failures);
    return failures != 0;
}
