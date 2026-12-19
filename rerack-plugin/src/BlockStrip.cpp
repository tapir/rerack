#include "BlockStrip.h"

#include "EffectCatalog.h"
#include "NumberText.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;

double dbGain (double db)
{
    return std::pow (10.0, db / 20.0);
}

rr_blend nativeBlend (int unit, int effect, const int* values)
{
    rr_blend blend {};
    if (! getDevice (unit).blend (deviceEffectIndex (unit, effect), values, &blend))
        blend.wet = 1.0;
    return blend;
}

double clampDb (double db, double low, double high)
{
    return std::isnan (db) ? 0.0 : std::clamp (db, low, high);
}

rr_channel_blend commonBlend (const rr_blend& blend)
{
    return { blend.wet, blend.dry, blend.inputDb, blend.outputDb };
}

bool splitBlend (const rr_blend& blend)
{
    return std::any_of (blend.routes, blend.routes + blend.routeCount,
                        [] (const rr_route& route) { return route.kind == RR_SPLIT_CHANNELS; });
}

// The blend's level after the effect, unclamped: -inf when it passes nothing.
double outputDbOf (const rr_channel_blend& blend)
{
    const double gain = std::hypot (blend.wet, blend.dry);
    return gain > 0.0 ? 20.0 * std::log10 (gain) + blend.outputDb : -HUGE_VAL;
}

StripSettings stripOf (const rr_channel_blend& blend)
{
    StripSettings settings;
    settings.inputDb = clampDb (blend.inputDb, kStripInputMin, kStripInputMax);

    const double outputDb = outputDbOf (blend);
    if (std::isinf (outputDb) && outputDb < 0.0)
    {
        settings.outputDb = kStripOutputMin;
        return settings;
    }

    settings.mix = std::clamp (std::atan2 (blend.wet, blend.dry) * 200.0 / kPi, kStripMixMin,
                               kStripMixMax);
    settings.outputDb = clampDb (outputDb, kStripOutputMin, kStripOutputMax);
    return settings;
}

std::string dbText (double db)
{
    if (std::isinf (db))
        return "Off";

    char text[32];
    formatNumber (text, sizeof (text), "%+.1f dB", db);
    return text;
}
} // namespace

double stripMin (int control)
{
    switch (control)
    {
        case kStripInput: return kStripInputMin;
        case kStripMix: return kStripMixMin;
        case kStripTrim: return kStripTrimMin;
        default: return kStripOutputMin;
    }
}

double stripMax (int control)
{
    switch (control)
    {
        case kStripInput: return kStripInputMax;
        case kStripMix: return kStripMixMax;
        case kStripTrim: return kStripTrimMax;
        default: return kStripOutputMax;
    }
}

double stripValue (const StripSettings& settings, int control)
{
    switch (control)
    {
        case kStripInput: return settings.inputDb;
        case kStripMix: return settings.mix;
        case kStripTrim: return settings.trimDb;
        default: return settings.outputDb;
    }
}

void setStripValue (StripSettings& settings, int control, double value)
{
    const double clamped = std::clamp (std::isnan (value) ? stripMin (control) : value,
                                       stripMin (control), stripMax (control));
    switch (control)
    {
        case kStripInput: settings.inputDb = clamped; break;
        case kStripMix: settings.mix = clamped; break;
        case kStripTrim: settings.trimDb = clamped; break;
        default: settings.outputDb = clamped; break;
    }
}

const char* stripName (int control)
{
    switch (control)
    {
        case kStripInput: return "Input Gain";
        case kStripMix: return "Mix";
        case kStripTrim: return "Trim";
        default: return "Output";
    }
}

std::string formatStrip (int control, double value)
{
    if (control == kStripOutput && value <= kStripOutputMin)
        return "Off";

    // A tenth is the finest step the editor shows; whole values drop it.
    const double tenths = std::round (value * 10.0) / 10.0;
    const bool whole = tenths == std::round (tenths);

    // Adding zero turns a rounded -0 into 0.
    char text[32];
    if (control == kStripMix)
        formatNumber (text, sizeof (text), whole ? "%.0f %%" : "%.1f %%", tenths + 0.0);
    else
        formatNumber (text, sizeof (text), whole ? "%.0f dB" : "%.1f dB", tenths + 0.0);

    return text;
}

