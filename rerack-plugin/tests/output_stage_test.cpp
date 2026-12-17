#include "OutputStage.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

namespace
{
constexpr double kRate = 48000.0;
constexpr double kPi = 3.14159265358979323846;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
constexpr float kInf = std::numeric_limits<float>::infinity();

int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

struct Pair
{
    std::vector<float> left, right;

    explicit Pair (int frames, float value = 0.0f)
        : left ((std::size_t) frames, value), right ((std::size_t) frames, value)
    {
    }
};

Pair sine (int frames, double hertz, double amplitude)
{
    Pair pair (frames);
    for (int i = 0; i < frames; ++i)
    {
        const double value = amplitude * std::sin (2.0 * kPi * hertz * (double) i / kRate);
        pair.left[(std::size_t) i] = (float) value;
        pair.right[(std::size_t) i] = (float) (value * 0.5);
    }

    return pair;
}

Pair noise (int frames, double amplitude, unsigned seed)
{
    Pair pair (frames);
    for (int i = 0; i < frames; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        pair.left[(std::size_t) i] = (float) (((double) (seed >> 8) / 16777216.0 - 0.5) * 2.0 * amplitude);
        seed = seed * 1664525u + 1013904223u;
        pair.right[(std::size_t) i] = (float) (((double) (seed >> 8) / 16777216.0 - 0.5) * 2.0 * amplitude);
    }

    return pair;
}

bool run (OutputStage& stage, Pair& pair, bool limit, int block)
{
    bool tripped = false;
    const int frames = (int) pair.left.size();

    for (int position = 0; position < frames; position += block)
    {
        const int count = std::min (block, frames - position);
        tripped = stage.process (pair.left.data() + position, pair.right.data() + position, count,
                                 limit)
                  || tripped;
    }

    return tripped;
}

float peak (const Pair& pair)
{
    float result = 0.0f;
    for (std::size_t i = 0; i < pair.left.size(); ++i)
        result = std::max ({ result, std::abs (pair.left[i]), std::abs (pair.right[i]) });

    return result;
}

void testZeroNonFinite()
{
    std::vector<float> samples { 0.5f, kNaN, -kInf, kInf, -0.25f };
    check (zeroNonFinite (samples.data(), (int) samples.size()), "a non-finite sample is reported");
    check (samples == std::vector<float> { 0.5f, 0.0f, 0.0f, 0.0f, -0.25f },
           "non-finite samples become 0 and the rest stay");
    check (! zeroNonFinite (samples.data(), (int) samples.size()), "finite samples are left alone");
}

void testGuard()
{
    OutputStage stage;
    stage.prepare (kRate);

    Pair clean = noise (1000, 0.5, 3);
    const Pair original = clean;
    check (! run (stage, clean, false, 64), "a finite signal does not trip the guard");
    check (clean.left == original.left && clean.right == original.right,
           "a finite signal passes bit for bit with the limiter off");

    for (const float bad : { kNaN, kInf, -kInf })
    {
        for (const bool onRight : { false, true })
        {
            Pair call (64, 0.5f);
            (onRight ? call.right : call.left)[10] = bad;
            check (stage.process (call.left.data(), call.right.data(), 64, false),
                   "a non-finite sample trips the guard");
            check (peak (call) == 0.0f, "the whole call is silence");

            Pair after (480, 0.5f);
            check (! stage.process (after.left.data(), after.right.data(), 480, false),
                   "the next call is clean");
            check (after.left[0] == 0.0f && after.right[0] == 0.0f, "the output restarts from silence");

            bool rising = true;
            for (std::size_t i = 1; i < 240; ++i)
                rising = rising && after.left[i] > after.left[i - 1] && after.left[i] < 0.5f;

            check (rising, "the output fades in over 5 ms");
            check (after.left[240] == 0.5f && after.left[479] == 0.5f && after.right[300] == 0.5f,
                   "and then passes at full level");
        }
    }
}

void testLimiterCeiling()
{
    OutputStage stage;
    stage.prepare (kRate);
    const float ceiling = OutputStage::kCeiling;

    Pair hot = sine (9600, 1000.0, 4.0);
    const Pair quiet (4800, 0.0f);
    const Pair burst = noise (9600, 3.0, 5);
    hot.left.insert (hot.left.end(), quiet.left.begin(), quiet.left.end());
    hot.right.insert (hot.right.end(), quiet.right.begin(), quiet.right.end());
    hot.left.insert (hot.left.end(), burst.left.begin(), burst.left.end());
    hot.right.insert (hot.right.end(), burst.right.begin(), burst.right.end());

    // One sample far over everything else, which the lookahead has to see coming.
    hot.left[3000] = 90.0f;
    hot.right[20000] = -1.0e30f;

    check (! run (stage, hot, true, 37), "an overload is not a guard trip");
    check (peak (hot) <= ceiling, "no sample passes the ceiling");
    check (peak (hot) > 0.9f * ceiling, "the limiter still passes a loud signal");
}

void testLimiterTransparency()
{
    OutputStage stage;
    stage.prepare (kRate);
    const int lookahead = stage.lookahead();
    check (lookahead == 72, "the lookahead is 1.5 ms: 72 frames at 48 kHz");

    const Pair input = noise (4000, 0.9, 7);
    Pair output = input;
    run (stage, output, true, 64);

    bool exact = true;
    for (int i = lookahead; i < (int) input.left.size(); ++i)
        exact = exact && output.left[(std::size_t) i] == input.left[(std::size_t) (i - lookahead)]
                && output.right[(std::size_t) i] == input.right[(std::size_t) (i - lookahead)];

    check (exact, "below the ceiling the limiter is its lookahead in delay and nothing else");

    bool silent = true;
    for (int i = 0; i < lookahead; ++i)
        silent = silent && output.left[(std::size_t) i] == 0.0f;

    check (silent, "the delay starts as silence");

    stage.reset();
    Pair pulse (400);
    pulse.left[100] = 0.5f;
    pulse.right[100] = -0.5f;
    run (stage, pulse, true, 400);
    check (pulse.left[(std::size_t) (100 + lookahead)] == 0.5f
               && pulse.right[(std::size_t) (100 + lookahead)] == -0.5f,
           "an impulse arrives exactly the lookahead late");
}

void testLimiterBehaviour()
{
    OutputStage stage;
    stage.prepare (kRate);
    const int lookahead = stage.lookahead();

    // The gain is shared by both channels: the quiet one is turned down with the loud one.
    Pair linked = sine (4000, 440.0, 2.0);
    const Pair input = linked;
    run (stage, linked, true, 128);

    double worst = 0.0;
    for (int i = 1000; i < 4000; ++i)
    {
        const float inLeft = input.left[(std::size_t) (i - lookahead)];
        const float inRight = input.right[(std::size_t) (i - lookahead)];
        if (std::abs (inLeft) < 0.5f)
            continue;

        const double leftGain = (double) linked.left[(std::size_t) i] / (double) inLeft;
        const double rightGain = (double) linked.right[(std::size_t) i] / (double) inRight;
        worst = std::max (worst, std::abs (leftGain - rightGain));
    }

    check (worst < 1.0e-4, "both channels get the same gain");

    // The gain comes back after the overload: a tenth of a second per time constant.
    stage.reset();
    Pair burst (2400, 4.0f);
    run (stage, burst, true, 256);

    Pair tone (static_cast<int> (3.0 * kRate), 0.5f);
    run (stage, tone, true, 256);
    check (tone.left[(std::size_t) (0.5 * kRate)] > 0.49f
               && tone.left[(std::size_t) (0.5 * kRate)] < 0.5f,
           "after half a second the gain is within 2 % of unity and still rising");
    check (tone.left.back() == 0.5f && tone.right.back() == 0.5f,
           "after three seconds the limiter is transparent again");
}

void testBlockSizes()
{
    const Pair input = noise (20000, 3.0, 11);

    OutputStage whole;
    whole.prepare (kRate);
    Pair reference = input;
    run (whole, reference, true, 20000);

    for (const int block : { 1, 7, 64, 513 })
    {
        OutputStage stage;
        stage.prepare (kRate);
        Pair chunked = input;
        run (stage, chunked, true, block);
        check (chunked.left == reference.left && chunked.right == reference.right,
               "the limiter does not depend on the host's block size");
    }
}

void testLimiterGuard()
{
    OutputStage stage;
    stage.prepare (kRate);

    Pair loud = noise (2000, 4.0, 13);
    run (stage, loud, true, 100);

    Pair bad (100, 1.0f);
    bad.right[99] = kNaN;
    check (stage.process (bad.left.data(), bad.right.data(), 100, true),
           "a non-finite sample trips the guard with the limiter on");
    check (peak (bad) == 0.0f, "and the call is silence");

    // The limiter forgot the overload and the delay: the next call is a clean fade in.
    Pair next = noise (3000, 0.5, 17);
    const Pair input = next;
    check (! run (stage, next, true, 100), "the call after it is clean");

    bool finite = true;
    for (std::size_t i = 0; i < next.left.size(); ++i)
        finite = finite && std::isfinite (next.left[i]) && std::abs (next.left[i]) <= 0.5f;

    check (finite, "its output is finite and no louder than its input");
    check (next.left.back() == input.left[input.left.size() - 1 - (std::size_t) stage.lookahead()],
           "and the limiter is transparent again");
}
} // namespace

int main()
{
    std::printf ("Guard\n");
    testZeroNonFinite();
    testGuard();

    std::printf ("Limiter\n");
    testLimiterCeiling();
    testLimiterTransparency();
    testLimiterBehaviour();
    testBlockSizes();
    testLimiterGuard();

    std::printf ("%s\n", failures == 0 ? "output_stage_test: PASS" : "output_stage_test: FAIL");
    return failures == 0 ? 0 : 1;
}
