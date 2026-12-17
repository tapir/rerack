#include "ChainGraph.h"
#include "ChainState.h"
#include "EffectCatalog.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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
    check (kindOf (kUnitH3500, "h35k_modfactory1", "LFO 1 Frequency") == SyncKind::Rate, "an LFO frequency is a rate");
    check (kindOf (kUnitH3500, "h35k_modfactory1", "BPM") == SyncKind::None, "the mod factory BPM stays as it is");
    check (kindOf (kUnitH3500, "h35k_modfactory1", "Cutoff 1") == SyncKind::None, "a filter cutoff is no rate");
    check (kindOf (kUnitH3500, "h35k_modfactory1", "LFO 1 Mod") == SyncKind::None, "an LFO depth is no rate");
    check (kindOf (kUnitH3500, "h35k_modfactory1", "Delay 1 Mod") == SyncKind::None, "a signed depth is no time");
    check (kindOf (kUnitH3500, "h35k_modfactory1", "Delay 1") == SyncKind::Length, "a mod factory delay is a time");
    check (kindOf (kUnitH3500, "h35k_phaser", "Sweep Rate") == SyncKind::Rate, "the phaser's sweep is a rate");
    check (kindOf (kUnitH3500, "h35k_stutter", "Speed") == SyncKind::Rate, "the stutter's sequencer is a rate");
    check (kindOf (kUnitH3500, "h35k_sweptcombs", "Rate 1") == SyncKind::None, "a random sweep has no period");
    check (kindOf (kUnitH3500, "h35k_stringmodeller", "Speed") == SyncKind::Rate, "the String Modeller's sweep is a rate");
}

void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int effect = 0; effect < getEffectCount (kUnitH3500); ++effect)
    {
        const EffectInfo& info = getEffectInfo (kUnitH3500, effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const SyncKind kind = syncKindOf (info, knob);
            if (kind == SyncKind::Length)
                ++lengths;
            else if (kind == SyncKind::Rate)
                ++rates;
        }
    }

    check (lengths == 75, "the H3500 catalog holds 75 time knobs, not " + std::to_string (lengths));
    check (rates == 6, "the H3500 catalog holds 6 rate knobs, not " + std::to_string (rates));
}

void testNotesToValues()
{
    bool clamped = true;
    const int quarter = parseSyncNote ("1/4");

    const EffectInfo& lfo = getEffectInfo (kUnitH3500, effectOf (kUnitH3500, "h35k_modfactory1"));
    int raw = rawAt (kUnitH3500, "h35k_modfactory1", "LFO 1 Frequency", quarter, 120.0, 0, clamped);
    check (! clamped && formatKnobValue (lfo.knobs[knobOf (lfo, "LFO 1 Frequency")], raw) == "2.00 Hz",
           "1/4 at 120 BPM is 2 Hz on a Hz knob");

    const EffectInfo& phaser = getEffectInfo (kUnitH3500, effectOf (kUnitH3500, "h35k_phaser"));
    raw = rawAt (kUnitH3500, "h35k_phaser", "Sweep Rate", quarter, 120.0, 0, clamped);
    const KnobDef& rateKnob = phaser.knobs[knobOf (phaser, "Sweep Rate")];
    check (! clamped && std::fabs (std::log (rateKnob.rateHz (raw, 0) / 2.0)) < 0.1,
           std::string ("h35k_phaser") + " Sweep Rate follows 1/4 at 120 BPM to " + std::to_string (rateKnob.rateHz (raw, 0)) + " Hz");
}

void testState()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, kUnitH3500, effectOf (kUnitH3500, "h35k_modfactory1"));
    const int slot = graph.cells[(std::size_t) cell].slot;
    const EffectInfo& info = getEffectInfo (kUnitH3500, effectOf (kUnitH3500, "h35k_modfactory1"));

    Store store;
    SyncSettings sync;
    sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "LFO 1 Frequency")] = 14;
    sync.note[(std::size_t) slot][(std::size_t) knobOf (info, "Delay 2")] = 3;

    std::vector<uint8_t> bytes;
    writeState (store.access(), graph, bytes, &sync);

    ChainGraph restored;
    SyncSettings back;
    const int read = readState (store.access(), restored, bytes.data(), (int) bytes.size(), &back);
    check (read == (int) bytes.size(), "a state with notes reads to its end");
    check (restored == graph, "the graph comes back");
    check (std::memcmp (&back, &sync, sizeof (back)) == 0, "the notes come back");

    // A host appends its bypass flag after the state.
    std::vector<uint8_t> flagged = bytes;
    flagged.insert (flagged.end(), { 1, 0, 0, 0 });
    check (readState (store.access(), restored, flagged.data(), (int) flagged.size(), &back)
               == (int) bytes.size(),
           "the bypass flag after the notes stays outside the state");

    std::vector<uint8_t> plain;
    writeState (store.access(), graph, plain, nullptr);
    check (plain.size() < bytes.size(), "a state without notes writes none");
    check (readState (store.access(), restored, plain.data(), (int) plain.size(), &back) == (int) plain.size()
               && ! back.any(),
           "an older state loads with sync off");

    std::vector<uint8_t> flaggedPlain = plain;
    flaggedPlain.insert (flaggedPlain.end(), { 1, 0, 0, 0 });
    check (readState (store.access(), restored, flaggedPlain.data(), (int) flaggedPlain.size(), &back)
                   == (int) plain.size()
               && ! back.any(),
           "an older state followed by a bypass flag loads with sync off");

    std::vector<uint8_t> cut = bytes;
    cut.pop_back();
    check (readState (store.access(), restored, cut.data(), (int) cut.size(), &back) == -1,
           "a state cut inside its notes is refused");

    // A note on a knob the block cannot sync is dropped, not trusted.
    SyncSettings stray;
    stray.note[(std::size_t) slot][(std::size_t) knobOf (info, "Cutoff 1")] = 13;
    stray.note[(std::size_t) slot][(std::size_t) knobOf (info, "LFO 2 Frequency")] = 13;
    writeState (store.access(), graph, bytes, &stray);
    check (readState (store.access(), restored, bytes.data(), (int) bytes.size(), &back) == (int) bytes.size()
               && back.note[(std::size_t) slot][(std::size_t) knobOf (info, "Cutoff 1")] == 0
               && back.note[(std::size_t) slot][(std::size_t) knobOf (info, "LFO 2 Frequency")] == 13,
           "a state's note on a knob that cannot sync is dropped");
}
} // namespace

int main()
{
    testKinds();
    testTables();
    testNotesToValues();
    testState();

    if (failures != 0)
    {
        std::printf ("h35k_time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("h35k_time_sync_test: PASS\n");
    return 0;
}
