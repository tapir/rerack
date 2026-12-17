#include "EffectCatalog.h"
#include "TempoReport.h"
#include "tempo_test_helpers.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

namespace
{
using namespace tempo_test_helpers;

int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

void check (bool condition, const EffectInfo& info, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s: %s\n", info.key, label);
        ++failures;
    }
}

// Which H3500 engines read the beat, and that it moves what they play.
void testReach()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    int beatEffects = 0;
    const int unit = kUnitH3500;

    for (int effect = 0; effect < getEffectCount (unit); ++effect)
    {
        const EffectInfo& info = getEffectInfo (unit, effect);
        auto values = defaultsOf (info);
        const bool expected = info.bpmKnob >= 0;

        check (takesBeat (unit, effect) == expected, info,
               expected ? "reads the beat it is handed" : "reads no beat");
        if (! expected)
            continue;

        ++beatEffects;
        const auto clock = render (unit, effect, values, nan);
        check (clock != render (unit, effect, values, 300.0), info, "follows the host's beat");

        auto otherClock = values;
        otherClock[(std::size_t) info.bpmKnob] = 60;
        check (otherClock[(std::size_t) info.bpmKnob] != values[(std::size_t) info.bpmKnob]
                   && render (unit, effect, values, 500.0) == render (unit, effect, otherClock, 500.0),
               info, "and a beat it is given leaves its Clock knob out of the delay");
    }

    check (beatEffects == 2, "both mod factories read a beat");

    // The mod factories count their divisions against the beat the block is handed, whatever their
    // hardware BPM knob says.
    for (const char* key : { "h35k_modfactory1", "h35k_modfactory2" })
    {
        const int effect = findEffect (kUnitH3500, key);
        const EffectInfo& info = getEffectInfo (kUnitH3500, effect);
        auto slow = defaultsOf (info);
        check (setKnobs (info, slow, 0, isBpmDivision) > 0 && info.bpmKnob >= 0, info,
               "has BPM divisions and a BPM knob");
        check (render (kUnitH3500, effect, slow, 500.0) == render (kUnitH3500, effect, slow, nan), info,
               "plays the same at any beat while its divisions say Ignore");

        setKnobs (info, slow, 24, isBpmDivision); // one beat
        check (render (kUnitH3500, effect, slow, 500.0) != render (kUnitH3500, effect, slow, 250.0), info,
               "follows the beat once a division counts beats");

        auto fast = slow;
        slow[(std::size_t) info.bpmKnob] = 60;
        fast[(std::size_t) info.bpmKnob] = 150;
        check (render (kUnitH3500, effect, slow, 500.0) == render (kUnitH3500, effect, fast, 500.0), info,
               "a beat it is handed leaves its BPM knob out");
        check (render (kUnitH3500, effect, slow, nan) != render (kUnitH3500, effect, fast, nan), info,
               "while without one its BPM knob sets the tempo");
    }
}

// The library's report for a tempo knob, as the editor shows it.
void testReport()
{
    EngineContext context {};
    context.sample_rate = 48000;

    // The mod factories report the delay or rate each BPM index knob drives.
    const int effect = findEffect (kUnitH3500, "h35k_modfactory1");
    const int first = knobByField (kUnitH3500, effect, "delay_1_bpm");
    const int second = knobByField (kUnitH3500, effect, "delay_2_bpm");
    const int lfo = knobByField (kUnitH3500, effect, "lfo_1_bpm");
    auto values = knobsOf (kUnitH3500, effect);
    values[(std::size_t) first] = 24;  // one beat
    values[(std::size_t) second] = 12; // half a beat
    values[(std::size_t) lfo] = 24;    // one cycle a beat

    const TempoReport one = tempoReportOf (kUnitH3500, effect, context, values.data(), 500.0, first);
    const TempoReport two = tempoReportOf (kUnitH3500, effect, context, values.data(), 500.0, second);
    const TempoReport rate = tempoReportOf (kUnitH3500, effect, context, values.data(), 500.0, lfo);
    check (one.shown && ! one.rate && ! one.limited && std::abs (one.value - 500.0) < 1.0,
           "a mod factory reports its delay at one beat as 500 ms");
    check (two.shown && std::abs (two.value - 250.0) < 1.0,
           "and its second delay at half a beat as 250 ms");
    check (rate.shown && rate.rate && std::abs (rate.value - 2.0) < 0.05,
           "its LFO at one cycle a beat as 2 Hz");

    values[(std::size_t) first] = 96; // four beats
    const TempoReport held = tempoReportOf (kUnitH3500, effect, context, values.data(), 2000.0, first);
    check (held.shown && held.limited && held.value < 701.0,
           "a mod factory delay past its memory holds at the limit and says so");

    values[(std::size_t) first] = 0; // Ignore
    check (std::isnan (tempoReportOf (kUnitH3500, effect, context, values.data(), 500.0, first).value),
           "an Ignored BPM index reports no time");
}
} // namespace

int main()
{
    testReach();
    testReport();

    if (failures != 0)
    {
        std::printf ("h35k_tempo_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("h35k_tempo_test: PASS\n");
    return 0;
}
