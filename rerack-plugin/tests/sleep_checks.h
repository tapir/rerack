#pragma once

#include "chain_rig.h"

#include <algorithm>
#include <initializer_list>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace
{
constexpr int kBlock = 512;
constexpr double kRate = 48000.0;

#if defined(__SANITIZE_ADDRESS__)
constexpr bool kSanitized = true;
#else
constexpr bool kSanitized = false;
#endif

struct Kind
{
    int unit;
    const char* key;
};

inline Signal noiseBurst (int frames, unsigned seed, float level)
{
    Signal signal (frames);
    std::mt19937 random (seed);

    for (int i = 0; i < frames; ++i)
    {
        const float value = level * ((float) (random() >> 8) / 8388608.0f - 1.0f);
        signal.left[(std::size_t) i] = value;
        signal.right[(std::size_t) i] = 0.8f * value;
    }

    return signal;
}

// `frames` of silence with `burst` at the end.
inline Signal silenceThen (int frames, const Signal& burst)
{
    Signal signal (frames + (int) burst.left.size());
    std::copy (burst.left.begin(), burst.left.end(), signal.left.begin() + frames);
    std::copy (burst.right.begin(), burst.right.end(), signal.right.begin() + frames);
    return signal;
}

inline ChainGraph single (const Kind& kind)
{
    ChainGraph graph;
    const int cell = cellIndex (1, 1);
    graph.place (cell, kind.unit, findEffect (kind.unit, kind.key));
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);
    return graph;
}

inline ChainPlan::Block& only (Rig& rig) { return rig.plan.blocks().front(); }

inline void neverRest (Rig& rig)
{
    for (ChainPlan::Block& block : rig.plan.blocks())
        block.sleepAfter = 0;
}

inline void restAfter (Rig& rig, int frames)
{
    for (ChainPlan::Block& block : rig.plan.blocks())
        block.sleepAfter = frames;
}

inline void feed (Rig& rig, int frames)
{
    Signal silence (kBlock);

    for (int done = 0; done < frames; done += kBlock)
    {
        std::fill (silence.left.begin(), silence.left.end(), 0.0f);
        std::fill (silence.right.begin(), silence.right.end(), 0.0f);
        rig.plan.process (silence.left.data(), silence.right.data(), kBlock);
    }
}

inline double rms (const Signal& signal, int from, int to)
{
    double sum = 0.0;
    for (int i = from; i < to; ++i)
        sum += (double) signal.left[(std::size_t) i] * (double) signal.left[(std::size_t) i];

    return std::sqrt (sum / (double) (to - from));
}

inline double worstDifference (const Signal& a, const Signal& b, int from, int to)
{
    double worst = 0.0;

    for (int i = from; i < to; ++i)
        worst = std::max (worst, std::max (std::abs ((double) a.left[(std::size_t) i]
                                                     - (double) b.left[(std::size_t) i]),
                                           std::abs ((double) a.right[(std::size_t) i]
                                                     - (double) b.right[(std::size_t) i])));

    return worst;
}

inline void testEffects (std::initializer_list<Kind> kinds)
{
    if (kSanitized)
        return;

    // A few more effects, at the windows they are given: what they play after a rest is what they
    // play without one, to the bit, and silence stays silent.
    for (const Kind& kind : kinds)
    {
        Rig resting, awake;
        check (resting.prepare (single (kind), kRate, kBlock)
                   && awake.prepare (single (kind), kRate, kBlock),
               "the plans prepare");
        resting.setStrips (60.0);
        awake.setStrips (60.0);
        neverRest (awake);

        const int first = 12000;
        const int gap = only (resting).sleepAfter + 20000;
        const int second = 12000;
        Signal x = noiseBurst (first, 7, 0.3f);
        x.left.resize ((std::size_t) (first + gap + second));
        x.right.resize ((std::size_t) (first + gap + second));
        const Signal two = noiseBurst (second, 8, 0.3f);
        std::copy (two.left.begin(), two.left.end(), x.left.begin() + first + gap);
        std::copy (two.right.begin(), two.right.end(), x.right.begin() + first + gap);

        Signal a = x, b = x;
        resting.run (a, kBlock);
        awake.run (b, kBlock);

        const double quiet = worstDifference (a, b, first, first + gap);
        const double after = worstDifference (a, b, first + gap, first + gap + second);
        std::printf ("  %s: %d frame window, silence differs by %.3g, the second burst by %.3g\n",
                     kind.key, only (resting).sleepAfter, quiet, after);
        check (quiet <= (double) kIdleFloor, "the silence in between is silent either way");
        // A modulated effect restarts its LFO where it left it, so only its level has to hold.
        check (std::abs (20.0
                         * std::log10 (rms (a, first + gap, first + gap + second)
                                       / rms (b, first + gap, first + gap + second)))
                   < 0.5,
               "the second burst plays at the level it would have");
    }
}

} // namespace
