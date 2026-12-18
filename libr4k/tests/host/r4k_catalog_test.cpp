// The Reverb 4000 catalog takes every knob's offset, window and default from libr4k's knob lists,
// pages every effect the editor's window cannot hold, replays the firmware's recorded impulse
// responses at all four rates sample for sample, and plays every knob at both ends of its window.
#include "EffectCatalog.h"
#include "EffectEngine.h"

#include <r4k.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace
{
// The editor's window holds twelve knob rows, the most a page may ask for.
constexpr int kEditorRows = 12;
constexpr int kToneFrames = 2048;
constexpr double kPi = 3.14159265358979323846;

int failures = 0;

void check (bool condition, const char* effect, const std::string& label)
{
    std::printf ("  [%s] %s: %s\n", condition ? "PASS" : "FAIL", effect, label.c_str());
    if (! condition)
        ++failures;
}

// The library's own fixture of one effect: a factory preset recorded at one rate.
struct Fixture
{
    const char* stem;
    int blocks;
    int streams;
};

struct DeviceRateCase
{
    double host;
    unsigned device;
};

constexpr Fixture kFixtures[] = {
    { "ambiator-box", 2048, 2 },     { "dvr2-preset", 4096, 4 },  { "nonlin2-tight", 4096, 2 },
    { "reverb4-soft-hall", 4096, 2 }, { "vss3-preset", 4096, 4 }, { "vss4-preset", 4096, 4 },
    { "vss4ts-dual-plate", 4096, 2 },
};

constexpr struct
{
    unsigned hz;
    const char* name;
} kRates[] { { 44100, "44.1" }, { 48000, "48" }, { 88200, "88.2" }, { 96000, "96" } };

// DVR-2 Mode and VSS-4 Dry Pan use int slots after their library structs.
constexpr size_t kRawSizes[] = {
    sizeof (r4k_ambiator_setup_raw), sizeof (r4k_dvr2_setup_raw) + sizeof (int),
    sizeof (r4k_nonlin2_setup_raw), sizeof (r4k_reverb4_setup_raw), sizeof (r4k_vss3_setup_raw),
    sizeof (r4k_vss4_setup_raw) + sizeof (int), sizeof (r4k_vss4ts_setup_raw),
};

constexpr const char* kKeys[] = { "r4k_ambiator", "r4k_dvr2", "r4k_nonlin2", "r4k_reverb4",
                                  "r4k_vss3",     "r4k_vss4", "r4k_vss4ts" };

constexpr DeviceRateCase kDeviceRates[] {
    { 44100.0, 44100 },  { 48000.0, 48000 }, { 88200.0, 88200 },  { 96000.0, 96000 },
    { 176400.0, 88200 }, { 192000.0, 96000 }, { 384000.0, 96000 }, { 16000.0, 48000 },
    { 32000.0, 48000 },  { 22050.0, 44100 }, { 64000.0, 48000 },
};

std::array<int, kMaxKnobs> defaultsOf (const EffectInfo& info)
{
    std::array<int, kMaxKnobs> values {};
    for (int i = 0; i < info.knobCount; ++i)
        values[(size_t) i] = info.knobs[i].def;

    return values;
}

int32_t signedWord (const uint8_t* bytes)
{
    const uint32_t word = (uint32_t) bytes[0] << 16 | (uint32_t) bytes[1] << 8 | (uint32_t) bytes[2];
    return (int32_t) (word & 0x7fffffu) - (int32_t) (word & 0x800000u);
}

bool readFile (const std::string& path, std::vector<uint8_t>& bytes)
{
    std::FILE* file = std::fopen (path.c_str(), "rb");
    if (file == nullptr)
    {
        std::printf ("  cannot open %s\n", path.c_str());
        return false;
    }

    std::fseek (file, 0, SEEK_END);
    const long size = std::ftell (file);
    std::fseek (file, 0, SEEK_SET);
    if (size <= 0)
    {
        std::fclose (file);
        return false;
    }

    bytes.resize ((size_t) size);
    const bool read = std::fread (bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fclose (file);
    return read;
}

// The 16-bit preset words a fixture's header holds, after the magic, the rate and the stress flag.
bool fixturePreset (const std::vector<uint8_t>& file, int words, std::vector<int16_t>& preset)
{
    const size_t header = 8 + 3 + 3;
    if (file.size() < header + (size_t) words * 2)
        return false;

    preset.resize ((size_t) words);
    for (int i = 0; i < words; ++i)
    {
        const size_t at = header + (size_t) i * 2;
        const uint32_t word = (uint32_t) file[at] << 8 | (uint32_t) file[at + 1];
        preset[(size_t) i] = (int16_t) ((int32_t) word - (int32_t) (word >= 0x8000u ? 0x10000u : 0u));
    }

    return true;
}

// DVR-2's 88.2 and 96 kHz fixtures use a different factory preset from the catalog defaults.
bool dvr2Values (const std::vector<uint8_t>& file, std::array<int, kMaxKnobs>& values)
{
    constexpr int kDvr2Words = 35;
    constexpr int kDvr2FieldWords[] = { 14, 11, 12, 13, 32, 31, 33, 34, 15, 16, 0, 5 };

    std::vector<int16_t> preset;
    if (! fixturePreset (file, kDvr2Words, preset))
        return false;

    constexpr int kDvr2Index = 1;
    const EffectInfo& info = getEffectInfo (kUnitR4000, kDvr2Index);
    if (info.knobCount != static_cast<int> (std::size (kDvr2FieldWords)) + 1
        || std::strcmp (info.knobs[info.knobCount - 1].field, "dry_level") != 0)
        return false;

    // These captures mute the dry path regardless of the raw preset word.
    for (size_t field = 0; field < std::size (kDvr2FieldWords); ++field)
        values[field] = preset[static_cast<size_t> (kDvr2FieldWords[field])];

    return true;
}

bool knobWindowsHold (const EffectInfo& info)
{
    for (int i = 0; i < info.knobCount; ++i)
    {
        const KnobDef& knob = info.knobs[i];
        const bool choice = knob.kind == RR_CHOICE;

        if (knob.def < knob.min || knob.def > knob.max || std::strlen (knob.name) == 0)
            return false;

        if (choice != (knob.choices != nullptr)
            || (choice && knob.choices->count != knob.max - knob.min + 1))
            return false;

        if (knob.rawOffset == kHostKnob || knob.rawOffset % sizeof (int) != 0)
            return false;
    }

    return true;
}

bool offsetsInsideStruct (const EffectInfo& info, size_t rawSize)
{
    for (int i = 0; i < info.knobCount; ++i)
        if (info.knobs[i].rawOffset + sizeof (int) > rawSize)
            return false;

    return true;
}

bool offsetsDistinct (const EffectInfo& info)
{
    for (int i = 0; i < info.knobCount; ++i)
        for (int j = i + 1; j < info.knobCount; ++j)
            if (info.knobs[i].rawOffset == info.knobs[j].rawOffset)
            {
                std::printf ("  %s: %s and %s share a raw offset\n", info.key, info.knobs[i].field,
                             info.knobs[j].field);
                return false;
            }

    return true;
}

bool pagesCoverKnobs (const EffectInfo& info)
{
    if (info.knobCount <= kEditorRows)
        return info.pageCount == 0 && info.pages == nullptr;

    if (info.pages == nullptr || info.pageCount <= 0)
        return false;

    std::vector<int> seen ((size_t) info.knobCount, 0);
    for (int page = 0; page < info.pageCount; ++page)
    {
        const PageInfo& pageInfo = info.pages[page];
        if (pageInfo.name == nullptr || pageInfo.name[0] == '\0' || pageInfo.knobs == nullptr
            || pageInfo.knobCount <= 0 || pageInfo.knobCount > kEditorRows)
            return false;

        for (int i = 0; i < pageInfo.knobCount; ++i)
        {
            const int knob = pageInfo.knobs[i];
            if (knob < 0 || knob >= info.knobCount || ++seen[(size_t) knob] != 1)
                return false;
        }
    }

    return std::all_of (seen.begin(), seen.end(), [] (int shown) { return shown == 1; });
}

// The fixture's audio is its last `blocks * 8 * streams * 3` bytes; streams 0 and 1 are the left
// and right output of each frame and the rest are status words. The input that produced it is an
// impulse of 0.125 at the left channel's first frame and the right channel's second.
bool replaysFixture (int effectIndex, const Fixture& fixture, unsigned rate, const char* rateName)
{
    const EffectInfo& info = getEffectInfo (kUnitR4000, effectIndex);
    const int frames = fixture.blocks * (int) R4K_CHUNK_FRAMES;
    const size_t audioBytes = (size_t) frames * (size_t) fixture.streams * 3u;

    const std::string path =
        std::string (HOST_FIXTURES) + "/" + fixture.stem + "-" + rateName + ".u24be";
    std::vector<uint8_t> file;
    if (! readFile (path, file) || file.size() < audioBytes)
        return false;

    const uint8_t* audio = file.data() + file.size() - audioBytes;

    auto engine = createEffectEngine (kUnitR4000, effectIndex);
    if (engine == nullptr)
        return false;

    EngineContext context {};
    context.sample_rate = rate;
    auto values = defaultsOf (info);
    if (rate > 48000 && std::strcmp (info.key, "r4k_dvr2") == 0 && ! dvr2Values (file, values))
        return false;

    engine->prepare (context, values.data(), 0.0);
    if (! engine->isValid())
        return false;

    constexpr int kBuffer = 500;
    constexpr int kSizes[] = { 1, 64, 257, kBuffer };
    std::array<float, kBuffer> inL {}, inR {}, outL {}, outR {};

    for (int start = 0, step = 0; start < frames; start += kSizes[step % 4], ++step)
    {
        const int count = std::min (kSizes[step % 4], frames - start);
        for (int i = 0; i < count; ++i)
        {
            inL[(size_t) i] = start + i == 0 ? 0x1p-3f : 0.0f;
            inR[(size_t) i] = start + i == 1 ? 0x1p-3f : 0.0f;
        }

        engine->process (inL.data(), inR.data(), outL.data(), outR.data(), count);

        for (int i = 0; i < count; ++i)
        {
            const uint8_t* frame = audio + ((size_t) (start + i) * (size_t) fixture.streams) * 3u;
            const float wantL = (float) signedWord (frame) * 0x1p-23f;
            const float wantR = (float) signedWord (frame + 3) * 0x1p-23f;

            if (outL[(size_t) i] != wantL || outR[(size_t) i] != wantR)
            {
                std::printf ("  %s at %u Hz frame %d: %a/%a, the firmware has %a/%a\n", info.key,
                             rate, start + i, (double) outL[(size_t) i], (double) outR[(size_t) i],
                             (double) wantL, (double) wantR);
                return false;
            }
        }
    }

    return true;
}

bool dryEditChangesOutput (int index, const EngineContext& context)
{
    const auto& info = getEffectInfo (kUnitR4000, index);
    const auto* dry = std::find_if (info.knobs, info.knobs + info.knobCount,
                                  [] (const KnobDef& knob) { return std::strcmp (knob.field, "dry_level") == 0; });
    if (dry == info.knobs + info.knobCount || dry->def != -100)
        return false;

    auto wetOnly = createEffectEngine (kUnitR4000, index);
    auto withDry = createEffectEngine (kUnitR4000, index);
    if (wetOnly == nullptr || withDry == nullptr)
        return false;

    auto values = defaultsOf (info);
    wetOnly->prepare (context, values.data(), 0.0);
    withDry->prepare (context, values.data(), 0.0);

    std::array<float, kToneFrames> input {}, left {}, right {}, dryLeft {}, dryRight {};
    wetOnly->process (input.data(), input.data(), left.data(), right.data(), kToneFrames);
    withDry->process (input.data(), input.data(), dryLeft.data(), dryRight.data(), kToneFrames);
    values[static_cast<size_t> (dry - info.knobs)] = dry->max;
    withDry->update (values.data(), 0.0);

    input.fill (0.125f);
    wetOnly->process (input.data(), input.data(), left.data(), right.data(), kToneFrames);
    withDry->process (input.data(), input.data(), dryLeft.data(), dryRight.data(), kToneFrames);
    return wetOnly->isValid() && withDry->isValid() && (left != dryLeft || right != dryRight);
}

// One knob at a time leaves its default for an end of its window while a tone runs.
bool knobEndsHold (int effectIndex, const EngineContext& context)
{
    const EffectInfo& info = getEffectInfo (kUnitR4000, effectIndex);
    auto engine = createEffectEngine (kUnitR4000, effectIndex);
    if (engine == nullptr)
        return false;

    const auto defaults = defaultsOf (info);
    std::vector<float> inL ((size_t) kToneFrames), inR ((size_t) kToneFrames);
    std::vector<float> outL ((size_t) kToneFrames), outR ((size_t) kToneFrames);
    for (int i = 0; i < kToneFrames; ++i)
    {
        const double t = (double) i / (double) context.sample_rate;
        inL[(size_t) i] = (float) (0.2 * std::sin (2.0 * kPi * 220.0 * t));
        inR[(size_t) i] = (float) (0.2 * std::sin (2.0 * kPi * 330.0 * t));
    }

    const auto finite = [&] {
        for (int i = 0; i < kToneFrames; ++i)
            if (! std::isfinite (outL[(size_t) i]) || ! std::isfinite (outR[(size_t) i]))
                return false;

        return true;
    };

    auto values = defaults;
    engine->prepare (context, values.data(), 0.0);
    engine->process (inL.data(), inR.data(), outL.data(), outR.data(), kToneFrames);
    bool holds = engine->isValid() && finite();

    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        for (const int end : { info.knobs[knob].min, info.knobs[knob].max })
        {
            values[(size_t) knob] = end;
            engine->update (values.data(), 0.0);
            engine->process (inL.data(), inR.data(), outL.data(), outR.data(), kToneFrames);

            if (! finite())
            {
                std::printf ("  %s %s at %d: no finite output\n", info.key, info.knobs[knob].name,
                             end);
                holds = false;
            }
        }

        values[(size_t) knob] = defaults[(size_t) knob];
        engine->update (values.data(), 0.0);
    }

    return holds;
}
} // namespace

