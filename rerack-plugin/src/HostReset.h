#pragma once

// Whether a host's reset leaves the plan as it is. At the rate and block size the plan was built
// for, a reset keeps every converter, line, tap and engine, so a tail that rings across a
// stop or a seek carries on without a step; any other rate or size builds the plan again.
inline bool resetKeepsPlan (double builtRate, int builtFrames, double rate, int frames) noexcept
{
    return rate == builtRate && frames == builtFrames;
}
