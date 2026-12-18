#include "ChainGraph.h"
#include "ChainState.h"
#include "EffectCatalog.h"
#include "ParamLayout.h"
#include "PresetFile.h"

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

#ifndef PRESETS_DIR
 #error "PRESETS_DIR must be defined by the plugin build"
#endif

namespace
{
typedef std::filesystem::path Path;

constexpr const char* kSampleName = "Test Preset";

int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

// What the plugin's parameter list looks like to the preset functions.
struct Store
{
    std::vector<double> values = std::vector<double> ((std::size_t) totalParameterCount(), 0.0);
    ChainGraph graph;

    static double get (void* context, int param)
    {
        return static_cast<Store*> (context)->values[(std::size_t) param];
    }

    static void set (void* context, int param, double value)
    {
        static_cast<Store*> (context)->values[(std::size_t) param] = value;
    }

    static bool take (void* context, const ChainGraph& next)
    {
        static_cast<Store*> (context)->graph = next;
        return true;
    }

    static void takeTempo (void* context, int slot, const BlockTempo& tempo)
    {
        static_cast<Store*> (context)->tempo[(std::size_t) slot] = tempo;
    }

    ChainParams access()
    {
        return ChainParams { this, totalParameterCount(), get, set };
    }

    PresetHost host()
    {
        return PresetHost { this, take, access(), nullptr, takeTempo };
    }

    std::array<BlockTempo, kBlockSlots> tempo {};
};

int rawKnob (const ChainGraph& graph, int slot, int knob)
{
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.hasEffect (cell) || graph.cells[(std::size_t) cell].slot != slot)
            continue;

        const GridBlock& block = graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        if (knob >= info.knobCount)
            return 0;

        return knob % 3 == 0 ? info.knobs[knob].max : info.knobs[knob].min;
    }

    return 0;
}

StereoStrip sampleStrip (int slot)
{
    StripSettings strip;
    strip.inputDb = 1.5 * slot - 3.0;
    strip.mix = 40.0 + 7.25 * slot;
    strip.outputDb = slot == 1 ? kStripOutputMin : -6.5;
    strip.trimDb = slot == 2 ? -4.5 : 0.0;
    StereoStrip result (strip);
    if (slot == 1)
    {
        result.channels[1] = { 0.0, 27.5, -12.0, 3.25 };
        result.linked.fill (false);
    }
    return result;
}

struct SampleEffect
{
    int unit;
    int effect;
};

bool hasKnobKind (const EffectInfo& info, bool wantFixed)
{
    for (int knob = 0; knob < info.knobCount; ++knob)
        if ((info.knobs[knob].fixed != 0) == wantFixed)
            return true;

    return false;
}

SampleEffect firstEffectWith (bool wantFixed, bool wantFree)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            if ((! wantFixed || hasKnobKind (info, true))
                && (! wantFree || hasKnobKind (info, false)))
                return { unit, effect };
        }

    return { 0, 0 };
}

SampleEffect anotherEffectIn (SampleEffect chosen)
{
    for (int effect = 0; effect < getEffectCount (chosen.unit); ++effect)
        if (effect != chosen.effect)
            return { chosen.unit, effect };

    return chosen;
}

SampleEffect effectInOtherUnit (SampleEffect chosen)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        if (unit != chosen.unit && getEffectCount (unit) > 0)
            return { unit, 0 };

    return anotherEffectIn (chosen);
}

struct SampleEffects
{
    SampleEffect first;
    SampleEffect second;
    SampleEffect third;
};

const SampleEffects& sampleEffects()
{
    static const SampleEffects effects = [] {
        const SampleEffect first = firstEffectWith (false, true);
        return SampleEffects { first, anotherEffectIn (first), effectInOtherUnit (first) };
    }();
    return effects;
}

// A graph with a branch, a bypassed block and the default cable straight from In to Out.
ChainGraph sampleGraph()
{
    const SampleEffects& effects = sampleEffects();
    ChainGraph graph = ChainGraph::makeDefault();
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int third = cellIndex (2, 4);

    graph.place (first, effects.first.unit, effects.first.effect);
    graph.place (second, effects.second.unit, effects.second.effect);
    graph.place (third, effects.third.unit, effects.third.effect);

    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);
    graph.toggleCable (first, third);
    graph.toggleCable (third, kOutputCell);
    graph.setBypass (second, true);
    return graph;
}

Preset samplePreset()
{
    const ChainGraph graph = sampleGraph();
    check (graph.isValid(), "the sample graph is valid");
    Preset preset = presetFromGraph (
        graph, [&graph] (int slot, int knob) { return rawKnob (graph, slot, knob); },
        sampleStrip);

    preset.name = kSampleName;
    preset.source.device = "Test Device";
    preset.source.bank = "Bank 1";
    preset.source.number = "12";
    preset.source.firmware = "Test Firmware";
    preset.bpmSource = kManualBpm;
    preset.hasManualBpm = true;
    preset.manualBpm = 96.25;
    preset.master = StripSettings { 1.1, 100.0, -7.25 };
    preset.notes.push_back ("a note");
    return preset;
}

// The strips and the knobs a file holds, which the fixed knobs are not.
bool sameBlocks (const Preset& a, const Preset& b)
{
    if (a.strips != b.strips)
        return false;

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! b.graph.hasEffect (cell))
            continue;

        const GridBlock& block = b.graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        for (int knob = 0; knob < info.knobCount; ++knob)
            if (! info.knobs[knob].fixed
                && a.knobs[(std::size_t) block.slot][(std::size_t) knob]
                       != b.knobs[(std::size_t) block.slot][(std::size_t) knob])
                return false;
    }

    return true;
}

