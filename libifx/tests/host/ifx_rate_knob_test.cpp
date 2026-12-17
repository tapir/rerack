// Holds the Intellifex's rate knob's Hz, which the catalog derives from the library's table, to
// what the library's own effect does: the speed its voice LFO turns at is measured from its state.
#include "EffectCatalog.h"

#include <ifx.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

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

const double kIfxRate = getDevice (kUnitIntellifex).deviceRate (0.0);

// A voice's LFO phase is a 24 bit fraction of a table entry added once a block; 32 entries make
// a cycle.
void testIntellifexVoice()
{
    for (const int rate : { 254, 130, 40 })
    {
        static ifx_chorus8_setup_raw raw;
        static ifx_chorus8_config config;
        static std::unique_ptr<ifx_chorus8_state> state;
        state = std::make_unique<ifx_chorus8_state>();
        std::memset (&raw, 0, sizeof raw);
        raw.chorus_level = 58;
        raw.level1 = 58;
        raw.rate1 = rate;
        check (ifx_chorus8_setup_config (&raw, &config) == 0, "the chorus sets up");
        ifx_chorus8_state_init (state.get(), &config);

        constexpr int kChunkFrames = 32 * 16;
        constexpr int kChunks = 400;
        std::vector<float> in (kChunkFrames, 0.0f), left (kChunkFrames), right (kChunkFrames);
        double advanced = 0.0;
        double last = state->chorus.phase[0][2] + (state->chorus.phase[0][3] & 0xFFFFFF) / 16777216.0;
        for (int chunk = 0; chunk < kChunks; ++chunk)
        {
            ifx_chorus8_process_f32 (state.get(), &config, in.data(), in.data(), left.data(), right.data(),
                                     kChunkFrames);
            const double now = state->chorus.phase[0][2] + (state->chorus.phase[0][3] & 0xFFFFFF) / 16777216.0;
            advanced += std::fmod (now - last + 32.0, 32.0);
            last = now;
        }

        const double seconds = (double) kChunkFrames * kChunks / kIfxRate;
        const KnobDef* knob = knobNamed (kUnitIntellifex, "ifx_chorus8", "Rate 1");
        check (knob != nullptr && knob->rateHz != nullptr
                   && near (advanced / 32.0 / seconds, knob->rateHz (rate, 0), 0.002),
               "Intellifex voice rate " + std::to_string (rate) + " turns at "
                   + std::to_string (knob != nullptr ? knob->rateHz (rate, 0) : 0.0) + " Hz, not "
                   + std::to_string (advanced / 32.0 / seconds));
    }
}
} // namespace

int main()
{
    testIntellifexVoice();

    if (failures != 0)
    {
        std::printf ("ifx_rate_knob_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("ifx_rate_knob_test: PASS\n");
    return 0;
}
