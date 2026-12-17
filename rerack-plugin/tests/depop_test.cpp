#include "EffectCatalog.h"
#include "EffectEngine.h"
#include "KnobCrossfade.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{
constexpr unsigned kRate = 48000;
constexpr int kBlock = 257;
constexpr int kFade = 720;
constexpr double kBeatMs = 500.0;
constexpr double kPi = 3.14159265358979323846;

using Channel = std::array<float, kBlock>;
struct Stereo
{
    Channel left {}, right {};
};

int failures = 0;

void check (bool condition, const char* effect, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s: %s\n", effect, label);
        ++failures;
    }
}

struct Signal
{
    unsigned frame = 0;
    unsigned seed = 1;

    Stereo next()
    {
        Stereo input;
        for (std::size_t i = 0; i < input.left.size(); ++i, ++frame)
        {
            seed = seed * 1664525u + 1013904223u;
            const double t = (double) frame / kRate;
            const double noise = ((double) (seed >> 8) / 16777216.0 - 0.5) * 0.01;
            const double tone = 0.2 * std::sin (2.0 * kPi * 82.41 * t)
                                + 0.1 * std::sin (2.0 * kPi * 220.0 * t);
            input.left[i] = (float) (tone + noise);
            input.right[i] = (float) (tone - noise);
        }
        return input;
    }
};

void renderInPlace (IEngine& engine, float* left, float* right, int frames)
{
    Stereo output;
    engine.process (left, right, output.left.data(), output.right.data(), frames);
    std::copy_n (output.left.begin(), frames, left);
    std::copy_n (output.right.begin(), frames, right);
}

bool equal (float a, float b)
{
    return std::memcmp (&a, &b, sizeof (a)) == 0;
}

bool testEffect (const EngineContext& context, int unit, int index)
{
    const auto& info = getEffectInfo (unit, index);
    auto live = createEffectEngine (unit, index);
    auto shadow = createEffectEngine (unit, index);
    auto exact = createEffectEngine (unit, index);
    auto held = createEffectEngine (unit, index);
    std::array<int, kMaxKnobs> defaults {}, turned {};
    for (int i = 0; i < info.knobCount; ++i)
    {
        defaults[(std::size_t) i] = info.knobs[i].def;
        turned[(std::size_t) i] = info.knobs[i].def == info.knobs[i].max ? info.knobs[i].min : info.knobs[i].max;
    }
    shadow->prepare ({ 0 }, defaults.data(), kBeatMs);
    if (! shadow->isValid())
        check (shadow->hasUpdate (defaults.data(), kBeatMs), info.key,
               "a rejected configuration is not cached as applied");

    auto skipped = defaults;
    skipped[0] = (defaults[0] + turned[0]) / 2;

    for (auto* engine : { live.get(), exact.get(), held.get() })
    {
        engine->prepare (context, defaults.data(), kBeatMs);
        check (engine->isValid(), info.key, "sets up at the defaults");
    }

    Signal signal;
    for (int i = 0; i < 16; ++i)
    {
        const Stereo input = signal.next();
        Stereo output;
        for (auto* engine : { live.get(), exact.get(), held.get() })
            engine->process (input.left.data(), input.right.data(), output.left.data(), output.right.data(), kBlock);
    }

    KnobCrossfade fade;
    fade.prepare (kRate, kBlock);
    int snapshots = 0;
    int shadowFrames = 0;
    bool heardFade = false;
    bool correctBlend = true;
    bool exactOutsideFade = true;

    for (int block = 0; block < 8; ++block)
    {
        const auto& values = block == 0 || block >= 5 ? turned : block == 1 ? skipped : defaults;
        const bool enabled = block < 5 || block == 7;
        const bool changed = fade.update (*live, *shadow, values.data(), kBeatMs, enabled,
                                          [&] { ++snapshots; });
        const bool committed = block == 0 || block == 3 || block == 6;
        check (changed == committed, info.key, "coalesces updates until the current fade ends");
        if (block == 3)
            exact->snapshotTo (*held);
        if (committed)
            exact->update (values.data(), kBeatMs);

        const Stereo input = signal.next();
        Stereo actual = input;
        Stereo reference;
        exact->process (input.left.data(), input.right.data(), reference.left.data(), reference.right.data(), kBlock);
        fade.render (actual.left.data(), actual.right.data(), kBlock,
                     [&] (float* left, float* right, int frames) {
                         renderInPlace (*live, left, right, frames);
                     },
                     [&] (float* left, float* right, int frames) {
                         renderInPlace (*shadow, left, right, frames);
                         shadowFrames += frames;
                     });

        Stereo old;
        const int fadeOffset = (block < 3 ? block : block < 6 ? block - 3 : 3) * kBlock;
        const int fadeFrames = std::clamp (kFade - fadeOffset, 0, kBlock);
        if (fadeFrames > 0)
            held->process (input.left.data(), input.right.data(), old.left.data(), old.right.data(), fadeFrames);

        for (int i = 0; i < kBlock; ++i)
        {
            const auto frame = (std::size_t) i;
            const bool exactFrame = equal (actual.left[frame], reference.left[frame])
                                    && equal (actual.right[frame], reference.right[frame]);
            const int position = fadeOffset + i;
            if (position < kFade - 1)
            {
                const double weight = 0.5 + 0.5 * std::cos (kPi * position / (kFade - 1));
                const auto mixed = [weight] (float from, float to) { return weight * from + (1.0 - weight) * to; };
                correctBlend &= std::abs (actual.left[frame] - mixed (old.left[frame], reference.left[frame])) < 2e-7
                                && std::abs (actual.right[frame] - mixed (old.right[frame], reference.right[frame])) < 2e-7;
                heardFade |= ! exactFrame;
            }
            else
                exactOutsideFade &= exactFrame;
        }
    }

    check (correctBlend, info.key, "fades from the live history, not a fresh instance");
    check (exactOutsideFade, info.key, "bit-exact at handoff and when disabled");
    check (snapshots == 2 && shadowFrames == 2 * kFade && ! fade.active(), info.key,
           "disabling lets the current fade finish without starting another");
    return heardFade;
}
} // namespace

int main()
{
    EngineContext context { kRate };

    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        bool heardFade = false;
        for (int index = 0; index < getEffectCount (unit); ++index)
            heardFade |= testEffect (context, unit, index);
        check (heardFade, getUnitName (unit), "crossfades change the output while turning");
    }

    std::printf ("%s\n", failures == 0 ? "depop_test: PASS" : "depop_test: FAIL");
    return failures == 0 ? 0 : 1;
}