void testRoundTrip()
{
    const Preset preset = samplePreset();
    const std::string text = writePreset (preset);

    check (! text.empty() && text.back() == '\n', "the file ends with a line break");
    check (text.find ("\n  \"format\"") != std::string::npos, "the file indents by two spaces");

    const std::size_t order[] { text.find ("\"format\""), text.find ("\"version\""),
                                text.find ("\"name\""), text.find ("\"source\""),
                                text.find ("\"settings\""), text.find ("\"blocks\""),
                                text.find ("\"cables\""), text.find ("\"notes\"") };
    bool ordered = true;
    for (std::size_t i = 0; i < std::size (order); ++i)
        ordered = ordered && order[i] != std::string::npos && (i == 0 || order[i] > order[i - 1]);

    check (ordered, "the keys keep the format's order");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, restored, diagnostics), "the written file reads strictly");
    check (diagnostics.warnings.empty(), "a strict read of a clean file warns about nothing");
    check (restored.name == preset.name && restored.source.device == preset.source.device
               && restored.source.bank == preset.source.bank
               && restored.source.number == preset.source.number
               && restored.source.firmware == preset.source.firmware,
           "the name and the source come back");
    check (restored.bpmSource == 0 && restored.hasManualBpm
               && restored.manualBpm == preset.manualBpm && restored.master == preset.master
               && ! restored.hasMasterMix,
           "the settings come back exactly");
    check (restored.notes == preset.notes, "the notes come back");
    check (restored.graph == preset.graph, "the graph comes back");
    check (sameBlocks (restored, preset), "every strip and every knob but the fixed ones come back");

    check (writePreset (restored) == text, "a second write is identical");

    // The file names units and effects the way the plugin does, and every knob the effect has.
    const int cell = cellIndex (1, 1);
    const SampleEffect sample = sampleEffects().first;
    const EffectInfo& info = getEffectInfo (sample.unit, sample.effect);
    const std::string unitName = getUnitName (sample.unit);
    check (text.find (std::string ("\"unit\": \"") + unitName + "\"") != std::string::npos,
           "a block names its unit");
    check (text.find (std::string ("\"effect\": \"") + info.key + "\"") != std::string::npos,
           "a block names its effect");
    check (text.find (std::string ("\"cell\": \"") + cellName (cell) + "\"") != std::string::npos,
           "a block names its cell");

    const nlohmann::ordered_json root = nlohmann::ordered_json::parse (text);
    bool wires = ! root["cables"].empty();
    for (const auto& cable : root["cables"])
        wires = wires && cable.size() == 2 && cable.contains ("from") && cable.contains ("to");
    check (wires, "every grouped stereo cable names only from and to");
    check (root["settings"].size() == 4 && ! root["settings"].contains ("master_mix"),
           "legacy settings do not gain any stereo fields or a master mix");

    const nlohmann::ordered_json block = root["blocks"][0];
    bool everyKnob = block["effect"] == info.key;
    for (int knob = 0; knob < info.knobCount; ++knob)
        everyKnob = everyKnob && block["knobs"].contains (info.knobs[knob].field) != info.knobs[knob].fixed;

    check (everyKnob, "the file holds every knob of the effect but the fixed ones");
    check (block["strip"].size() == kStripControls - 1 && block["strip"].contains ("mix")
               && ! block["strip"].contains ("trim"),
           "a block holds its strip, and a trim of 0 is left out");
}

// A block's Own BPM in the file.
void testTempo()
{
    Preset preset = samplePreset();
    preset.tempo[1] = BlockTempo { true, 90.555 };

    const std::string text = writePreset (preset);
    check (text.find ("\"tempo\": 90.5") != std::string::npos,
           "an Own tempo is a number in its block");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, restored, diagnostics), "a file with a tempo reads strictly");
    check (restored.tempo[1].own && restored.tempo[1].bpm == 90.555 && ! restored.tempo[0].own
               && ! restored.tempo[2].own,
           "the Own BPM comes back and the other blocks follow");
    check (writePreset (restored) == text, "a second write of the Own tempo is identical");

    Store store;
    check (applyPreset (restored, store.host(), diagnostics.error), "the preset applies");
    check (store.tempo[1].own && store.tempo[1].bpm == 90.555 && ! store.tempo[0].own,
           "applying it sets the block's Own BPM and lets the others follow");

    // A block without a tempo field follows, whatever the preset's settings say.
    Preset following = samplePreset();
    following.bpmSource = kManualBpm;
    following.hasManualBpm = true;
    following.manualBpm = 120.0;
    Preset plain;
    check (readPreset (writePreset (following), true, plain, diagnostics),
           "a current file without a tempo reads");
    check (! plain.tempo[0].own && ! plain.tempo[1].own && ! plain.tempo[2].own,
           "a block the file leaves without a tempo follows, whatever its settings say");
}

bool stripApplied (const Store& store, int slot, const StereoStrip& expected)
{
    const int count = slot == kBlockSlots ? kStripBankControls : kStripControls;
    for (int control = 0; control < count; ++control)
    {
        if (store.values[stripLinkParam (slot, control)] != (expected.linked[control] ? 1.0 : 0.0))
            return false;

        for (int channel = 0; channel < 2; ++channel)
            if (store.values[stripParam (slot, control, channel)]
                != stripValue (expected.channels[channel], control))
                return false;
    }

    return true;
}

void testStereo()
{
    Preset preset = samplePreset();
    preset.hasMasterMix = true;
    preset.master.channels[0] = { 0.0, 0.0, -2.0 };
    preset.master.channels[1] = { 4.5, 65.5, 0.0 };
    preset.master.linked = { false, false, false, true };
    preset.strips[0].linked[kStripTrim] = false;
    preset.strips[0].channels[1].mix = 35.0;

    const std::string text = writePreset (preset);
    const auto root = nlohmann::ordered_json::parse (text);
    const auto& settings = root["settings"];
    check (! settings.contains ("master_input") && settings["master_input_right"] == 4.5
               && settings["master_mix"] == 0.0 && settings["master_mix_right"] == 65.5
               && settings["master_mix_linked"] == false,
           "zero master mix is explicit and independent of right values and links");
    const auto& strip = root["blocks"][0]["strip"];
    check (strip["trim_linked"] == false && ! strip.contains ("trim_right")
               && strip["mix_right"] == 35.0 && ! strip.contains ("mix_linked"),
           "equal values may be unlinked and linked values may be offset");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, restored, diagnostics) && restored.hasMasterMix
               && restored.master == preset.master && restored.strips == preset.strips
               && writePreset (restored) == text,
           "both channels and every link survive a strict round trip");

    Store store;
    check (applyPreset (restored, store.host(), diagnostics.error)
               && stripApplied (store, kBlockSlots, preset.master)
               && stripApplied (store, 0, preset.strips[0])
               && stripApplied (store, 1, preset.strips[1]),
           "applying stereo values sets both sides and their links");

    const auto legacy = samplePreset();
    StereoStrip expected = legacy.master;
    expected.channels[0].mix = preset.master.channels[0].mix;
    expected.channels[1].mix = preset.master.channels[1].mix;
    expected.linked[kStripMix] = false;
    check (readPreset (writePreset (legacy), true, restored, diagnostics) && ! restored.hasMasterMix
               && applyPreset (restored, store.host(), diagnostics.error)
               && stripApplied (store, kBlockSlots, expected),
           "legacy levels reset both channels and links without changing either master mix or its link");

    preset.master = StereoStrip {};
    check (readPreset (writePreset (preset), true, restored, diagnostics) && restored.hasMasterMix
               && applyPreset (restored, store.host(), diagnostics.error)
               && stripApplied (store, kBlockSlots, preset.master),
           "a saved default master mix restores 100 percent and a linked pair");
}

