// A block's strip in place of its effect's own level and mix knobs: for every
// effect that has them, the effect with those knobs fixed and the strip they
// convert to sound as the knobs did. The strip controls themselves map and
// print as the editor shows them.
#include "BlockStrip.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
int failures = 0;

void check (bool condition, const std::string& label)
{
    if (!condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

void testGains ()
{
    const StripGains plain = stripGains (StripSettings{});
    check (plain.input == 1.0f && plain.wet == 1.0f && plain.dry == 0.0f,
           "the plain strip passes the effect untouched");

    StripSettings dry;
    dry.mix = 0.0;
    const StripGains dryGains = stripGains (dry);
    check (dryGains.wet == 0.0f && dryGains.dry == 1.0f, "Mix 0 passes the dry alone, with positive polarity");

    StripSettings half;
    half.mix = 50.0;
    half.outputDb = -6.0;
    const StripGains halfGains = stripGains (half);
    const double power = (double) halfGains.wet * halfGains.wet + (double) halfGains.dry * halfGains.dry;
    check (std::abs (halfGains.wet - halfGains.dry) < 1.0e-7f
               && std::abs (power - std::pow (10.0, -6.0 / 10.0)) < 1.0e-6,
           "the mix is equal power, at the Output level");

    StripSettings off;
    off.outputDb = kStripOutputMin;
    const StripGains offGains = stripGains (off);
    check (offGains.wet == 0.0f && offGains.dry == 0.0f, "Output at its bottom is Off");
}

void testText ()
{
    check (std::strcmp (stripName (kStripInput), "Input Gain") == 0,
           "the strip labels the pre-effect control Input Gain");
    check (formatStrip (kStripInput, -0.04) == "0 dB" && formatStrip (kStripInput, 3.25) == "3.3 dB",
           "Input Gain prints in dB, a tenth at most");
    check (formatStrip (kStripMix, 63.43) == "63.4 %" && formatStrip (kStripMix, 100.0) == "100 %",
           "Mix prints in percent");
    check (formatStrip (kStripOutput, kStripOutputMin) == "Off", "Output prints Off at its bottom");

    for (const char* invalid : { "", "  ", "garbage", "-", "+", "3,5", "nan", "cutoff", "3 cats" })
        check (std::isnan (parseStrip (kStripOutput, invalid)), "bad text must not unmute Output");
    check (parseStrip (kStripOutput, "off") == kStripOutputMin, "Off types as the Output's bottom");
    check (parseStrip (kStripInput, "+3.5 dB") == 3.5 && parseStrip (kStripMix, "62 %") == 62.0,
           "a typed number takes its unit off");
    check (parseStrip (kStripMix, "250") == kStripMixMax && parseStrip (kStripInput, "-99") == kStripInputMin,
           "a typed number is held to the control's range");
}

void testTrim ()
{
    StripSettings strip;
    strip.inputDb = 3.0;
    strip.mix = 40.0;
    strip.outputDb = -5.0;
    const StripGains plain = stripGains (strip);

    check (stripMin (kStripTrim) == -24.0 && stripMax (kStripTrim) == 24.0
               && std::strcmp (stripName (kStripTrim), "Trim") == 0,
           "Trim runs from -24 to +24 dB");
    check (stripValue (StripSettings{}, kStripTrim) == 0.0, "Trim starts at 0");

    bool exact = true;
    bool around = true;
    for (const double trim : { -24.0, -7.5, 0.0, 6.0, 24.0 })
    {
        StripSettings trimmed = strip;
        setStripValue (trimmed, kStripTrim, trim);
        const StripGains gains = stripGains (trimmed);
        const StripGains reference = stripGains (strip);

        exact = exact
                && std::abs (gains.input / reference.input - std::pow (10.0, trim / 20.0))
                       < 1.0e-4 * std::pow (10.0, trim / 20.0)
                && std::abs (gains.wet / reference.wet - std::pow (10.0, -trim / 20.0))
                       < 1.0e-4 * std::pow (10.0, -trim / 20.0);
        around = around
                 && std::abs (gains.input * gains.wet / (reference.input * reference.wet) - 1.0f) < 1.0e-5f
                 && std::abs (gains.input * gains.dry / (reference.input * reference.dry) - 1.0f) < 1.0e-5f;
    }

    check (exact, "the effect sees Input Gain + Trim and the block's output gets Output - Trim");
    check (around, "the level through the block, wet and dry, does not depend on Trim");

    StripSettings off = strip;
    off.outputDb = kStripOutputMin;
    off.trimDb = -24.0;
    check (stripGains (off).wet == 0.0f && stripGains (off).dry == 0.0f,
           "Trim does not wake an Off output");

    StripSettings zero = strip;
    zero.trimDb = 0.0;
    check (stripGains (zero).input == plain.input && stripGains (zero).wet == plain.wet
               && stripGains (zero).dry == plain.dry,
           "a Trim of 0 leaves every gain as it was");

    check (formatStrip (kStripTrim, 6.0) == "6 dB" && parseStrip (kStripTrim, "-3.5 dB") == -3.5
               && parseStrip (kStripTrim, "99") == kStripTrimMax && std::isnan (parseStrip (kStripTrim, "x")),
           "Trim's text prints and parses like Input Gain's");
}

void testDefaults ()
{
    bool everyEffect = true;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const auto strip = defaultStereoStrip (unit, effect);
            for (const auto& settings : strip.channels)
            {
                check (settings.trimDb == 0.0, "no device's own knobs set a trim");
                for (int control = 0; control < kStripControls; ++control)
                {
                    const double value = stripValue (settings, control);
                    everyEffect = everyEffect && std::isfinite (value) && value >= stripMin (control)
                                  && value <= stripMax (control);
                }
            }
        }

    check (everyEffect, "every effect's default strip is inside the controls' ranges");
}
} // namespace

int main ()
{
    std::printf ("Strip controls\n");
    testGains();
    testText();
    testTrim();
    testDefaults();

    std::printf ("%s\n", failures == 0 ? "block_strip_test: PASS" : "block_strip_test: FAIL");
    return failures == 0 ? 0 : 1;
}
