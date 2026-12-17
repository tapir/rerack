#include "ChainState.h"

#include "ParamLayout.h"

#include <cmath>
#include <cstring>

namespace
{
constexpr char kStateMagic[4] = { 'R', 'R', 'V', 'D' };
constexpr uint16_t kStateVersion = 6;
constexpr int kMagicBytes = 4;
constexpr int kVersionBytes = 2;
constexpr int kCountBytes = 4;
// After the graph blob: the magic, a note count and that many (slot, knob, note) triples. Without
// the magic the bytes are not ours, and the bypass flag a host appends never matches it.
constexpr char kSyncMagic[4] = { 'S', 'Y', 'N', 'C' };
constexpr int kSyncEntryBytes = 3;
// After the sync notes: the magic, a count and that many (slot, Own BPM) pairs.
constexpr char kTempoMagic[4] = { 'T', 'E', 'M', 'P' };
constexpr int kTempoEntryBytes = 1 + (int) sizeof (double);

template <class T>
void append (std::vector<uint8_t>& out, T value)
{
    const auto* raw = reinterpret_cast<const uint8_t*> (&value);
    out.insert (out.end(), raw, raw + sizeof (value));
}

double storedValue (const uint8_t* data, int param)
{
    double value = 0.0;
    std::memcpy (&value, data + (std::size_t) param * sizeof (double), sizeof (value));
    return value;
}
} // namespace

void ChainParams::setStrip (int slot, const StereoStrip& strip, bool includeMix) const
{
    for (int control = 0; control < stripControlCount (slot); ++control)
    {
        if (! includeMix && control == kStripMix)
            continue;

        for (int channel = 0; channel < 2; ++channel)
            set (context, stripParam (slot, control, channel),
                 stripValue (strip.channels[(std::size_t) channel], control));
        set (context, stripLinkParam (slot, control), strip.linked[(std::size_t) control] ? 1.0 : 0.0);
    }
}

bool writeState (const ChainParams& params, const ChainGraph& graph, std::vector<uint8_t>& out,
                 const SyncSettings* sync, const TempoSettings* tempo)
{
    out.clear();
    if (! graph.isValid() || params.count < 0 || ! params.get)
        return false;
    out.reserve (kMagicBytes + kVersionBytes + kCountBytes + sizeof (double) * (std::size_t) params.count + 4);

    out.insert (out.end(), kStateMagic, kStateMagic + kMagicBytes);

    append (out, kStateVersion);
    append (out, (uint32_t) params.count);

    for (int param = 0; param < params.count; ++param)
    {
        const double value = params.get (params.context, param);
        if (! std::isfinite (value))
            return false;
        append (out, value);
    }

    std::vector<uint8_t> graphBytes;
    graph.serialize (graphBytes);

    append (out, (uint32_t) graphBytes.size());
    out.insert (out.end(), graphBytes.begin(), graphBytes.end());

    if (sync != nullptr && sync->any())
    {
        std::vector<uint8_t> entries;
        for (int slot = 0; slot < kBlockSlots; ++slot)
            for (int knob = 0; knob < kBlockKnobs; ++knob)
            {
                const uint8_t note = sync->note[(std::size_t) slot][(std::size_t) knob];
                if (note > kSyncNotes)
                    return false;
                if (note != 0)
                    entries.insert (entries.end(), { (uint8_t) slot, (uint8_t) knob, note });
            }

        const uint32_t entryCount = (uint32_t) (entries.size() / kSyncEntryBytes);
        out.insert (out.end(), kSyncMagic, kSyncMagic + 4);
        append (out, entryCount);
        out.insert (out.end(), entries.begin(), entries.end());
    }

    if (tempo == nullptr || ! tempo->any())
        return true;

    std::vector<uint8_t> tempos;
    for (int slot = 0; slot < kBlockSlots; ++slot)
    {
        const BlockTempo& block = tempo->slots[(std::size_t) slot];
        if (! block.own)
            continue;

        if (! std::isfinite (block.bpm) || block.bpm < kBpmMin || block.bpm > kBpmMax)
            return false;
        tempos.push_back ((uint8_t) slot);
        append (tempos, block.bpm);
    }

    const uint32_t temposCount = (uint32_t) (tempos.size() / kTempoEntryBytes);
    out.insert (out.end(), kTempoMagic, kTempoMagic + 4);
    append (out, temposCount);
    out.insert (out.end(), tempos.begin(), tempos.end());
    return true;
}

