#pragma once

#include "EffectEngine.h"
#include "engine_defaults.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

namespace tempo_test_helpers
{
inline constexpr double kHostRate = 48000.0;
inline constexpr int kBlock = 256;
inline constexpr int kFrames = 48000;

inline bool endsWith (const char* text, const char* tail)
{
    const std::size_t length = std::strlen (text);
    const std::size_t size = std::strlen (tail);
    return length >= size && std::strcmp (text + length - size, tail) == 0;
}

inline auto defaultsOf (const EffectInfo& info) { return engineDefaults (info); }

// Every knob whose field `matches` set to `raw`; the count of them.
template <typename Matches>
inline int setKnobs (const EffectInfo& info, std::array<int, kMaxKnobs>& values, int raw,
                     Matches matches)
{
    int count = 0;
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (matches (info.knobs[knob].field))
        {
            values[(std::size_t) knob] = raw;
            ++count;
        }

    return count;
}

inline bool isTempoKnob (const char* field) { return std::strncmp (field, "tempo", 5) == 0; }
inline bool isBpmDivision (const char* field) { return endsWith (field, "_bpm"); }

// A second of the effect's output for a steady noise, both channels.
inline std::vector<float> render (int unit, int effect, const std::array<int, kMaxKnobs>& values,
                                  double beatMs)
{
    const EngineContext context = getEngineContext (unit, kHostRate);
    auto engine = createEffectEngine (unit, effect);
    std::vector<float> out;
    if (engine == nullptr)
        return out;

    engine->prepare (context, values.data(), beatMs);

    std::vector<float> inLeft ((std::size_t) kBlock), inRight ((std::size_t) kBlock);
    std::vector<float> outLeft ((std::size_t) kBlock), outRight ((std::size_t) kBlock);
    unsigned seed = 0x2545f491u;

    for (int done = 0; done < kFrames; done += kBlock)
    {
        for (int i = 0; i < kBlock; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            inLeft[(std::size_t) i] = 0.25f * ((float) (seed >> 8) / 8388608.0f - 1.0f);
            seed = seed * 1664525u + 1013904223u;
            inRight[(std::size_t) i] = 0.25f * ((float) (seed >> 8) / 8388608.0f - 1.0f);
        }

        engine->process (inLeft.data(), inRight.data(), outLeft.data(), outRight.data(), kBlock);
        out.insert (out.end(), outLeft.begin(), outLeft.end());
        out.insert (out.end(), outRight.begin(), outRight.end());
    }

    return out;
}

// Whether the engine reads the beat it is handed at all.
inline bool takesBeat (int unit, int effect)
{
    const EffectInfo& info = getEffectInfo (unit, effect);
    const EngineContext context = getEngineContext (unit, kHostRate);
    const auto values = defaultsOf (info);
    auto engine = createEffectEngine (unit, effect);
    if (engine == nullptr)
        return false;

    engine->prepare (context, values.data(), 500.0);
    return engine->hasUpdate (values.data(), 300.0);
}

inline std::array<int, kMaxKnobs> knobsOf (int unit, int effect)
{
    std::array<int, kMaxKnobs> values {};
    const EffectInfo& info = getEffectInfo (unit, effect);
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = info.knobs[knob].def;

    return values;
}

inline int knobByField (int unit, int effect, const char* field)
{
    const EffectInfo& info = getEffectInfo (unit, effect);
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (std::strcmp (info.knobs[knob].field, field) == 0)
            return knob;

    return -1;
}
} // namespace tempo_test_helpers
