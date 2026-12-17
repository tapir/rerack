#include "EffectCatalog.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <array>
#include <cmath>
#include <cstdint>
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
    check (kindOf (kUnitIntellifex, "ifx_delay", "Dly Time 1") == SyncKind::Length, "an Intellifex delay time");
    check (kindOf (kUnitIntellifex, "ifx_chorus8", "Rate 1") == SyncKind::Rate, "an Intellifex voice rate is a rate");
}

void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int effect = 0; effect < getEffectCount (kUnitIntellifex); ++effect)
    {
        const EffectInfo& info = getEffectInfo (kUnitIntellifex, effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const SyncKind kind = syncKindOf (info, knob);
            if (kind == SyncKind::Length)
                ++lengths;
            else if (kind == SyncKind::Rate)
                ++rates;
        }
    }

    check (lengths == 32, "the Intellifex catalog holds 32 time knobs, not " + std::to_string (lengths));
    check (rates == 12, "the Intellifex catalog holds 12 rate knobs, not " + std::to_string (rates));
}

void testNotesToValues()
{
    bool clamped = true;
    const int quarter = parseSyncNote ("1/4");

    const EffectInfo& chorus = getEffectInfo (kUnitIntellifex, effectOf (kUnitIntellifex, "ifx_chorus8"));
    const int raw = rawAt (kUnitIntellifex, "ifx_chorus8", "Rate 1", quarter, 120.0, 0, clamped);
    const KnobDef& rateKnob = chorus.knobs[knobOf (chorus, "Rate 1")];
    check (! clamped && std::fabs (std::log (rateKnob.rateHz (raw, 0) / 2.0)) < 0.1,
           std::string ("ifx_chorus8") + " Rate 1 follows 1/4 at 120 BPM to " + std::to_string (rateKnob.rateHz (raw, 0)) + " Hz");
}

void testLinkedAndChoice()
{
    bool clamped = false;
    const int quarter = parseSyncNote ("1/4");

    // The Intellifex counts its delay in 5 ms steps, and 10 ms steps in 2-Tap.
    check (rawAt (kUnitIntellifex, "ifx_delay", "Dly Time 1", quarter, 120.0, 0, clamped) == 100,
           "an Intellifex delay time steps in 5 ms");
    check (rawAt (kUnitIntellifex, "ifx_delay", "Dly Time 1", quarter, 120.0, 2, clamped) == 50,
           "a 2-Tap delay time steps in 10 ms");
}

void testApplyLinked()
{
    SyncTables tables;
    const int delayEffect = effectOf (kUnitIntellifex, "ifx_delay");
    const EffectInfo& delay = getEffectInfo (kUnitIntellifex, delayEffect);
    const int time1 = knobOf (delay, "Dly Time 1");
    std::array<int, kMaxKnobs> ifx {};
    std::array<uint8_t, kBlockKnobs> ifxNotes {};
    ifxNotes[(std::size_t) time1] = (uint8_t) parseSyncNote ("1/4");
    tables.ensure (kUnitIntellifex, delayEffect, time1);

    for (const int type : { 0, 2 })
    {
        ifx[(std::size_t) delay.knobs[time1].link] = type;
        applySyncNotes (tables, kUnitIntellifex, delayEffect, ifxNotes.data(), 500.0, ifx.data());
        check (ifx[(std::size_t) time1] == (type == 2 ? 50 : 100), "the delay type picks the table");
    }
}
} // namespace

int main()
{
    testKinds();
    testTables();
    testNotesToValues();
    testLinkedAndChoice();
    testApplyLinked();

    if (failures != 0)
    {
        std::printf ("ifx_time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("ifx_time_sync_test: PASS\n");
    return 0;
}
