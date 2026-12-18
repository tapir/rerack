// The DP/4 catalog keeps its pages on every knob, fits the editor, and plays every effect at its
// defaults and at both ends of every knob, clamping what lies outside; libdp4 holds each effect's
// knobs to the firmware's tables, and the catalog takes every knob's offset, window and default
// from the library's lists. Tempo Delay follows the host's beat, keeps its state across a beat
// change, and falls back on its Internal Clock knob when the host has none.
#include "EffectCatalog.h"
#include "EffectEngine.h"

#include <dp4.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace
{
constexpr int kEditorRows = 12;
constexpr int kFrames = 4096;
constexpr int kShortFrames = 256;
constexpr int kTempoFrames = 20000; // past a Tempo Delay echo at 120 BPM (375 ms)
constexpr double kNone = std::numeric_limits<double>::quiet_NaN();

int failures = 0;

void check (bool condition, const char* effect, const char* label)
{
    std::printf ("  [%s] %s: %s\n", condition ? "PASS" : "FAIL", effect, label);
    if (! condition)
        ++failures;
}

// The catalog key is "dp4_<module>", which is the library's fixture stem.
const char* moduleOf (const EffectInfo& info)
{
    return info.key + 4;
}

std::array<int, kMaxKnobs> defaultsOf (const EffectInfo& info)
{
    std::array<int, kMaxKnobs> values {};
    for (int i = 0; i < info.knobCount; ++i)
        values[(size_t) i] = info.knobs[i].def;

    return values;
}

// The stereo pattern every range walk runs over, so two setups of one effect see one input.
struct Rig
{
    explicit Rig (int frames = kFrames)
        : inL ((size_t) frames), inR ((size_t) frames), outL ((size_t) frames),
          outR ((size_t) frames)
    {
        uint32_t seed = 0x12345678u;
        for (int i = 0; i < frames; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            inL[(size_t) i] = (float) ((double) (seed >> 8) / 8388608.0 - 1.0);
            seed = seed * 1664525u + 1013904223u;
            inR[(size_t) i] = (float) ((double) (seed >> 8) / 8388608.0 - 1.0);
        }
    }

    std::vector<float> inL;
    std::vector<float> inR;
    std::vector<float> outL;
    std::vector<float> outR;

    void run (IEngine& engine, int frames = kFrames)
    {
        std::fill (outL.begin(), outL.end(), 0.0f);
        std::fill (outR.begin(), outR.end(), 0.0f);
        engine.process (inL.data(), inR.data(), outL.data(), outR.data(), frames);
    }

    bool finite (int frames = kFrames) const
    {
        for (int i = 0; i < frames; ++i)
            if (! std::isfinite (outL[(size_t) i]) || ! std::isfinite (outR[(size_t) i]))
                return false;

        return true;
    }

    bool silent (int frames = kFrames) const
    {
        for (int i = 0; i < frames; ++i)
            if (outL[(size_t) i] != 0.0f || outR[(size_t) i] != 0.0f)
                return false;

        return true;
    }

    bool sameAs (const Rig& other, int frames) const
    {
        return std::equal (outL.begin(), outL.begin() + frames, other.outL.begin())
            && std::equal (outR.begin(), outR.begin() + frames, other.outR.begin());
    }
};

bool kindsHold (const EffectInfo& info)
{
    for (int i = 0; i < info.knobCount; ++i)
    {
        const KnobDef& knob = info.knobs[i];
        const bool choice = knob.kind == RR_CHOICE;

        if (knob.def < knob.min || knob.def > knob.max)
            return false;

        if (choice != (knob.choices != nullptr)
            || (choice && knob.choices->count != knob.max - knob.min + 1))
        {
            std::printf ("  %s %s: a choice list must cover min..max and only they\n", info.key,
                         knob.name);
            return false;
        }
    }

    return true;
}

bool labelsFit (const EffectInfo& info)
{
    std::vector<std::string> names;

    for (int i = 0; i < info.knobCount; ++i)
    {
        const KnobDef& knob = info.knobs[i];
        if (std::strlen (knob.name) > 16
            || std::find (names.begin(), names.end(), knob.name) != names.end())
        {
            std::printf ("  %s: bad knob name \"%s\"\n", info.key, knob.name);
            return false;
        }
        names.emplace_back (knob.name);

        if (knob.kind != RR_CHOICE)
            continue;

        for (int item = 0; item < knob.choices->count; ++item)
            if (std::strlen (knob.choices->items[item]) > 14)
            {
                std::printf ("  %s %s: long item \"%s\"\n", info.key, knob.name,
                             knob.choices->items[item]);
                return false;
            }
    }

    return true;
}

bool textRoundTrips (const EffectInfo& info)
{
    for (int i = 0; i < info.knobCount; ++i)
    {
        const KnobDef& knob = info.knobs[i];
        const int raws[] = { knob.min, knob.def, knob.max };

        for (const int raw : raws)
        {
            const std::string text = formatKnobValue (knob, raw);
            const int parsed = parseKnobValue (knob, text.c_str());
            if (parsed != raw)
            {
                std::printf ("  %s %s: \"%s\" reads back as %d, not %d\n", info.key, knob.name,
                             text.c_str(), parsed, raw);
                return false;
            }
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

// A beat change must reach the library and must not restart it: a reference that keeps its state
// across the same change has to match sample for sample, a re-initialised one must not.
struct TempoReference
{
    dp4_context context {};
    dp4_tempo_delay_config config {};
    std::unique_ptr<dp4_tempo_delay_state> state = std::make_unique<dp4_tempo_delay_state> ();
    std::array<int, 8> values {};

    explicit TempoReference (const std::array<int, kMaxKnobs>& knobs)
    {
        dp4_context_init (&context);
        for (size_t i = 0; i < values.size (); ++i)
            values[i] = knobs[i];
    }

    void configure (double beatMs)
    {
        dp4_tempo_delay_setup_raw raw {};
        raw.tempo_delay_time = values[0];
        raw.internal_clock_tempo_120_bpm = values[1];
        raw.tempo_delay_fine_tune = values[2];
        raw.tempo_delay_regen = values[3];
        raw.pan = values[4];
        raw.tempo_delay_regen_damping = values[5];
        raw.volume = values[6];
        raw.mix = values[7];
        raw.beat_ms = beatMs;
        dp4_tempo_delay_setup_config (&context, &raw, &config);
    }

    void init ()
    {
        dp4_tempo_delay_state_init (state.get (), &config);
    }

    void process (Rig& rig, int offset, int frames)
    {
        dp4_tempo_delay_process_f32 (state.get (), &config, rig.inL.data () + offset,
                                     rig.inR.data () + offset, rig.outL.data () + offset,
                                     rig.outR.data () + offset, (size_t) frames);
    }
};

// Only effects with a direct wet path: an echo's first tap is not processing latency.
void checkWetTiming (const EngineContext& context, int index, IEngine& engine)
{
    const EffectInfo& info = getEffectInfo (kUnitDP4, index);
    const std::string name = moduleOf (info);
    if (name != "parametric_eq" && name != "vocoder" && name != "deesser"
        && name != "ducker_gate" && name != "keyed_expander" && name != "expander"
        && name != "inverse_expander")
        return;

    auto values = defaultsOf (info);
    for (int i = 0; i < info.knobCount; ++i)
        values[(size_t) i] = engineRaw (info.knobs[i], values[(size_t) i]);

    Rig pulse, silence;
    for (Rig* rig : { &pulse, &silence })
    {
        std::fill (rig->inL.begin(), rig->inL.end(), 0.0f);
        std::fill (rig->inR.begin(), rig->inR.end(), 0.0f);
    }
    constexpr int at = 512;
    pulse.inL[at] = 0.375f;
    pulse.inR[at] = 0.125f;
    engine.prepare (context, values.data(), kNone);
    silence.run (engine);
    engine.prepare (context, values.data(), kNone);
    pulse.run (engine);
    const auto onset = [] (const auto& a, const auto& b) {
        return std::mismatch (a.begin(), a.end(), b.begin()).first - a.begin() - at;
    };
    check (onset (pulse.outL, silence.outL) == info.deviceLatency[0]
               && onset (pulse.outR, silence.outR) == info.deviceLatency[1],
           info.key, "wet impulse reaches each channel at its advertised processing delay");
}

void tempoTests (const EngineContext& context)
{
    int index = -1;
    for (int i = 0; i < getEffectCount (kUnitDP4); ++i)
        if (std::strcmp (moduleOf (getEffectInfo (kUnitDP4, i)), "tempo_delay") == 0)
            index = i;

    check (index >= 0, "tempo_delay", "is in the catalog");
    if (index < 0)
        return;

    const EffectInfo& info = getEffectInfo (kUnitDP4, index);
    const int bpm = info.bpmKnob;
    const bool hasClock = bpm >= 0 && bpm < info.knobCount
        && std::strcmp (info.knobs[(size_t) bpm].field, "internal_clock_tempo_120_bpm") == 0
        && info.knobs[(size_t) bpm].min == 50 && info.knobs[(size_t) bpm].max == 250;
    check (hasClock, "tempo_delay", "the BPM knob is the Internal Clock tempo, 50..250");
    if (! hasClock)
        return;

    const auto values = defaultsOf (info);
    Rig rig (kTempoFrames);

    // A NaN beat leaves the Internal Clock knob in charge: at 250 BPM its echo is 180 ms out, at
    // 120 BPM 375 ms, so the two runs cannot agree over a length that reaches the later echo.
    TempoReference clock120 (values);
    TempoReference clock250 (values);
    clock250.values[1] = info.knobs[(size_t) bpm].max;
    clock120.configure (kNone);
    clock120.init ();
    clock120.process (rig, 0, kTempoFrames);
    const Rig clock120Out = rig;
    clock250.configure (kNone);
    clock250.init ();
    clock250.process (rig, 0, kTempoFrames);
    check (! clock120Out.sameAs (rig, kTempoFrames), "tempo_delay",
           "with no host tempo the Internal Clock knob sets the delay");

    auto engine = createEffectEngine (kUnitDP4, index);
    check (engine != nullptr, "tempo_delay", "has an engine");
    if (engine == nullptr)
        return;

    auto settings = values;
    engine->prepare (context, settings.data (), kNone);
    check (engine->isValid (), "tempo_delay", "sets up with a NaN beat");
    engine->process (rig.inL.data (), rig.inR.data (), rig.outL.data (), rig.outR.data (),
                     kTempoFrames);
    const Rig nanOut = rig;

    TempoReference fallback (values);
    fallback.configure (kNone);
    fallback.init ();
    fallback.process (rig, 0, kTempoFrames);
    check (nanOut.sameAs (rig, kTempoFrames), "tempo_delay",
           "a NaN beat plays what the library plays");

    // A host beat applies mid-stream without a restart. The first block fills the delay line; the
    // second runs after the change. The library keeps the fraction, so 483.87 ms is no whole one.
    constexpr double kBeatMs = 483.87;
    const int first = 1024;
    const int second = kTempoFrames - first;

    engine->prepare (context, settings.data (), kNone);
    engine->process (rig.inL.data (), rig.inR.data (), rig.outL.data (), rig.outR.data (), first);
    engine->update (settings.data (), kBeatMs);
    engine->process (rig.inL.data () + first, rig.inR.data () + first, rig.outL.data () + first,
                     rig.outR.data () + first, second);
    const Rig live = rig;

    TempoReference kept (values);
    kept.configure (kNone);
    kept.init ();
    kept.process (rig, 0, first);
    kept.configure (kBeatMs);
    kept.process (rig, first, second);
    check (live.sameAs (rig, kTempoFrames), "tempo_delay",
           "a live beat change keeps the state the library kept");

    TempoReference restarted (values);
    restarted.configure (kNone);
    restarted.init ();
    restarted.process (rig, 0, first);
    restarted.configure (kBeatMs);
    restarted.init ();
    restarted.process (rig, first, second);
    check (! live.sameAs (rig, kTempoFrames), "tempo_delay", "the beat change is not a restart");

    TempoReference whole (values);
    whole.configure (kNone);
    whole.init ();
    whole.process (rig, 0, first);
    whole.configure (483.0);
    whole.process (rig, first, second);
    check (! live.sameAs (rig, kTempoFrames), "tempo_delay",
           "483.87 ms is not the library's whole 483: the exact path keeps the fraction");
}

} // namespace

int main()
{
    dp4_context dp4 {};
    check (dp4_context_init (&dp4) == 0 && dp4_context_rate (&dp4) == DP4_DEVICE_RATE_MHZ
               && std::lround (getDevice (kUnitDP4).deviceRate (48000.0) * 1000.0)
                      == (long) DP4_DEVICE_RATE_MHZ,
           "catalog", "the device rate is the library's own 35,720.96 Hz");

    // The DP/4 engines run at the device rate and read nothing from the shared context.
    EngineContext context {};

    check (getEffectCount (kUnitDP4) == 49, "catalog", "forty-nine effects");

    // A block's effect is its catalog index in the graph blob and in a released build's selector
    // parameter, so an effect is only ever appended. These indexes pin that.
    check (std::strcmp (getEffectInfo (kUnitDP4, 0).key, "dp4_hall_reverb") == 0
               && std::strcmp (getEffectInfo (kUnitDP4, 12).key, "dp4_ddl_2u") == 0
               && std::strcmp (getEffectInfo (kUnitDP4, 47).key, "dp4_octave_divider") == 0
               && std::strcmp (getEffectInfo (kUnitDP4, 48).key, "dp4_no_effect") == 0,
           "catalog", "No Effect is appended after every released effect");
    check (createEffectEngine (kUnitDP4, -1) == nullptr
               && createEffectEngine (kUnitDP4, getEffectCount (kUnitDP4)) == nullptr,
           "catalog", "no engine outside the catalog");
    check (&getEffectInfo (kUnitDP4, -1) == &getEffectInfo (kUnitDP4, 0)
               && &getEffectInfo (kUnitDP4, getEffectCount (kUnitDP4))
                      == &getEffectInfo (kUnitDP4, getEffectCount (kUnitDP4) - 1),
           "catalog", "an index outside the catalog clamps to its ends");

    const auto inputs = [&] (const char* key) {
        return getDevice (kUnitDP4).channels (findEffect (kUnitDP4, key), nullptr, context.sample_rate);
    };
    const auto roles = [&] (const char* key, rr_channel_role left, rr_channel_role right) {
        const auto* pins = inputs (key);
        check (pins && pins->layout == RR_INPUT_SPECIALIZED && pins->left == left && pins->right == right,
               key, "specialized inputs in hardware order");
    };
    roles ("dp4_vocoder", RR_CH_MODULATOR, RR_CH_CARRIER);
    roles ("dp4_ring_modulator", RR_CH_CARRIER, RR_CH_MODULATOR);
    roles ("dp4_keyed_expander", RR_CH_AUDIO, RR_CH_KEY);
    roles ("dp4_ducker_gate", RR_CH_AUDIO, RR_CH_KEY);
    const auto* panner = inputs ("dp4_eq_panner_ddl");
    check (panner && panner->input == RR_IN_STEREO, "dp4_eq_panner_ddl", "separate EQ paths before panning");

    std::vector<std::string> keys;
    std::vector<std::string> names;
    std::set<std::string> families;

    for (int index = 0; index < getEffectCount (kUnitDP4); ++index)
    {
        const EffectInfo& info = getEffectInfo (kUnitDP4, index);

        check (std::strncmp (info.key, "dp4_", 4) == 0, info.key, "key is dp4_<module>");
        check (std::find (keys.begin(), keys.end(), info.key) == keys.end()
                   && std::find (names.begin(), names.end(), info.name) == names.end(),
               info.key, "key and name are unique");
        keys.emplace_back (info.key);
        names.emplace_back (info.name);

        check (rr_family_index (info.family) >= 0, info.key, "has a catalog family");
        if (info.family)
            families.insert (info.family);

        const bool silent = std::strcmp (moduleOf (info), "no_effect") == 0
                            || std::strcmp (moduleOf (info), "sine_noise_gen") == 0;
        const bool skew = std::strcmp (moduleOf (info), "pitch_shift_2u") == 0
                          || std::strcmp (moduleOf (info), "vocoder") == 0;
        check ((silent ? info.deviceLatency[0] == 0 : info.deviceLatency[0] >= 1)
                   && info.deviceLatency[1] == info.deviceLatency[0] + (skew ? 1 : 0),
               info.key, "accounts for the wet serial window on each channel");
        check (kindsHold (info), info.key, "choices cover their window and only Int knobs are free");
        check (labelsFit (info), info.key, "knob names and choice items fit the editor");
        check (textRoundTrips (info), info.key, "every knob's text reads back as its raw value");
        check (pagesCoverKnobs (info), info.key, "pages are chunks of twelve covering every knob");
        check (offsetsDistinct (info), info.key, "library knobs have distinct raw offsets");

        auto values = defaultsOf (info);
        auto engine = createEffectEngine (kUnitDP4, index);
        check (engine != nullptr, info.key, "has an engine");
        if (engine == nullptr)
            continue;

        checkWetTiming (context, index, *engine);
        const bool tempo = std::strcmp (moduleOf (info), "tempo_delay") == 0;
        const double beat = tempo ? kNone : 0.0;
        check ((info.bpmKnob >= 0) == tempo, info.key,
               "only Tempo Delay exposes a BPM knob");

        Rig rig;
        engine->prepare (context, values.data (), beat);
        rig.run (*engine);
        check (engine->isValid () && rig.finite () && ! rig.silent (), info.key,
               "plays noise at its defaults");

        // Both ends of every knob, and a value past each end. The library stages a stored value
        // into the unit's value byte whether or not the catalog window holds it, so the plugin
        // needs every such value to play rather than to be clamped.
        int rangeFailures = 0;
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const KnobDef& def = info.knobs[knob];
            const int raws[] = { def.min, def.max, def.min - 13, def.max + 13 };

            for (const int raw : raws)
            {
                values[(size_t) knob] = raw;
                engine->prepare (context, values.data (), beat);
                rig.run (*engine, kShortFrames);

                if (! engine->isValid () || ! rig.finite (kShortFrames))
                {
                    std::printf ("  %s %s at %d: no finite output\n", info.key, def.name, raw);
                    ++rangeFailures;
                }
            }

            values[(size_t) knob] = def.def;
        }

        check (rangeFailures == 0, info.key,
               "every knob plays at both ends of its window and past them");
    }

    check (families == std::set<std::string> { RR_FAMILY_DYNAMICS, RR_FAMILY_EQ, RR_FAMILY_DRIVE,
                                              RR_FAMILY_PITCH, RR_FAMILY_MODULATION, RR_FAMILY_DELAY,
                                              RR_FAMILY_REVERB, RR_FAMILY_SYNTH, RR_FAMILY_UTILITY },
           "catalog", "nine families group the effects");

    tempoTests (context);

    std::printf ("%s\n", failures == 0 ? "dp4_catalog_test: PASS" : "dp4_catalog_test: FAIL");
    return failures == 0 ? 0 : 1;
}
