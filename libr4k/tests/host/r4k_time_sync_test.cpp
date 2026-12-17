#include "EffectCatalog.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <cstdio>
#include <string>

namespace
{
using namespace time_sync_test_helpers;

int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

void testKinds()
{
    check (kindOf (kUnitR4000, "r4k_vss4", "Decay") == SyncKind::Length, "an R4000 decay is a time");
    check (kindOf (kUnitR4000, "r4k_vss4", "Mod Rate") == SyncKind::None, "a speed factor has no period");
}

void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int effect = 0; effect < getEffectCount (kUnitR4000); ++effect)
    {
        const EffectInfo& info = getEffectInfo (kUnitR4000, effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const SyncKind kind = syncKindOf (info, knob);
            if (kind == SyncKind::Length)
                ++lengths;
            else if (kind == SyncKind::Rate)
                ++rates;
        }
    }

    check (lengths == 15, "the R4000 catalog holds 15 time knobs, not " + std::to_string (lengths));
    check (rates == 0, "the R4000 catalog holds 0 rate knobs, not " + std::to_string (rates));
}

void testNotesToValues()
{
    bool clamped = false;
    const int raw = rawAt (kUnitR4000, "r4k_nonlin2", "Hold", parseSyncNote ("1/32T"), 600.0, 0, clamped);
    check (clamped && raw == 10, "a note shorter than the knob reaches stops at its bottom and says so");
}
} // namespace

int main()
{
    testKinds();
    testTables();
    testNotesToValues();

    if (failures != 0)
    {
        std::printf ("r4k_time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("r4k_time_sync_test: PASS\n");
    return 0;
}
