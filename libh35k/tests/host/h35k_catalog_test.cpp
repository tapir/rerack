// The H3500 catalog keeps its pages on every knob, fits the editor, and plays every effect at its
// defaults with the device latency its D/As need: libh35k holds each algorithm's knobs to the
// firmware's tables, and the catalog takes every knob's window and default from the library's
// lists.
#include "EffectCatalog.h"
#include "EffectEngine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
constexpr int kEditorRows = 12;
constexpr int kFrames = 4096;

int failures = 0;

void check (bool condition, const char* effect, const char* label)
{
    std::printf ("  [%s] %s: %s\n", condition ? "PASS" : "FAIL", effect, label);
    if (! condition)
        ++failures;
}

bool isDaEffect (const char* key)
{
    static const char* const kNames[] = { "h35k_diatonicshift", "h35k_layeredshift",
                                          "h35k_dualshift",     "h35k_stereoshift",
                                          "h35k_reverseshift",  "h35k_stutter" };

    for (const char* name : kNames)
        if (std::strcmp (key, name) == 0)
            return true;

    return false;
}

bool trimsMatch (const EffectInfo& info, int first)
{
    static const char* const kTrimFields[] = { "left_in_level", "right_in_level",
                                              "left_out_level", "right_out_level" };
    for (int i = 0; i < 4; ++i)
    {
        const KnobDef& trim = info.knobs[first + i];
        if (std::strcmp (trim.field, kTrimFields[i]) != 0 || trim.rawOffset != kHostKnob
            || trim.min != -48 || trim.max != 48 || trim.def != 0 || ! trim.fixed)
            return false;
    }

    return true;
}

// The device's four level trims come after the algorithm's knobs, which are the library's.
bool trimsLast (const EffectInfo& info)
{
    return info.knobCount > 4 && trimsMatch (info, info.knobCount - 4);
}

bool labelsFit (const EffectInfo& info)
{
    std::vector<std::string> names;

    for (int i = 0; i < info.knobCount; ++i)
    {
        const KnobDef& def = info.knobs[i];
        if (std::strlen (def.name) > 16
            || std::find (names.begin(), names.end(), def.name) != names.end())
        {
            std::printf ("  %s: bad knob name \"%s\"\n", info.key, def.name);
            return false;
        }
        names.emplace_back (def.name);

        if (def.kind != RR_CHOICE || def.choices == nullptr)
            continue;

        for (int item = 0; item < def.choices->count; ++item)
            if (std::strlen (def.choices->items[item]) > 14)
            {
                std::printf ("  %s %s: long item \"%s\"\n", info.key, def.name,
                             def.choices->items[item]);
                return false;
            }
    }

    return true;
}

bool pagesCoverKnobs (const EffectInfo& info)
{
    if (info.knobCount <= kEditorRows)
        return info.pageCount == 0 && info.pages == nullptr;

    const int expected = (info.knobCount + kEditorRows - 1) / kEditorRows;
    if (info.pageCount != expected)
        return false;

    int next = 0;
    for (int page = 0; page < info.pageCount; ++page)
    {
        const PageInfo& infoPage = info.pages[page];
        if (infoPage.name != "Page " + std::to_string (page + 1)
            || infoPage.knobCount != std::min (kEditorRows, info.knobCount - page * kEditorRows))
            return false;

        for (int i = 0; i < infoPage.knobCount; ++i)
            if (infoPage.knobs[i] != next++)
                return false;
    }

    return next == info.knobCount;
}
} // namespace