void testApply()
{
    const Preset preset = samplePreset();
    Store store;
    std::string error;

    check (applyPreset (preset, store.host(), error), "a preset applies");
    check (error.empty(), "an applied preset reports no error");
    check (store.graph == preset.graph, "the applied preset lays out its graph");

    bool knobsMoved = true;
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! preset.graph.hasEffect (cell))
            continue;

        const GridBlock& block = preset.graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);

        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const double expected = knobNormalized (info.knobs[knob], preset.knobs[(std::size_t) block.slot][(std::size_t) knob]);
            knobsMoved = knobsMoved
                         && store.values[(std::size_t) blockKnobParam (block.slot, knob)] == expected;
        }
    }

    check (knobsMoved, "every knob lands in its slot's parameters");

    bool stripsMoved = true;
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! preset.graph.hasEffect (cell))
            continue;

        const int slot = preset.graph.cells[(std::size_t) cell].slot;
        stripsMoved = stripsMoved && stripApplied (store, slot, preset.strips[slot]);
    }

    check (stripsMoved, "every strip lands in its slot's parameters");
    check (store.values[kMasterInputParam] == preset.master.channels[0].inputDb
               && store.values[kMasterOutputParam] == preset.master.channels[0].outputDb,
           "the master strip takes both levels");
    check (store.values[(std::size_t) kBpmSourceParam] == 0.0, "BPM Source takes the preset's setting");
    check (store.values[(std::size_t) kManualBpmParam] == preset.manualBpm,
           "Manual BPM takes the preset's setting");

    Preset bare;
    bare.graph = ChainGraph::makeDefault();
    check (applyPreset (bare, store.host(), error), "a preset without settings applies");
    check (store.values[kMasterInputParam] == 0.0 && store.values[kMasterOutputParam] == 0.0,
           "a different preset does not inherit the previous levels");
    check (store.values[kManualBpmParam] == preset.manualBpm,
           "a preset without settings leaves Manual BPM alone");

    PresetHost broken;
    check (! applyPreset (preset, broken, error) && ! error.empty(),
           "a host with no graph setter rejects a preset");
}

// Replaces one occurrence of `from` in the sample file, to break it in one place.
std::string broken (const std::string& from, const std::string& to)
{
    std::string text = writePreset (samplePreset());
    const std::size_t at = text.find (from);
    if (at != std::string::npos)
        text.replace (at, from.size(), to);

    return text;
}

void testStrictErrors()
{
    const auto rejects = [] (const std::string& text, const std::string& named, const char* label) {
        Preset preset;
        PresetDiagnostics diagnostics;
        const bool read = readPreset (text, true, preset, diagnostics);

        if (read)
        {
            std::printf ("  [FAIL] %s: the read passed\n", label);
            ++failures;
            return;
        }

        if (! diagnostics.error.empty()
            && diagnostics.error.find (named) == std::string::npos)
        {
            std::printf ("  [FAIL] %s: \"%s\" does not name %s\n", label, diagnostics.error.c_str(),
                         named.c_str());
            ++failures;
        }
    };

    const SampleEffect sample = sampleEffects().first;
    const std::string unitName = getUnitName (sample.unit);
    const std::string effectKey = getEffectInfo (sample.unit, sample.effect).key;

    rejects ("not json", "JSON", "a file that is not JSON");
    rejects (std::string (40, '[') + "0" + std::string (40, ']'), "deeply", "excessive nesting");
    rejects (R"({"name":"A\u0000B"})", "NUL", "a name the editor cannot show in full");
    rejects ("[]", "JSON object", "a file that is not an object");
    rejects (broken ("\"rerack-preset\"", "\"something-else\""), "format", "an unknown format");
    rejects (broken ("\"version\": 3", "\"version\": 4"), "version", "an unknown version");
    rejects (broken ("\"version\": 3", "\"version\": 2"), "version", "a version from before the current format");
    rejects (broken (std::string ("\"") + kSampleName + "\"", "17"), "name", "a name that is not a string");
    rejects (broken (std::string ("\"unit\": \"") + unitName + "\"",
                     "\"unit\": \"No Such Unit\""),
            "No Such Unit", "an unknown unit");
    rejects (broken (std::string ("\"effect\": \"") + effectKey + "\"",
                     "\"effect\": \"no_such_effect\""),
            "no_such_effect", "an unknown effect");
    rejects (broken ("\"cell\": \"B2\"", "\"cell\": \"Q2\""), "Q2", "a cell outside the grid");
    rejects (broken ("\"cell\": \"B2\"", "\"cell\": \"B1\""), "B1", "a fixed cell as a block cell");
    rejects (broken ("\"bypass\": false", "\"bypass\": 0"), "bypass", "a bypass that is not a boolean");
    rejects (broken ("\"from\": \"C5\",\n      \"to\": \"B10\"", "\"from\": \"C5\",\n      \"to\": \"C5\""),
            "C5", "a self cable");
    rejects (broken ("\"from\": \"B2\",\n      \"to\": \"B3\"",
                     "\"from\": \"B10\",\n      \"to\": \"B3\""),
            "B10", "a cable out of Out");
    rejects (broken ("\"from\": \"B1\",\n      \"to\": \"B2\"",
                     "\"from\": \"B3\",\n      \"to\": \"B1\""),
            "B1", "a cable into In");
    rejects (broken ("\"from\": \"B3\",\n      \"to\": \"B10\"",
                     "\"from\": \"B3\",\n      \"to\": \"B2\""),
            "B2", "a cable that closes a loop");
    rejects (broken ("\"from\": \"C5\"",
                     "\"from\": \"B1\",\n      \"to\": \"B2\"\n    },\n    {\n      \"from\": \"C5\""),
            "duplicate", "a duplicate cable");
    rejects (broken ("\"from\": \"C5\"",
                     "\"from\": \"C5\",\n      \"gain\": [[1, 0], [0, 1]]"),
            "gain", "a cable with a gain matrix");
    rejects (broken ("\"from\": \"C5\"", "\"from\": \"C5\",\n      \"delay\": 4"),
            "delay", "a cable with a delay");
    rejects (broken ("\"from\": \"C5\"",
                     "\"from\": \"C5\",\n      \"delayUnit\": \"" + unitName + "\""),
            "delayUnit", "a cable with a delay unit");
    rejects (broken ("\"from\": \"C5\"", "\"from\": \"C5\",\n      \"wet\": 1"),
            "wet", "a cable with an unknown property");
    rejects (broken ("\"from\": \"B1\"", "\"from\": \"B01\""), "B01", "a malformed endpoint");
    rejects (broken ("\"from\": \"B1\"", "\"from\": \"B2\", \"from\": \"B1\""),
             "duplicate", "two from keys in one cable");
    rejects (broken ("\"to\": \"B2\"", "\"to\": false"), "to", "a non-string endpoint");
    rejects (broken ("\"mix\": 40.0", "\"mix_right\": 100.1"), "mix_right", "right mix over 100");
    rejects (broken ("\"mix\": 40.0", "\"input_right\": \"0\""), "input_right", "text instead of dB");
    rejects (broken ("\"mix\": 40.0", "\"trim_linked\": 1"), "trim_linked", "a numeric link");
    rejects (broken ("\"mix\": 40.0", "\"mix_right\": 30, \"mix_right\": 40"),
             "duplicate", "two values for one channel");
    rejects (broken ("\"mix\": 40.0", "\"mix_linked\": true, \"mix_linked\": false"),
             "duplicate", "two links for one control");
    rejects (broken ("\"master_input\": 1.1", "\"master_input_linked\": \"true\""),
             "master_input_linked", "a non-boolean master link");
    rejects (broken ("\"master_input\": 1.1", "\"master_trim_right\": 1"),
             "master_trim_right", "a master trim");
    rejects (broken ("\"master_input\": 1.1", "\"master_mix\": -1"),
             "master_mix", "a master mix below zero");
    rejects (broken ("\"master_input\": 1.1", "\"master_mix_right\": 20"),
             "master_mix", "a partial master mix");
    rejects (broken ("\"master_input\": 1.1", "\"master_mix_linked\": false"),
             "master_mix", "a link without a master mix");
    rejects (broken ("\"notes\": [\n    \"a note\"\n  ]", "\"notes\": [\n    7\n  ]"), "notes",
            "a note that is not a string");
}

