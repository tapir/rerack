#include "ChainGraph.h"
#include "ChainState.h"
#include "EffectCatalog.h"
#include "PresetFile.h"
#include "TimeSync.h"
#include "time_sync_test_helpers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

struct SyncFixture
{
    int unit = -1;
    int effect = -1;
    int knobs[3] = { -1, -1, -1 };
    int unsync = -1;
};

SyncFixture findSyncFixture()
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            SyncFixture fixture;
            fixture.unit = unit;
            fixture.effect = effect;
            int lengths = 0;
            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                if (syncKindOf (info, knob) == SyncKind::Length && lengths < 3)
                    fixture.knobs[lengths++] = knob;
                else if (syncKindOf (info, knob) == SyncKind::None && ! info.knobs[knob].fixed
                         && fixture.unsync < 0)
                    fixture.unsync = knob;
            }

            if (lengths == 3 && fixture.unsync >= 0)
                return fixture;
        }

    return {};
}

const SyncFixture& syncFixture()
{
    static const SyncFixture fixture = findSyncFixture();
    return fixture;
}

void testNotes()
{
    check (syncNoteBeats (13) == 1.0 && std::string (syncNoteName (13)) == "1/4", "note 13 is 1/4");
    check (syncNoteBeats (1) == 16.0 && std::string (syncNoteName (1)) == "4/1", "note 1 is four bars");
    check (std::string (syncNoteName (0)) == "Off" && syncNoteBeats (0) == 0.0, "note 0 is Off");

    for (int note = 1; note <= kSyncNotes; ++note)
    {
        check (parseSyncNote (syncNoteName (note)) == note, std::string ("round trip of ") + syncNoteName (note));

        if (note > 1)
            check (syncNoteBeats (note) != syncNoteBeats (note - 1), "notes differ in length");
    }

    check (parseSyncNote (" 1/8d ") == parseSyncNote ("1/8D"), "case and spaces do not matter");
    check (parseSyncNote ("1/8.") == parseSyncNote ("1/8D"), "a dot is a dotted note");
    check (syncNoteBeats (parseSyncNote ("1/8D")) == 0.75, "dotted 1/8 is 0.75 beats");
    check (std::fabs (syncNoteBeats (parseSyncNote ("1/8T")) - 1.0 / 3.0) < 1e-12, "1/8 triplet is a third of a beat");
    check (parseSyncNote ("off") == 0 && parseSyncNote ("Off") == 0, "off is note 0");
    check (parseSyncNote ("1/3") == -1 && parseSyncNote ("500 ms") == -1 && parseSyncNote ("") == -1,
           "other text is no note");
}

// Every syncable knob over the whole catalog: its table rises with the raw value, and the raw value
// a note picks is the nearest one.
void testTables()
{
    int lengths = 0;
    int rates = 0;

    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                const SyncKind kind = syncKindOf (info, knob);
                if (kind == SyncKind::None)
                    continue;

                (kind == SyncKind::Rate ? rates : lengths)++;
                const std::string label = std::string (getUnitName (unit)) + " " + info.key + " "
                                          + info.knobs[knob].name;

                const SyncTable table (info, knob);
                const int window = info.knobs[knob].max - info.knobs[knob].min + 1;
                check (table.kind() == kind
                           && (info.knobs[knob].rateHz != nullptr ? table.count() >= 2 && table.count() <= window
                                                                  : table.count() == window),
                       label + " has a table of its window");

                const int link = info.knobs[knob].link;
                const int linkMin = link >= 0 ? info.knobs[link].min : 0;
                const int variants = link >= 0 ? info.knobs[link].max - linkMin + 1 : 1;
                bool rising = true;
                bool moving = false;
                for (int variant = 0; variant < variants; ++variant)
                {
                    const double* values = table.values (linkMin + variant);
                    for (int i = 1; i < table.count(); ++i)
                    {
                        rising = rising && values[i] >= values[i - 1];
                        moving = moving || values[i] > values[i - 1];
                    }

                    rising = rising && values[0] >= 0.0;
                }

                check (rising, label + " rises with its raw value");
                check (moving, label + " is not flat");

                for (const int note : { 1, 7, 13, 14, 15, 18, 24 })
                {
                    bool clamped = false;
                    const int raw = table.rawFor (note, 500.0, linkMin, clamped);
                    check (raw >= info.knobs[knob].min && raw <= info.knobs[knob].max, label + " picks a raw value in its window");

                    // A rate takes the entry a smaller ratio away, a time the nearer one.
                    const double* values = table.values (linkMin);
                    const double length = syncNoteBeats (note) * 500.0;
                    const double target = kind == SyncKind::Rate ? 1000.0 / length : length;
                    double best = std::numeric_limits<double>::infinity();
                    for (int i = 0; i < table.count(); ++i)
                    {
                        const double distance = kind == SyncKind::Rate
                                                    ? (values[i] > 0.0 ? std::fabs (std::log (values[i] / target))
                                                                       : std::numeric_limits<double>::infinity())
                                                    : std::fabs (values[i] - target);
                        best = std::min (best, distance);
                    }

                    const double picked = values[raw - info.knobs[knob].min];
                    const double pickedDistance = kind == SyncKind::Rate
                                                      ? (picked > 0.0 ? std::fabs (std::log (picked / target)) : best + 1.0)
                                                      : std::fabs (picked - target);
                    check (pickedDistance <= best * (1.0 + 1e-12) + 1e-12, label + " picks the nearest value");
                }
            }
        }

    check (lengths > 0 && rates > 0, "the catalog holds time and rate knobs");
}

