#include "PresetFile.h"

#include "EffectCatalog.h"
#include "LegacyInputs.h"
#include "ParamLayout.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace
{
using Json = nlohmann::ordered_json;

constexpr const char* kFormat = "rerack-preset";
// The factory importer supplies native knobs in version 1. Version 3 holds the converted strips.
constexpr int kFirstVersion = 1;
constexpr int kStripVersion = 3;
constexpr int kFormatVersion = 4;

std::string quoted (const std::string& text)
{
    return "\"" + text + "\"";
}

int cellOfSlot (const ChainGraph& graph, int slot)
{
    for (int cell = 0; cell < kGridCells; ++cell)
        if (graph.hasEffect (cell) && graph.cells[(std::size_t) cell].slot == slot)
            return cell;

    return -1;
}

int clampToWindow (double value, int low, int high, bool& outside)
{
    outside = ! (value >= (double) low && value <= (double) high);

    if (! (value >= (double) low))
        return low;

    if (value > (double) high)
        return high;

    return (int) std::lround (value);
}

// Strict reads fail, lenient reads clamp or leave the item out; both name the item they are about.
struct Parse
{
    bool strict = true;
    PresetDiagnostics& diagnostics;

    bool error (const std::string& message)
    {
        diagnostics.error = message;
        return false;
    }

    // False when the read has to stop, true when a lenient read may go on with the clamped value.
    bool complained (const std::string& message)
    {
        if (strict)
            return error (message);

        diagnostics.warnings.push_back (message);
        return true;
    }
};

bool readString (const Json& object, const char* key, std::string& out, Parse& parse,
                 const std::string& prefix)
{
    const auto entry = object.find (key);
    if (entry == object.end())
        return true;

    if (! entry->is_string())
        return parse.error (prefix + quoted (key) + " is not a string");

    out = entry->get<std::string>();
    return true;
}

bool readCell (const Json& object, const char* key, int& cell, Parse& parse,
               const std::string& prefix)
{
    const auto entry = object.find (key);
    if (entry == object.end())
        return parse.error (prefix + "has no " + quoted (key));

    if (! entry->is_string())
        return parse.error (prefix + quoted (key) + " is not a cell name");

    const std::string name = entry->get<std::string>();
    cell = cellFromName (name);
    return (cell >= 0 && name == cellName (cell))
           || parse.error (prefix + quoted (name) + " is not a cell of the grid");
}

// `withFixed` takes the level and mix knobs the strip stands in for, which only version 1 holds.
bool readKnobs (const Json& block, const EffectInfo& info, std::array<int, kBlockKnobs>& values,
                bool withFixed, Parse& parse, const std::string& prefix)
{
    for (int knob = 0; knob < kBlockKnobs; ++knob)
        values[(std::size_t) knob] = knob < info.knobCount ? info.knobs[knob].def : 0;

    const auto knobs = block.find ("knobs");
    if (knobs == block.end())
        return true;

    if (! knobs->is_object())
        return parse.error (prefix + "\"knobs\" is not an object");

    for (const auto& entry : knobs->items())
    {
        const std::string field = entry.key();
        int index = -1;

        for (int knob = 0; knob < info.knobCount; ++knob)
            if (field == info.knobs[knob].field)
                index = knob;

        if (index < 0)
        {
            if (! parse.complained (prefix + "has no knob " + quoted (field)))
                return false;

            continue;
        }

        if (info.knobs[index].fixed && ! withFixed)
        {
            if (! parse.complained (prefix + quoted (field) + " is held by the strip"))
                return false;

            continue;
        }

        if (! entry.value().is_number())
        {
            if (! parse.complained (prefix + quoted (field) + " is not a number"))
                return false;

            continue;
        }

        const KnobDef& knobDef = info.knobs[index];
        bool outside = false;
        const int raw = clampToWindow (entry.value().get<double>(), knobDef.min, knobDef.max, outside);

        if (outside
            && ! parse.complained (prefix + quoted (field) + " is "
                                   + entry.value().dump() + ", outside " + std::to_string (knobDef.min)
                                   + " to " + std::to_string (knobDef.max)))
            return false;

        values[(std::size_t) index] = raw;
    }

    return true;
}

bool readSync (const Json& block, const EffectInfo& info,
               std::array<uint8_t, kBlockKnobs>& notes, Parse& parse, const std::string& prefix)
{
    notes.fill (0);

    const auto entry = block.find ("sync");
    if (entry == block.end())
        return true;

    if (! entry->is_object())
        return parse.error (prefix + "\"sync\" is not an object");

    for (const auto& item : entry->items())
    {
        const std::string field = item.key();
        int index = -1;

        for (int knob = 0; knob < info.knobCount; ++knob)
            if (field == info.knobs[knob].field)
                index = knob;

        if (index < 0)
        {
            if (! parse.complained (prefix + "has no knob " + quoted (field) + " to sync"))
                return false;

            continue;
        }

        if (syncKindOf (info, index) == SyncKind::None)
        {
            if (! parse.complained (prefix + quoted (field) + " is not a time or rate knob that syncs"))
                return false;

            continue;
        }

        const int note = item.value().is_string() ? parseSyncNote (item.value().get<std::string>()) : -1;
        if (note < 0)
        {
            if (! parse.complained (prefix + "sync " + quoted (field) + " is " + item.value().dump()
                                    + ", not a note value such as \"1/8\" or \"1/4D\""))
                return false;

            continue;
        }

        notes[(std::size_t) index] = (uint8_t) note;
    }

    return true;
}

constexpr const char* kStripKeys[kStripControls] = { "input", "mix", "output", "trim" };

void writeStrip (Json& fields, const StereoStrip& strip, bool master = false, bool hasMix = true)
{
    const int count = master ? kStripBankControls : kStripControls;
    for (int control = 0; control < count; ++control)
    {
        if (control == kStripMix && ! hasMix)
            continue;

        const std::string key = std::string (master ? "master_" : "") + kStripKeys[control];
        const auto value = [&] (const StripSettings& channel) {
            const double level = stripValue (channel, control);
            return master ? level : std::round (level * 100.0) / 100.0;
        };
        const double left = value (strip.channels[0]);
        const double right = value (strip.channels[1]);
        if (left != 0.0 || (master ? control == kStripMix : control != kStripTrim))
            fields[key] = left;
        if (right != left)
            fields[key + "_right"] = right;
        if (! strip.linked[control])
            fields[key + "_linked"] = false;
    }
}

bool readStrip (const Json& fields, StereoStrip& strip, Parse& parse, const std::string& prefix,
                bool master = false)
{
    if (! fields.is_object())
        return parse.error (prefix + "is not an object");

    const std::string base = master ? "master_" : "";
    const int count = master ? kStripBankControls : kStripControls;
    const auto end = kStripKeys + count;
    std::array<bool, kStripControls> hasRight {};
    for (const auto& item : fields.items())
    {
        const std::string& field = item.key();
        if (field.compare (0, base.size(), base) != 0)
            continue;

        const auto separator = field.find ('_', base.size());
        const auto name = field.substr (base.size(), separator - base.size());
        const auto suffix = separator == std::string::npos ? "" : field.substr (separator);
        const auto known = std::find (kStripKeys, end, name);
        if (known == end || (! suffix.empty() && suffix != "_right" && suffix != "_linked"))
        {
            if (! parse.complained (prefix + "unknown control " + quoted (field)))
                return false;

            continue;
        }

        const int control = static_cast<int> (known - kStripKeys);
        if (master && control == kStripMix && ! fields.contains ("master_mix"))
        {
            if (! parse.complained (prefix + quoted (field) + " requires master_mix"))
                return false;

            continue;
        }

        if (suffix == "_linked")
        {
            if (item.value().is_boolean())
                strip.linked[control] = item.value().get<bool>();
            else if (! parse.complained (prefix + quoted (field) + " is not true or false"))
                return false;

            continue;
        }

        if (! item.value().is_number())
        {
            if (! parse.complained (prefix + quoted (field) + " is not a number"))
                return false;

            continue;
        }

        const double value = item.value().get<double>();
        if (! (value >= stripMin (control) && value <= stripMax (control))
            && ! parse.complained (prefix + quoted (field) + " is " + item.value().dump()
                                   + ", outside " + formatStrip (control, stripMin (control)) + " to "
                                   + formatStrip (control, stripMax (control))))
            return false;

        const bool right = suffix == "_right";
        setStripValue (strip.channels[right ? 1 : 0], control, value);
        if (right)
            hasRight[control] = true;
    }

    for (int control = 0; control < count; ++control)
        if (! hasRight[control])
            setStripValue (strip.channels[1], control, stripValue (strip.channels[0], control));

    return true;
}

constexpr struct
{
    const char* name;
    rr_input_mode mode;
} kWetModes[] = {
    { "stereo", RR_MODE_STEREO }, { "mono", RR_MODE_AVERAGE }, { "left", RR_MODE_LEFT },
    { "right", RR_MODE_RIGHT }, { "swap", RR_MODE_SWAP }
};

void writeWetInput (Json& entry, rr_input_mode mode)
{
    for (const auto& option : kWetModes)
        if (option.mode == mode)
            entry["wet_input"] = option.name;
}

bool readWetInput (const Json& block, bool legacy, rr_input_mode& mode, Parse& parse,
                   const std::string& prefix)
{
    const char* key = legacy ? "mono_input" : "wet_input";
    const auto value = block.find (key);
    if (value == block.end())
        return true;

    for (const auto& option : kWetModes)
    {
        if (legacy && !(option.mode & RR_SINGLE_MODES))
            continue;
        const char* name = legacy && option.mode == RR_MODE_AVERAGE ? "average" : option.name;
        if (*value == name)
        {
            mode = option.mode;
            return true;
        }
    }
    return parse.complained (prefix + "invalid " + quoted (key) + ": " + value->dump());
}

bool readCable (const Json& entry, ChainGraph& graph, LegacyInputs* legacy, Parse& parse,
                const std::string& prefix)
{
    if (! entry.is_object())
        return parse.error (prefix + "is not an object");

    for (const auto& item : entry.items())
        if (item.key() != "from" && item.key() != "to"
            && ! (legacy && (item.key() == "pins" || item.key() == "average"))
            && ! parse.complained (prefix + "the cable has no " + quoted (item.key())))
            return false;

    int from = -1;
    int to = -1;
    if (! readCell (entry, "from", from, parse, prefix) || ! readCell (entry, "to", to, parse, prefix))
        return false;

    const std::string name = cellName (from) + " to " + cellName (to);

    if (graph.connected (from, to))
        return parse.complained (prefix + name + " is a duplicate cable");

    if (const char* problem = graph.cableProblem (from, to))
        return parse.complained (prefix + name + ": " + problem);

    if (! legacy)
        return graph.setConnected (from, to, true);

    constexpr struct { const char* name; int bit; } kPins[] = {
        { "LL", LegacyInputs::LL }, { "LR", LegacyInputs::LR },
        { "RL", LegacyInputs::RL }, { "RR", LegacyInputs::RR }
    };
    int mask = LegacyInputs::stereo;
    const auto pins = entry.find ("pins");
    if (pins != entry.end())
    {
        if (! pins->is_array() || pins->empty())
            return parse.complained (prefix + name + ": pins must be a nonempty array");

        mask = 0;
        for (const Json& pin : *pins)
        {
            const auto found = std::find_if (std::begin (kPins), std::end (kPins),
                                             [&] (const auto& pair) { return pin == pair.name; });
            if (found == std::end (kPins))
                return parse.complained (prefix + name + ": expected pin LL, LR, RL or RR");
            if ((mask & found->bit) != 0)
                return parse.complained (prefix + name + ": duplicate pin " + found->name);

            mask |= found->bit;
        }
    }

    const auto average = entry.find ("average");
    if (average != entry.end())
    {
        if (! average->is_array() || average->empty())
            return parse.complained (prefix + name + ": average must be a nonempty array of L or R");

        for (const Json& item : *average)
        {
            const std::string label = item.is_string() ? item.get<std::string>() : std::string {};
            if (label != "L" && label != "R")
                return parse.complained (prefix + name + ": average expects destination L or R");

            const int half = label == "L" ? LegacyInputs::halfL : LegacyInputs::halfR;
            if ((mask & half) != 0)
                return parse.complained (prefix + name + ": duplicate average destination " + label);

            mask |= half;
        }
    }

    if (! legacy->add (to, mask))
        return parse.complained (prefix + name + ": average needs both L and R source pins");
    if (mask != LegacyInputs::stereo && ! parse.strict)
        parse.diagnostics.warnings.push_back (prefix + name + " now carries stereo; check Wet Input");
    return graph.setConnected (from, to, true);
}
} // namespace

