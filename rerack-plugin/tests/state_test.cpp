#include "ChainGraph.h"
#include "ChainState.h"
#include "ParamLayout.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

int unitWithEffect (int effect, int exclude = -1)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        if (unit != exclude && effect < getEffectCount (unit))
            return unit;

    return -1;
}

// What the plugin's parameter list looks like to the state functions.
struct Store
{
    std::vector<double> values = std::vector<double> ((std::size_t) totalParameterCount(), 0.0);
    ChainGraph graph;

    static double get (void* context, int param)
    {
        return static_cast<Store*> (context)->values[(std::size_t) param];
    }

    static void set (void* context, int param, double value)
    {
        static_cast<Store*> (context)->values[(std::size_t) param] = value;
    }

    ChainParams access()
    {
        return ChainParams { this, totalParameterCount(), get, set };
    }
};

ChainGraph sampleGraph()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int firstUnit = unitWithEffect (18);
    const int secondUnit = unitWithEffect (1, firstUnit);
    graph.place (cellIndex (1, 1), firstUnit, 18);
    graph.place (cellIndex (2, 4), secondUnit, 1);
    graph.toggleCable (kInputCell, cellIndex (1, 1));
    graph.setConnected (cellIndex (1, 1), cellIndex (2, 4), true);
    graph.setWetMode (cellIndex (1, 1), RR_MODE_LEFT);
    graph.setWetMode (cellIndex (2, 4), RR_MODE_SWAP);
    graph.toggleCable (cellIndex (2, 4), kOutputCell);
    graph.toggleCable (kInputCell, kOutputCell);
    return graph;
}

void testRoundTrip()
{
    Store store;
    store.graph = sampleGraph();
    store.values[(std::size_t) kDepopParam] = 0.0;
    store.values[(std::size_t) kBpmSourceParam] = 1.0;
    for (int knob = 0; knob < kBlockKnobs; ++knob)
        store.values[(std::size_t) blockKnobParam (1, knob)] = (double) knob / (double) kBlockKnobs;

    for (int control = 0; control < kStripControls; ++control)
    {
        store.values[(std::size_t) stripParam (1, control, 0)] = 3.5 + control;
        store.values[(std::size_t) stripParam (1, control, 1)] = 8.5 + control;
        store.values[(std::size_t) stripLinkParam (1, control)] = control % 2;
    }
    store.values[stripParam (kBlockSlots, kStripMix, 1)] = 62.5;
    store.values[stripLinkParam (kBlockSlots, kStripMix)] = 1.0;

    std::vector<uint8_t> bytes;
    auto source = store.access();
    source.set = nullptr;
    check (writeState (source, store.graph, bytes) && ! bytes.empty(), "save needs only the getter");

    Store restored;
    restored.values[(std::size_t) kSongLockParam] = 1.0;
    ChainGraph graph;
    auto target = restored.access();
    target.get = nullptr;
    const int read = readState (target, graph, bytes.data(), (int) bytes.size());
    check (read == (int) bytes.size(), "restore needs only the setter");
    check (restored.values == store.values, "every parameter is restored, Song Lock Off among them");
    check (graph == store.graph, "the graph is restored");
    check (graph.cells[(std::size_t) cellIndex (1, 1)].wetMode == RR_MODE_LEFT
               && graph.cells[(std::size_t) cellIndex (2, 4)].wetMode == RR_MODE_SWAP,
           "the wet modes are restored with the graph");

    // The bypass flag the host appends after the state must not be read as part of it.
    bytes.insert (bytes.end(), { 1, 0, 0, 0 });
    Store withBypass;
    ChainGraph bypassGraph;
    const int bypassRead = readState (withBypass.access(), bypassGraph, bytes.data(),
                                      (int) bytes.size());
    check (bypassRead == read, "the trailing bypass flag is left to the host");
    check (withBypass.values == store.values, "the bypass flag does not disturb the parameters");
}

