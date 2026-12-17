// Brings preset files to the current format in place: upgrade_presets PATH..., each a file or a
// folder searched for .json files.
#include "PresetFile.h"
#include "PresetLibrary.h"

#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

int main (int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf (stderr, "usage: %s PATH...\n", argv[0]);
        return 2;
    }

    std::vector<std::filesystem::path> files;
    for (int arg = 1; arg < argc; ++arg)
    {
        const std::filesystem::path path (argv[arg]);
        if (! std::filesystem::is_directory (path))
        {
            files.push_back (path);
            continue;
        }

        for (const auto& entry : std::filesystem::recursive_directory_iterator (path))
            if (entry.is_regular_file() && entry.path().extension() == ".json")
                files.push_back (entry.path());
    }

    int upgraded = 0;
    int failed = 0;
    for (const std::filesystem::path& path : files)
    {
        std::string text;
        std::string next;
        std::string error;
        if (! presets::readText (path, text) || ! upgradePreset (text, next, error))
        {
            std::fprintf (stderr, "%s: %s\n", path.c_str(), error.empty() ? "cannot read" : error.c_str());
            ++failed;
            continue;
        }

        if (next == text)
            continue;

        if (! presets::writeText (path, next))
        {
            std::fprintf (stderr, "%s: cannot write\n", path.c_str());
            ++failed;
            continue;
        }

        ++upgraded;
    }

    std::printf ("%d of %zu preset files upgraded\n", upgraded, files.size());
    return failed == 0 ? 0 : 1;
}