bool readPreset (const std::string& text, bool strict, Preset& preset,
                 PresetDiagnostics& diagnostics)
{
    diagnostics = PresetDiagnostics {};

    Json root;
    try
    {
        // The JSON DOM otherwise silently keeps the last of two conflicting values.
        std::vector<std::set<std::string>> keys;
        root = Json::parse (text, [&] (int depth, Json::parse_event_t event, Json& value) {
            if (depth > 32)
                throw std::invalid_argument ("preset nested too deeply");
            if ((event == Json::parse_event_t::key || event == Json::parse_event_t::value)
                && value.is_string() && value.get_ref<const std::string&>().find ('\0') != std::string::npos)
                throw std::invalid_argument ("embedded NUL in preset text");
            if (event == Json::parse_event_t::object_start)
                keys.emplace_back();
            else if (event == Json::parse_event_t::object_end)
                keys.pop_back();
            else if (event == Json::parse_event_t::key
                     && ! keys.back().insert (value.get<std::string>()).second)
                throw std::invalid_argument ("duplicate key " + value.dump());

            return true;
        });
    }
    catch (const std::exception& error)
    {
        diagnostics.error = std::string ("the file is not JSON: ") + error.what();
        return false;
    }

    Parse parse { strict, diagnostics };
    Preset result;

    if (! root.is_object())
        return parse.error ("the file is not a JSON object");

    const auto format = root.find ("format");
    if (format == root.end() || ! format->is_string() || format->get<std::string>() != kFormat)
        return parse.error (std::string ("\"format\" is not ") + quoted (kFormat));

    const auto version = root.find ("version");
    if (version == root.end() || ! version->is_number()
        || (version->get<double>() != (double) kFirstVersion
            && version->get<double>() != (double) kStripVersion
            && version->get<double>() != (double) kFormatVersion))
        return parse.error ("unsupported preset version");

    const bool legacy = version->get<double>() < kFormatVersion;
    const bool knobsOnly = version->get<double>() == (double) kFirstVersion;

    if (! readString (root, "name", result.name, parse, ""))
        return false;

    const auto source = root.find ("source");
    if (source != root.end())
    {
        if (! source->is_object())
            return parse.error ("\"source\" is not an object");

        if (! readString (*source, "device", result.source.device, parse, "source: ")
            || ! readString (*source, "bank", result.source.bank, parse, "source: ")
            || ! readString (*source, "number", result.source.number, parse, "source: ")
            || ! readString (*source, "firmware", result.source.firmware, parse, "source: "))
            return false;
    }

    const auto settings = root.find ("settings");
    if (settings != root.end())
    {
        if (! settings->is_object())
            return parse.error ("\"settings\" is not an object");

        const auto bpm = settings->find ("bpm_source");
        if (bpm != settings->end())
        {
            if (! bpm->is_string())
                return parse.error ("settings: \"bpm_source\" is not a string");

            const std::string name = bpm->get<std::string>();
            if (name == "Manual" || name == "DAW")
                result.bpmSource = name == "Manual" ? kManualBpm : kDawBpm;
            else if (! parse.complained ("settings: \"bpm_source\" is " + quoted (name)
                                         + ", neither \"Manual\" nor \"DAW\""))
                return false;
        }

        const auto manual = settings->find ("manual_bpm");
        if (manual != settings->end())
        {
            if (! manual->is_number())
                return parse.error ("settings: \"manual_bpm\" is not a number");

            const double value = manual->get<double>();
            if ((value < kBpmMin || value > kBpmMax)
                && ! parse.complained ("settings: \"manual_bpm\" is " + manual->dump()
                                       + ", outside 20 to 300"))
                return false;

            result.hasManualBpm = true;
            result.manualBpm = std::clamp (value, kBpmMin, kBpmMax);
        }

        result.hasMasterMix = settings->contains ("master_mix") && (*settings)["master_mix"].is_number();
        if (! readStrip (*settings, result.master, parse, "settings: ", true))
            return false;
    }

    const auto blocks = root.find ("blocks");
    if (blocks == root.end() || ! blocks->is_array())
        return parse.error ("\"blocks\" is not an array");

    if (blocks->size() > (std::size_t) kBlockSlots)
        return parse.error ("the file holds more blocks than the grid has slots");

    std::array<bool, kGridCells> taken {};
    int slot = 0;

    for (const Json& block : *blocks)
    {
        const std::string prefix = "block " + std::to_string (slot + 1) + ": ";

        if (! block.is_object())
            return parse.error (prefix + "is not an object");

        int cell = -1;
        if (! readCell (block, "cell", cell, parse, prefix))
            return false;

        if (isFixedCell (cell))
            return parse.error (prefix + cellName (cell) + " is a fixed cell");

        if (taken[(std::size_t) cell])
            return parse.error (prefix + cellName (cell) + " already holds a block");

        int unit = -1;
        const auto unitName = block.find ("unit");
        if (unitName == block.end() || ! unitName->is_string())
            return parse.error (prefix + "\"unit\" is missing");

        unit = findUnit (unitName->get<std::string>());
        if (unit < 0)
            return parse.error (prefix + quoted (unitName->get<std::string>()) + " is not a unit");

        const auto effectKey = block.find ("effect");
        if (effectKey == block.end() || ! effectKey->is_string())
            return parse.error (prefix + "\"effect\" is missing");

        const int effect = findEffect (unit, effectKey->get<std::string>());
        if (effect < 0)
            return parse.error (prefix + quoted (effectKey->get<std::string>())
                                + " is unavailable for " + getUnitName (unit) + " in this build");

        const auto bypass = block.find ("bypass");
        if (bypass != block.end() && ! bypass->is_boolean())
            return parse.error (prefix + "\"bypass\" is not true or false");

        rr_input_mode wetMode = RR_MODE_NONE;
        if (! readWetInput (block, legacy, wetMode, parse, prefix))
            return false;

        const EffectInfo& info = getEffectInfo (unit, effect);
        std::array<int, kBlockKnobs>& knobs = result.knobs[(std::size_t) slot];
        if (! readKnobs (block, info, knobs, knobsOnly, parse, prefix))
            return false;

        // A block without a strip gets the one its effect's own level and mix knobs give, and is
        // told what of them the strip cannot hold.
        StereoStrip& strip = result.strips[(std::size_t) slot];
        strip = nativeStereoStrip (unit, effect, knobs.data());
        const auto fields = block.find ("strip");
        if (fields == block.end())
        {
            if (! knobsOnly && ! parse.complained (prefix + "has no strip"))
                return false;

            for (const std::string& loss : nativeStripLosses (unit, effect, knobs.data()))
                diagnostics.warnings.push_back (cellName (cell) + " " + info.name + ": " + loss);
        }
        else
        {
            // An explicit legacy strip overrides even a split native blend.
            strip = StereoStrip (strip.channels[0]);
            if (! readStrip (*fields, strip, parse, prefix + "strip: "))
                return false;
        }

        if (! readSync (block, info, result.sync.note[(std::size_t) slot], parse, prefix))
            return false;

        const auto tempo = block.find ("tempo");
        if (tempo != block.end())
        {
            const double bpm = tempo->is_number() ? tempo->get<double>() : 0.0;
            if (! (bpm >= kBpmMin && bpm <= kBpmMax))
            {
                if (! parse.complained (prefix + "\"tempo\" is " + tempo->dump() + ", outside "
                                        + std::to_string ((int) kBpmMin) + " to "
                                        + std::to_string ((int) kBpmMax)))
                    return false;

                if (tempo->is_number() && std::isfinite (bpm))
                    result.tempo[(std::size_t) slot] =
                        BlockTempo { true, std::clamp (bpm, kBpmMin, kBpmMax) };
            }
            else
            {
                result.tempo[(std::size_t) slot] = BlockTempo { true, bpm };
            }
        }

        for (int knob = 0; knob < info.knobCount; ++knob)
            knobs[(std::size_t) knob] = engineRaw (info.knobs[knob], knobs[(std::size_t) knob]);

        if (! result.graph.place (cell, unit, effect, slot))
            return parse.error (prefix + "cannot be placed at " + cellName (cell));

        if (! result.graph.setWetMode (cell, wetMode))
            return parse.error (prefix + "cannot set its wet input");

        if (bypass != block.end() && bypass->get<bool>())
            result.graph.setBypass (cell, true);

        taken[(std::size_t) cell] = true;
        ++slot;
    }

    const auto cables = root.find ("cables");
    if (cables != root.end())
    {
        if (! cables->is_array())
            return parse.error ("\"cables\" is not an array");

        LegacyInputs inputs;
        int index = 0;
        for (const Json& cable : *cables)
            if (! readCable (cable, result.graph, legacy ? &inputs : nullptr, parse,
                             "cable " + std::to_string (++index) + ": "))
                return false;
        if (legacy)
            inputs.apply (result.graph);
    }

    const auto notes = root.find ("notes");
    if (notes != root.end())
    {
        if (! notes->is_array())
            return parse.error ("\"notes\" is not an array");

        for (const Json& line : *notes)
        {
            if (! line.is_string())
                return parse.error ("\"notes\" holds a line that is not a string");

            result.notes.push_back (line.get<std::string>());
        }
    }

    preset = std::move (result);
    return true;
}