int main()
{
    check (getEffectCount (kUnitR4000) == 7, "catalog", "seven effects");
    check (getEffectCount (kUnitR4000) == (int) (sizeof (kFixtures) / sizeof (kFixtures[0]))
               && getEffectCount (kUnitR4000) == (int) (sizeof (kRawSizes) / sizeof (kRawSizes[0]))
               && getEffectCount (kUnitR4000) == (int) (sizeof (kKeys) / sizeof (kKeys[0])),
           "catalog", "every fixture, raw struct and key has an effect");
    check (createEffectEngine (kUnitR4000, -1) == nullptr
               && createEffectEngine (kUnitR4000, getEffectCount (kUnitR4000)) == nullptr,
           "catalog", "no engine outside the catalog");
    check (&getEffectInfo (kUnitR4000, -1) == &getEffectInfo (kUnitR4000, 0)
               && &getEffectInfo (kUnitR4000, getEffectCount (kUnitR4000))
                      == &getEffectInfo (kUnitR4000, getEffectCount (kUnitR4000) - 1),
           "catalog", "an index outside the catalog clamps to its ends");

    for (int index = 0; index < getEffectCount (kUnitR4000); ++index)
    {
        const EffectInfo& info = getEffectInfo (kUnitR4000, index);

        check (std::strcmp (info.key, kKeys[index]) == 0, info.key, "sits at its key");
        check (info.name != nullptr && info.name[0] != '\0' && info.family != nullptr
                   && std::strcmp (info.family, RR_FAMILY_REVERB) == 0,
               info.key, "has a name and belongs to Reverb");
        check (info.deviceLatency[0] == (int) R4K_LATENCY_FRAMES
                   && info.deviceLatency[1] == (int) R4K_LATENCY_FRAMES, info.key,
               "claims the device's eight frames of latency");
        const auto delay = getDevice (kUnitR4000).conversionDelay;
        const bool symmetric = std::strcmp (info.key, "r4k_vss4") == 0;
        const bool ts = std::strcmp (info.key, "r4k_vss4ts") == 0;
        const double at96 = symmetric ? 48.0 : 7.31026128;
        const double at88 = symmetric || ts ? at96 : 5.35284161;
        check (delay && delay (index, 44100) == 0 && delay (index, 48000) == 0
                   && std::abs (delay (index, 88200) - at88) < 1e-6
                   && std::abs (delay (index, 96000) - at96) < 1e-6,
               info.key, "only double rates include the half-rate filter pair");
        check (info.bpmKnob == -1, info.key, "exposes no BPM knob");
        check (knobWindowsHold (info), info.key,
               "every knob has a name, a window around its default and a raw offset");
        check (offsetsDistinct (info), info.key, "no two knobs share a raw offset");
        check (offsetsInsideStruct (info, kRawSizes[index]), info.key,
               "every raw offset lies inside the library's setup struct");
        check (pagesCoverKnobs (info), info.key,
               "pages fit the editor and cover every knob of an effect it cannot hold");
    }

    for (int index = 0; index < getEffectCount (kUnitR4000); ++index)
    {
        const EffectInfo& info = getEffectInfo (kUnitR4000, index);

        for (const auto& rate : kRates)
            check (replaysFixture (index, kFixtures[index], rate.hz, rate.name), info.key,
                   std::string ("replays the firmware's ") + kFixtures[index].stem + "-" + rate.name
                       + ".u24be");
    }

    EngineContext context {};
    context.sample_rate = 48000;

    for (int index = 0; index < getEffectCount (kUnitR4000); ++index)
        check (knobEndsHold (index, context), getEffectInfo (kUnitR4000, index).key,
               "every knob plays at both ends of its window");

    for (const int index : { 0, 1, 2, 4, 5 })
        check (dryEditChangesOutput (index, context), getEffectInfo (kUnitR4000, index).key,
               "enabling Dry Level during playback changes the audio");

    for (const auto& rate : kDeviceRates)
    {
        const unsigned device = (unsigned) getDevice (kUnitR4000).deviceRate (rate.host);
        std::printf ("  [%s] device rate: host %.0f Hz runs the effects at %u Hz\n",
                     device == rate.device ? "PASS" : "FAIL", rate.host, device);
        if (device != rate.device)
            ++failures;
    }

    std::printf ("%s\n", failures == 0 ? "r4k_catalog_test: PASS" : "r4k_catalog_test: FAIL");
    return failures == 0 ? 0 : 1;
}