void testApply()
{
    const SyncFixture& fixture = syncFixture();
    const int unit = fixture.unit;
    const int effect = fixture.effect;
    const EffectInfo& info = getEffectInfo (unit, effect);
    const int tap1 = fixture.knobs[0];
    const int tap2 = fixture.knobs[1];

    SyncTables tables;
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
    check (tables.ensure (unit, effect, fixture.unsync) == nullptr, "a knob that cannot sync gets none");
    check (tables.ensure (unit, effect, info.knobCount) == nullptr && tables.ensure (unit, 999, 0) == nullptr,
           "a knob that does not exist gets none");

    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    const SyncTable* first = tables.find (unit, effect, tap1);
    const int link1 = info.knobs[tap1].link;
    bool clamped = false;
    const int firstRaw = first->rawFor (parseSyncNote ("1/4"), 500.0, link1 >= 0 ? values[(std::size_t) link1] : 0, clamped);
    check (synced[(std::size_t) tap1] == firstRaw && synced[(std::size_t) tap2] == values[(std::size_t) tap2],
           "only the knob with a table and a note moves");

    tables.ensure (unit, effect, tap2);
    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    applySyncNotes (tables, unit, effect, notes.data(), 400.0, synced.data());
    const SyncTable* second = tables.find (unit, effect, tap2);
    const int link2 = info.knobs[tap2].link;
    const int oneAt500 = first->rawFor (parseSyncNote ("1/4"), 500.0, link1 >= 0 ? values[(std::size_t) link1] : 0, clamped);
    const int twoAt500 = second->rawFor (parseSyncNote ("1/8"), 500.0, link2 >= 0 ? values[(std::size_t) link2] : 0, clamped);
    const int one = first->rawFor (parseSyncNote ("1/4"), 400.0, link1 >= 0 ? values[(std::size_t) link1] : 0, clamped);
    const int two = second->rawFor (parseSyncNote ("1/8"), 400.0, link2 >= 0 ? values[(std::size_t) link2] : 0, clamped);
    check (synced[(std::size_t) tap1] == one && synced[(std::size_t) tap2] == two
               && one <= oneAt500 && two <= twoAt500 && (one < oneAt500 || two < twoAt500),
           "a faster tempo shortens both, 1/8 being half of 1/4");

    synced = values;
    applySyncNotes (tables, unit, effect, notes.data(), std::numeric_limits<double>::quiet_NaN(),
                    synced.data());
    check (synced == values, "no tempo leaves every knob its own value");

    notes[(std::size_t) tap1] = 0;
    applySyncNotes (tables, unit, effect, notes.data(), 500.0, synced.data());
    check (synced[(std::size_t) tap1] == values[(std::size_t) tap1], "Off leaves the knob its own value");
}

void testSettings()
{
    const SyncFixture& fixture = syncFixture();
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, fixture.unit, fixture.effect);
    const int slot = graph.cells[(std::size_t) cell].slot;
    const int tap = fixture.knobs[0];

    SyncSettings settings;
    settings.note[(std::size_t) slot][(std::size_t) tap] = 13;
    settings.note[(std::size_t) slot][(std::size_t) fixture.unsync] = 13;
    settings.note[(std::size_t) (slot + 1)][(std::size_t) tap] = 13;
    settings.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] = (uint8_t) (kSyncNotes + 1);
    sanitizeSync (graph, settings);

    check (settings.note[(std::size_t) slot][(std::size_t) tap] == 13, "a note on a time knob stays");
    check (settings.note[(std::size_t) slot][(std::size_t) fixture.unsync] == 0,
           "a note on a knob that cannot sync goes");
    check (settings.note[(std::size_t) (slot + 1)][(std::size_t) tap] == 0, "a note on an empty slot goes");
    check (settings.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] == 0, "a note past the table goes");
}