Preset presetFromGraph (const ChainGraph& graph, const std::function<int (int, int)>& rawKnob,
                        const std::function<StereoStrip (int)>& strip,
                        const std::function<int (int, int)>& syncNote,
                        const std::function<BlockTempo (int)>& tempo)
{
    Preset preset;
    preset.graph = graph;

    // A file numbers its blocks from 0 in cell order, so the knob values follow the block that
    // held them rather than the slot it happened to land in.
    int slot = 0;
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! preset.graph.hasEffect (cell))
            continue;

        GridBlock& block = preset.graph.cells[(std::size_t) cell];
        const int sourceSlot = block.slot;
        block.slot = (int8_t) slot;

        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        std::array<int, kBlockKnobs>& values = preset.knobs[(std::size_t) slot];
        values.fill (0);

        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            values[(std::size_t) knob] = rawKnob (sourceSlot, knob);

            if (syncNote && syncKindOf (info, knob) != SyncKind::None)
                preset.sync.note[(std::size_t) slot][(std::size_t) knob] =
                    (uint8_t) std::clamp (syncNote (sourceSlot, knob), 0, kSyncNotes);
        }

        const StereoStrip source = strip (sourceSlot);
        auto& target = preset.strips[slot];
        target.channels = source.channels;
        target.linked = source.linked;

        if (tempo)
            preset.tempo[(std::size_t) slot] = tempo (sourceSlot);

        ++slot;
    }

    return preset;
}

