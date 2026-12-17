#include "EffectCatalog.h"
#include "ParamLayout.h"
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

// Which G Major 2 engines read the beat, and that it moves what they play.
void testReach()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double manualBeat = beatMsOf (blockBpm (true, 120.0, nan));
    const double slowerBeat = beatMsOf (blockBpm (true, 200.0, nan));
    int beatEffects = 0;
    const int unit = kUnitGMajor2;

    for (int effect = 0; effect < getEffectCount (unit); ++effect)
    {
        const EffectInfo& info = getEffectInfo (unit, effect);
        auto values = defaultsOf (info);
        const int tempoKnobs = setKnobs (info, values, 0, isTempoKnob);
        const bool expected = tempoKnobs > 0;

        check (takesBeat (unit, effect) == expected, info,
               expected ? "reads the beat it is handed" : "reads no beat");
        if (! expected)
            continue;

        ++beatEffects;

        // Tempo at Ignore leaves the Speed and Delay knobs in charge.
        check (render (unit, effect, values, 500.0) == render (unit, effect, values, 300.0), info,
               "plays the same at any tempo while its Tempo knobs say Ignore");

        setKnobs (info, values, 6, isTempoKnob); // a quarter note
        const auto at120 = render (unit, effect, values, manualBeat);
        check (at120 != render (unit, effect, values, slowerBeat), info,
               "follows the beat once a Tempo knob names a note");
        check (at120 == render (unit, effect, values, nan), info,
               "runs at the device's own 120 BPM while there is no tempo");
    }

    check (beatEffects == 20, "twenty G Major 2 effects read a beat");
}

// The library's report for a tempo knob, as the editor shows it.
void testReport()
{
    EngineContext context {};
    context.sample_rate = 48000;

    // A G Major 2 delay: the tempo knob's quarter note is half a second at 120 BPM, and its whole
    // note is past what the effect holds.
    {
        const int effect = findEffect (kUnitGMajor2, "pingpong");
        const int tempo = knobByField (kUnitGMajor2, effect, "tempo");
        auto values = knobsOf (kUnitGMajor2, effect);

        values[(std::size_t) tempo] = 6; // 1/4
        const TempoReport quarter = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, tempo);
        check (quarter.shown && ! quarter.rate && ! quarter.limited
                   && std::abs (quarter.value - 500.0) < 0.5,
               "a ping pong delay reports its quarter note as 500 ms");

        values[(std::size_t) tempo] = 1; // a whole note, four beats
        const TempoReport whole = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, tempo);
        check (whole.shown && whole.limited && whole.value < 1800.5 && whole.value > 1700.0,
               "its whole note holds at the effect's limit and says so");

        values[(std::size_t) tempo] = 0; // Ignore
        const TempoReport ignored = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, tempo);
        check (ignored.shown && std::isnan (ignored.value),
               "Tempo at Ignore reports no time, so the knob keeps its own text");

        check (! tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0,
                                knobByField (kUnitGMajor2, effect, "fb_1"))
                    .shown,
               "a knob no report entry follows has no report");
    }

    // A G Major 2 LFO reports a rate: one cycle per eighth note at 120 BPM is 4 Hz.
    {
        const int effect = findEffect (kUnitGMajor2, "tremolo");
        const int tempo = knobByField (kUnitGMajor2, effect, "tempo");
        auto values = knobsOf (kUnitGMajor2, effect);
        values[(std::size_t) tempo] = 9; // 1/8

        const TempoReport report = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, tempo);
        check (report.shown && report.rate && ! report.limited && std::abs (report.value - 4.0) < 0.01,
               "a tremolo reports one cycle per eighth note as 4 Hz");
    }

    // The dual delay has one entry per line, so each tempo knob reports its own line.
    {
        const int effect = findEffect (kUnitGMajor2, "dualdelay");
        const int first = knobByField (kUnitGMajor2, effect, "tempo_1");
        const int second = knobByField (kUnitGMajor2, effect, "tempo_2");
        auto values = knobsOf (kUnitGMajor2, effect);
        values[(std::size_t) first] = 6;  // 1/4
        values[(std::size_t) second] = 3; // 1/2

        const TempoReport one = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, first);
        const TempoReport two = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, second);
        check (one.shown && two.shown && std::abs (one.value - 500.0) < 0.5
                   && std::abs (two.value - 1000.0) < 0.5,
               "the dual delay reports its two lines apart");
    }

    // A univibe reports the rate of the speed its Select knob picks, and only that one.
    {
        const int effect = findEffect (kUnitGMajor2, "vintunivibe");
        const int first = knobByField (kUnitGMajor2, effect, "tempo_1");
        const int second = knobByField (kUnitGMajor2, effect, "tempo_2");
        const int select = knobByField (kUnitGMajor2, effect, "select");
        auto values = knobsOf (kUnitGMajor2, effect);
        values[(std::size_t) first] = 9;  // 1/8
        values[(std::size_t) second] = 12; // 1/16

        values[(std::size_t) select] = 0;
        const TempoReport slow = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, first);
        const TempoReport notPicked = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, second);
        values[(std::size_t) select] = 1;
        const TempoReport fast = tempoReportOf (kUnitGMajor2, effect, context, values.data(), 500.0, second);

        check (slow.shown && ! notPicked.shown && fast.shown && fast.value > slow.value,
               "a univibe reports the tempo its Select knob picks");
    }
}
} // namespace

int main()
{
    testReach();
    testReport();

    if (failures != 0)
    {
        std::printf ("gm2_tempo_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("gm2_tempo_test: PASS\n");
    return 0;
}
