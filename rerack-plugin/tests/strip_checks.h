#pragma once

#include "BlockStrip.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
constexpr double kNoBeat = std::numeric_limits<double>::quiet_NaN();
constexpr int kChunk = 256;
// Long enough for the longest default delay to come back at every device rate.
constexpr int kWarmup = 1 << 17;
constexpr int kCompared = 1 << 14;

int failures = 0;

void check (bool condition, const std::string& label)
{
    if (!condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

struct Stereo
{
    std::vector<float> left, right;

    explicit Stereo (int frames) : left ((std::size_t) frames, 0.0f), right ((std::size_t) frames, 0.0f) {}
};

// Quiet enough that the loudest level a converted knob can ask for stays clear
// of clipping.
Stereo noise (int frames, bool centred)
{
    Stereo signal (frames);
    uint32_t seed = 0x1234567u;
    const auto next = [&seed]
    {
        seed = seed * 1664525u + 1013904223u;
        return (float) ((double) (seed >> 8) / 16777216.0 - 0.5) * 0.2f;
    };

    for (int i = 0; i < frames; ++i)
    {
        signal.left[(std::size_t) i] = next();
        signal.right[(std::size_t) i] = centred ? signal.left[(std::size_t) i] : next();
    }

    return signal;
}

Stereo render (int unit, int effect, unsigned rate, const std::array<int, kMaxKnobs>& values,
               const Stereo& input)
{
    const EngineContext context { rate };

    auto engine = createEffectEngine (unit, effect);
    engine->prepare (context, values.data(), kNoBeat);

    // The hardware mix knobs see the native connectors, before plugin wet input selection.
    const auto* channels = getDevice (unit).channels (deviceEffectIndex (unit, effect), values.data(), rate);
    Stereo output ((int) input.left.size());
    for (std::size_t at = 0; at < input.left.size(); at += kChunk)
    {
        const int count = (int) std::min ((std::size_t) kChunk, input.left.size() - at);
        engine->process (input.left.data() + at, input.right.data() + at, output.left.data() + at,
                         output.right.data() + at, count, channels->defaultMode);
    }

    return output;
}

// The strip's render of the effect with its level and mix knobs fixed.
Stereo renderStrip (int unit, int effect, unsigned rate, const std::array<int, kMaxKnobs>& values,
                    const Stereo& input)
{
    const EffectInfo& info = getEffectInfo (unit, effect);
    std::array<int, kMaxKnobs> pinned{};
    for (int knob = 0; knob < info.knobCount; ++knob)
        pinned[(std::size_t) knob] = engineRaw (info.knobs[knob], values[(std::size_t) knob]);

    const auto strip = nativeStereoStrip (unit, effect, values.data());
    const auto l = stripGains (strip.channels[0]);
    const auto r = stripGains (strip.channels[1]);
    const auto& device = getDevice (unit);
    const float polarity = device.invertDry ? -1.0f : 1.0f;

    Stereo gained ((int) input.left.size());
    for (std::size_t i = 0; i < input.left.size(); ++i)
    {
        gained.left[i] = l.input * input.left[i];
        gained.right[i] = r.input * input.right[i];
    }

    Stereo output = render (unit, effect, rate, pinned, gained);
    // This oracle reconstructs the hardware mixer, not the plugin's compensated dry path.
    const std::size_t lagLeft = (std::size_t) info.nativeDryDelay[0];
    const std::size_t lagRight = (std::size_t) info.nativeDryDelay[1];

    for (std::size_t i = 0; i < output.left.size(); ++i)
    {
        const float dryLeft = i >= lagLeft ? gained.left[i - lagLeft] : 0.0f;
        const float dryRight = i >= lagRight ? gained.right[i - lagRight] : 0.0f;
        output.left[i] = l.wet * output.left[i] + polarity * l.dry * dryLeft;
        output.right[i] = r.wet * output.right[i] + polarity * r.dry * dryRight;
    }

    return output;
}

double energy (const Stereo& signal)
{
    double sum = 0.0;
    for (std::size_t i = kWarmup; i < signal.left.size(); ++i)
        sum += (double) signal.left[i] * signal.left[i] + (double) signal.right[i] * signal.right[i];

    return sum;
}

// How far the strip's render is from the knobs', in dB against the louder of
// what the knobs give and the input: a device's fixed-point output keeps its
// own noise floor however low its level.
double residualDb (const Stereo& input, const Stereo& expected, const Stereo& actual)
{
    Stereo difference ((int) expected.left.size());
    for (std::size_t i = 0; i < expected.left.size(); ++i)
    {
        difference.left[i] = expected.left[i] - actual.left[i];
        difference.right[i] = expected.right[i] - actual.right[i];
    }

    return 10.0 * std::log10 (energy (difference) / std::max (energy (expected), energy (input)) + 1.0e-300);
}

bool hasFixedField (const EffectInfo& info)
{
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (info.knobs[knob].fixed && info.knobs[knob].rawOffset != kHostKnob)
            return true;

    return false;
}

struct StripCase
{
    double toleranceDb;
    bool centred = false;
    const char* pinned = nullptr;
    const char* alternate = nullptr;
    unsigned maxRate = 0;
};

std::vector<std::array<int, kMaxKnobs>> settingsOf (const EffectInfo& info, StripCase policy)
{
    std::array<int, kMaxKnobs> defaults{};
    for (int knob = 0; knob < info.knobCount; ++knob)
        defaults[(std::size_t) knob] = info.knobs[knob].def;

    std::vector<std::array<int, kMaxKnobs>> settings{ defaults };

    for (const double part : { 0.3, 0.6, 0.85 })
    {
        std::array<int, kMaxKnobs> values = defaults;
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const KnobDef& def = info.knobs[knob];
            if (def.fixed && def.kind == RR_INT && def.rawOffset != kHostKnob
                && (!policy.pinned || std::strcmp (def.field, policy.pinned) != 0))
                values[(std::size_t) knob] =
                    def.min + (int) std::lround (part * (double) (def.max - def.min));
        }

        settings.push_back (values);
    }

    // An effect with a second direct path takes a setting with that path switched
    // on.
    std::array<int, kMaxKnobs> post = settings[2];
    bool alternate = false;
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (policy.alternate && std::strcmp (info.knobs[knob].field, policy.alternate) == 0)
        {
            post[(std::size_t) knob] = 1;
            alternate = true;
        }

    if (alternate)
        settings.push_back (post);

    return settings;
}

template <class Policy> void testNativeKnobs (int unit, Policy policyOf)
{
    int effects = 0;
    double worst = -std::numeric_limits<double>::infinity();

    std::vector<unsigned> rates;
    for (const double host : { 44100.0, 48000.0, 96000.0 })
    {
        const unsigned rate = getEngineContext (unit, host).sample_rate;
        if (std::find (rates.begin(), rates.end(), rate) == rates.end())
            rates.push_back (rate);
    }

    for (int effect = 0; effect < getEffectCount (unit); ++effect)
    {
        const EffectInfo& info = getEffectInfo (unit, effect);
        if (!hasFixedField (info))
            continue;

        ++effects;
        const StripCase policy = policyOf (info);
        const Stereo input = noise (kWarmup + kCompared, policy.centred);

        for (const unsigned rate : rates)
        {
            if (policy.maxRate && rate > policy.maxRate)
                continue;

            int index = 0;
            for (const std::array<int, kMaxKnobs>& values : settingsOf (info, policy))
            {
                const double residual = residualDb (input, render (unit, effect, rate, values, input),
                                                    renderStrip (unit, effect, rate, values, input));
                worst = std::max (worst, residual);

                const auto strip = nativeStereoStrip (unit, effect, values.data()).channels[0];
                char label[192];
                std::snprintf (label, sizeof (label),
                               "%s at %u Hz, setting %d: the strip (%.1f dB, %.1f %%, %.1f dB) is "
                               "%.1f dB off the effect's own knobs",
                               info.key, rate, index, strip.inputDb, strip.mix, strip.outputDb, residual);
                // A level below the Output's range rounds to Off, which keeps that far
                // down.
                const double tolerance =
                    strip.outputDb <= kStripOutputMin ? kStripOutputMin : policy.toleranceDb;
                check (residual <= tolerance, label);
                ++index;
            }
        }
    }

    std::printf ("  %s: %d effects with level or mix knobs, worst residual %.1f dB\n", getUnitName (unit),
                 effects, worst);
}
} // namespace
