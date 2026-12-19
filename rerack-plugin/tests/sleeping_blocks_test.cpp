#include "sleep_checks.h"

#include <chrono>

namespace
{
void testWindows()
{
    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        const auto& device = getDevice (unit);
        check (getUnitSilence (unit) == std::ldexp (1.0f, 1 - device.resolutionBits),
               "silence is the least significant bit of the unit's word");
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const double rate = getUnitDeviceRate (unit, kRate);
            const int window = getBlockSleepFrames (unit, effect, rate);
            check (window == getEffectInfo (unit, effect).engine->sleepFrames (rate) && window >= 0,
                   "the library supplies the idle window");
        }
    }
}

template <std::size_t N>
ChainGraph serial (const Kind (&kinds)[N], int count)
{
    ChainGraph graph;
    int from = kInputCell;
    for (int i = 0; i < count; ++i)
    {
        const Kind& kind = kinds[(std::size_t) i % N];
        const int cell = cellIndex (1 + i / 8, 1 + i % 8);
        graph.place (cell, kind.unit, findEffect (kind.unit, kind.key));
        graph.toggleCable (from, cell);
        from = cell;
    }
    graph.toggleCable (from, kOutputCell);
    return graph;
}

void testIslandRest()
{
    // An island whose blocks all rest and whose inputs stay exactly zero skips its conversions, and
    // plays what it would have played running them: zeros, with every clock where it was.
    const Kind kinds[] = { ISLAND_TEST_EFFECTS };
    const ChainGraph graph = serial (kinds, (int) std::size (kinds));

    const int sizes[] = { 1, 3, 17, 64, 255, 256, 257, 63, 511 };
    const std::vector<double> rates =
        kSanitized ? std::vector<double>{ 44100.0 }
                   : std::vector<double>{ 44100.0, 48000.0, 88200.0, 96000.0 };

    for (const double rate : rates)
    {
        Rig skipping, running;
        check (skipping.prepare (graph, rate, 512) && running.prepare (graph, rate, 512),
               "the plans prepare");
        skipping.setStrips (40.0);
        running.setStrips (40.0);
        restAfter (skipping, 4096);
        restAfter (running, 4096);
        running.plan.restIslands = false;

        // Bursts with silences of different lengths between them, the second shorter than the
        // islands' memory, in odd blocks.
        const int silences[] = { (int) (1.4 * rate), (int) (0.9 * rate), (int) (1.6 * rate), 3000,
                                 (int) (1.4 * rate) };
        int total = 0;
        for (const int silence : silences)
            total += 2500 + silence;

        Signal x (total);
        int at = 0;
        unsigned seed = 11;
        for (const int silence : silences)
        {
            const Signal burst = noiseBurst (2500, seed++, 0.3f);
            std::copy (burst.left.begin(), burst.left.end(), x.left.begin() + at);
            std::copy (burst.right.begin(), burst.right.end(), x.right.begin() + at);
            at += 2500 + silence;
        }

        Signal a = x, b = x;
        int position = 0;
        int resting = 0;
        int mostResting = 0;

        for (std::size_t i = 0; position < total; ++i)
        {
            const int size = std::min (sizes[i % 9], total - position);
            skipping.plan.process (a.left.data() + position, a.right.data() + position, size);
            running.plan.process (b.left.data() + position, b.right.data() + position, size);
            position += size;
            resting += skipping.plan.restingIslands() > 0 ? size : 0;
            mostResting = std::max (mostResting, skipping.plan.restingIslands());
            check (running.plan.restingIslands() == 0,
                   "an island that is told not to rest never does");
        }

        std::printf ("  islands at %.0f: up to %d rest, one did for %d of %d frames, worst "
                     "difference %.3g\n",
                     rate, mostResting, resting, total, worstDifference (a, b, 0, total));
        check (mostResting >= 2 && resting > total / 2, "islands rest through the long silences");
        check (worstDifference (a, b, 0, total) == 0.0,
               "an island that skips plays what one that runs does, to the bit");
    }
}

double nanosPerFrame (Rig& rig)
{
    Signal silence (kBlock);
    constexpr int kBlocks = 1000;
    double best = 1.0e30;

    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < kBlocks; ++i)
            rig.plan.process (silence.left.data(), silence.right.data(), kBlock);

        const auto elapsed = std::chrono::steady_clock::now() - begin;
        best = std::min (
            best, (double) std::chrono::duration_cast<std::chrono::nanoseconds> (elapsed).count()
                      / (double) (kBlocks * kBlock));
    }

    return best;
}

void testCost()
{
    const Kind kinds[] = { IDLE_TEST_EFFECTS };
    const ChainGraph graph = serial (kinds, 10);

    Rig running, resting;
    check (running.prepare (graph, kRate, kBlock) && resting.prepare (graph, kRate, kBlock),
           "the ten block plans prepare");
    neverRest (running);

    // Wait out the longest window the plan was given; under the sanitizers a short one is enough.
    if (kSanitized)
        restAfter (resting, 2 * kBlock);

    double waitSeconds = 0.0;
    for (const ChainPlan::Block& block : resting.plan.blocks())
        if (block.sleepAfter > 0)
            waitSeconds = std::max (waitSeconds, (double) block.sleepAfter / block.deviceRate);

    feed (resting, (int) std::ceil ((waitSeconds + 0.25) * kRate));

    int asleep = 0;
    for (const ChainPlan::Block& block : resting.plan.blocks())
        asleep += block.sleeping() ? 1 : 0;

    check (asleep == 10, "all ten blocks rest after their windows");

    if (! kSanitized)
    {
        const double before = nanosPerFrame (running);
        const double after = nanosPerFrame (resting);
        std::printf ("  ten blocks on silence at 48 kHz: %.0f ns per frame running, %.0f resting\n",
                     before, after);
        check (after < 0.25 * before,
               "ten resting blocks cost under a quarter of ten running ones");
    }
}
} // namespace

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        std::printf ("%s converters\n", mode == ConverterMode::studio ? "Studio" : "Live");

        std::printf ("Windows\n");
        testWindows();

        std::printf ("Islands\n");
        testIslandRest();
    }

    std::printf ("Cost\n");
    testCost();

    std::printf ("%s\n",
                 failures == 0 ? "sleeping_blocks_test: PASS" : "sleeping_blocks_test: FAIL");
    return failures == 0 ? 0 : 1;
}