void testStrictKnobs()
{
    const Preset preset = samplePreset();
    const SampleEffect sample = sampleEffects().first;
    const EffectInfo& info = getEffectInfo (sample.unit, sample.effect);
    int knobIndex = 0;
    while (knobIndex < info.knobCount && info.knobs[knobIndex].fixed)
        ++knobIndex;

    const KnobDef& knob = info.knobs[knobIndex];
    const std::string field = knob.field;
    const std::string key = std::string ("\"") + field + "\": ";

    const auto withKnob = [&preset, knobIndex] (int value) {
        Preset copy = preset;
        copy.knobs[0][(std::size_t) knobIndex] = value;
        return writePreset (copy);
    };

    // An out-of-window value and an unknown field, both of which the writer would not write.
    std::string text = withKnob (knob.max);
    Preset copy;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, copy, diagnostics), "the highest knob value reads strictly");

    text = withKnob (knob.max + 1);
    check (! readPreset (text, true, copy, diagnostics), "a knob above its window is a strict error");
    check (diagnostics.error.find (field) != std::string::npos,
           "the error names the knob that is outside its window");

    text = broken (key + std::to_string (knob.max), key + std::to_string (knob.max + 1));
    check (! readPreset (text, true, copy, diagnostics), "a broken value is a strict error");

    text = broken (key, "\"not_a_knob\": 3,\n        " + key);
    check (! readPreset (text, true, copy, diagnostics), "an unknown knob is a strict error");
    check (diagnostics.error.find ("not_a_knob") != std::string::npos,
           "the error names the unknown knob");

    // A JSON number is a double, so a value no integer can hold has to be caught, not converted.
    text = broken (key + std::to_string (knob.max), key + "1e300");
    check (! readPreset (text, true, copy, diagnostics),
           "a knob value beyond any integer is a strict error");

    diagnostics = PresetDiagnostics {};
    check (readPreset (text, false, copy, diagnostics), "a lenient read clamps it");
    check (copy.knobs[0][(std::size_t) knobIndex] == knob.max, "the clamped value is the window's top");

    // Lenient: the same two files clamp and warn.
    PresetDiagnostics lenient;
    text = withKnob (knob.max + 1);
    check (readPreset (text, false, copy, lenient), "a lenient read clamps an out-of-window knob");
    check (copy.knobs[0][(std::size_t) knobIndex] == knob.max, "the clamped value is the window's top");
    check (! lenient.warnings.empty() && lenient.warnings[0].find (field) != std::string::npos,
           "the warning names the knob");

    lenient = PresetDiagnostics {};
    text = broken (key, "\"not_a_knob\": 3,\n        " + key);
    check (readPreset (text, false, copy, lenient), "a lenient read drops an unknown knob");
    check (lenient.warnings.size() == 1 && lenient.warnings[0].find ("not_a_knob") != std::string::npos,
           "the warning names the unknown knob");
}

void testTrim()
{
    const std::string text = writePreset (samplePreset());
    const nlohmann::ordered_json root = nlohmann::ordered_json::parse (text);
    check (root["blocks"][2]["strip"]["trim"] == -4.5 && ! root["blocks"][0]["strip"].contains ("trim"),
           "a trim is written only where it is not 0");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, restored, diagnostics) && restored.strips[2].channels[0].trimDb == -4.5
               && restored.strips[0].channels[0].trimDb == 0.0,
           "a trim reads back and the others stay at 0");

    // A file from before the trim has no key for it.
    nlohmann::ordered_json without = root;
    without["blocks"][2]["strip"].erase ("trim");
    diagnostics = PresetDiagnostics {};
    check (readPreset (without.dump(), true, restored, diagnostics) && restored.strips[2].channels[0].trimDb == 0.0
               && diagnostics.warnings.empty(),
           "a strip without a trim reads strictly, at 0");

    const std::string wild = broken ("\"trim\": -4.5", "\"trim\": 30");
    diagnostics = PresetDiagnostics {};
    check (! readPreset (wild, true, restored, diagnostics), "a trim beyond 24 dB is a strict error");
    diagnostics = PresetDiagnostics {};
    check (readPreset (wild, false, restored, diagnostics) && restored.strips[2].channels[0].trimDb == kStripTrimMax
               && diagnostics.warnings.size() == 1,
           "a lenient read clamps it and says so");
}

void testLenientValues()
{
    Preset preset = samplePreset();
    preset.master = StripSettings { -25.0, 100.0, 25.0 };
    Preset clamped;
    PresetDiagnostics levels;
    check (! readPreset (writePreset (preset), true, clamped, levels),
           "strict loading rejects invalid master levels");
    check (readPreset (writePreset (preset), false, clamped, levels)
               && levels.warnings.size() == 2
               && clamped.master == StripSettings { kStripInputMin, 100.0, kStripOutputMax },
           "lenient loading clamps both master levels");

    const auto badMaster = broken ("\"master_input\": 1.1", "\"master_input\": \"oops\"");
    check (! readPreset (badMaster, true, clamped, levels)
               && readPreset (badMaster, false, clamped, levels) && levels.warnings.size() == 1
               && clamped.master.channels[0].inputDb == 0.0,
           "user files warn and ignore malformed master levels; factory files reject them");
    const std::string invalid = broken ("\"mix\": 40.0",
                                        "\"mix_right\": -5, \"mix_linked\": 1, \"mix\": 40");
    check (readPreset (invalid, false, clamped, levels) && levels.warnings.size() == 2
               && clamped.strips[0].channels[0].mix == 40.0
               && clamped.strips[0].channels[1].mix == 0.0 && clamped.strips[0].linked[kStripMix],
           "lenient loading clamps right values and discards malformed links regardless of key order");
    preset = samplePreset();
    preset.manualBpm = 60.0;

    std::string text = writePreset (preset);
    const std::string bpm = "\"manual_bpm\": 60";
    const std::size_t bpmAt = text.find (bpm);
    if (bpmAt != std::string::npos)
        text.replace (bpmAt, bpm.size(), "\"manual_bpm\": 400");
    Preset restored;
    PresetDiagnostics diagnostics;
    check (! readPreset (text, true, restored, diagnostics),
           "a manual BPM outside its window is a strict error");

    diagnostics = PresetDiagnostics {};
    check (readPreset (text, false, restored, diagnostics), "a lenient read clamps the manual BPM");
    check (restored.hasManualBpm && restored.manualBpm == 300.0, "the clamped BPM is the window's top");
    check (diagnostics.warnings.size() == 1
               && diagnostics.warnings[0].find ("manual_bpm") != std::string::npos,
           "the warning names the setting");
}