void testState()
{
    const SyncFixture& fixture = syncFixture();
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, fixture.unit, fixture.effect);
    const int slot = graph.cells[(std::size_t) cell].slot;

    Store store;
    SyncSettings sync;
    sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[0]] = 14;
    sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] = 3;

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
    stray.note[(std::size_t) slot][(std::size_t) fixture.unsync] = 13;
    stray.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] = 13;
    writeState (store.access(), graph, bytes, &stray);
    check (readState (store.access(), restored, bytes.data(), (int) bytes.size(), &back) == (int) bytes.size()
               && back.note[(std::size_t) slot][(std::size_t) fixture.unsync] == 0
               && back.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] == 13,
           "a state's note on a knob that cannot sync is dropped");
}

std::string presetText (const SyncFixture& fixture, const std::string& sync)
{
    const EffectInfo& info = getEffectInfo (fixture.unit, fixture.effect);
    return R"({"format":"rerack-preset","version":3,"name":"Sync","blocks":[{"cell":"B2","unit":")"
           + std::string (getUnitName (fixture.unit)) + R"(","effect":")" + info.key
           + R"(","strip":{"input":0,"mix":100,"output":0},"knobs":{)"
           + (sync.empty() ? std::string() : R"(},"sync":{)" + sync) + R"(}}],"cables":[
        {"from":"B1","to":"B2"},{"from":"B2","to":"B10"}]})";
}

void testPreset()
{
    const SyncFixture& fixture = syncFixture();
    const EffectInfo& info = getEffectInfo (fixture.unit, fixture.effect);
    const std::string firstField = info.knobs[fixture.knobs[0]].field;
    const std::string secondField = info.knobs[fixture.knobs[1]].field;
    const std::string badField = info.knobs[fixture.unsync].field;
    const auto entry = [] (const std::string& field, const std::string& value) {
        return "\"" + field + "\":" + value;
    };

    Preset preset;
    PresetDiagnostics diagnostics;
    const std::string goodSync = entry (firstField, R"("1/8D")") + "," + entry (secondField, R"("1/4")");
    const bool read = readPreset (presetText (fixture, goodSync), true, preset, diagnostics);
    check (read, "a file with sync notes reads: " + diagnostics.error);

    const int slot = preset.graph.cells[(std::size_t) cellIndex (1, 1)].slot;
    check (preset.sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[0]] == parseSyncNote ("1/8D")
               && preset.sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] == parseSyncNote ("1/4"),
           "the notes land on their knobs");

    const std::string written = writePreset (preset);
    check (written.find ("\"sync\"") != std::string::npos && written.find ("\"1/8D\"") != std::string::npos,
           "the notes are written as note names");

    Preset again;
    check (readPreset (written, true, again, diagnostics) && again.sync.note == preset.sync.note,
           "a written file reads back with the same notes");

    check (readPreset (presetText (fixture, ""), true, again, diagnostics) && ! again.sync.any(),
           "a file without sync reads with sync off");
    check (writePreset (again).find ("\"sync\"") == std::string::npos, "sync off writes no sync key");

    PresetStore store;
    PresetHost host { &store, PresetStore::take, ChainParams { &store, totalParameterCount(), PresetStore::get, PresetStore::set }, PresetStore::sync };
    std::string error;
    check (applyPreset (preset, host, error), "a preset with notes applies");
    check (store.notes[(std::size_t) (slot * kBlockKnobs + fixture.knobs[0])] == parseSyncNote ("1/8D"),
           "the host gets a note");
    check (store.notes[(std::size_t) (slot * kBlockKnobs + fixture.knobs[2])] == 0,
           "the host gets Off for the knobs the file leaves out");

    check (! readPreset (presetText (fixture, entry ("nope", R"("1/4")")), true, again, diagnostics),
           "strict: an unknown knob is refused");
    check (! readPreset (presetText (fixture, entry (badField, R"("1/4")")), true, again, diagnostics),
           "strict: a knob that cannot sync is refused");
    check (! readPreset (presetText (fixture, entry (firstField, R"("1/3")")), true, again, diagnostics),
           "strict: an unknown note is refused");
    check (! readPreset (presetText (fixture, entry (firstField, "5")), true, again, diagnostics),
           "strict: a note that is no string is refused");

    diagnostics = PresetDiagnostics {};
    const std::string lenient = entry ("nope", R"("1/4")") + "," + entry (badField, R"("1/4")") + ","
                                + entry (firstField, R"("1/3")") + "," + entry (secondField, R"("1/4")");
    check (readPreset (presetText (fixture, lenient), false, again, diagnostics)
               && diagnostics.warnings.size() == 3
               && again.sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[1]] == parseSyncNote ("1/4")
               && again.sync.note[(std::size_t) slot][(std::size_t) fixture.knobs[0]] == 0,
           "lenient: bad entries are left out with a warning each, good ones stay");
}
} // namespace

int main()
{
    check (syncFixture().unit >= 0, "the catalog has an effect with syncable knobs");
    testNotes();
    testTables();
    testApply();
    testSettings();
    testState();
    testPreset();

    if (failures != 0)
    {
        std::printf ("time_sync_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("time_sync_test: PASS\n");
    return 0;
}
