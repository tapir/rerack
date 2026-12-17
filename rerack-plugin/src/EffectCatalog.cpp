#include "EffectCatalog.h"

#include <rr_registry.h>

#include <algorithm>
#include <cmath>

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

int getEffectCount (int unit)
{
    return getDevice (unit).effectCount;
}

bool validEffect (int unit, int effect)
{
    return unit >= 0 && unit < kUnitCount && effect >= 0 && effect < getEffectCount (unit);
}

int findEffect (int unit, std::string_view key)
{
    if (unit < 0 || unit >= kUnitCount)
        return -1;

    const auto& device = getDevice (unit);
    for (int effect = 0; effect < device.effectCount; ++effect)
        if (key == device.effects[effect].key)
            return effect;

    return -1;
}

const EffectInfo& getEffectInfo (int unit, int index)
{
    const auto& device = getDevice (unit);
    return device.effects[std::clamp (index, 0, device.effectCount - 1)];
}

WireMask recommendedRoute (const rr_channels& info, int sourceCh)
{
    switch (info.input)
    {
        case RR_IN_LEFT: return wireBit (sourceCh, 0);
        case RR_IN_RIGHT: return wireBit (sourceCh, 1);
        case RR_IN_AVERAGE: return wireBit (sourceCh, 0) | wireBit (sourceCh, 1);
        default: return 0;
    }
}

const char* channelRole (rr_channel_role role, int channel)
{
    switch (role)
    {
        case RR_CH_KEY: return "Key";
        case RR_CH_CARRIER: return "Carrier";
        case RR_CH_MODULATOR: return "Mod";
        case RR_CH_CONTROL: return "Control";
        case RR_CH_UNUSED: return "Dry only";
        case RR_CH_AUDIO: return channel == 0 ? "L" : "R";
    }
    return "";
}

std::string channelBadge (const rr_channels& info)
{
    const char* input = "";
    switch (info.input)
    {
        case RR_IN_AVERAGE:
        case RR_IN_SUM:
        case RR_IN_FOLD: input = "MONO"; break;
        case RR_IN_LEFT: input = "L ONLY"; break;
        case RR_IN_RIGHT: input = "R ONLY"; break;
        case RR_IN_DUAL: return "DUAL MONO";
        case RR_IN_HYBRID:
            return info.left == RR_CH_UNUSED && info.right == RR_CH_UNUSED ? "GENERATOR" : "HYBRID";
        case RR_IN_STEREO: input = "L/R"; break;
        case RR_IN_ROLES:
            if (info.left == RR_CH_CARRIER && info.right == RR_CH_MODULATOR)
                return "CARR / MOD";
            if (info.left == RR_CH_MODULATOR && info.right == RR_CH_CARRIER)
                return "MOD / CARR";
            if (info.left == RR_CH_AUDIO && info.right == RR_CH_KEY)
                return "AUDIO / KEY";
            return std::string (channelRole (info.left, 0)) + " / " + channelRole (info.right, 1);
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
