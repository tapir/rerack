#pragma once

#include "ChainGraph.h"
#include "EffectCatalog.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// The note values a time or rate knob can follow, 4/1 (four bars) down to 1/32 with a dotted and a
// triplet form of each. Note 0 is Off. The order is stored in states, so entries are only appended.
constexpr int kSyncNotes = 24;

const char* syncNoteName (int note);
double syncNoteBeats (int note);
// The note a text such as "1/8", "1/8D", "1/8T" or "1/4." names, 0 for "off", else -1.
int parseSyncNote (const std::string& text);

enum class SyncKind : uint8_t
{
    None = RR_SYNC_NONE,
    Length = RR_SYNC_LENGTH, // a time: the note's length in ms
    Rate = RR_SYNC_RATE // a speed: one cycle per note, in Hz
};

// Whether a knob can follow a note: its text is a time or an LFO rate, it is not a modulation
// depth, and no tempo knob of its effect already drives it.
SyncKind syncKindOf (const EffectInfo& info, int knob);

// Whether the rack's tempo reaches the effect: a tempo knob of its own drives a note or a rate, or
// the device has a BPM knob for the tempo to stand in for. Such a block has a tempo to choose.
bool hasTempoControl (const EffectInfo& info);

// What the editor shows for a knob: its note, and the raw value the note stands for right now.
struct SyncView
{
    int note = 0;
    int raw = 0;
    bool clamped = false;
    bool timed = false; // `raw` is the note's value; false without a tempo, where the knob keeps its own
};

// The note of each knob of each slot, as a state and a preset file hold them.
struct SyncSettings
{
    std::array<std::array<uint8_t, kBlockKnobs>, kBlockSlots> note {};

    bool any() const;
};

// Drops every note of a knob the graph's block in that slot cannot sync.
void sanitizeSync (const ChainGraph& graph, SyncSettings& settings);

// What a knob's raw values mean as a time (ms) or a rate (Hz), derived from the catalog's own
// formatting, and the raw value nearest to a note.
class SyncTable
{
public:
    SyncTable (const EffectInfo& info, int knob);

    SyncKind kind() const { return syncKind; }
    // The knob's value for each raw value in its window, per value of its link knob.
    const double* values (int linked) const;
    int count() const { return rawCount; }

    // The raw value whose time or rate is nearest to `note` at `beatMs`. `clamped` says the note
    // lies outside what the knob can reach.
    int rawFor (int note, double beatMs, int linked, bool& clamped) const noexcept;

private:
    SyncKind syncKind = SyncKind::None;
    int firstRaw = 0;
    int rawCount = 0;
    int firstLinked = 0;
    int linkedCount = 1;
    std::vector<double> table;
};

// The tables of every knob that has been given a note. The main thread builds them, so the audio
// thread only reads: a table is published once and never changes.
class SyncTables
{
public:
    SyncTables();

    // Null for a knob that cannot sync.
    const SyncTable* ensure (int unit, int effect, int knob);
    const SyncTable* find (int unit, int effect, int knob) const noexcept;

private:
    int indexOf (int unit, int effect, int knob) const noexcept;

    std::array<std::vector<int>, kUnitCount> firstIndex;
    std::unique_ptr<std::atomic<const SyncTable*>[]> published;
    std::vector<std::unique_ptr<SyncTable>> owned;
};

// Replaces the raw value of each knob that has a note, in the block's `values`, with the one its
// note gives at `beatMs`. `notes` holds one note per knob of the effect. A knob whose table is not
// built, or a `beatMs` that is not a number, leaves the value alone.
void applySyncNotes (const SyncTables& tables, int unit, int effect, const uint8_t* notes,
                     double beatMs, int* values) noexcept;
