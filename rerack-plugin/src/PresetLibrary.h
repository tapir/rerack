#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace presets
{
struct Entry
{
    std::string device;
    std::string bank;
    std::string label;
    std::string path;
};

// A preset file's text. False when it cannot be read, or is longer than any preset.
bool readText (const std::filesystem::path& path, std::string& text);

// Replaces the file with `text`. False unless every byte reached it.
bool writeText (const std::filesystem::path& path, const std::string& text);

// The name of the file a preset is saved under, without its ".json".
std::string fileStem (const std::string& presetName);

// The name a preset saved as `stem` takes: the file's, or the loaded preset's own while the file
// still carries that preset's name.
std::string savedName (const std::string& stem, const std::string& loadedName);

// Readable presets directly under `root`, in device, optional bank and label order.
std::vector<Entry> scanPresets (const std::filesystem::path& root);

// The factory presets folder that belongs to the plugin at `modulePath`, or an empty path when
// there is none: `<bundle>/Contents/Resources/presets`, else `presets/` next to the library.
std::filesystem::path findPresetRoot (const std::filesystem::path& modulePath);

// The shared library the plugin runs from, or an empty path when it cannot be told.
std::filesystem::path modulePath();
} // namespace presets