int main()
{
    EngineContext context {};
    context.sample_rate = (unsigned) getDevice (kUnitH3500).deviceRate (0.0);

    check (getEffectCount (kUnitH3500) == 21, "catalog", "twenty-one effects");

    const auto* pins = getDevice (kUnitH3500).channels (findEffect (kUnitH3500, "h35k_vocoder"),
                                                       nullptr, context.sample_rate);
    check (pins && pins->layout == RR_INPUT_SPECIALIZED && pins->left == RR_CH_CARRIER
               && pins->right == RR_CH_MODULATOR, "h35k_vocoder", "carrier on L and modulator on R");

    for (int index = 0; index < getEffectCount (kUnitH3500); ++index)
    {
        const auto& info = getEffectInfo (kUnitH3500, index);

        check (std::strncmp (info.key, "h35k_", 5) == 0, info.key, "key is h35k_<module>");
        check (trimsLast (info), info.key,
               "the four trims come last, after the library's knobs");
        check (pagesCoverKnobs (info), info.key, "pages are chunks of twelve covering every knob");
        check (labelsFit (info), info.key, "knob names and choice items fit the editor");

        std::vector<uint32_t> offsets;
        int hostKnobs = 0;
        bool distinctOffsets = true;
        bool choicesCover = true;

        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const KnobDef& def = info.knobs[knob];
            if (def.rawOffset == kHostKnob)
            {
                ++hostKnobs;
                continue;
            }

            if (std::find (offsets.begin(), offsets.end(), def.rawOffset) != offsets.end())
                distinctOffsets = false;
            offsets.push_back (def.rawOffset);

            if (def.kind == RR_CHOICE
                && (def.choices == nullptr || def.choices->count != def.max - def.min + 1))
                choicesCover = false;
        }

        for (int knob = 0; knob < info.knobCount; ++knob)
            if (std::strcmp (info.knobs[knob].field, "low_note") == 0)
                check (info.knobs[knob].link >= 0
                           && std::strcmp (info.knobs[info.knobs[knob].link].field, "high_note") == 0,
                       info.key, "Low Note takes its octave from High Note");

        check (distinctOffsets, info.key, "library knobs have distinct raw offsets");
        check (hostKnobs == 4, info.key, "exactly the four trims are host knobs");
        check (choicesCover, info.key, "every choice list covers min..max");
        const int converter = isDaEffect (info.key) ? 16 : 0;
        check (info.nativeDryDelay[0] == converter && info.nativeDryDelay[1] == converter
                   && info.deviceLatency[0] >= converter && info.deviceLatency[1] >= converter,
               info.key, "both paths include the synthesizer-D/A delay");

        std::array<int, kMaxKnobs> values {};
        for (int knob = 0; knob < info.knobCount; ++knob)
            values[(size_t) knob] = info.knobs[knob].def;

        const int bpm = info.bpmKnob >= 0 && info.bpmKnob < info.knobCount ? info.bpmKnob : -1;
        check (bpm == info.bpmKnob
                   && (bpm >= 0) == (std::strcmp (info.key, "h35k_modfactory1") == 0
                                     || std::strcmp (info.key, "h35k_modfactory2") == 0)
                   && (bpm < 0 || std::strcmp (info.knobs[bpm].field, "bpm") == 0),
               info.key, "only the mod factories have a hardware BPM knob");

        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const KnobDef& def = info.knobs[knob];
            const std::string field = def.field;
            if (field.size () < 4 || field.compare (field.size () - 4, 4, "_bpm") != 0)
                continue;

            check (formatKnobValue (def, 0) == "Ignore" && parseKnobValue (def, "Ignore") == 0
                       && formatKnobValue (def, 24) == "24 /24",
                   info.key, "a zero BPM division reads Ignore, a nonzero one its n/24");
        }

        auto engine = createEffectEngine (kUnitH3500, index);
        check (engine != nullptr, info.key, "has an engine");
        if (engine == nullptr)
            continue;

        engine->prepare (context, values.data(), 500.0);
        check (engine->isValid(), info.key, "sets up at the defaults");

        std::vector<float> inL ((size_t) kFrames), inR ((size_t) kFrames);
        std::vector<float> outL ((size_t) kFrames), outR ((size_t) kFrames);
        unsigned seed = 0x12345678u;

        for (int i = 0; i < kFrames; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            inL[(size_t) i] = (float) ((double) (seed >> 8) / 8388608.0 - 1.0);
            seed = seed * 1664525u + 1013904223u;
            inR[(size_t) i] = (float) ((double) (seed >> 8) / 8388608.0 - 1.0);
        }

        engine->process (inL.data(), inR.data(), outL.data(), outR.data(), kFrames);

        bool finite = true;
        for (int i = 0; i < kFrames; ++i)
            finite = finite && std::isfinite (outL[(size_t) i]) && std::isfinite (outR[(size_t) i]);

        check (finite, info.key, "plays noise at its defaults with finite output");
    }

    std::printf ("%s\n", failures == 0 ? "h35k_catalog_test: PASS" : "h35k_catalog_test: FAIL");
    return failures == 0 ? 0 : 1;
}
