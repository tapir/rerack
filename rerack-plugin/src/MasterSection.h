#pragma once

#include "BlockStrip.h"
#include "ChainPlan.h"
#include "LevelMeter.h"

#include <vector>

// Master Input Gain precedes the chain, Master Mix blends it with the delayed input, and
// Master Output follows both. At 0 dB and Mix 0 % the output is the delayed input, bit for bit.
class MasterSection
{
public:
    static constexpr double kGlideSeconds = 0.01;

    // Allocates; main thread, while the audio thread is stopped.
    void prepare (double hostRate, int maxFrames);

    void setSettings (const StereoStrip& settings, bool glide) noexcept;

    // left and right hold the host's input pair and are overwritten by the master's output. The
    // input meter reads what the chain receives. Without a plan the pair passes untouched.
    void process (ChainPlan* plan, float* left, float* right, int frames, MeterSide& inputMeter) noexcept;

private:
    StereoStrip settings;
    std::array<StripGlide, 2> gains;
    int glideFrames = 1;
    std::vector<float> dryLeft, dryRight;
};
