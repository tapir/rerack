// Holds the DP/4's rate knobs' Hz, which the catalog derives from the library's tables, to what
// the library's own effect does: the speed it turns its LFO at is measured from its state.
#include "EffectCatalog.h"

#include <dp4.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

namespace
{
int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

const KnobDef* knobNamed (int unit, const char* effectKey, const char* name, int occurrence = 0)
{
    for (int effect = 0; effect < getEffectCount (unit); ++effect)
    {
        const EffectInfo& info = getEffectInfo (unit, effect);
        if (std::strcmp (info.key, effectKey) != 0)
            continue;

        for (int knob = 0; knob < info.knobCount; ++knob)
            if (std::strcmp (info.knobs[knob].name, name) == 0 && occurrence-- == 0)
                return &info.knobs[knob];
    }

    return nullptr;
}

bool near (double measured, double expected, double tolerance)
{
    return std::fabs (measured - expected) <= tolerance * expected;
}

// Over `frames` device frames of an effect, the registers whose rising zero crossings repeat at
// `expected` Hz (an LFO's pair) and the registers that changed `expected` times a second (a sample
// and hold draw). Both ask only that some register of the effect does.
struct Watch
{
    static constexpr int kRegisters = 256;
    double firstCrossing[kRegisters] {};
    double lastCrossing[kRegisters] {};
    int crossings[kRegisters] {};
    int changes[kRegisters] {};
    int previous[kRegisters] {};

    void see (const int32_t* gpr, int frame)
    {
        for (int g = 0; g < kRegisters; ++g)
        {
            const int value = gpr[g];
            if (frame > 100 && previous[g] < 0 && value >= 0)
            {
                const double at = frame - (double) value / ((double) value - previous[g]);
                if (crossings[g]++ == 0)
                    firstCrossing[g] = at;

                lastCrossing[g] = at;
            }

            if (frame > 100 && value != previous[g])
                ++changes[g];

            previous[g] = value;
        }
    }

    bool oscillatesAt (double hz, double rate) const
    {
        for (int g = 0; g < kRegisters; ++g)
            if (crossings[g] >= 6
                && near ((crossings[g] - 1) / ((lastCrossing[g] - firstCrossing[g]) / rate), hz, 0.001))
                return true;

        return false;
    }

