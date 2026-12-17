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

// Which DP/4 engines read the beat, and that it moves what they play.
void testReach()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    int beatEffects = 0;
    const int unit = kUnitDP4;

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

    check (beatEffects == 1, "the Tempo Delay reads a beat");
}

// The library's report for a tempo knob, as the editor shows it.
void testReport()
{
    EngineContext context {};
    context.sample_rate = 48000;

    // The DP/4's Note knob reports the delay it runs.
    const int effect = findEffect (kUnitDP4, "dp4_tempo_delay");
    const int note = knobByField (kUnitDP4, effect, "tempo_delay_time");
    auto values = knobsOf (kUnitDP4, effect);
    values[(std::size_t) note] = 8; // 1/4 note

    const TempoReport report = tempoReportOf (kUnitDP4, effect, context, values.data(), 500.0, note);
    check (report.shown && ! report.rate && std::abs (report.value - 500.0) < 1.0,
           "the Tempo Delay's Note reports the delay it runs");

    check (! tempoReportOf (kUnitDP4, effect, context, values.data(), 500.0,
                            knobByField (kUnitDP4, effect, "internal_clock_tempo_120_bpm"))
                .shown,
           "its Clock BPM knob has no report");
}
} // namespace

int main()
{
    testReach();
    testReport();

    if (failures != 0)
    {
        std::printf ("dp4_tempo_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("dp4_tempo_test: PASS\n");
    return 0;
}