void testTempo()
{
    {
        Store store;
        store.graph = sampleGraph();
        TempoSettings saved;
        saved.slots[0] = BlockTempo { true, 90.5 };
        saved.slots[2] = BlockTempo { true, 120.0 };

        std::vector<uint8_t> bytes;
        writeState (store.access(), store.graph, bytes, nullptr, &saved);

        Store target;
        ChainGraph graph;
        TempoSettings tempo;
        check (readState (target.access(), graph, bytes.data(), (int) bytes.size(), nullptr, &tempo)
                   == (int) bytes.size(),
               "a state with tempos is read whole");
        check (tempo.slots[0].own && tempo.slots[0].bpm == 90.5 && tempo.slots[2].own
                   && tempo.slots[2].bpm == 120.0 && ! tempo.slots[1].own,
               "the Own BPMs come back, the fraction kept, and the other slots follow");
    }

    {
        Store store;
        store.graph = sampleGraph();
        std::vector<uint8_t> bytes;
        writeState (store.access(), store.graph, bytes);

        Store target;
        ChainGraph graph;
        TempoSettings tempo;
        tempo.slots[0] = BlockTempo { true, 90.0 };
        check (readState (target.access(), graph, bytes.data(), (int) bytes.size(), nullptr, &tempo)
                   == (int) bytes.size(),
               "a state without tempos is read whole");
        check (! tempo.any(), "a block a state leaves without a tempo follows");
    }
}