// A file with knobs the effect does not have: the lenient read drops them, says so, and keeps
// every block, cable and other knob.
void testLenientDrops()
{
    const Preset preset = samplePreset();
    const auto replaceOnce = [] (std::string text, const std::string& from, const std::string& to) {
        const std::size_t at = text.find (from);
        if (at != std::string::npos)
            text.replace (at, from.size(), to);

        return text;
    };

    std::string text = writePreset (preset);
    text = replaceOnce (text, "\"knobs\": {",
                        "\"knobs\": {\n        \"no_such_knob\": 0,\n        \"another_knob\": 0,");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, false, restored, diagnostics),
           "a lenient read takes a file with unknown knobs");
    check (sameBlocks (restored, preset), "every strip and knob value survives");
    check (restored.graph == preset.graph, "every block and cable survives");

    bool named = ! diagnostics.warnings.empty();
    for (const std::string& warning : diagnostics.warnings)
        named = named
                && (warning.find ("no_such_knob") != std::string::npos
                    || warning.find ("another_knob") != std::string::npos);

    check (diagnostics.warnings.size() == 2, "the read reports every item it dropped");
    check (named, "each report names the item it dropped");

    Preset strict;
    diagnostics = PresetDiagnostics {};
    check (! readPreset (text, true, strict, diagnostics),
           "a strict read refuses what the lenient one drops");
    check (diagnostics.error.find ("no_such_knob") != std::string::npos,
           "the error names the unknown knob");
}

// Cables are wires: one entry for each connected cell pair, with no gain, delay or tap data.
void testCables()
{
    const SampleEffects& effects = sampleEffects();
    const int first = cellIndex (1, 1); // B2
    const int second = cellIndex (1, 2); // B3
    const int patch = cellIndex (2, 3); // C4, left empty

    ChainGraph graph;
    check (graph.place (first, effects.first.unit, effects.first.effect)
               && graph.place (second, effects.second.unit, effects.second.effect),
           "two blocks stand for the wire test");
    check (graph.toggleCable (kInputCell, second) && graph.toggleCable (second, first)
               && graph.toggleCable (first, patch) && graph.toggleCable (patch, kOutputCell),
           "an acyclic chain of backward and empty patch wires is made");
    check (graph.isValid(), "the wire graph is valid");

    Preset preset = presetFromGraph (
        graph, [&graph] (int slot, int knob) { return rawKnob (graph, slot, knob); },
        sampleStrip);
    const std::string text = writePreset (preset);

    const nlohmann::ordered_json root = nlohmann::ordered_json::parse (text);
    check (root["cables"].size() == 4, "the file holds one entry per wire");
    bool bare = true;
    for (const auto& cable : root["cables"])
        bare = bare && cable.size() == 2 && cable.contains ("from") && cable.contains ("to");
    check (bare, "every cable entry holds only from and to");

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (text, true, restored, diagnostics), "the plain wire file reads strictly");
    check (diagnostics.warnings.empty(), "the plain wire file warns about nothing");
    check (restored.graph == graph, "the backward and empty patch wires come back");
    check (writePreset (restored) == text, "a second wire write is identical");

    // A legacy file with gain, delay and delayUnit entries reads leniently as plain wires.
    nlohmann::ordered_json legacy = root;
    legacy["cables"][0]["gain"] = nlohmann::ordered_json::array (
        { nlohmann::ordered_json::array ({ 1, 0 }), nlohmann::ordered_json::array ({ 0, 1 }) });
    legacy["cables"][0]["delay"] = 4;
    legacy["cables"][0]["delayUnit"] = getUnitName (effects.first.unit);
    const std::string legacyText = legacy.dump();

    check (! readPreset (legacyText, true, restored, diagnostics),
           "a strict read refuses a cable with non-wire data");
    check (diagnostics.error.find ("gain") != std::string::npos,
           "the error names the cable's non-wire property");

    diagnostics = PresetDiagnostics {};
    check (readPreset (legacyText, false, restored, diagnostics),
           "a lenient read takes the legacy cable as a wire");
    check (restored.graph == graph, "the legacy cable keeps its wire");
    check (diagnostics.warnings.size() == 3, "the lenient read reports each property it dropped");
    bool named = diagnostics.warnings.size() == 3;
    for (const std::string& warning : diagnostics.warnings)
        named = named
                && (warning.find ("gain") != std::string::npos
                    || warning.find ("delay") != std::string::npos
                    || warning.find ("delayUnit") != std::string::npos);
    check (named, "each report names the property it dropped");

    // A duplicate cable is refused strictly and dropped leniently.
    nlohmann::ordered_json duplicate = root;
    duplicate["cables"].push_back (duplicate["cables"][0]);
    const std::string duplicateText = duplicate.dump();
    diagnostics = PresetDiagnostics {};
    check (! readPreset (duplicateText, true, restored, diagnostics),
           "a strict read refuses a duplicate cable");
    check (diagnostics.error.find ("duplicate") != std::string::npos,
           "the error names the duplicate");
    diagnostics = PresetDiagnostics {};
    check (readPreset (duplicateText, false, restored, diagnostics) && restored.graph == graph,
           "a lenient read drops the duplicate and keeps one wire");
    check (diagnostics.warnings.size() == 1
               && diagnostics.warnings[0].find ("duplicate") != std::string::npos,
           "the warning names the duplicate");

    // A self cable is refused strictly and never made leniently.
    nlohmann::ordered_json self = root;
    nlohmann::ordered_json selfEntry = nlohmann::ordered_json::object();
    selfEntry["from"] = cellName (first);
    selfEntry["to"] = cellName (first);
    self["cables"].push_back (selfEntry);
    const std::string selfText = self.dump();
    diagnostics = PresetDiagnostics {};
    check (! readPreset (selfText, true, restored, diagnostics),
           "a strict read refuses a self cable");
    check (diagnostics.error.find (cellName (first)) != std::string::npos,
           "the error names the cell that feeds itself");
    diagnostics = PresetDiagnostics {};
    check (readPreset (selfText, false, restored, diagnostics) && restored.graph == graph
               && ! restored.graph.connected (first, first)
               && diagnostics.warnings.size() == 1,
           "a lenient read drops the self cable and warns");

    // A cable that closes a loop is refused strictly and dropped leniently: no feedback is made.
    nlohmann::ordered_json loop = root;
    nlohmann::ordered_json loopEntry = nlohmann::ordered_json::object();
    loopEntry["from"] = cellName (first);
    loopEntry["to"] = cellName (second);
    loop["cables"].push_back (loopEntry);
    const std::string loopText = loop.dump();
    diagnostics = PresetDiagnostics {};
    check (! readPreset (loopText, true, restored, diagnostics),
           "a strict read refuses a cable that closes a loop");
    check (diagnostics.error.find (cellName (first)) != std::string::npos,
           "the error names the loop's cells");
    diagnostics = PresetDiagnostics {};
    check (readPreset (loopText, false, restored, diagnostics) && restored.graph == graph
               && ! restored.graph.connected (first, second) && restored.graph.isValid()
               && diagnostics.warnings.size() == 1,
           "a lenient read drops the loop and never makes feedback");
}

