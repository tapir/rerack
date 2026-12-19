#pragma once

#include "ChainGraph.h"

#include <rr_limits.h>
#include <rr_device.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

class IEngine;

inline constexpr int kUnitCount = RR_DEVICE_COUNT;

struct EngineContext
{
    unsigned sample_rate = 0;
};

using KnobDef = rr_param;
using ChoiceList = rr_choices;
using EffectInfo = rr_effect;
using PageInfo = rr_page;

constexpr uint32_t kHostKnob = RR_NO_OFFSET;
constexpr int kMaxKnobs = RR_MAX_KNOBS;

constexpr int engineRaw (const KnobDef& knob, int raw)
{
    return knob.fixed ? knob.fixedRaw : raw;
}

const rr_device& getDevice (int unit);
const char* getUnitName (int unit);
double getUnitDeviceRate (int unit, double hostRate);
EngineContext getEngineContext (int unit, double hostRate);
int findUnit (std::string_view name);
int getEffectCount (int unit);
bool validEffect (int unit, int effect);
int deviceEffectIndex (int unit, int effect);
int pluginEffectIndex (int unit, int deviceIndex);
int findEffect (int unit, std::string_view key);
const EffectInfo& getEffectInfo (int unit, int index);
std::unique_ptr<IEngine> createEffectEngine (int unit, int index);

inline rr_input_mode effectiveMonoMode (const rr_channels& info, rr_input_mode requested)
{
    return (info.supportedModes & requested) ? requested : info.defaultMode;
}

const char* familyLabel (const char* family);
std::string channelBadge (const rr_channels& info);
WireMask recommendedRoute (const rr_channels& info, int sourceCh);

// Display text of an Int knob's raw value, and the raw value nearest to a typed text. `linked`
// is the raw value of the knob's link, when it has one.
std::string formatKnobValue (const KnobDef& knob, int raw, int linked = 0, bool compact = false);
int parseKnobValue (const KnobDef& knob, const char* text, int linked = 0);

// The number formatKnobValue shows for an Int knob's raw value, in the unit it shows (Hz, ms, s...).
double getKnobUnitValue (const KnobDef& knob, int raw, int linked = 0);