double parseStrip (int control, const char* text)
{
    std::string lower = text != nullptr ? text : "";
    std::transform (lower.begin(), lower.end(), lower.begin(),
                    [] (unsigned char c) { return (char) std::tolower (c); });

    const auto trim = [] (std::string& value) {
        value.erase (0, value.find_first_not_of (" \t\r\n"));
        value.erase (value.find_last_not_of (" \t\r\n") + 1);
    };
    trim (lower);
    if (control == kStripOutput && (lower == "off" || lower == "-inf" || lower == "-inf db"))
        return kStripOutputMin;

    const double value = parseField (lower.c_str(), control == kStripMix ? "%" : "db");
    return std::clamp (value, stripMin (control), stripMax (control));
}

StripGains stripGains (const StripSettings& settings)
{
    const double mix = std::clamp (settings.mix, kStripMixMin, kStripMixMax);
    const double trim = clampDb (settings.trimDb, kStripTrimMin, kStripTrimMax);
    const double output = settings.outputDb <= kStripOutputMin
                              ? 0.0
                              : dbGain (std::min (settings.outputDb, kStripOutputMax) - trim);
    const double angle = mix * kPi / 200.0;

    StripGains gains;
    gains.input = (float) dbGain (clampDb (settings.inputDb, kStripInputMin, kStripInputMax) + trim);
    // The ends are exact, so a block at 100 % runs its effect's output untouched.
    gains.wet = (float) (mix >= kStripMixMax ? output : output * std::sin (angle));
    gains.dry = (float) (mix >= kStripMixMax ? 0.0 : output * std::cos (angle));
    return gains;
}

StereoStrip nativeStereoStrip (int unit, int effect, const int* values)
{
    const rr_blend blend = nativeBlend (unit, effect, values);
    if (! splitBlend (blend))
        return stripOf (commonBlend (blend));

    StereoStrip result;
    for (std::size_t ch = 0; ch < result.channels.size(); ++ch)
        result.channels[ch] = stripOf (blend.channels[ch]);
    for (int c = 0; c < kStripControls; ++c)
        result.linked[(std::size_t) c] = stripValue (result.channels[0], c) == stripValue (result.channels[1], c);
    return result;
}

std::vector<std::string> nativeStripLosses (int unit, int effect, const int* values)
{
    const EffectInfo& info = getEffectInfo (unit, effect);
    const rr_blend blend = nativeBlend (unit, effect, values);
    std::vector<std::string> losses;
    const auto knobText = [&] (int index) {
        const auto& knob = info.knobs[index];
        const int raw = std::clamp (values[index], knob.min, knob.max);
        return std::string (knob.name) + " at " + formatKnobValue (knob, raw);
    };

    for (int i = 0; i < blend.routeCount; ++i)
    {
        const auto& route = blend.routes[i];
        const auto first = knobText (route.first);
        switch (route.kind)
        {
            case RR_SPLIT_CHANNELS: break;
            case RR_SPLIT_ENGINES:
                losses.push_back (first + " and " + knobText (route.second)
                                  + " differ, and the strip sets both engines alike");
                break;
            case RR_GATED_DRY:
                losses.push_back (first + " ran the dry through the " + route.processor
                                  + ", and the strip's dry is not gated");
                break;
            case RR_PANNED_DRY:
                losses.push_back (first + " panned the dry, and the strip's dry is not panned");
                break;
        }
    }

    const auto checkLevels = [&] (const rr_channel_blend& levels, const std::string& side) {
        const double inputDb = levels.inputDb;
        if (inputDb < kStripInputMin || inputDb > kStripInputMax)
            losses.push_back (side + stripName (kStripInput) + " of " + dbText (inputDb)
                              + " is outside the strip's range, so it is "
                              + formatStrip (kStripInput, clampDb (inputDb, kStripInputMin, kStripInputMax)));

        const double outputDb = outputDbOf (levels);
        if (outputDb > kStripOutputMax || (outputDb < kStripOutputMin && ! std::isinf (outputDb)))
            losses.push_back (side + "the output level " + dbText (outputDb)
                              + " is outside the strip's Output, so it is "
                              + formatStrip (kStripOutput, clampDb (outputDb, kStripOutputMin, kStripOutputMax)));
    };
    if (splitBlend (blend))
    {
        checkLevels (blend.channels[0], "L: ");
        checkLevels (blend.channels[1], "R: ");
    }
    else
        checkLevels (commonBlend (blend), "");

    return losses;
}

StereoStrip defaultStereoStrip (int unit, int effect)
{
    const EffectInfo& info = getEffectInfo (unit, effect);

    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = info.knobs[knob].def;

    return nativeStereoStrip (unit, effect, values.data());
}