void testPins()
{
    using Json = nlohmann::ordered_json;
    Preset restored;
    PresetDiagnostics diagnostics;
    for (WireMask mask = 1; mask <= kWireAll; ++mask)
    {
        Preset preset;
        check (preset.graph.setRoute (kInputCell, kOutputCell, mask), "a pin bundle is accepted");
        const auto text = writePreset (preset);
        const auto root = Json::parse (text);
        const auto& cable = root["cables"][0];
        check (root["cables"].size() == 1 && cable.contains ("pins") == (mask != kWireStereo),
               "only nonstandard bundles list their pins");
        if (mask == (kWireLR | kWireRL))
            check (cable["pins"] == Json::array ({ "LR", "RL" }), "a crossed cable lists both pins");

        check (readPreset (text, true, restored, diagnostics)
                   && restored.graph.route (kInputCell, kOutputCell) == mask
                   && writePreset (restored) == text,
               "each nonempty pin mask survives a strict round trip");
    }

    Preset plain;
    plain.graph = ChainGraph::makeDefault();
    auto root = Json::parse (writePreset (plain));
    for (const auto& bad : { Json ("LL"), Json::array(), Json::array ({ "LR", "LL", "LR" }),
                             Json::array ({ "RR", "LX" }), Json::array ({ 1 }) })
    {
        root["cables"][0]["pins"] = bad;
        check (! readPreset (root.dump(), true, restored, diagnostics)
                   && diagnostics.error.find ("pin") != std::string::npos,
               "malformed and duplicate pins are strict errors");
        check (readPreset (root.dump(), false, restored, diagnostics)
                   && diagnostics.warnings.size() == 1 && restored.graph == ChainGraph {},
               "a lenient read drops an invalid bundle without inventing a stereo route");
    }

    root["cables"][0]["pins"] = Json::array ({ "LR" });
    auto duplicate = root["cables"][0];
    duplicate["pins"] = Json::array ({ "RL" });
    root["cables"].push_back (duplicate);
    check (! readPreset (root.dump(), true, restored, diagnostics)
               && diagnostics.error.find ("duplicate") != std::string::npos,
           "disjoint pins cannot be split across duplicate endpoints");
    check (readPreset (root.dump(), false, restored, diagnostics)
               && restored.graph.route (kInputCell, kOutputCell) == kWireLR
               && diagnostics.warnings.size() == 1,
           "a lenient read keeps just the first route");
}

void testMonoAndAveragedCables()
{
    using Json = nlohmann::ordered_json;
    const int cells[] { cellIndex (1, 1), cellIndex (1, 2), cellIndex (2, 4) };
    ChainGraph graph = sampleGraph();
    check (graph.setMonoMode (cells[0], RR_MODE_AVERAGE)
               && graph.setMonoMode (cells[1], RR_MODE_LEFT)
               && graph.setMonoMode (cells[2], RR_MODE_RIGHT),
           "each mono input mode sets on a stereo block");

    Preset preset = presetFromGraph (
        graph, [&graph] (int slot, int knob) { return rawKnob (graph, slot, knob); },
        sampleStrip);
    const std::string monoText = writePreset (preset);
    const Json monoRoot = Json::parse (monoText);
    Preset restored;
    PresetDiagnostics diagnostics;
    check (monoRoot["blocks"].size() == 3 && monoRoot["blocks"][0]["mono_input"] == "average"
               && monoRoot["blocks"][1]["mono_input"] == "left"
               && monoRoot["blocks"][2]["mono_input"] == "right"
               && readPreset (monoText, true, restored, diagnostics)
               && restored.graph == graph && writePreset (restored) == monoText,
           "mono input modes round-trip on stereo blocks");
    for (const auto& bad : { Json ("middle"), Json (1) })
    {
        auto altered = monoRoot;
        altered["blocks"][0]["mono_input"] = bad;
        check (! readPreset (altered.dump(), true, restored, diagnostics)
                   && diagnostics.error.find ("mono_input") != std::string::npos
                   && readPreset (altered.dump(), false, restored, diagnostics)
                   && restored.graph.cells[(std::size_t) cells[0]].monoMode == RR_MODE_NONE
                   && diagnostics.warnings.size() == 1,
               "invalid mono_input fails strictly and drops leniently");
    }
    const WireMask masks[] { wireLane (0), wireLane (1), kWireAverage,
        static_cast<WireMask> (wireLane (0) | kWireRR),
        static_cast<WireMask> (wireLane (1) | kWireLL) };
    for (WireMask mask : masks)
    {
        Preset cable;
        cable.graph.setRoute (kInputCell, kOutputCell, mask);
        check (readPreset (writePreset (cable), true, restored, diagnostics)
                   && restored.graph.route (kInputCell, kOutputCell) == mask
                   && writePreset (restored) == writePreset (cable),
               "an averaged cable survives a strict round trip");
    }

    Preset all;
    all.graph.setRoute (kInputCell, kOutputCell, kWireAverage);
    const Json root = Json::parse (writePreset (all));
    check (root["cables"][0]["pins"] == Json::array ({ "LL", "LR", "RL", "RR" })
               && root["cables"][0]["average"] == Json::array ({ "L", "R" }),
           "an averaged cable writes its four pins and both destinations");

    const auto oneCable = [] (const std::string& fields) {
        return "{\"format\":\"rerack-preset\",\"version\":3,\"name\":\"T\",\"blocks\":[],"
               "\"cables\":[{\"from\":\"B1\",\"to\":\"B10\"" + fields + "}]}";
    };
    const std::string averagePins = ",\"pins\":[\"LL\",\"RL\"],\"average\":";
    const std::string bad[] {
        averagePins + "\"L\"", averagePins + "[]", averagePins + "[1]", averagePins + "[\"X\"]",
        averagePins + "[\"L\",\"L\"]", averagePins + "[\"R\"]",
        ",\"pins\":[\"LL\"],\"average\":[\"L\"]", ",\"average\":[\"L\"]",
    };
    for (const std::string& fields : bad)
    {
        const std::string file = oneCable (fields);
        check (! readPreset (file, true, restored, diagnostics)
                   && diagnostics.error.find ("average") != std::string::npos
                   && readPreset (file, false, restored, diagnostics)
                   && restored.graph.route (kInputCell, kOutputCell) == 0
                   && diagnostics.warnings.size() == 1,
               "an invalid average fails strictly and drops leniently");
    }

    const std::string unknown = oneCable (",\"average_left\":true");
    check (! readPreset (unknown, true, restored, diagnostics)
               && diagnostics.error.find ("average_left") != std::string::npos,
           "an unknown cable key is a strict error");
    const std::string old = writePreset (samplePreset());
    check (old.find ("\"average\"") == std::string::npos
               && old.find ("\"mono_input\"") == std::string::npos
               && readPreset (old, true, restored, diagnostics)
               && restored.graph.cells[(std::size_t) cells[0]].monoMode == RR_MODE_NONE
               && writePreset (restored) == old,
           "an old preset file gains no new keys and round-trips identically");
}

