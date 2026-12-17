// A host that stops and starts the plugin resets it. At the rate and block size the plan was built
// for that must not step a ringing island; the output guard's reset of the plan still clears it.
#include "HostReset.h"
#include "chain_rig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 512;
constexpr int kFrames = 96 * kBlock;
constexpr int kResetBlock = 56; // 0.6 s in, a tail after the half second of noise

ChainGraph single (int unit, const char* key)
{
    ChainGraph graph;
    const int cell = cellIndex (1, 1);
    graph.place (cell, unit, findEffect (unit, key));
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);
    return graph;
}

enum class Reset
{
    none,
    host, // what the plugin does at the rate and block size the plan was built for
    guard // the output guard's own reset of the plan
};

// Half a second of noise through the effect, then silence, with a reset in the tail.
Signal render (int unit, const char* key, Reset reset)
{
    Rig rig;
    Signal out (kFrames);
    if (! rig.prepare (single (unit, key), kRate, kBlock))
        return out;

    rig.setStrips (100.0);

    std::mt19937 random (9);
    for (int i = 0; i < 24000; ++i)
    {
        out.left[(std::size_t) i] = 0.5f * ((float) (random() >> 8) / 8388608.0f - 1.0f);
        out.right[(std::size_t) i] = 0.5f * ((float) (random() >> 8) / 8388608.0f - 1.0f);
    }

    for (int block = 0; block < kFrames / kBlock; ++block)
    {
        if (block == kResetBlock)
        {
            if (reset == Reset::guard || (reset == Reset::host && ! resetKeepsPlan (kRate, kBlock, kRate, kBlock)))
                rig.plan.reset();
        }

        rig.plan.process (out.left.data() + block * kBlock, out.right.data() + block * kBlock, kBlock);
    }

    return out;
}

// The largest sample the reset moved, against the run that had none.
double deviation (const Signal& run, const Signal& straight)
{
    double largest = 0.0;
    for (std::size_t i = 0; i < straight.left.size(); ++i)
        largest = std::max ({ largest, (double) std::fabs (run.left[i] - straight.left[i]),
                              (double) std::fabs (run.right[i] - straight.right[i]) });

    return largest;
}
} // namespace

int main()
{
    check (resetKeepsPlan (48000.0, 512, 48000.0, 512), "a reset at the built rate and size keeps the plan");
    check (! resetKeepsPlan (48000.0, 512, 44100.0, 512), "a new rate builds the plan again");
    check (! resetKeepsPlan (48000.0, 512, 48000.0, 256), "a new block size builds the plan again");

    struct Tail { int unit; const char* key; };
    const Tail tails[] = { RESET_TEST_EFFECTS };
    for (const auto& [unit, key] : tails)
    {
        check (getUnitDeviceRate (unit, kRate) != kRate, "the tail includes converter history");
        const Signal straight = render (unit, key, Reset::none);
        const Signal kept = render (unit, key, Reset::host);
        const Signal guarded = render (unit, key, Reset::guard);

        const double guardedMoved = deviation (guarded, straight);
        std::printf ("  %-18s a reset moves the output by %.4f at the output guard, %.4f at the host\n", key,
                     guardedMoved, deviation (kept, straight));

        check (kept.left == straight.left && kept.right == straight.right,
               "a host reset carries the tail on as if nothing happened");
        check (guardedMoved > 0.01, "the output guard's reset of the plan still clears it");
    }

    if (failures != 0)
    {
        std::printf ("host_reset_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("host_reset_test: PASS\n");
    return 0;
}
