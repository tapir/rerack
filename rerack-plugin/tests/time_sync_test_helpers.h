#pragma once

#include "ChainGraph.h"
#include "ChainState.h"
#include "EffectCatalog.h"
#include "ParamLayout.h"
#include "PresetFile.h"
#include "TimeSync.h"

#include <cstddef>
#include <cstring>
#include <vector>

namespace time_sync_test_helpers
{
inline int effectOf (int unit, const char* key)
{
    for (int effect = 0; effect < getEffectCount (unit); ++effect)
        if (std::strcmp (getEffectInfo (unit, effect).key, key) == 0)
            return effect;

    return -1;
}

inline int knobOf (const EffectInfo& info, const char* name)
{
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (std::strcmp (info.knobs[knob].name, name) == 0)
            return knob;

    return -1;
}

inline const KnobDef* knobNamed (const EffectInfo& info, const char* name)
{
    const int knob = knobOf (info, name);
    return knob >= 0 ? &info.knobs[knob] : nullptr;
}

inline SyncKind kindOf (int unit, const char* effectKey, const char* knobName)
{
    const int effect = effectOf (unit, effectKey);
    if (effect < 0)
        return SyncKind::None;

    const EffectInfo& info = getEffectInfo (unit, effect);
    return syncKindOf (info, knobOf (info, knobName));
}

inline int rawAt (int unit, const char* effectKey, const char* knobName, int note, double bpm,
                  int linked, bool& clamped)
{
    const EffectInfo& info = getEffectInfo (unit, effectOf (unit, effectKey));
    const SyncTable table (info, knobOf (info, knobName));
    return table.rawFor (note, 60000.0 / bpm, linked, clamped);
}

struct Store
{
    std::vector<double> values = std::vector<double> ((std::size_t) totalParameterCount(), 0.0);

    static double get (void* context, int param)
    {
        return static_cast<Store*> (context)->values[(std::size_t) param];
    }

    static void set (void* context, int param, double value)
    {
        static_cast<Store*> (context)->values[(std::size_t) param] = value;
    }

    ChainParams access() { return ChainParams { this, totalParameterCount(), get, set }; }
};

struct PresetStore
{
    std::vector<double> values = std::vector<double> ((std::size_t) totalParameterCount(), 0.0);
    ChainGraph graph;
    std::vector<int> notes = std::vector<int> ((std::size_t) (kBlockSlots * kBlockKnobs), 7);

    static double get (void* context, int param)
    {
        return static_cast<PresetStore*> (context)->values[(std::size_t) param];
    }

    static void set (void* context, int param, double value)
    {
        static_cast<PresetStore*> (context)->values[(std::size_t) param] = value;
    }

    static bool take (void* context, const ChainGraph& next)
    {
        static_cast<PresetStore*> (context)->graph = next;
        return true;
    }

    static void sync (void* context, int slot, int knob, int note)
    {
        static_cast<PresetStore*> (context)->notes[(std::size_t) (slot * kBlockKnobs + knob)] = note;
    }
};
} // namespace time_sync_test_helpers