int readState (const ChainParams& params, ChainGraph& graph, const uint8_t* data, int size,
               SyncSettings* sync, TempoSettings* tempo, bool requireBypass)
{
    if (data == nullptr || size < 0 || params.count < 0 || params.set == nullptr)
        return -1;

    if (size < kMagicBytes || std::memcmp (data, kStateMagic, kMagicBytes) != 0)
        return -1;

    int position = kMagicBytes;

    uint16_t version = 0;
    uint32_t count = 0;
    if (size < position + kVersionBytes + kCountBytes)
        return -1;

    std::memcpy (&version, data + position, kVersionBytes);
    position += kVersionBytes;
    std::memcpy (&count, data + position, kCountBytes);
    position += kCountBytes;

    if (version != kStateVersion || count != (uint32_t) params.count)
        return -1;

    const int doubleBytes = (int) sizeof (double);
    const int paramsStart = position;
    if ((long long) size - position < (long long) count * doubleBytes)
        return -1;

    position += (int) count * doubleBytes;

    uint32_t graphBytes = 0;
    if (size - position < 4)
        return -1;

    std::memcpy (&graphBytes, data + position, 4);
    position += 4;

    if ((long long) size - position < (long long) graphBytes)
        return -1;

    // Read before anything changes, like the graph.
    SyncSettings notes;
    int syncBytes = 0;
    const int syncStart = position + (int) graphBytes;
    if (size - syncStart >= 8 && std::memcmp (data + syncStart, kSyncMagic, 4) == 0)
    {
        uint32_t entryCount = 0;
        std::memcpy (&entryCount, data + syncStart + 4, 4);
        if ((long long) size - syncStart - 8 < (long long) entryCount * kSyncEntryBytes)
            return -1;

        for (uint32_t entry = 0; entry < entryCount; ++entry)
        {
            const uint8_t* triple = data + syncStart + 8 + entry * kSyncEntryBytes;
            if (triple[0] >= kBlockSlots || triple[1] >= kBlockKnobs
                || ! triple[2] || triple[2] > kSyncNotes || notes.note[triple[0]][triple[1]])
                return -1;
            notes.note[triple[0]][triple[1]] = triple[2];
        }

        syncBytes = 8 + (int) entryCount * kSyncEntryBytes;
    }

    TempoSettings own;
    int tempoBytes = 0;
    const int tempoStart = syncStart + syncBytes;
    if (size - tempoStart >= 8 && std::memcmp (data + tempoStart, kTempoMagic, 4) == 0)
    {
        uint32_t entryCount = 0;
        std::memcpy (&entryCount, data + tempoStart + 4, 4);
        if ((long long) size - tempoStart - 8 < (long long) entryCount * kTempoEntryBytes)
            return -1;

        for (uint32_t entry = 0; entry < entryCount; ++entry)
        {
            const uint8_t* pair = data + tempoStart + 8 + entry * kTempoEntryBytes;
            double bpm = 0.0;
            std::memcpy (&bpm, pair + 1, sizeof (bpm));
            if (pair[0] >= kBlockSlots || own.slots[pair[0]].own || ! std::isfinite (bpm)
                || bpm < kBpmMin || bpm > kBpmMax)
                return -1;
            own.slots[pair[0]] = BlockTempo { true, bpm };
        }

        tempoBytes = 8 + (int) entryCount * kTempoEntryBytes;
    }

    const int end = tempoStart + tempoBytes;
    if (requireBypass || end != size)
    {
        if (size - end != 4)
            return -1;
        uint32_t bypass = 0;
        std::memcpy (&bypass, data + end, 4);
        if (bypass > 1)
            return -1;
    }

    // Nothing is published until the whole state, including the host trailer, checks out.
    for (int param = 0; param < params.count; ++param)
        if (! std::isfinite (storedValue (data + paramsStart, param)))
            return -1;

    ChainGraph restored;
    if (restored.unserialize (data + position, graphBytes) != (int) graphBytes)
        return -1;

    for (uint32_t param = 0; param < count; ++param)
        params.set (params.context, (int) param, storedValue (data + paramsStart, (int) param));

    graph = restored;
    if (sync != nullptr)
    {
        sanitizeSync (graph, notes);
        *sync = notes;
    }

    if (tempo != nullptr)
        *tempo = own;

    return end;
}
