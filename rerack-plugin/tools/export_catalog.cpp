#include "EffectCatalog.h"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <fstream>

int main (int argc, char** argv)
{
    const bool devices = argc == 3 && std::string_view (argv[2]) == "--devices";
    if (argc != 2 && ! devices)
    {
        std::fprintf (stderr, "usage: %s PATH [--devices]\n", argv[0]);
        return 2;
    }

    using Json = nlohmann::ordered_json;
    Json units = Json::array();

    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        Json effects = Json::array();
        const auto& device = getDevice (unit);
        for (int index = 0; index < device.effectCount; ++index)
        {
            const bool available = pluginEffectIndex (unit, index) >= 0;
            if (! devices && ! available)
                continue;
            const EffectInfo& info = device.effects[index];

            Json knobs = Json::array();
            for (int knob = 0; knob < info.knobCount; ++knob)
            {
                const KnobDef& def = info.knobs[knob];
                Json entry = Json::object();
                entry["field"] = def.field;
                entry["name"] = def.name;
                entry["min"] = def.min;
                entry["max"] = def.max;
                entry["default"] = def.def;
                // The plugin applies the knob itself; the library's setup struct has no field for it.
                entry["plugin_side"] = def.rawOffset == kHostKnob;
                knobs.push_back (entry);
            }

            Json entry = Json::object();
            entry["key"] = info.key;
            entry["name"] = info.name;
            entry["family"] = devices ? info.family : familyLabel (info.family);
            if (devices)
                entry["plugin"] = available;
            entry["knobs"] = knobs;
            effects.push_back (entry);
        }

        Json entry = Json::object();
        entry["unit"] = getUnitName (unit);
        entry["effects"] = effects;
        units.push_back (entry);
    }

    Json root = Json::object();
    root["units"] = units;

    std::ofstream file (argv[1], std::ios::binary | std::ios::trunc);
    file << root.dump (2, ' ', true) << "\n";
    if (! file.good())
    {
        std::fprintf (stderr, "%s: cannot write\n", argv[1]);
        return 1;
    }

    return 0;
}