void testRejects()
{
    Store store;
    store.graph = sampleGraph();
    std::vector<uint8_t> bytes;
    writeState (store.access(), store.graph, bytes);
    const std::vector<uint8_t> original = bytes;

    const auto rejected = [&bytes] (const char* label, bool requireBypass = false) {
        Store target;
        target.values[0] = 0.75;
        ChainGraph graph = ChainGraph::makeDefault();
        SyncSettings sync;
        sync.note[1][1] = 2;
        TempoSettings tempo;
        tempo.slots[0] = { true, 94.0 };
        check (readState (target.access(), graph, bytes.data(), (int) bytes.size(), &sync, &tempo,
                          requireBypass) < 0, label);
        check (target.values[0] == 0.75 && graph == ChainGraph::makeDefault()
                   && sync.note[1][1] == 2 && tempo.slots[0].own && tempo.slots[0].bpm == 94.0,
               "a failed read changes no part of the current state");
    };

    rejected ("a VST3 state requires a bypass trailer", true);
    for (double bad : { std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity() })
    {
        std::memcpy (bytes.data() + 10, &bad, sizeof (bad));
        rejected ("non-finite host parameter");
    }
    for (const char* magic : { "SYNC", "TEMP" })
    {
        bytes = original;
        for (int i = 0; i < 7; ++i)
        {
            bytes.push_back (i < 4 ? (uint8_t) magic[i] : 0);
            rejected ("partial section header");
        }
    }

    bytes = original;
    bytes.insert (bytes.end(), { 2, 0, 0, 0 });
    rejected ("invalid bypass flag");
    bytes = original;
    bytes.insert (bytes.end(), { 'S', 'Y', 'N', 'C', 2, 0, 0, 0, 0, 1, 2, 0, 1, 3 });
    rejected ("duplicate sync entry");
    bytes.back() = 0;
    rejected ("invalid note");
    bytes = original;

    TempoSettings tempos;
    tempos.slots[0] = { true, 91.0 };
    tempos.slots[1] = { true, 87.5 };
    writeState (store.access(), store.graph, bytes, nullptr, &tempos);
    bytes[bytes.size() - 9] = 0;
    rejected ("duplicate tempo entry");
    tempos.slots[1].bpm = std::numeric_limits<double>::quiet_NaN();
    bytes[bytes.size() - 9] = 1;
    std::memcpy (bytes.data() + bytes.size() - sizeof (double), &tempos.slots[1].bpm, sizeof (double));
    rejected ("non-finite tempo");
    check (! writeState (store.access(), store.graph, bytes, nullptr, &tempos),
           "cannot write a non-finite tempo");
    check (! writeState ({}, store.graph, bytes), "cannot save without a parameter reader");
    store.values[0] = std::numeric_limits<double>::infinity();
    check (! writeState (store.access(), store.graph, bytes), "cannot save a non-finite parameter");
    bytes = original;

    bytes[4] = 5; // the state version before this one
    rejected ("a state from an older version is rejected");
    bytes = original;

    bytes[4] = 7;
    rejected ("a newer state version is rejected");
    bytes = original;

    bytes[6] = 3; // parameter count
    rejected ("a state from another parameter layout is rejected");
    bytes = original;

    const uint32_t shortCount = (uint32_t) (totalParameterCount() - 1);
    bytes[6] = (uint8_t) (shortCount & 0xff);
    bytes[7] = (uint8_t) ((shortCount >> 8) & 0xff);
    rejected ("a state with fewer parameters than this build is rejected");
    bytes = original;

    const uint32_t longCount = (uint32_t) (totalParameterCount() + 1);
    bytes[6] = (uint8_t) (longCount & 0xff);
    bytes[7] = (uint8_t) ((longCount >> 8) & 0xff);
    rejected ("a state with parameters this build lacks is rejected");
    bytes = original;

    bytes.pop_back();
    rejected ("a truncated state is rejected");
    bytes = original;

    const uint32_t badGraph = 1u << 30;
    std::memcpy (bytes.data() + 4 + 2 + 4 + (std::size_t) totalParameterCount() * sizeof (double),
                 &badGraph, 4);
    rejected ("a graph longer than the state is rejected");
    bytes = original;

    // A state whose graph blob does not parse.
    const std::size_t graphStart
        = 4 + 2 + 4 + (std::size_t) totalParameterCount() * sizeof (double) + 4;
    bytes[graphStart + 2] = (uint8_t) (kBlockSlots + 1); // more blocks than any grid holds
    rejected ("an unreadable graph is rejected");
    bytes = original;

    bytes[graphStart + 1] = 9;
    rejected ("a state with an unknown graph version is rejected");
    bytes = original;

    bytes[graphStart + 8] = 6;
    rejected ("a state with an invalid graph wet mode is rejected");
    bytes = original;

    // A state whose parameters are readable but whose graph is not leaves the parameters be.
    {
        Store target;
        target.values[(std::size_t) blockKnobParam (0, 0)] = 0.25;
        ChainGraph kept = ChainGraph::makeDefault();
        bytes[graphStart + 2] = 34;
        check (readState (target.access(), kept, bytes.data(), (int) bytes.size()) < 0,
               "an unreadable graph is rejected");
        check (target.values[(std::size_t) blockKnobParam (0, 0)] == 0.25,
               "a rejected state leaves the parameters alone");
        check (kept == ChainGraph::makeDefault(), "a rejected state leaves the graph alone");
    }

    // A state from a build before the grid: a plain double per parameter, no magic.
    const std::vector<uint8_t> bare ((std::size_t) totalParameterCount() * sizeof (double), 0);
    Store target;
    ChainGraph graph;
    check (readState (target.access(), graph, bare.data(), (int) bare.size()) < 0,
           "a bare parameter state without the magic is rejected");

    const std::vector<uint8_t> nothing;
    check (readState (target.access(), graph, nothing.data(), 0) < 0, "an empty state is rejected");
    check (readState (target.access(), graph, bare.data(), -1) < 0, "a negative size is rejected");
    check (readState (target.access(), graph, nullptr, 16) < 0, "a null state is rejected");
}
} // namespace

int main()
{
    std::printf ("State round trip\n");
    testRoundTrip();
    testTempo();
    testRejects();

    std::printf ("%s\n", failures == 0 ? "state_test: PASS" : "state_test: FAIL");
    return failures == 0 ? 0 : 1;
}