std::string writePreset (const Preset& preset)
{
    Json root = Json::object();
    root["format"] = kFormat;
    root["version"] = kFormatVersion;
    root["name"] = preset.name;

    if (! preset.source.empty())
    {
        Json source = Json::object();
        if (! preset.source.device.empty())
            source["device"] = preset.source.device;
        if (! preset.source.bank.empty())
            source["bank"] = preset.source.bank;
        if (! preset.source.number.empty())
            source["number"] = preset.source.number;
        if (! preset.source.firmware.empty())
            source["firmware"] = preset.source.firmware;

        root["source"] = source;
    }

    Json settings = Json::object();
    if (preset.bpmSource >= 0)
        settings["bpm_source"] = preset.bpmSource == kManualBpm ? "Manual" : "DAW";
    if (preset.hasManualBpm)
        settings["manual_bpm"] = preset.manualBpm;
    writeStrip (settings, preset.master, true, preset.hasMasterMix);
    if (! settings.empty())
        root["settings"] = settings;

    Json blocks = Json::array();
    for (int slot = 0; slot < kBlockSlots; ++slot)
    {
        const int cell = cellOfSlot (preset.graph, slot);
        if (cell < 0)
            continue;

        const GridBlock& block = preset.graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);

        Json entry = Json::object();
        entry["cell"] = cellName (cell);
        entry["unit"] = getUnitName (block.unit);
        entry["effect"] = info.key;
        entry["bypass"] = block.bypass;

        writeWetInput (entry, block.wetMode);
        writeStrip (entry["strip"], preset.strips[(std::size_t) slot]);

        Json knobs = Json::object();
        for (int knob = 0; knob < info.knobCount; ++knob)
            if (! info.knobs[knob].fixed)
                knobs[info.knobs[knob].field] = preset.knobs[(std::size_t) slot][(std::size_t) knob];

        entry["knobs"] = knobs;

        Json sync = Json::object();
        for (int knob = 0; knob < info.knobCount; ++knob)
            if (const int note = preset.sync.note[(std::size_t) slot][(std::size_t) knob])
                sync[info.knobs[knob].field] = syncNoteName (note);

        if (! sync.empty())
            entry["sync"] = sync;

        if (preset.tempo[(std::size_t) slot].own)
            entry["tempo"] = preset.tempo[(std::size_t) slot].bpm;

        blocks.push_back (entry);
    }

    root["blocks"] = blocks;

    Json cables = Json::array();
    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
        {
            if (! preset.graph.connected (from, to))
                continue;

            Json entry = Json::object();
            entry["from"] = cellName (from);
            entry["to"] = cellName (to);
            cables.push_back (entry);
        }

    root["cables"] = cables;

    if (! preset.notes.empty())
        root["notes"] = preset.notes;

    return root.dump (2) + "\n";
}

