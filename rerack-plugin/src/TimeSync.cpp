#include "TimeSync.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace
{
struct NoteDef
{
    const char* name;
    double beats;
};

constexpr NoteDef kNotes[kSyncNotes] = {
    { "4/1", 16.0 }, { "4/1D", 24.0 }, { "4/1T", 32.0 / 3.0 },
    { "2/1", 8.0 }, { "2/1D", 12.0 }, { "2/1T", 16.0 / 3.0 },
    { "1/1", 4.0 }, { "1/1D", 6.0 }, { "1/1T", 8.0 / 3.0 },
    { "1/2", 2.0 }, { "1/2D", 3.0 }, { "1/2T", 4.0 / 3.0 },
    { "1/4", 1.0 }, { "1/4D", 1.5 }, { "1/4T", 2.0 / 3.0 },
    { "1/8", 0.5 }, { "1/8D", 0.75 }, { "1/8T", 1.0 / 3.0 },
    { "1/16", 0.25 }, { "1/16D", 0.375 }, { "1/16T", 1.0 / 6.0 },
    { "1/32", 0.125 }, { "1/32D", 0.1875 }, { "1/32T", 1.0 / 12.0 },
};

std::string lowered (const std::string& text)
{
    std::string result;
    for (const char c : text)
        if (std::isspace ((unsigned char) c) == 0)
            result += (char) std::tolower ((unsigned char) c);

    return result;
}

rr_role roleOf (const KnobDef& knob)
{
    return knob.device->role ? knob.device->role (&knob) : RR_NORMAL;
}

double knobPhysical (const KnobDef& knob, int raw, int linked, SyncKind kind)
{
    if (knob.rateHz != nullptr)
        return knob.rateHz (raw, linked);

    return kind == SyncKind::Length ? knob.device->milliseconds (&knob, raw, linked)
                                    : getKnobUnitValue (knob, raw, linked);
}
} // namespace

const char* syncNoteName (int note)
{
    return note >= 1 && note <= kSyncNotes ? kNotes[note - 1].name : "Off";
}

double syncNoteBeats (int note)
{
    return note >= 1 && note <= kSyncNotes ? kNotes[note - 1].beats : 0.0;
}

int parseSyncNote (const std::string& text)
{
    std::string clean = lowered (text);
    if (clean == "off")
        return 0;

    if (! clean.empty() && clean.back() == '.')
        clean.back() = 'd';

    for (int note = 1; note <= kSyncNotes; ++note)
        if (clean == lowered (kNotes[note - 1].name))
            return note;

    return -1;
}

SyncKind syncKindOf (const EffectInfo& info, int knobIndex)
{
    if (knobIndex < 0 || knobIndex >= info.knobCount)
        return SyncKind::None;

    const KnobDef& knob = info.knobs[knobIndex];
    return static_cast<SyncKind> (knob.device->syncKind (&knob));
}

bool hasTempoControl (const EffectInfo& info)
{
    if (info.bpmKnob >= 0)
        return true;

    for (int knob = 0; knob < info.knobCount; ++knob)
        if (roleOf (info.knobs[knob]) == RR_DIVISION
            || syncKindOf (info, knob) != SyncKind::None)
            return true;

    return false;
}

bool SyncSettings::any() const
{
    for (const auto& slot : note)
        for (const uint8_t value : slot)
            if (value != 0)
                return true;

    return false;
}

void sanitizeSync (const ChainGraph& graph, SyncSettings& settings)
{
    std::array<const EffectInfo*, kBlockSlots> blocks {};
    for (int cell = 0; cell < kGridCells; ++cell)
        if (graph.hasEffect (cell))
        {
            const GridBlock& block = graph.cells[(std::size_t) cell];
            if (block.slot >= 0 && block.slot < kBlockSlots)
                blocks[(std::size_t) block.slot] = &getEffectInfo (block.unit, block.effect);
        }

    for (int slot = 0; slot < kBlockSlots; ++slot)
        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            uint8_t& note = settings.note[(std::size_t) slot][(std::size_t) knob];
            if (note != 0
                && (note > kSyncNotes || blocks[(std::size_t) slot] == nullptr
                    || syncKindOf (*blocks[(std::size_t) slot], knob) == SyncKind::None))
                note = 0;
        }
}