void testOrdinaryCells()
{
    // C1 and C10 take a block like any other cell.
    ChainGraph graph;
    const int first = cellIndex (2, 0);
    const int last = cellIndex (2, kGridCols - 1);
    const SampleEffects& effects = sampleEffects();
    check (graph.place (first, effects.first.unit, effects.first.effect)
               && graph.place (last, effects.third.unit, effects.third.effect),
           "the cells of row C take a block");
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, last);
    graph.toggleCable (last, kOutputCell);
    check (graph.isValid(), "a chain through row C is valid");

    Preset preset = presetFromGraph (
        graph, [&graph] (int slot, int knob) { return rawKnob (graph, slot, knob); },
        sampleStrip);

    Preset restored;
    PresetDiagnostics diagnostics;
    check (readPreset (writePreset (preset), true, restored, diagnostics),
           "a preset through row C reads strictly");
    check (restored.graph == graph, "its blocks and cables come back");
}

void testMissingParts()
{
    const auto accepts = [] (const std::string& text, const char* label) {
        Preset preset;
        PresetDiagnostics diagnostics;
        check (readPreset (text, true, preset, diagnostics), label);
    };

    accepts ("{\"format\": \"rerack-preset\", \"version\": 1, \"name\": \"Bare\", "
             "\"blocks\": [], \"cables\": []}",
             "a preset with no source, settings, notes or blocks reads");

    Preset preset;
    PresetDiagnostics diagnostics;
    const std::string text = "{\"format\": \"rerack-preset\", \"version\": 1, \"name\": \"Bare\", "
                             "\"blocks\": [], \"cables\": []}";
    check (readPreset (text, true, preset, diagnostics), "the bare preset reads");
    check (preset.bpmSource < 0 && ! preset.hasManualBpm, "absent settings stay unset");
    check (preset.graph == ChainGraph {}, "a bare preset lays out no cables");
}

void testPresetFiles()
{
    std::error_code error;
    const Path folder = PRESETS_DIR;
    if (! std::filesystem::is_directory (folder, error))
    {
        check (false, std::string ("the factory preset folder ") + PRESETS_DIR + " is there");
        return;
    }

    int files = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator (folder, error))
    {
        if (! entry.is_regular_file() || entry.path().extension() != ".json")
            continue;

        ++files;
        std::FILE* file = std::fopen (entry.path().c_str(), "rb");
        check (file != nullptr, entry.path().string());
        if (file == nullptr)
            continue;

        std::string text;
        char chunk[4096];
        for (std::size_t read = std::fread (chunk, 1, sizeof (chunk), file); read > 0;
             read = std::fread (chunk, 1, sizeof (chunk), file))
            text.append (chunk, read);

        std::fclose (file);

        Preset preset;
        PresetDiagnostics diagnostics;
        const bool read = readPreset (text, true, preset, diagnostics);
        if (! read)
            std::printf ("  [FAIL] %s: %s\n", entry.path().c_str(), diagnostics.error.c_str());

        check (read, entry.path().string());
        check (! read || preset.graph.isValid(), entry.path().string() + " lays out a valid graph");

        // One entry per cell pair, even when the bundle carries multiple pins.
        std::size_t listed = 0;
        for (std::size_t at = text.find ("\"from\":"); at != std::string::npos;
             at = text.find ("\"from\":", at + 1))
            ++listed;

        std::size_t wires = 0;
        for (int from = 0; from < kGridCells; ++from)
            for (int to = 0; to < kGridCells; ++to)
                if (preset.graph.connected (from, to))
                    ++wires;

        if (read && wires != listed)
            std::printf ("  [FAIL] %s: %zu cable entries, %zu wires\n", entry.path().c_str(), listed,
                         wires);

        check (! read || wires == listed, entry.path().string() + " keeps every cable entry");

        std::string upgraded;
        std::string upgradeError;
        check (! read || (upgradePreset (text, upgraded, upgradeError) && upgraded == text),
               entry.path().string() + " is at the current version");
    }

    check (files > 0, "the preset folder is not empty");
    std::printf ("  %d preset file(s) under %s\n", files, PRESETS_DIR);
}
} // namespace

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

std::array<int, kMaxKnobs> sampleValues (const EffectInfo& info)
{
    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        const KnobDef& def = info.knobs[knob];
        values[(std::size_t) knob] =
            def.fixed ? def.def : (knob % 3 == 0 ? def.max : def.min);
    }

    return values;
}

SampleEffect upgradeEffect()
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const EffectInfo& info = getEffectInfo (unit, effect);
            if (! hasKnobKind (info, true) || ! hasKnobKind (info, false))
                continue;

            const std::array<int, kMaxKnobs> values = sampleValues (info);
            const auto strip = nativeStereoStrip (unit, effect, values.data()).channels[0];
            if (std::isfinite (strip.inputDb) && std::isfinite (strip.mix)
                && std::isfinite (strip.outputDb)
                && nativeStripLosses (unit, effect, values.data()).empty())
                return { unit, effect };
        }

    return firstEffectWith (true, true);
}

std::string versionOneWith (SampleEffect chosen, const std::array<int, kMaxKnobs>& values)
{
    const EffectInfo& info = getEffectInfo (chosen.unit, chosen.effect);
    std::string knobs;
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        if (knob > 0)
            knobs += ",\n";

        knobs += "        \"" + std::string (info.knobs[knob].field) + "\": "
                 + std::to_string (values[(std::size_t) knob]);
    }

    return versionOne (getUnitName (chosen.unit), info.key, knobs);
}