bool upgradePreset (const std::string& text, std::string& upgraded, std::string& error)
{
    Preset preset;
    PresetDiagnostics diagnostics;
    if (! readPreset (text, true, preset, diagnostics))
    {
        error = diagnostics.error;
        return false;
    }

    Json root = Json::parse (text);
    if (root["version"].get<double>() == (double) kFormatVersion)
    {
        upgraded = text;
        return true;
    }

    // Patched in place rather than written anew, so every other key keeps its order and the
    // file changes only where the format did.
    const bool knobsOnly = root["version"] == kFirstVersion;
    root["version"] = kFormatVersion;
    if (root.contains ("cables"))
        for (Json& cable : root["cables"])
        {
            cable.erase ("pins");
            cable.erase ("average");
        }

    for (Json& block : root["blocks"])
    {
        const GridBlock& placed =
            preset.graph.cells[(std::size_t) cellFromName (block["cell"].get<std::string>())];
        block.erase ("mono_input");
        writeWetInput (block, placed.wetMode);
        if (! knobsOnly)
            continue;

        const EffectInfo& info = getEffectInfo (placed.unit, placed.effect);
        Json strip = Json::object();
        writeStrip (strip, preset.strips[(std::size_t) placed.slot]);

        Json patched = Json::object();
        for (const auto& item : block.items())
        {
            if (item.key() == "strip")
                continue;

            if (item.key() == "knobs")
            {
                patched["strip"] = strip;

                Json knobs = Json::object();
                for (const auto& knob : item.value().items())
                    for (int index = 0; index < info.knobCount; ++index)
                        if (knob.key() == info.knobs[index].field && ! info.knobs[index].fixed)
                            knobs[knob.key()] = knob.value();

                patched["knobs"] = knobs;
                continue;
            }

            patched[item.key()] = item.value();
        }

        if (! patched.contains ("strip"))
            patched["strip"] = strip;

        block = patched;
    }

    for (const std::string& loss : diagnostics.warnings)
        root["notes"].push_back (loss);

    upgraded = root.dump (2, ' ', true) + "\n";
    return true;
}

