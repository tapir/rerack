#include "ChainGraph.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"
#include "EffectEngine.h"
#include "PresetFile.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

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
    check (kindOf (kUnitDP4, "dp4_multitap_delay", "Tap 1 Time") == SyncKind::Length, "a DP/4 tap time is a time");
    check (kindOf (kUnitDP4, "dp4_eq_ddl_with_lfo", "LFO Rate") == SyncKind::Rate, "a DP/4 LFO rate is a rate");
    check (kindOf (kUnitDP4, "dp4_eq_tremolo_ddl", "S&H Rate") == SyncKind::Rate, "a sample and hold rate is a rate");
    check (kindOf (kUnitDP4, "dp4_rotating_speaker", "Slow Speed") == SyncKind::Rate, "the rotor's speed is a rate");
    check (kindOf (kUnitDP4, "dp4_rotating_speaker", "Fast Speed") == SyncKind::Rate, "the rotor's speed is a rate");
    check (kindOf (kUnitDP4, "dp4_parametric_eq", "Mid1 Fc") == SyncKind::None, "an EQ frequency is no rate");
}

void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int effect = 0; effect < getEffectCount (kUnitDP4); ++effect)
    {
        const EffectInfo& info = getEffectInfo (kUnitDP4, effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const SyncKind kind = syncKindOf (info, knob);
            if (kind == SyncKind::Length)
                ++lengths;
            else if (kind == SyncKind::Rate)
                ++rates;
        }
    }

    check (lengths == 55, "the DP/4 catalog holds 55 time knobs, not " + std::to_string (lengths));
    check (rates == 22, "the DP/4 catalog holds 22 rate knobs, not " + std::to_string (rates));

    const KnobDef* tremolo = knobNamed (getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_eq_tremolo_ddl")), "Rate");
    check (tremolo != nullptr && SyncTable (getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_eq_tremolo_ddl")),
                                            knobOf (getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_eq_tremolo_ddl")), "Rate"))
                                    .count() == 100,
           "the tremolo's table stops where its Hz does");
}

void testNotesToValues()
{
    bool clamped = true;
    const int quarter = parseSyncNote ("1/4");

    const EffectInfo& tap = getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_multitap_delay"));
    int raw = rawAt (kUnitDP4, "dp4_multitap_delay", "Tap 1 Time", quarter, 120.0, 0, clamped);
    check (! clamped && formatKnobValue (tap.knobs[knobOf (tap, "Tap 1 Time")], raw) == "500 ms",
           "1/4 at 120 BPM is 500 ms on a ms knob");

    const EffectInfo& flanger = getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_flanger"));
    raw = rawAt (kUnitDP4, "dp4_flanger", "LFO Rate", quarter, 120.0, 0, clamped);
    const KnobDef& rateKnob = flanger.knobs[knobOf (flanger, "LFO Rate")];
    check (! clamped && std::fabs (std::log (rateKnob.rateHz (raw, 0) / 2.0)) < 0.1,
           std::string ("dp4_flanger") + " LFO Rate follows 1/4 at 120 BPM to " + std::to_string (rateKnob.rateHz (raw, 0)) + " Hz");
}

void testApply()
{
    SyncTables tables;
    const int unit = kUnitDP4;
    const int effect = effectOf (unit, "dp4_multitap_delay");
    const EffectInfo& info = getEffectInfo (unit, effect);
    const int tap1 = knobOf (info, "Tap 1 Time");
    const int tap2 = knobOf (info, "Tap 2 Time");

    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = info.knobs[knob].def;

    std::array<uint8_t, kBlockKnobs> notes {};
    notes[(std::size_t) tap1] = (uint8_t) parseSyncNote ("1/4");
    notes[(std::size_t) tap2] = (uint8_t) parseSyncNote ("1/8");

    check (tables.find (unit, effect, tap1) == nullptr, "no table before a note asks for it");
    auto synced = values;
    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    check (synced == values, "a knob whose table is not built keeps its value");

    check (tables.ensure (unit, effect, tap1) != nullptr && tables.find (unit, effect, tap1) != nullptr,
           "a time knob gets its table");
    check (tables.ensure (unit, effect, knobOf (info, "Tap 1 Level")) == nullptr, "a level knob gets none");
    check (tables.ensure (unit, effect, info.knobCount) == nullptr && tables.ensure (unit, 999, 0) == nullptr,
           "a knob that does not exist gets none");

    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    check (synced[(std::size_t) tap1] == 500 && synced[(std::size_t) tap2] == values[(std::size_t) tap2],
           "only the knob with a table and a note moves");

    tables.ensure (unit, effect, tap2);
    applySyncNotes (tables, unit, effect, notes.data(), 400.0, synced.data());
    check (synced[(std::size_t) tap1] == 400 && synced[(std::size_t) tap2] == 200,
           "a faster tempo shortens both, 1/8 being half of 1/4");

    synced = values;
    applySyncNotes (tables, unit, effect, notes.data(), std::numeric_limits<double>::quiet_NaN(),
                    synced.data());
    check (synced == values, "no tempo leaves every knob its own value");

    notes[(std::size_t) tap1] = 0;
    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    check (synced[(std::size_t) tap1] == values[(std::size_t) tap1], "Off leaves the knob its own value");
}

// The audible promise: a DDL given the raw value of 1/4 at 120 BPM echoes an impulse 500 ms later.
void testEchoTime()
{
    const int unit = kUnitDP4;
    const int effect = effectOf (unit, "dp4_ddl_2u");
    const EffectInfo& info = getEffectInfo (unit, effect);
    const int time = knobOf (info, "Delay Time");

    SyncTables tables;
    tables.ensure (unit, effect, time);

    for (const double bpm : { 120.0, 90.0 })
    {
        std::array<int, kMaxKnobs> values {};
        for (int knob = 0; knob < info.knobCount; ++knob)
            values[(std::size_t) knob] = engineRaw (info.knobs[knob], info.knobs[knob].def);

        values[(std::size_t) knobOf (info, "Regen")] = 0;

        std::array<uint8_t, kBlockKnobs> notes {};
        notes[(std::size_t) time] = (uint8_t) parseSyncNote ("1/4");
        applySyncNotes (tables, unit, effect, notes.data(), 60000.0 / bpm, values.data());
        check (values[(std::size_t) time] == (int) std::lround (60000.0 / bpm), "the raw value is the note's ms");

        EngineContext context {};
        context.sample_rate = (unsigned) std::llround (getUnitDeviceRate (unit, 48000.0));
        auto engine = createEffectEngine (unit, effect);
        engine->prepare (context, values.data(), 60000.0 / bpm);
        check (engine->isValid(), "the DDL prepares");

        const int frames = (int) context.sample_rate;
        std::vector<float> in ((std::size_t) frames, 0.0f), left ((std::size_t) frames), right ((std::size_t) frames);
        in[100] = 1.0f;
        for (int start = 0; start < frames; start += 256)
        {
            const int count = std::min (256, frames - start);
            engine->process (in.data() + start, in.data() + start, left.data() + start,
                             right.data() + start, count);
        }

        int echo = 0;
        float peak = 0.0f;
        for (int i = 2000; i < frames; ++i)
            if (std::fabs (left[(std::size_t) i]) > peak)
            {
                peak = std::fabs (left[(std::size_t) i]);
                echo = i;
            }

        // The device's own delay-line offset adds a few ms to the echo.
        const double measuredMs = 1000.0 * (echo - 100) / context.sample_rate;
        check (peak > 0.01f && std::fabs (measuredMs - 60000.0 / bpm) < 5.0,
               "the echo of 1/4 at " + std::to_string (bpm) + " BPM lands at "
                   + std::to_string (60000.0 / bpm) + " ms, not " + std::to_string (measuredMs));
    }
}

void testSettings()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, kUnitDP4, effectOf (kUnitDP4, "dp4_multitap_delay"));
    const int slot = graph.cells[(std::size_t) cell].slot;
    const EffectInfo& info = getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_multitap_delay"));
    const int tap = knobOf (info, "Tap 1 Time");
    const int regen = knobOf (info, "Tap 1 Level");

    SyncSettings settings;
    settings.note[(std::size_t) slot][(std::size_t) tap] = 13;
    settings.note[(std::size_t) slot][(std::size_t) regen] = 13;
    settings.note[(std::size_t) (slot + 1)][(std::size_t) tap] = 13;
    settings.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 2 Time")] = (uint8_t) (kSyncNotes + 1);
    sanitizeSync (graph, settings);

    check (settings.note[(std::size_t) slot][(std::size_t) tap] == 13, "a note on a time knob stays");
    check (settings.note[(std::size_t) slot][(std::size_t) regen] == 0, "a note on a knob that cannot sync goes");
    check (settings.note[(std::size_t) (slot + 1)][(std::size_t) tap] == 0, "a note on an empty slot goes");
    check (settings.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 2 Time")] == 0, "a note past the table goes");
}

std::string presetText (const std::string& sync)
{
    return R"({"format":"rerack-preset","version":3,"name":"Sync","blocks":[{"cell":"B2","unit":"DP/4",
        "effect":"dp4_multitap_delay","strip":{"input":0,"mix":100,"output":0},"knobs":{)"
           + (sync.empty() ? std::string() : R"(},"sync":{)" + sync) + R"(}}],"cables":[
        {"from":"B1","to":"B2"},{"from":"B2","to":"B10"}]})";
}

