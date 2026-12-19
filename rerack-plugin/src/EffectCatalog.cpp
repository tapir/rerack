#include "EffectCatalog.h"

#include <rr_registry.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

const rr_device& getDevice (int unit)
{
    return *rr_devices[std::clamp (unit, 0, kUnitCount - 1)]();
}

const char* getUnitName (int unit)
{
    return getDevice (unit).name;
}

double getUnitDeviceRate (int unit, double hostRate)
{
    return getDevice (unit).deviceRate (hostRate);
}

EngineContext getEngineContext (int unit, double hostRate)
{
    return { static_cast<unsigned> (std::llround (getUnitDeviceRate (unit, hostRate))) };
}

int findUnit (std::string_view name)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        if (name == getUnitName (unit))
            return unit;

    return -1;
}

namespace
{
// Device callbacks and saved graphs use the original indices, including gaps in the plugin catalog.
const std::vector<int>& deviceIndices (int unit)
{
    static const auto indices = [] {
        std::array<std::vector<int>, kUnitCount> result;
        for (int u = 0; u < kUnitCount; ++u)
        {
            const auto& device = getDevice (u);
            const unsigned rate = getEngineContext (u, 48000).sample_rate;
            for (int i = 0; i < device.effectCount; ++i)
            {
                const auto layout = device.channels (i, nullptr, rate)->layout;
                if ((layout == RR_INPUT_STEREO || layout == RR_INPUT_MONO)
                    && std::string_view (device.effects[i].key) != "dp4_no_effect")
                    result[(std::size_t) u].push_back (i);
            }
        }
        return result;
    }();
    return indices[(std::size_t) std::clamp (unit, 0, kUnitCount - 1)];
}
} // namespace

int getEffectCount (int unit)
{
    return (int) deviceIndices (unit).size();
}

bool validEffect (int unit, int effect)
{
    return unit >= 0 && unit < kUnitCount && effect >= 0 && effect < getEffectCount (unit);
}

int deviceEffectIndex (int unit, int effect)
{
    return validEffect (unit, effect) ? deviceIndices (unit)[(std::size_t) effect] : -1;
}

int pluginEffectIndex (int unit, int deviceIndex)
{
    if (unit < 0 || unit >= kUnitCount)
        return -1;
    const auto& indices = deviceIndices (unit);
    const auto it = std::find (indices.begin(), indices.end(), deviceIndex);
    return it == indices.end() ? -1 : (int) (it - indices.begin());
}

int findEffect (int unit, std::string_view key)
{
    if (unit < 0 || unit >= kUnitCount)
        return -1;

    for (int effect = 0; effect < getEffectCount (unit); ++effect)
        if (key == getEffectInfo (unit, effect).key)
            return effect;

    return -1;
}

const EffectInfo& getEffectInfo (int unit, int index)
{
    const auto& indices = deviceIndices (unit);
    const int effect = indices[(std::size_t) std::clamp (index, 0, (int) indices.size() - 1)];
    return getDevice (unit).effects[effect];
}

WireMask recommendedRoute (const rr_channels& info, int sourceCh)
{
    switch (info.input)
    {
        case RR_IN_LEFT: return wireBit (sourceCh, 0);
        case RR_IN_RIGHT: return wireBit (sourceCh, 1);
        case RR_IN_MONO:
        case RR_IN_AVERAGE: return wireBit (sourceCh, 0) | wireBit (sourceCh, 1);
        default: return 0;
    }
}

const char* familyLabel (const char* family)
{
    return std::string_view (family) == RR_FAMILY_SYNTH ? "Synth" : family;
}

std::string channelBadge (const rr_channels& info)
{
    const char* input = "";
    switch (info.input)
    {
        case RR_IN_MONO:
        case RR_IN_AVERAGE:
        case RR_IN_SUM:
        case RR_IN_FOLD: input = "MONO"; break;
        case RR_IN_LEFT: input = "L ONLY"; break;
        case RR_IN_RIGHT: input = "R ONLY"; break;
        case RR_IN_DUAL: return "DUAL MONO";
        case RR_IN_HYBRID: return "HYBRID";
        case RR_IN_STEREO: input = "L/R"; break;
        case RR_IN_ROLES: return {};
    }
    const char* output = info.output == RR_OUT_MONO ? "MONO"
                         : info.output == RR_OUT_LEFT ? "L"
                         : info.output == RR_OUT_RIGHT ? "R" : "L/R";
    return std::string (input) + " > " + output;
}

double getKnobUnitValue (const KnobDef& knob, int raw, int linked)
{
    return knob.device->value (&knob, raw, linked);
}

std::string formatKnobValue (const KnobDef& knob, int raw, int linked, bool compact)
{
    const auto format = compact ? knob.device->formatShort : knob.device->format;
    char text[128];
    const int size = format (&knob, raw, linked, text, sizeof (text));
    if (size < 0)
        return {};
    if (static_cast<std::size_t> (size) < sizeof (text))
        return text;

    std::string result (static_cast<std::size_t> (size), '\0');
    format (&knob, raw, linked, result.data(), result.size() + 1);
    return result;
}

int parseKnobValue (const KnobDef& knob, const char* text, int linked)
{
    return knob.device->parse (&knob, text, linked);
}
