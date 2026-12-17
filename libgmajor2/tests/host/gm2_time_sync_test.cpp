#include "EffectCatalog.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <cmath>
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
    check (kindOf (kUnitGMajor2, "pingpong", "Delay") == SyncKind::None, "a Tempo knob drives the delay");
    check (kindOf (kUnitGMajor2, "dualdelay", "Delay 2") == SyncKind::None, "tempo 2 drives delay 2");
    check (kindOf (kUnitGMajor2, "tremolo", "Speed") == SyncKind::None, "a Tempo knob drives the speed");
    check (kindOf (kUnitGMajor2, "vintunivibe", "Speed 2") == SyncKind::None, "tempo 2 drives speed 2");
    check (kindOf (kUnitGMajor2, "achorus", "Delay") == SyncKind::Length, "a chorus delay is no tempo target");
    check (kindOf (kUnitGMajor2, "dyndelay", "Offset") == SyncKind::Length, "the Dynamic Delay offset is a time");
    check (kindOf (kUnitGMajor2, "detune", "Delay L") == SyncKind::Length, "a detune delay is a time");
    check (kindOf (kUnitGMajor2, "comp", "Release") == SyncKind::Length, "a choice of times is a time");
    check (kindOf (kUnitGMajor2, "comp", "Ratio") == SyncKind::None, "a choice of ratios is not");
    check (kindOf (kUnitGMajor2, "reverb_hall", "Decay") == SyncKind::Length, "a decay time is a time");
    check (kindOf (kUnitGMajor2, "reverb_hall", "Pre-Delay") == SyncKind::Length, "a pre-delay is a time");
}

void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int effect = 0; effect < getEffectCount (kUnitGMajor2); ++effect)
    {
        const EffectInfo& info = getEffectInfo (kUnitGMajor2, effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const SyncKind kind = syncKindOf (info, knob);
            if (kind == SyncKind::Length)
                ++lengths;
            else if (kind == SyncKind::Rate)
                ++rates;
        }
    }

    check (lengths == 24, "the G Major 2 catalog holds 24 time knobs, not " + std::to_string (lengths));
    check (rates == 0, "the G Major 2 catalog holds 0 rate knobs, not " + std::to_string (rates));
}

void testNotesToValues()
{
    bool clamped = false;
    int raw = 0;

    const EffectInfo& decay = getEffectInfo (kUnitGMajor2, effectOf (kUnitGMajor2, "reverb_hall"));
    raw = rawAt (kUnitGMajor2, "reverb_hall", "Decay", parseSyncNote ("1/1"), 120.0, 0, clamped);
    check (! clamped && formatKnobValue (decay.knobs[knobOf (decay, "Decay")], raw) == "2.0 s",
           "a knob in seconds follows the note in seconds");

    raw = rawAt (kUnitGMajor2, "detune", "Delay L", parseSyncNote ("1/1"), 120.0, 0, clamped);
    check (clamped && raw == 50, "a note longer than the knob reaches stops at its top and says so");
}

void testLinkedAndChoice()
{
    bool clamped = false;

    const EffectInfo& comp = getEffectInfo (kUnitGMajor2, effectOf (kUnitGMajor2, "comp"));
    const int raw = rawAt (kUnitGMajor2, "comp", "Release", parseSyncNote ("1/4"), 120.0, 0, clamped);
    check (formatKnobValue (comp.knobs[knobOf (comp, "Release")], raw) == "500 ms",
           "a choice of times lands on the item nearest the note");
}
} // namespace

int main()
{
    testKinds();
    testTables();
    testNotesToValues();
    testLinkedAndChoice();

    if (failures != 0)
    {
        std::printf ("gm2_time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("gm2_time_sync_test: PASS\n");
    return 0;
}
