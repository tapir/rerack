#pragma once

#include "dp4_hall_reverb_oracle.h"

namespace chain_fixtures
{
inline Fixture hall() { return find (kUnitDP4, "dp4_hall_reverb"); }
inline Fixture dualDelay() { return find (kUnitDP4, "dp4_dual_delay"); }
inline Fixture splitDelay() { return find (kUnitDP4, "dp4_pitch_shift_2u"); }
inline Fixture parametricEq() { return find (kUnitDP4, "dp4_parametric_eq"); }
inline constexpr int eqBassGain = 1, eqTrebleGain = 9, eqInputTrim = 10;
inline Fixture numberedFirst() { return { kUnitDP4, 0 }; }
inline Fixture numberedSecond() { return { kUnitDP4, 1 }; }
inline Fixture numberedThird() { return { kUnitDP4, 2 }; }

inline bool renderReference (const Fixture& fixture, const float* left, const float* right,
                             float* outLeft, float* outRight, int frames)
{
    if (! (fixture == hall()))
        return false;

    Dp4HallReverb reference (fixture.effect);
    if (! reference.valid)
        return false;

    reference.processF32 (left, right, outLeft, outRight, frames);
    return true;
}
} // namespace chain_fixtures
