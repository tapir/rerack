#pragma once

#include "EffectCatalog.h"

#include <array>
#include <cstddef>

inline std::array<int, kMaxKnobs> engineDefaults (const EffectInfo& info)
{
    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = engineRaw (info.knobs[knob], info.knobs[knob].def);
    return values;
}
