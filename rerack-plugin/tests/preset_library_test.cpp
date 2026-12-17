#include "PresetLibrary.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <tuple>

#ifndef PRESETS_DIR
 #error "PRESETS_DIR must be defined by the plugin build"
#endif

namespace
{
typedef std::filesystem::path Path;

int failures = 0;
Path work;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

std::string presetText (const std::string& name, const std::string& device, const std::string& bank,
                        const std::string& number)
{
    std::string text = "{\"format\": \"rerack-preset\", \"version\": 1, \"name\": \"" + name + "\"";

    if (! device.empty() || ! bank.empty() || ! number.empty())
    {
        text += ", \"source\": {\"device\": \"" + device + "\", \"bank\": \"" + bank + "\", \"number\": \""
                + number + "\"}";
    }

    return text + ", \"blocks\": [], \"cables\": []}";
}

void writeFile (const Path& path, const std::string& text)
{
    std::filesystem::create_directories (path.parent_path());
    std::ofstream file (path, std::ios::binary | std::ios::trunc);
    file << text;
}

void testScan()
{
    const Path root = work / "scan-tree";

    writeFile (root / "3.json", presetText ("A1 Main - 003 - Echo - Wide", "A/1", "Main", "3"));
    writeFile (root / "1.json", presetText ("A1 Alt - 003 - Echo - Wide", "A/1", "Alt", "3"));
    writeFile (root / "10.json", presetText ("A1 Main - 010 - Air", "A/1", "Main", "Main 10"));
    writeFile (root / "9.json", presetText ("Other - 009 - Ninth", "Other", "Hush;Delay", "9"));
    writeFile (root / "2.json", presetText ("Other - 002 - Second", "Other", "", "2"));
    writeFile (root / "5.json", presetText ("Fifth", "", "", ""));
    // Unreadable and non-preset files do not list.
    writeFile (root / "6.json", "not a preset file");
    writeFile (root / "notes.txt", presetText ("Ignored", "", "", ""));
    // Files in a nested folder do not list.
    writeFile (root / "nested" / "7.json", presetText ("Nested", "", "", ""));

    const std::vector<presets::Entry> entries = presets::scanPresets (root);

    check (entries.size() == 6, "six presets list from the flat folder");
    if (entries.size() != 6)
        return;

    check (entries[0].device.empty() && entries[0].label == "Fifth", "unlabelled sources still list");
    check (entries[1].device == "A/1" && entries[1].bank == "Alt" && entries[2].bank == "Main",
           "hardware and bank folders use source labels");
    check (entries[1].label == "003 - Echo - Wide" && entries[2].label == entries[1].label
               && entries[1].path == root / "1.json" && entries[2].path == root / "3.json",
           "matching titles in different banks keep distinct files");
    check (entries[3].label == "010 - Air", "the numbered label sorts within the bank");
    check (entries[4].device == "Other" && entries[4].bank.empty() && entries[4].label == "002 - Second"
               && entries[5].bank.empty() && entries[5].label == "009 - Ninth",
           "device-only names skip the bank even with a source configuration");

    check (presets::scanPresets (root / "missing").empty(), "a missing folder lists nothing");
    check (presets::scanPresets (root / "1.json").empty(), "a file lists nothing");

    // A folder that cannot be listed, where the user running this is refused one.
    const Path locked = root / "locked";
    writeFile (locked / "8.json", presetText ("Eighth", "", "", "8"));

    std::error_code error;
    std::filesystem::permissions (locked, std::filesystem::perms::none, error);
    error.clear();
    const bool refused = std::filesystem::directory_iterator (locked, error) == std::filesystem::directory_iterator()
                         && error;

    if (refused)
        check (presets::scanPresets (locked).empty(), "a folder that cannot be listed lists nothing");
    std::filesystem::permissions (locked, std::filesystem::perms::owner_all, error);
}

// The file a typed path names.
void testFiles()
{
    const Path folder = work / "files";
    std::error_code error;
    std::filesystem::create_directories (folder, error);

    // Shorter than a stream's buffer, as most presets are, and longer.
    const std::string small (2000, 'x');
    const std::string large (100000, 'y');
    std::string text;

    check (presets::writeText (folder / "small.json", small) && presets::readText (folder / "small.json", text)
               && text == small,
           "a written file reads back");
    std::filesystem::create_hard_link (folder / "small.json", folder / "old.json");
    check (presets::writeText (folder / "small.json", large) && presets::readText (folder / "small.json", text)
               && text == large,
           "and is replaced by the next write");
    check (presets::readText (folder / "old.json", text) && text == small,
           "replacement does not truncate the last good file");
    std::filesystem::create_symlink (folder / "small.json", folder / "link.json");
    check (! presets::writeText (folder / "link.json", small)
               && std::filesystem::is_symlink (folder / "link.json"),
           "saving cannot overwrite a symlink or its target");
    check (! presets::writeText (folder / "small.json", std::string ((16u << 20) + 1, 'z'))
               && presets::readText (folder / "small.json", text) && text == large,
           "a failed oversized save keeps the readable preset");
    check (! presets::readText (folder / "missing.json", text), "a missing file does not read");
    check (! presets::writeText (folder / "missing" / "a.json", small), "a missing folder takes no file");

    if (std::filesystem::exists ("/dev/full", error))
    {
        check (! presets::writeText ("/dev/full", small), "a full disk fails a write the stream buffers");
        check (! presets::writeText ("/dev/full", large), "and one it does not");
    }

    if (std::filesystem::exists ("/dev/zero", error))
        check (! presets::readText ("/dev/zero", text), "a file with no end does not read");

    check (presets::fileStem ("My Preset") == "My Preset", "a preset is saved under its name");
    check (presets::fileStem ("Old/New") == "Old-New", "without the slash a file name cannot hold");
    check (presets::fileStem ("") == "preset", "and an unnamed one as preset");

    check (presets::savedName ("Old-New", "Old/New") == "Old/New",
           "a preset saved under its own file name keeps its name");
    check (presets::savedName ("Mine", "Old/New") == "Mine", "one saved under another takes the file's");
    check (presets::savedName ("preset", "") == "preset", "as does one that had no name");
}

// The folder the plugin ships, at the path the build gives.
void testFactoryFolder()
{
    const Path folder = PRESETS_DIR;
    std::error_code error;
    if (! std::filesystem::is_directory (folder, error))
    {
        check (false, std::string ("the factory preset folder ") + PRESETS_DIR + " is there");
        return;
    }

    std::size_t files = 0;
    for (const auto& file : std::filesystem::directory_iterator (folder, error))
    {
        check (! file.is_directory (error), "the factory preset folder is flat");
        if (file.is_regular_file (error) && file.path().extension() == ".json")
            ++files;
    }

    const std::vector<presets::Entry> entries = presets::scanPresets (folder);

    check (! entries.empty(), "the shipped folder lists its presets");
    check (entries.size() == files,
           "every preset file of the folder lists (" + std::to_string (files) + ")");

    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        const presets::Entry& entry = entries[i];
        const std::string stem = Path (entry.path).stem().string();
        check (! entry.device.empty() && entry.label.find_first_not_of ("0123456789") == 3
                   && entry.label.find (" - ") == 3 && entry.label.size() > 6,
               "each device lists a numbered title: " + stem);
        const std::string suffix = (entry.bank.empty() ? entry.device : " " + entry.bank)
                                   + " - " + entry.label;
        check (stem.size() >= suffix.size()
                   && stem.compare (stem.size() - suffix.size(), suffix.size(), suffix) == 0,
               "factory file and menu path agree: " + stem);
        check (Path (entry.path).parent_path() == folder,
               "a factory preset is a direct child of the folder");
        check (Path (entry.path).extension() == ".json", "a factory preset is a JSON file");

        if (i == 0)
            continue;

        const presets::Entry& before = entries[i - 1];
        check (std::tie (before.device, before.bank, before.label)
                   < std::tie (entry.device, entry.bank, entry.label),
               "factory menu paths sort and are unique: " + stem);
    }