    bool changesAt (double hz, double rate, int frames) const
    {
        const double expected = hz * frames / rate;
        for (int g = 0; g < kRegisters; ++g)
            if (changes[g] > 20 && std::fabs (changes[g] - expected) <= 2.0)
                return true;

        return false;
    }
};

const double kDp4Rate = getDevice (kUnitDP4).deviceRate (0.0);

#define DP4_EFFECT(name, key)                                                                       \
    template <typename Setup>                                                                       \
    void measure_##name (int rateRaw, int holdRaw, int frames, Setup&& setKnobs, Watch& watch)      \
    {                                                                                               \
        static dp4_##name##_setup_raw raw;                                                          \
        static dp4_##name##_config config;                                                          \
        static dp4_##name##_state state;                                                            \
        std::memset (&raw, 0, sizeof raw);                                                          \
        raw.volume = 127;                                                                           \
        raw.mix = 64;                                                                               \
        setKnobs (raw, rateRaw, holdRaw);                                                           \
        const dp4_context context { DP4_DEVICE_RATE_MHZ };                                          \
        if (dp4_##name##_setup_config (&context, &raw, &config) != 0)                               \
            return;                                                                                 \
        dp4_##name##_state_init (&state, &config);                                                  \
        const int32_t in[2] = { 1000, 1000 };                                                       \
        int32_t out[2];                                                                             \
        for (int i = 0; i < frames; ++i)                                                            \
        {                                                                                           \
            dp4_##name##_process_frame (&state, &config, in, out);                                  \
            watch.see (state.esp.gpr, i);                                                           \
        }                                                                                           \
    }

DP4_EFFECT (flanger, "dp4_flanger")
DP4_EFFECT (eq_chorus_ddl, "dp4_eq_chorus_ddl")
DP4_EFFECT (eq_ddl_with_lfo, "dp4_eq_ddl_with_lfo")
DP4_EFFECT (eq_flanger_ddl, "dp4_eq_flanger_ddl")
DP4_EFFECT (eq_panner_ddl, "dp4_eq_panner_ddl")
DP4_EFFECT (eq_tremolo_ddl, "dp4_eq_tremolo_ddl")
DP4_EFFECT (eq_vibrato_ddl, "dp4_eq_vibrato_ddl")
DP4_EFFECT (pitch_shifter, "dp4_pitch_shifter")
DP4_EFFECT (fast_pitch_shift, "dp4_fast_pitch_shift")
DP4_EFFECT (phaser_ddl, "dp4_phaser_ddl")
DP4_EFFECT (voice_chorus8, "dp4_voice_chorus8")
DP4_EFFECT (hall_reverb, "dp4_hall_reverb")
DP4_EFFECT (large_room_rev, "dp4_large_room_rev")
DP4_EFFECT (small_room_rev, "dp4_small_room_rev")

void checkLfo (const char* effectKey, const char* knobName, const Watch& watch, int raw)
{
    const KnobDef* knob = knobNamed (kUnitDP4, effectKey, knobName);
    check (knob != nullptr && knob->rateHz != nullptr, std::string (effectKey) + " " + knobName + " has a rate");
    if (knob == nullptr || knob->rateHz == nullptr)
        return;

    const double hz = knob->rateHz (raw, 0);
    check (watch.oscillatesAt (hz, kDp4Rate),
           std::string (effectKey) + " " + knobName + " " + std::to_string (raw) + " turns at "
               + std::to_string (hz) + " Hz");
}

#define LFO_CASE(name, key, knobName, field)                                                        \
    for (const int raw : { 99, 85, 70 })                                                            \
    {                                                                                               \
        Watch watch;                                                                                \
        measure_##name (raw, 0, raw == 99 ? 60000 : raw == 85 ? 120000 : 240000,                    \
                        [] (auto& setup, int rate, int) { setup.field = rate; }, watch);            \
        checkLfo (key, knobName, watch, raw);                                                       \
    }

void testDp4Lfos()
{
    LFO_CASE (flanger, "dp4_flanger", "LFO Rate", flanger_lforate)
    LFO_CASE (eq_chorus_ddl, "dp4_eq_chorus_ddl", "LFO Rate", chorus_lforate)
    LFO_CASE (eq_ddl_with_lfo, "dp4_eq_ddl_with_lfo", "LFO Rate", ddl_lfolforate)
    LFO_CASE (eq_flanger_ddl, "dp4_eq_flanger_ddl", "LFO Rate", flanger_lforate)
    LFO_CASE (eq_panner_ddl, "dp4_eq_panner_ddl", "Rate", panner_rate)
    LFO_CASE (eq_tremolo_ddl, "dp4_eq_tremolo_ddl", "Rate", tremolo_rate)
    LFO_CASE (eq_vibrato_ddl, "dp4_eq_vibrato_ddl", "Rate", vibrato_rate)
    LFO_CASE (pitch_shifter, "dp4_pitch_shifter", "LFO Rate", pitch_shifter_lforate)
    LFO_CASE (fast_pitch_shift, "dp4_fast_pitch_shift", "LFO Rate", pitch_shifter_lforate)
    LFO_CASE (phaser_ddl, "dp4_phaser_ddl", "LFO Rate", phaser_lforate)
    LFO_CASE (voice_chorus8, "dp4_voice_chorus8", "LFO Rate", k_8_v_chorus_lforate)
    LFO_CASE (hall_reverb, "dp4_hall_reverb", "Detune Rate", hall_detune_rate)
    LFO_CASE (large_room_rev, "dp4_large_room_rev", "Detune Rate", room_detune_rate)
    LFO_CASE (small_room_rev, "dp4_small_room_rev", "Detune Rate", room_detune_rate)
}

void testDp4SampleHold()
{
#define HOLD_CASE(name, key, field)                                                                 \
    for (const int raw : { 100, 80 })                                                               \
    {                                                                                               \
        Watch watch;                                                                                \
        const int frames = 400000;                                                                  \
        measure_##name (50, raw, frames, [] (auto& setup, int, int hold) { setup.field = hold; },   \
                        watch);                                                                     \
        const KnobDef* knob = knobNamed (kUnitDP4, key, "S&H Rate");                                \
        check (knob != nullptr && knob->rateHz != nullptr                                           \
                   && watch.changesAt (knob->rateHz (raw, 0), kDp4Rate, frames),                       \
               std::string (key) + " S&H " + std::to_string (raw) + " draws at its Hz");            \
    }