bool applyPreset (const Preset& preset, const PresetHost& host, std::string& error)
{
    if (host.setGraph == nullptr || host.params.set == nullptr)
    {
        error = "the plugin does not take a preset";
        return false;
    }

    if (! preset.graph.isValid())
    {
        error = "the preset's graph is not valid";
        return false;
    }

    if (! host.setGraph (host.context, preset.graph))
    {
        error = "the plugin rejected the preset's graph";
        return false;
    }

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! preset.graph.hasEffect (cell))
            continue;

        const GridBlock& block = preset.graph.cells[(std::size_t) cell];
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        const std::array<int, kBlockKnobs>& values = preset.knobs[(std::size_t) block.slot];

        for (int knob = 0; knob < kBlockKnobs; ++knob)
        {
            const double value = knob < info.knobCount
                                     ? knobNormalized (info.knobs[knob], values[(std::size_t) knob])
                                     : 0.0;
            host.params.set (host.params.context, blockKnobParam (block.slot, knob), value);
        }

        host.params.setStrip (block.slot, preset.strips[(std::size_t) block.slot]);

        if (host.setSync != nullptr)
            for (int knob = 0; knob < kBlockKnobs; ++knob)
                host.setSync (host.context, block.slot, knob,
                              preset.sync.note[(std::size_t) block.slot][(std::size_t) knob]);

        if (host.setTempo != nullptr)
            host.setTempo (host.context, block.slot, preset.tempo[(std::size_t) block.slot]);
    }

    host.params.setStrip (kBlockSlots, preset.master, preset.hasMasterMix);

    if (preset.bpmSource >= 0)
        host.params.set (host.params.context, kBpmSourceParam, (double) preset.bpmSource);

    if (preset.hasManualBpm)
        host.params.set (host.params.context, kManualBpmParam, preset.manualBpm);

    return true;
}
