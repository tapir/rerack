// One DP/4 hall reverb as libdp4 runs it, for references that call the library's own entry points
// instead of the plan.
#pragma once

#include "EffectCatalog.h"

#include <dp4.h>

#include <memory>

struct Dp4HallReverb
{
    explicit Dp4HallReverb (int effect)
    : info (getEffectInfo (kUnitDP4, effect)), state (std::make_unique<dp4_hall_reverb_state> ())
    {
        for (int knob = 0; knob < info.knobCount; ++knob)
            if (info.knobs[knob].rawOffset != kHostKnob)
                *reinterpret_cast<int*> (reinterpret_cast<char*> (&raw) + info.knobs[knob].rawOffset)
                    = engineRaw (info.knobs[knob], info.knobs[knob].def);

        valid = dp4_hall_reverb_setup_config (&context, &raw, &config) == 0;
        dp4_hall_reverb_state_init (state.get (), &config);
    }

    void processF32 (const float* left, const float* right, float* outLeft, float* outRight,
                     int frames)
    {
        dp4_hall_reverb_process_f32 (state.get (), &config, left, right, outLeft, outRight,
                                     (std::size_t) frames);
    }

    const EffectInfo& info;
    dp4_context context { DP4_DEVICE_RATE_MHZ };
    dp4_hall_reverb_setup_raw raw {};
    dp4_hall_reverb_config config {};
    std::unique_ptr<dp4_hall_reverb_state> state;
    bool valid = false;
};