SyncTable::SyncTable (const EffectInfo& info, int knobIndex)
    : syncKind (syncKindOf (info, knobIndex))
{
    if (syncKind == SyncKind::None)
        return;

    const KnobDef& knob = info.knobs[knobIndex];
    firstRaw = knob.min;
    rawCount = knob.max - knob.min + 1;

    // Only a knob whose text depends on another knob needs a table for each of that knob's values.
    if (knob.link >= 0 && knob.link < info.knobCount)
    {
        firstLinked = info.knobs[knob.link].min;
        linkedCount = info.knobs[knob.link].max - firstLinked + 1;
    }

    table.reserve ((std::size_t) rawCount * (std::size_t) linkedCount);
    for (int linked = 0; linked < linkedCount; ++linked)
        for (int raw = knob.min; raw <= knob.max; ++raw)
            table.push_back (knobPhysical (knob, raw, firstLinked + linked, syncKind));

    // A library rate may be known for only the start of the window; the table stops where it does.
    if (knob.rateHz != nullptr && linkedCount == 1)
    {
        int known = 1;
        while (known < rawCount && std::isfinite (table[(std::size_t) known])
               && table[(std::size_t) known] >= table[(std::size_t) known - 1])
            ++known;

        table.resize ((std::size_t) known);
        rawCount = known;
    }
}

const double* SyncTable::values (int linked) const
{
    const int variant = std::clamp (linked - firstLinked, 0, linkedCount - 1);
    return table.data() + (std::size_t) variant * (std::size_t) rawCount;
}

int SyncTable::rawFor (int note, double beatMs, int linked, bool& clamped) const noexcept
{
    clamped = false;
    const double length = syncNoteBeats (note) * beatMs;
    if (rawCount < 1 || ! (length > 0.0) || ! std::isfinite (length))
        return firstRaw;

    const double target = syncKind == SyncKind::Rate ? 1000.0 / length : length;
    const double* first = values (linked);
    const double* last = first + rawCount;
    const double* above = std::lower_bound (first, last, target);

    const double slack = 1e-9 * std::max (1.0, std::fabs (target));
    clamped = target < first[0] - slack || target > last[-1] + slack;

    if (above == first)
        return firstRaw;

    if (above == last)
        return firstRaw + rawCount - 1;

    // Rates sit on a ratio scale, so the nearer one is the one a smaller ratio away.
    const double* below = above - 1;
    const bool lower = syncKind == SyncKind::Rate ? (*below > 0.0 && target / *below <= *above / target)
                                                  : target - *below <= *above - target;
    return firstRaw + (int) ((lower ? below : above) - first);
}

SyncTables::SyncTables()
{
    int total = 0;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            firstIndex[(std::size_t) unit].push_back (total);
            total += getEffectInfo (unit, effect).knobCount;
        }

    published = std::make_unique<std::atomic<const SyncTable*>[]> ((std::size_t) total);
    for (int i = 0; i < total; ++i)
        published[(std::size_t) i].store (nullptr, std::memory_order_relaxed);
}

int SyncTables::indexOf (int unit, int effect, int knob) const noexcept
{
    if (unit < 0 || unit >= kUnitCount || effect < 0
        || effect >= (int) firstIndex[(std::size_t) unit].size() || knob < 0
        || knob >= getEffectInfo (unit, effect).knobCount)
        return -1;

    return firstIndex[(std::size_t) unit][(std::size_t) effect] + knob;
}

const SyncTable* SyncTables::ensure (int unit, int effect, int knob)
{
    const int index = indexOf (unit, effect, knob);
    if (index < 0)
        return nullptr;

    if (const SyncTable* built = published[(std::size_t) index].load (std::memory_order_acquire))
        return built;

    auto table = std::make_unique<SyncTable> (getEffectInfo (unit, effect), knob);
    if (table->kind() == SyncKind::None)
        return nullptr;

    const SyncTable* result = table.get();
    owned.push_back (std::move (table));
    published[(std::size_t) index].store (result, std::memory_order_release);
    return result;
}

const SyncTable* SyncTables::find (int unit, int effect, int knob) const noexcept
{
    const int index = indexOf (unit, effect, knob);
    return index < 0 ? nullptr : published[(std::size_t) index].load (std::memory_order_acquire);
}

void applySyncNotes (const SyncTables& tables, int unit, int effect, const uint8_t* notes,
                     double beatMs, int* values) noexcept
{
    if (std::isnan (beatMs))
        return;

    const EffectInfo& info = getEffectInfo (unit, effect);
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        const SyncTable* table = notes[knob] != 0 ? tables.find (unit, effect, knob) : nullptr;
        if (table == nullptr)
            continue;

        const int link = info.knobs[knob].link;
        bool clamped = false;
        values[knob] = table->rawFor (notes[knob], beatMs, link >= 0 && link < info.knobCount ? values[link] : 0,
                                      clamped);
    }
}
