#pragma once

#include "EffectCatalog.h"

#include <cstring>
#include <cstdlib>
#include <cstdio>

namespace chain_fixtures
{
struct Fixture
{
    int unit = -1;
    int effect = -1;

    const char* key() const { return getEffectInfo (unit, effect).key; }

    bool valid() const
    {
        return validEffect (unit, effect);
    }

    bool operator== (const Fixture& other) const
    {
        return unit == other.unit && effect == other.effect;
    }
};

inline Fixture find (int unit, const char* key)
{
    const int effect = findEffect (unit, key);
    if (effect >= 0)
        return { unit, effect };

    std::fprintf (stderr, "%s has no test effect %s\n", getUnitName (unit), key);
    std::abort();
}
} // namespace chain_fixtures

#include <rr_plan_fixtures.h>

namespace chain_fixtures
{
inline Fixture sampleForUnit (int unit)
{
    for (const auto& fixture : { equalizer(), reverb(), dualShifter(), hall(), room() })
        if (fixture.unit == unit)
            return fixture;

    return { unit, 0 };
}
} // namespace chain_fixtures