    HOLD_CASE (eq_flanger_ddl, "dp4_eq_flanger_ddl", flanger_sample_hold_rate)
    HOLD_CASE (eq_panner_ddl, "dp4_eq_panner_ddl", panner_sample_hold_rate)
    HOLD_CASE (eq_tremolo_ddl, "dp4_eq_tremolo_ddl", tremolo_sample_hold_rate)
    HOLD_CASE (eq_vibrato_ddl, "dp4_eq_vibrato_ddl", vibrato_sample_hold_rate)
    HOLD_CASE (phaser_ddl, "dp4_phaser_ddl", phaser_sample_hold_rate)

    const KnobDef* off = knobNamed (kUnitDP4, "dp4_eq_vibrato_ddl", "S&H Rate");
    check (off != nullptr && off->rateHz (0, 0) == 0.0, "S&H Off is no draws");
}

// The tremolo's LFO matches the rule below 100 only; above it the knob has no Hz.
void testTremoloWindow()
{
    const KnobDef* knob = knobNamed (kUnitDP4, "dp4_eq_tremolo_ddl", "Rate");
    check (knob != nullptr && std::isfinite (knob->rateHz (99, 0)) && std::isnan (knob->rateHz (100, 0)),
           "the tremolo has a rate up to 99");
    check (knob != nullptr && formatKnobValue (*knob, 150) == "150", "the tremolo shows its index above that");
}

// The rotor's table is what the library does once it has settled, for every setting and both speeds.
void testRotor()
{
    const dp4_context context { DP4_DEVICE_RATE_MHZ };
    auto state = std::make_unique<dp4_rotating_speaker_state>();

    const auto measure = [&] (int speed, int selector) {
        dp4_rotating_speaker_setup_raw raw {};
        raw.rotating_speaker_slow_speed = speed;
        raw.rotating_speaker_fast_speed = speed;
        raw.rotating_speaker_speed = selector;
        raw.volume = 127;
        raw.mix = 64;
        dp4_rotating_speaker_config config {};
        if (dp4_rotating_speaker_setup_config (&context, &raw, &config) != 0)
            return 0.0;

        dp4_rotating_speaker_state_init (state.get(), &config);
        const int32_t in[2] = { 1000, 1000 };
        int32_t out[2];
        const int settle = 12 * 35721;
        int previous = 0;
        double first = -1.0;
        double last = 0.0;
        int cycles = 0;
        for (int frame = 0; cycles < 3; ++frame)
        {
            dp4_rotating_speaker_process_frame (state.get(), &config, in, out);
            const int value = state->esp.gpr[4];
            if (frame > settle && previous < 0 && value >= 0)
            {
                const double at = frame - (double) value / ((double) value - previous);
                if (first < 0.0)
                    first = at;
                else
                {
                    last = at;
                    ++cycles;
                }
            }

            previous = value;
        }

        return cycles * kDp4Rate / (last - first);
    };

    for (const char* name : { "Slow Speed", "Fast Speed" })
    {
        const KnobDef* knob = knobNamed (kUnitDP4, "dp4_rotating_speaker", name);
        check (knob != nullptr && knob->rateHz != nullptr, std::string (name) + " has a rate");
        if (knob == nullptr || knob->rateHz == nullptr)
            continue;

        const bool slow = name[0] == 'S';
        for (int speed = knob->min; speed <= knob->max; ++speed)
        {
            // The fast knob reaches the same words through the other selector, so a few settings do.
            if (! slow && speed % 18 != 1)
                continue;

            const double measured = measure (speed, slow ? 0 : 1);
            check (near (measured, knob->rateHz (speed, 0), 2e-5),
                   std::string (name) + " " + std::to_string (speed) + " turns at "
                       + std::to_string (measured) + " Hz, not " + std::to_string (knob->rateHz (speed, 0)));
        }
    }
}

void testDisplay()
{
    const KnobDef* knob = knobNamed (kUnitDP4, "dp4_flanger", "LFO Rate");
    check (knob != nullptr, "the flanger has an LFO rate");
    if (knob == nullptr)
        return;

    const std::string text = formatKnobValue (*knob, 70);
    check (text.rfind ("2.25 Hz (70)", 0) == 0, "an LFO rate shows its Hz and its index: " + text);
    check (parseKnobValue (*knob, text.c_str()) == 70, "that text reads back");
    check (parseKnobValue (*knob, "2.3 Hz") == 70, "a bare Hz reads as the nearest rate");
    check (parseKnobValue (*knob, "69") == 69, "a bare number is the index");
}
} // namespace

int main()
{
    testDp4Lfos();
    testDp4SampleHold();
    testTremoloWindow();
    testRotor();
    testDisplay();

    if (failures != 0)
    {
        std::printf ("dp4_rate_knob_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("dp4_rate_knob_test: PASS\n");
    return 0;
}