void testPreset()
{
    Preset preset;
    PresetDiagnostics diagnostics;
    const bool read = readPreset (presetText (R"("multi_tap1_time":"1/8D","multi_tap2_time":"1/4")"), true,
                                  preset, diagnostics);
    check (read, "a file with sync notes reads: " + diagnostics.error);

    const EffectInfo& info = getEffectInfo (kUnitDP4, effectOf (kUnitDP4, "dp4_multitap_delay"));
    const int slot = preset.graph.cells[(std::size_t) cellIndex (1, 1)].slot;
    check (preset.sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 1 Time")]
                   == parseSyncNote ("1/8D")
               && preset.sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 2 Time")]
                      == parseSyncNote ("1/4"),
           "the notes land on their knobs");

    const std::string written = writePreset (preset);
    check (written.find ("\"sync\"") != std::string::npos && written.find ("\"1/8D\"") != std::string::npos,
           "the notes are written as note names");

    Preset again;
    check (readPreset (written, true, again, diagnostics) && again.sync.note == preset.sync.note,
           "a written file reads back with the same notes");

    check (readPreset (presetText (""), true, again, diagnostics) && ! again.sync.any(),
           "a file without sync reads with sync off");
    check (writePreset (again).find ("\"sync\"") == std::string::npos, "sync off writes no sync key");

    PresetStore store;
    PresetHost host { &store, PresetStore::take, ChainParams { &store, totalParameterCount(), PresetStore::get, PresetStore::set }, PresetStore::sync };
    std::string error;
    check (applyPreset (preset, host, error), "a preset with notes applies");
    check (store.notes[(std::size_t) (slot * kBlockKnobs + knobOf (info, "Tap 1 Time"))] == parseSyncNote ("1/8D"),
           "the host gets a note");
    check (store.notes[(std::size_t) (slot * kBlockKnobs + knobOf (info, "Tap 3 Time"))] == 0,
           "the host gets Off for the knobs the file leaves out");

    check (! readPreset (presetText (R"("nope":"1/4")"), true, again, diagnostics),
           "strict: an unknown knob is refused");
    check (! readPreset (presetText (R"("ms_level":"1/4")"), true, again, diagnostics),
           "strict: a knob that cannot sync is refused");
    check (! readPreset (presetText (R"("multi_tap1_time":"1/3")"), true, again, diagnostics),
           "strict: an unknown note is refused");
    check (! readPreset (presetText (R"("multi_tap1_time":5)"), true, again, diagnostics),
           "strict: a note that is no string is refused");

    diagnostics = PresetDiagnostics {};
    check (readPreset (presetText (R"("nope":"1/4","ms_level":"1/4","multi_tap1_time":"1/3","multi_tap2_time":"1/4")"),
                       false, again, diagnostics)
               && diagnostics.warnings.size() == 3
               && again.sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 2 Time")] == parseSyncNote ("1/4")
               && again.sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "Tap 1 Time")] == 0,
           "lenient: bad entries are left out with a warning each, good ones stay");
}
} // namespace

int main()
{
    testKinds();
    testTables();
    testNotesToValues();
    testApply();
    testEchoTime();
    testSettings();
    testPreset();

    if (failures != 0)
    {
        std::printf ("dp4_time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("dp4_time_sync_test: PASS\n");
    return 0;
}
