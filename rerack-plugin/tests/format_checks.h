#pragma once

#include "EffectCatalog.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", label);
    if (!condition)
        ++failures;
}

const KnobDef* findKnob (const char* effectKey, const char* field)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        for (int index = 0; index < getEffectCount (unit); ++index)
        {
            const auto& info = getEffectInfo (unit, index);
            if (std::strcmp (info.key, effectKey) != 0)
                continue;

            for (int knob = 0; knob < info.knobCount; ++knob)
                if (std::strcmp (info.knobs[knob].field, field) == 0)
                    return &info.knobs[knob];
        }
    }

    return nullptr;
}

inline bool shows (const char* effectKey, const char* field, int raw, const char* expected, int linked = 0)
{
    const KnobDef* knob = findKnob (effectKey, field);
    return knob != nullptr && formatKnobValue (*knob, raw, linked) == expected;
}
inline bool reads (const char* effectKey, const char* field, const char* text, int expected, int linked = 0)
{
    const KnobDef* knob = findKnob (effectKey, field);
    return knob != nullptr && parseKnobValue (*knob, text, linked) == expected;
}
} // namespace
