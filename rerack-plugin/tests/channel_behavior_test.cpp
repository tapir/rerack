#include "EffectEngine.h"
#include "engine_defaults.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
using Signal = std::vector<float>;
struct Pair { Signal left, right; };
constexpr int frames = 65536;

bool verify (int unit, int index, double hostRate, int variant, const Signal& x, const Signal& y,
             const Signal& mean, const Signal& silence)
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
    const bool monoInput = info.layout == RR_INPUT_MONO && info.supportedModes == RR_SINGLE_MODES;
    const bool stereoInput = info.layout == RR_INPUT_STEREO
        && info.supportedModes == (RR_MODE_STEREO | RR_SINGLE_MODES | RR_MODE_SWAP);
    bool ok = (monoInput || stereoInput) && ! channelBadge (info).empty();
    for (int ch = 0; ch < 2; ++ch)
    {
        const WireMask suggested = recommendedRoute (info, ch);
        if (info.input == RR_IN_AVERAGE || info.input == RR_IN_MONO)
            ok = ok && suggested == (ch == 0 ? kWireLL | kWireLR : kWireRL | kWireRR);
        else if (info.input == RR_IN_LEFT || info.input == RR_IN_RIGHT)
            ok = ok && suggested == wireBit (ch, info.input == RR_IN_RIGHT ? 1 : 0);
        else
            ok = ok && suggested == 0;
    }
    const auto render = [&] (const Signal& l, const Signal& r,
                             rr_input_mode mode = RR_MODE_NONE) {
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
    const auto pair = render (x, y);
    const auto same = [&] (const Pair& test) {
        return pair.left == test.left && pair.right == test.right;
    };
    switch (info.input)
    {
        case RR_IN_LEFT: ok = ok && same (render (x, silence, RR_MODE_LEFT)); break;
        case RR_IN_RIGHT: ok = ok && same (render (silence, y, RR_MODE_RIGHT)); break;
        case RR_IN_DUAL:
            ok = ok && pair.left == render (x, silence).left
                    && pair.right == render (silence, y).right;
            break;
        case RR_IN_AVERAGE:
        case RR_IN_SUM:
            ok = ok && same (render (mean, mean)) && same (render (y, x));
            break;
        case RR_IN_MONO: break;
        case RR_IN_FOLD:
        case RR_IN_STEREO:
        case RR_IN_ROLES:
        case RR_IN_HYBRID:
            if (pair.left != silence || pair.right != silence)
                ok = ok && ! same (render (x, silence)) && ! same (render (silence, y));
            break;
    }
    if (info.layout == RR_INPUT_MONO)
    {
        ok = ok && same (render (x, y, info.defaultMode));
        for (auto mode : { RR_MODE_AVERAGE, RR_MODE_LEFT, RR_MODE_RIGHT })
        {
            if (! (info.supportedModes & mode))
                continue;
            const auto& mono = mode == RR_MODE_LEFT ? x : mode == RR_MODE_RIGHT ? y : mean;
            const auto selected = render (x, y, mode);
            const auto reference = render (mono, mono);
            ok = ok && selected.left == reference.left && selected.right == reference.right;
        }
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
            for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0 })
                for (int variant = -1; variant < 2 * getEffectInfo (unit, effect).knobCount; ++variant)
                    failures += ! verify (unit, effect, rate, variant, x, y, mean, silence);
    std::printf ("channel_behavior_test: %d contradictions\n", failures);
    return failures != 0;
}
