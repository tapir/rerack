#pragma once

#include <array>
#include <string>
#include <vector>

// The controls every block has around its effect, in place of the devices' own level and mix knobs:
// Input before the effect, then Mix between the effect and its dry signal, then Output. Trim moves
// Input and Output by the same amount in opposite directions: the effect sees Input + Trim and the
// block's output gets Output - Trim, so the level inside the unit changes and the level around it
// does not.
enum StripControl
{
    kStripInput,
    kStripMix,
    kStripOutput,
    kStripTrim,
    kStripControls
};

inline constexpr double kStripInputMin = -24.0;
inline constexpr double kStripInputMax = 24.0;
inline constexpr double kStripMixMin = 0.0;
inline constexpr double kStripMixMax = 100.0;
inline constexpr double kStripOutputMin = -60.0; // Off
inline constexpr double kStripOutputMax = 24.0;
inline constexpr double kStripTrimMin = -24.0;
inline constexpr double kStripTrimMax = 24.0;

struct StripSettings
{
    double inputDb = 0.0;
    double mix = 100.0; // percent of the way from dry to the effect, on an equal-power curve
    double outputDb = 0.0;
    double trimDb = 0.0;

    bool operator== (const StripSettings& other) const
    {
        return inputDb == other.inputDb && mix == other.mix && outputDb == other.outputDb
               && trimDb == other.trimDb;
    }

    bool operator!= (const StripSettings& other) const { return ! (*this == other); }
};

struct StereoStrip
{
    std::array<StripSettings, 2> channels {};
    std::array<bool, kStripControls> linked { true, true, true, true };

    StereoStrip() = default;
    StereoStrip (const StripSettings& both) : channels { both, both } {}

    bool operator== (const StereoStrip& other) const
    {
        return channels == other.channels && linked == other.linked;
    }
    bool operator!= (const StereoStrip& other) const { return ! (*this == other); }
};

StereoStrip nativeStereoStrip (int unit, int effect, const int* values);
StereoStrip defaultStereoStrip (int unit, int effect);

double stripMin (int control);
double stripMax (int control);
double stripValue (const StripSettings& settings, int control);
void setStripValue (StripSettings& settings, int control, double value);

// What the editor and the host show for one control's value, and the value a typed text names.
const char* stripName (int control);
std::string formatStrip (int control, double value);
double parseStrip (int control, const char* text); // NaN for invalid text

// The gains a block runs: input (Input + Trim) on what reaches it, wet on its effect's output, dry on
// its delayed input; Output - Trim is in both of those.
struct StripGains
{
    float input = 1.0f;
    float wet = 1.0f;
    float dry = 0.0f;
};

StripGains stripGains (const StripSettings& settings);

// Routing or levels that independent strip controls cannot reproduce.
std::vector<std::string> nativeStripLosses (int unit, int effect, const int* values);