void testUpgrade()
{
    const SampleEffect chosen = upgradeEffect();
    const EffectInfo& info = getEffectInfo (chosen.unit, chosen.effect);
    const std::array<int, kMaxKnobs> values = sampleValues (info);
    const std::string file = versionOneWith (chosen, values);

    std::string upgraded;
    std::string error;
    check (upgradePreset (file, upgraded, error), "a version 1 file upgrades");
    const std::string current = upgraded;

    const nlohmann::ordered_json root = nlohmann::ordered_json::parse (upgraded);
    const nlohmann::ordered_json& block = root["blocks"][0];
    check (root["version"] == 3, "it is the current version");

    const auto native = nativeStereoStrip (chosen.unit, chosen.effect, values.data());
    const auto& strip = native.channels[0];
    const auto round2 = [] (double value) { return std::round (value * 100.0) / 100.0; };
    check (std::abs (block["strip"]["input"].get<double>() - round2 (strip.inputDb)) < 1.0e-9
               && std::abs (block["strip"]["mix"].get<double>() - round2 (strip.mix)) < 1.0e-9
               && std::abs (block["strip"]["output"].get<double>() - round2 (strip.outputDb))
                      < 1.0e-9
               && ! block["strip"].contains ("trim"),
           "its block holds the strip its effect's own mix and level give");

    nlohmann::ordered_json kept = nlohmann::ordered_json::object();
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (! info.knobs[knob].fixed)
            kept[info.knobs[knob].field] = values[(std::size_t) knob];

    check (block["knobs"] == kept, "and keeps every other knob, in order, without them");
    check (! root.contains ("notes"), "a strip that holds them all adds no note");

    std::string same;
    check (upgradePreset (upgraded, same, error) && same == upgraded, "a current file stays as it is");

    Preset preset;
    PresetDiagnostics diagnostics;
    check (readPreset (upgraded, true, preset, diagnostics)
               && preset.strips[0].linked == native.linked
               && preset.strips[0].channels[0].mix == round2 (strip.mix)
               && preset.strips[0].channels[1].mix == round2 (native.channels[1].mix),
           "the upgraded file reads strictly");

    const auto reads = [] (const std::string& text, bool strict, PresetDiagnostics& result) {
        Preset ignored;
        return readPreset (text, strict, ignored, result);
    };

    const std::size_t stripAt = upgraded.find ("      \"strip\"");
    const std::string noStrip = upgraded.substr (0, stripAt)
                                + upgraded.substr (upgraded.find ("      \"knobs\"", stripAt));
    PresetDiagnostics refused;
    check (! reads (noStrip, true, refused) && refused.error.find ("strip") != std::string::npos,
           "a strict read refuses a current version block without a strip");

    int fixedKnob = -1;
    int freeKnob = -1;
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        if (info.knobs[knob].fixed && fixedKnob < 0)
            fixedKnob = knob;
        if (! info.knobs[knob].fixed && freeKnob < 0)
            freeKnob = knob;
    }

    const std::string freeKey = "\"" + std::string (info.knobs[freeKnob].field) + "\"";
    const std::string fixedKey = "\"" + std::string (info.knobs[fixedKnob].field) + "\"";
    const std::string fixedValue = std::to_string (info.knobs[fixedKnob].def);
    std::string fixedFile = current;
    const std::size_t knobsAt = fixedFile.find ("\"knobs\"");
    const std::size_t freeAt = knobsAt == std::string::npos ? std::string::npos
                                                           : fixedFile.find (freeKey, knobsAt);
    if (freeAt != std::string::npos)
        fixedFile.replace (freeAt, freeKey.size(), fixedKey + ": " + fixedValue + ", " + freeKey);

    check (freeAt != std::string::npos && ! reads (fixedFile, true, refused)
               && refused.error.find (fixedKey) != std::string::npos,
           "a strict read refuses a fixed knob in a current version file");

    PresetDiagnostics warned;
    check (reads (fixedFile, false, warned) && warned.warnings.size() == 1,
           "a lenient read drops it and says so");
}

void testStripFromKnobs()
{
    const SampleEffect chosen = firstEffectWith (true, true);
    const EffectInfo& info = getEffectInfo (chosen.unit, chosen.effect);

    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        const KnobDef& def = info.knobs[knob];
        values[(std::size_t) knob] = def.fixed ? def.min + (def.max - def.min) / 2 : def.def;
    }

    const auto read = [&chosen] (const std::string& block, bool strict, Preset& preset) {
        PresetDiagnostics diagnostics;
        return readPreset (std::string ("{\"format\": \"rerack-preset\", \"version\": 1, "
                                        "\"name\": \"Old\", \"blocks\": [{\"cell\": \"B2\", \"unit\": \"")
                               + getUnitName (chosen.unit) + "\", \"effect\": \""
                               + getEffectInfo (chosen.unit, chosen.effect).key + "\", " + block
                               + "}], \"cables\": []}",
                           strict, preset, diagnostics);
    };

    std::string knobs = "\"knobs\": {";
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        if (knob > 0)
            knobs += ", ";
        knobs += "\"" + std::string (info.knobs[knob].field) + "\": "
                 + std::to_string (values[(std::size_t) knob]);
    }
    knobs += "}";

    Preset preset;
    check (read (knobs, true, preset), "a block without a strip reads strictly");
    const auto expected = nativeStereoStrip (chosen.unit, chosen.effect, values.data());
    check (preset.strips[0] == expected,
           "it takes the strip its effect's own mix and level knobs give");

    const GridBlock& placed = preset.graph.cells[(std::size_t) cellIndex (1, 1)];
    const EffectInfo& placedInfo = getEffectInfo (placed.unit, placed.effect);
    bool pinned = placed.unit == chosen.unit && placed.effect == chosen.effect;
    for (int knob = 0; knob < placedInfo.knobCount; ++knob)
        pinned = pinned
                 && (! placedInfo.knobs[knob].fixed
                     || preset.knobs[0][(std::size_t) knob] == placedInfo.knobs[knob].fixedRaw);

    check (pinned, "its fixed level and mix knobs come back at their fixed values");

    int fixedIndex = -1;
    for (int knob = 0; knob < info.knobCount; ++knob)
        if (info.knobs[knob].fixed)
        {
            fixedIndex = knob;
            break;
        }

    const std::string fixedKnob = "\"" + std::string (info.knobs[fixedIndex].field) + "\": "
                                  + std::to_string (info.knobs[fixedIndex].def);
    check (read ("\"strip\": {\"input\": 2, \"mix\": 75, \"output\": -3}, "
                 "\"knobs\": {" + fixedKnob + "}",
                 true, preset)
               && preset.strips[0] == StripSettings { 2.0, 75.0, -3.0 },
           "a block's own strip wins over its effect's level and mix knobs");

    check (! read ("\"strip\": {\"mix\": 120}", true, preset), "a strict read refuses a Mix over 100");
    check (read ("\"strip\": {\"mix\": 120, \"pan\": 1}", false, preset)
               && preset.strips[0].channels[0].mix == 100.0
               && preset.strips[0].channels[1].mix == 100.0,
           "a lenient read clamps the strip and drops what it does not know");
}

int main()
{
    std::printf ("Preset tempo\n");
    testTempo();

    std::printf ("Preset round trip\n");
    testRoundTrip();
    testStereo();
    testApply();

    std::printf ("Preset errors\n");
    testStrictErrors();
    testStrictKnobs();
    testLenientValues();
    testTrim();
    testLenientDrops();
    testCables();
    testPins();
    testMonoAndAveragedCables();
    testOrdinaryCells();
    testMissingParts();
    testStripFromKnobs();
    testUpgrade();

    std::printf ("Factory presets\n");
    testPresetFiles();

    std::printf ("%s\n", failures == 0 ? "preset_file_test: PASS" : "preset_file_test: FAIL");
    return failures == 0 ? 0 : 1;
}
