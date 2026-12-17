// Holds the H3500's rate knobs' Hz, which the catalog derives from the library's tables, to what
// the library's own effect does: the speed it turns its LFO at is measured from its state.
#include "EffectCatalog.h"

#include <h35k.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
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

const EffectInfo* effectNamed (int unit, const char* effectKey)
{
    for (int effect = 0; effect < getEffectCount (unit); ++effect)
        if (std::strcmp (getEffectInfo (unit, effect).key, effectKey) == 0)
            return &getEffectInfo (unit, effect);

    return nullptr;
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

const double kH35kRate = getDevice (kUnitH3500).deviceRate (0.0);

void testH35k()
{
    for (const int sweep : { 10000, 2200, 300 })
    {
        h35k_phaser_setup_raw raw {};
        raw.sweep_rate = sweep;
        h35k_phaser_config config {};
        check (h35k_phaser_setup_config (&raw, &config) == 0, "the phaser sets up");
        auto state = std::make_unique<h35k_phaser_state>();
        h35k_phaser_state_init (state.get(), &config);

        const int frames = 44100 * 4;
        std::vector<float> in ((std::size_t) frames, 0.0f), left ((std::size_t) frames), right ((std::size_t) frames);
        double cycles = 0.0;
        int32_t last = state->lfo_phase;
        for (int start = 0; start < frames; start += 441)
        {
            h35k_phaser_process_f32 (state.get(), &config, in.data(), in.data(), left.data(), right.data(), 441);
            cycles += (double) (uint32_t) ((uint32_t) state->lfo_phase - (uint32_t) last) / 4294967296.0;
            last = state->lfo_phase;
        }

        const KnobDef* knob = knobNamed (kUnitH3500, "h35k_phaser", "Sweep Rate");
        check (knob != nullptr && near (cycles / 4.0, knob->rateHz (sweep, 0), 0.002),
               "phaser sweep rate " + std::to_string (sweep) + " turns at its Hz");
    }

    for (const int speed : { 100, 95, 90 })
    {
        h35k_stutter_setup_raw raw {};
        raw.speed = speed;
        h35k_stutter_config config {};
        check (h35k_stutter_setup_config (&raw, &config) == 0, "the stutter sets up");
        auto state = std::make_unique<h35k_stutter_state>();
        h35k_stutter_state_init (state.get(), &config);

        const int frames = 44100 * 20;
        std::vector<float> in (64, 0.0f), left (64), right (64);
        int steps = 0;
        int index = state->seq_index;
        for (int start = 0; start < frames; start += 64)
        {
            h35k_stutter_process_f32 (state.get(), &config, in.data(), in.data(), left.data(), right.data(), 64);
            if (state->seq_index != index)
                ++steps;

            index = state->seq_index;
        }

        const KnobDef* knob = knobNamed (kUnitH3500, "h35k_stutter", "Speed");
        // Each step moves the index by two, or back to the start of the list: a step changes it once.
        check (knob != nullptr && near (steps / 20.0, knob->rateHz (speed, 0), 0.05),
               "stutter speed " + std::to_string (speed) + " steps at its Hz, not " + std::to_string (steps / 20.0));
    }
}

// The chorus sweep's turns are counted in frames on the library's own state.
void testStringModeller()
{
    const KnobDef* knob = knobNamed (kUnitH3500, "h35k_stringmodeller", "Speed");
    check (knob != nullptr && knob->rateHz != nullptr && knob->link >= 0, "the String Modeller's Speed has a rate and a link");
    if (knob == nullptr || knob->rateHz == nullptr)
        return;

    const EffectInfo* info = effectNamed (kUnitH3500, "h35k_stringmodeller");
    check (info != nullptr && knob->link >= 0 && std::strcmp (info->knobs[knob->link].name, "Depth") == 0,
           "its link is Depth");

    for (const auto& [speed, depthRaw] : { std::pair<int, int> { 100, 2 }, { 100, 5 }, { 63, 3 }, { 40, 2 }, { 17, 1 } })
    {
        h35k_stringmodeller_setup_raw raw {};
        raw.speed = speed;
        raw.depth = depthRaw;
        raw.chorus = 100;
        raw.mix = 100;
        h35k_stringmodeller_config config {};
        check (h35k_stringmodeller_setup_config (&raw, &config) == 0, "the String Modeller sets up");
        auto state = std::make_unique<h35k_stringmodeller_state>();
        h35k_stringmodeller_state_init (state.get(), &config);

        const int16_t in[2] = { 0, 0 };
        int16_t out[2];
        int previousStep = state->chorus_step;
        long frame = 0;
        long firstTurn = -1;
        long lastTurn = 0;
        int cycles = 0;
        // Each turn at the bottom is the step going from falling to rising.
        const double hz = knob->rateHz (speed, depthRaw);
        const long limit = (long) (14.0 * kH35kRate / std::max (hz, 1e-3)) + 200000;
        for (; cycles < 12 && frame < limit; ++frame)
        {
            h35k_stringmodeller_process_frame (state.get(), &config, in, out);
            if (previousStep < 0 && state->chorus_step > 0)
            {
                if (firstTurn < 0)
                    firstTurn = frame;
                else
                {
                    lastTurn = frame;
                    ++cycles;
                }
            }

            previousStep = state->chorus_step;
        }

        const double measured = cycles > 0 ? cycles * kH35kRate / (double) (lastTurn - firstTurn) : 0.0;
        check (near (measured, hz, 2e-4),
               "String Modeller Speed " + std::to_string (speed) + " Depth " + std::to_string (depthRaw)
                   + " sweeps at " + std::to_string (hz) + " Hz, not " + std::to_string (measured));
    }

    check (knob->rateHz (50, 0) == 0.0 && knob->rateHz (0, 50) == 0.0, "no Depth or no Speed is no sweep");
    check (knob->rateHz (100, 100) < knob->rateHz (100, 10) && knob->rateHz (100, 10) < knob->rateHz (100, 1),
           "a wider sweep takes longer");
    check (formatKnobValue (*knob, 40, 8).find (" Hz (40)") != std::string::npos, "its text shows the Hz for the Depth");
}
} // namespace

int main()
{
    testH35k();
    testStringModeller();

    if (failures != 0)
    {
        std::printf ("h35k_rate_knob_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("h35k_rate_knob_test: PASS\n");
    return 0;
}
