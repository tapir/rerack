// The G Major 2's Classic Chorus is the hardware fixture for version 1 preset conversion: its Mix
// and Out Level knobs become the block strip, and its other knobs stay in the file in order.
#include "EffectCatalog.h"
#include "PresetFile.h"

#include <nlohmann/json.hpp>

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

void testUpgrade()
{
    const std::string chorus = versionOne (getUnitName (kUnitGMajor2), "cchorus",
                                           "        \"speed\": 40,\n        \"mix\": 30,\n"
                                           "        \"out_level\": -6,\n        \"depth\": 70");
    std::string upgraded;
    std::string error;
    check (upgradePreset (chorus, upgraded, error), "a version 1 file upgrades");
    const std::string chorusTwo = upgraded;

    const nlohmann::ordered_json root = nlohmann::ordered_json::parse (upgraded);
    const nlohmann::ordered_json& block = root["blocks"][0];
    check (root["version"] == 4, "it is the current version");
    check (block["strip"] == nlohmann::ordered_json::parse ("{\"input\": 0.0, \"mix\": 30.0, \"output\": -6.0}"),
           "its block holds the strip the Mix and Out Level give");
    check (block["knobs"] == nlohmann::ordered_json::parse ("{\"speed\": 40, \"depth\": 70}"),
           "and keeps every other knob, in order, without them");
    check (! root.contains ("notes"), "a strip that holds them all adds no note");

    std::string same;
    check (upgradePreset (upgraded, same, error) && same == upgraded, "a current file stays as it is");

    Preset preset;
    PresetDiagnostics diagnostics;
    check (readPreset (upgraded, true, preset, diagnostics)
               && std::abs (preset.strips[0].channels[0].mix - 30.0) < 1.0e-9,
           "the upgraded file reads strictly");

    const auto reads = [] (const std::string& text, bool strict, PresetDiagnostics& result) {
        Preset ignored;
        return readPreset (text, strict, ignored, result);
    };

    std::string fixedKnob = chorusTwo;
    fixedKnob.replace (fixedKnob.find ("\"speed\""), 7, "\"mix\": 10, \"speed\"");
    PresetDiagnostics refused;
    check (! reads (fixedKnob, true, refused) && refused.error.find ("\"mix\"") != std::string::npos,
           "a strict read refuses a level or mix knob in a current version file");

    PresetDiagnostics warned;
    check (reads (fixedKnob, false, warned) && warned.warnings.size() == 1,
           "a lenient read drops it and says so");

    const std::string shift = versionOne (getUnitName (kUnitGMajor2), "cchorus",
                                          "        \"speed\": 40,\n        \"mix\": 30,\n"
                                          "        \"out_level\": -6,\n        \"depth\": 70");
    check (upgradePreset (shift, upgraded, error), "a version 1 file upgrades again");
    const std::size_t stripAt = upgraded.find ("      \"strip\"");
    const std::string noStrip = upgraded.substr (0, stripAt)
                                + upgraded.substr (upgraded.find ("      \"knobs\"", stripAt));
    check (! reads (noStrip, true, refused) && refused.error.find ("strip") != std::string::npos,
           "a strict read refuses a current version block without a strip");
}

void testStripFromKnobs()
{
    const auto read = [] (const std::string& block, bool strict, Preset& preset) {
        PresetDiagnostics diagnostics;
        return readPreset (std::string ("{\"format\": \"rerack-preset\", \"version\": 1, "
                                        "\"name\": \"Old\", \"blocks\": [{\"cell\": \"B2\", \"unit\": \"")
                               + getUnitName (kUnitGMajor2)
                               + "\", \"effect\": \"cchorus\", " + block
                               + "}], \"cables\": []}",
                           strict, preset, diagnostics);
    };

    Preset preset;
    check (read ("\"knobs\": {\"mix\": 30, \"out_level\": -6}", true, preset),
           "a block without a strip reads strictly");
    check (std::abs (preset.strips[0].channels[1].mix - 30.0) < 1.0e-9
               && std::abs (preset.strips[0].channels[0].outputDb + 6.0) < 1.0e-9
               && preset.strips[0].channels[0].inputDb == 0.0,
           "it takes the strip its effect's own Mix and Out Level give");

    const EffectInfo& chorus = getEffectInfo (preset.graph.cells[(std::size_t) cellIndex (1, 1)].unit,
                                              preset.graph.cells[(std::size_t) cellIndex (1, 1)].effect);
    bool pinned = true;
    for (int knob = 0; knob < chorus.knobCount; ++knob)
        pinned = pinned
                 && (! chorus.knobs[knob].fixed
                     || preset.knobs[0][(std::size_t) knob] == chorus.knobs[knob].fixedRaw);

    check (pinned, "its Mix and Out Level come back at full effect and 0 dB");

    check (read ("\"strip\": {\"input\": 2, \"mix\": 75, \"output\": -3}, "
                 "\"knobs\": {\"mix\": 30}",
                 true, preset)
               && preset.strips[0] == StripSettings { 2.0, 75.0, -3.0 },
           "a block's own strip wins over its effect's level and mix knobs");

    check (! read ("\"strip\": {\"mix\": 120}", true, preset), "a strict read refuses a Mix over 100");
    check (read ("\"strip\": {\"mix\": 120, \"pan\": 1}", false, preset)
               && preset.strips[0].channels[0].mix == 100.0,
           "a lenient read clamps the strip and drops what it does not know");
}
} // namespace

int main()
{
    testUpgrade();
    testStripFromKnobs();

    std::printf ("%s\n", failures == 0 ? "gm2_preset_file_test: PASS" : "gm2_preset_file_test: FAIL");
    return failures == 0 ? 0 : 1;
}
