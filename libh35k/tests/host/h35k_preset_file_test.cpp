#include "EffectCatalog.h"
#include "PresetFile.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace
{
int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

// A version 1 file as the importer writes it: one block, with every knob it names.
std::string versionOne (const std::string& unit, const std::string& effect, const std::string& knobs)
{
    return "{\n  \"format\": \"rerack-preset\",\n  \"version\": 1,\n  \"name\": \"Old\",\n"
           "  \"blocks\": [\n    {\n      \"cell\": \"B2\",\n      \"unit\": \""
           + unit + "\",\n      \"effect\": \"" + effect
           + "\",\n      \"bypass\": false,\n      \"knobs\": {\n" + knobs
           + "\n      }\n    }\n  ],\n  \"cables\": [\n    {\n      \"from\": \"B1\",\n"
             "      \"to\": \"B2\"\n    },\n    {\n      \"from\": \"B2\",\n      \"to\": \"B10\"\n"
             "    }\n  ]\n}\n";
}
} // namespace

int main()
{
    const std::string shift = versionOne (getUnitName (kUnitH3500), "h35k_diatonicshift",
                                          "        \"left_mix\": 40,\n        \"right_mix\": 80");
    std::string upgraded;
    std::string error;
    check (upgradePreset (shift, upgraded, error), "a file with a Left and Right Mix upgrades");

    Preset original, converted;
    PresetDiagnostics diagnostics;
    check (readPreset (shift, false, original, diagnostics) && diagnostics.warnings.empty(),
           "unequal mixes need no loss warning");
    check (readPreset (upgraded, true, converted, diagnostics) && converted.notes.empty(),
           "a converted stereo strip needs no loss note");
    const auto& strip = converted.strips[0];
    check (strip.channels[0].mix < strip.channels[1].mix && ! strip.linked[kStripMix],
           "the two mixes survive conversion independently");
    for (std::size_t channel = 0; channel < strip.channels.size(); ++channel)
    {
        const auto& expected = original.strips[0].channels[channel];
        const auto& actual = strip.channels[channel];
        check (actual.mix == std::round (expected.mix * 100.0) / 100.0
                   && actual.outputDb == std::round (expected.outputDb * 100.0) / 100.0,
               "the channel keeps its own mix and level at preset precision");
    }

    std::printf ("%s\n", failures == 0 ? "h35k_preset_file_test: PASS" : "h35k_preset_file_test: FAIL");
    return failures == 0 ? 0 : 1;
}