    std::printf ("  %d preset(s)\n", (int) entries.size());
}

void testRoot()
{
    const Path& base = work;
    const Path module = base / "bundle" / "Contents" / "x86_64-linux" / "ReRack.so";
    const Path bundled = base / "bundle" / "Contents" / "Resources" / "presets";
    std::filesystem::create_directories (bundled);
    std::filesystem::create_directories (module.parent_path());
    std::ofstream (module).put ('\0');

    std::error_code error;
    check (presets::findPresetRoot (module) == std::filesystem::weakly_canonical (bundled, error),
           "a bundle finds the presets beside its architecture folder");

    const Path tree = base / "tree";
    const Path library = tree / "ReRack.so";
    std::filesystem::create_directories (tree / "presets");
    std::ofstream (library).put ('\0');

    check (presets::findPresetRoot (library) == std::filesystem::weakly_canonical (tree / "presets", error),
           "a build tree finds the presets beside the library");

    check (presets::findPresetRoot (base / "empty" / "missing.so").empty(), "no folder, no root");
    check (presets::findPresetRoot (Path {}).empty(), "an unknown module has no root");

    check (presets::modulePath().filename() == "preset_library_test",
           "the test's own module path resolves");
}

void cleanup()
{
    std::error_code error;
    std::filesystem::remove_all (work, error);
}
} // namespace

int main()
{
    auto folder = (std::filesystem::temp_directory_path() / "rerack-test-XXXXXX").string();
    if (! ::mkdtemp (folder.data()))
        return 1;
    work = folder;
    std::printf ("Factory preset folder\n");
    testScan();

    std::printf ("Preset files\n");
    testFiles();

    std::printf ("The shipped factory presets\n");
    testFactoryFolder();

    std::printf ("Preset folder of the plugin\n");
    testRoot();

    cleanup();

    std::printf ("%s\n", failures == 0 ? "preset_library_test: PASS" : "preset_library_test: FAIL");
    return failures == 0 ? 0 : 1;
}
