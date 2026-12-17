#include "PresetLibrary.h"

#include "PresetFile.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fstream>
#include <tuple>
#include <utility>

namespace presets
{
namespace
{
// dladdr only needs an address inside this shared object. A file-scope object serves, and keeps
// the pointer-to-function to void* cast out of a build that warns on it.
const int kModuleAnchor = 0;

// A full grid with every cable is well under 1 MB. The limit stops a typed path to a device or a
// stray large file from filling memory.
constexpr std::size_t kMaxPresetBytes = 16u << 20;

} // namespace

bool readText (const std::filesystem::path& path, std::string& text)
{
    std::error_code error;
    if (path.native().find ('\0') != std::string::npos || ! std::filesystem::is_regular_file (path, error))
        return false;

    std::ifstream file (path, std::ios::binary);
    if (! file)
        return false;

    text.clear();
    char chunk[16384];

    while (file.read (chunk, sizeof (chunk)) || file.gcount() > 0)
    {
        text.append (chunk, (std::size_t) file.gcount());
        if (text.size() > kMaxPresetBytes)
            return false;
    }

    return ! file.bad();
}

bool writeText (const std::filesystem::path& path, const std::string& text)
{
    if (text.size() > kMaxPresetBytes || path.empty() || path.native().find ('\0') != std::string::npos)
        return false;

    struct stat target {};
    const bool exists = ::lstat (path.c_str(), &target) == 0;
    if (exists ? ! S_ISREG (target.st_mode) || ::access (path.c_str(), W_OK) != 0 : errno != ENOENT)
        return false;

    // A full disk must not truncate the previous preset. Rename on the same filesystem.
    std::string temporary = (path.parent_path() / ".rerack-XXXXXX").string();
    const int fd = ::mkostemp (temporary.data(), O_CLOEXEC);
    if (fd < 0)
        return false;

    std::size_t written = 0;
    while (written < text.size())
    {
        const auto count = ::write (fd, text.data() + written, text.size() - written);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        written += (std::size_t) count;
    }

    const bool ready = written == text.size()
                       && (! exists || ::fchmod (fd, target.st_mode & 0777) == 0)
                       && ::fsync (fd) == 0;
    if (::close (fd) == 0 && ready && ::rename (temporary.c_str(), path.c_str()) == 0)
        return true;
    ::unlink (temporary.c_str());
    return false;
}

std::string fileStem (const std::string& presetName)
{
    std::string stem = presetName.empty() ? "preset" : presetName;
    std::replace (stem.begin(), stem.end(), '/', '-');
    return stem;
}

std::string savedName (const std::string& stem, const std::string& loadedName)
{
    return ! loadedName.empty() && stem == fileStem (loadedName) ? loadedName : stem;
}

std::vector<Entry> scanPresets (const std::filesystem::path& root)
{
    using Folder = std::filesystem::directory_iterator;

    std::error_code error;
    std::vector<Entry> entries;
    if (! std::filesystem::is_directory (root, error))
        return entries;

    // A range-for would throw out of the menu callback on a directory read error.
    std::error_code scanError;
    for (Folder file (root, scanError); ! scanError && file != Folder(); file.increment (scanError))
    {
        if (! file->is_regular_file (error) || file->path().extension() != ".json")
            continue;

        std::string text;
        if (! readText (file->path(), text))
            continue;

        Preset preset;
        PresetDiagnostics diagnostics;
        if (! readPreset (text, false, preset, diagnostics))
            continue;

        Entry entry { preset.source.device, preset.source.bank, preset.name, file->path().string() };
        const auto divider = preset.name.find (" - ");
        if (! entry.device.empty() && divider != std::string::npos
            && preset.name.find (" - ", divider + 3) != std::string::npos)
        {
            // A device-only prefix omits the bank even when the source records a configuration.
            if (preset.name.compare (0, divider, entry.device) == 0)
                entry.bank.clear();
            entry.label.erase (0, divider + 3);
        }

        entries.push_back (std::move (entry));
    }

    std::sort (entries.begin(), entries.end(), [] (const Entry& a, const Entry& b) {
        return std::tie (a.device, a.bank, a.label) < std::tie (b.device, b.bank, b.label);
    });

    return entries;
}

std::filesystem::path findPresetRoot (const std::filesystem::path& modulePath)
{
    if (modulePath.empty())
        return {};

    const std::filesystem::path folder = modulePath.parent_path();
    // A bundle keeps them beside the architecture folder, a build tree next to the library.
    const std::filesystem::path candidates[] { folder / ".." / "Resources" / "presets",
                                               folder / "presets" };

    std::error_code error;
    for (const std::filesystem::path& candidate : candidates)
        if (std::filesystem::is_directory (candidate, error))
            return std::filesystem::weakly_canonical (candidate, error);

    return {};
}

std::filesystem::path modulePath()
{
    Dl_info info {};
    if (dladdr (&kModuleAnchor, &info) == 0 || info.dli_fname == nullptr)
        return {};

    return info.dli_fname;
}
} // namespace presets
