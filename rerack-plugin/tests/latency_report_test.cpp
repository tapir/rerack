// The latency the plan reports is the longest path an impulse takes, across rates, islands, merges
// and cells folded into an island.
#include "chain_rig.h"

#include "chain_plan_fixtures.h"
#include "Resampler.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

namespace
{
constexpr int kAt = 1000;
constexpr int kLength = 6000;

int resamplerLatency (double hostRate, double deviceRate, int deviceLatency)
{
    Resampler resampler;
    resampler.prepare (hostRate, deviceRate, kMaxBlock, deviceLatency, rigConverters);
    return resampler.getLatencySamples();
}

// The frame of the loudest sample, after the impulse's own position.
int peakFrame (const Signal& signal)
{
    int peak = 0;
    float loudest = 0.0f;

    for (int i = 0; i < (int) signal.left.size(); ++i)
        if (std::abs (signal.left[(std::size_t) i]) > loudest)
        {
            loudest = std::abs (signal.left[(std::size_t) i]);
            peak = i;
        }

    return peak - kAt;
}

double worstDifference (const Signal& a, const Signal& b)
{
    double worst = 0.0;

    for (std::size_t i = 0; i < a.left.size(); ++i)
        worst = std::max ({ worst, std::abs ((double) a.left[i] - b.left[i]),
                            std::abs ((double) a.right[i] - b.right[i]) });

    return worst;
}

using Block = chain_fixtures::Fixture;
const Block kShifter = chain_fixtures::shifter();
const Block kReverb = chain_fixtures::reverb();
const Block kChorus = chain_fixtures::chorus();
const Block kPhaser = chain_fixtures::phaser();
const Block kRoom = chain_fixtures::room();
const Block kHall = chain_fixtures::hall();

// In, the blocks in a row, then Out.
ChainGraph chainOf (const std::vector<Block>& blocks)
{
    ChainGraph graph;
    int from = kInputCell;

    for (std::size_t i = 0; i < blocks.size(); ++i)
    {
        const int cell = cellIndex (1, 1 + (int) i);
        graph.place (cell, blocks[i].unit, blocks[i].effect);
        graph.toggleCable (from, cell);
        from = cell;
    }

    graph.toggleCable (from, kOutputCell);
    return graph;
}

// Mix 0 % on every block, so what comes out is the dry path's own timing.
void dryOnly (Rig& rig)
{
    rig.setStrips (0.0);
}

void testChains()
{
    const struct
    {
        const char* label;
        std::vector<Block> blocks;
        std::vector<double> rates;
    } chains[] = {
        { "shifter into reverb", { kShifter, kReverb }, { 44100.0, 48000.0, 96000.0 } },
        { "reverb into shifter into room", { kReverb, kShifter, kRoom },
          { 44100.0, 48000.0, 96000.0 } },
        { "shifter into chorus into reverb", { kShifter, kChorus, kReverb },
          { 44100.0, 48000.0, 96000.0 } },
        { "room into shifter", { kRoom, kShifter }, { 176400.0, 192000.0 } },
        { "four units in a row", { kReverb, kShifter, kRoom, kChorus }, { 48000.0, 192000.0 } },
    };

    for (const auto& chain : chains)
        for (const double rate : chain.rates)
        {
            Rig rig;
            check (rig.prepare (chainOf (chain.blocks), rate, kMaxBlock),
                   "the chain plan prepares");
            dryOnly (rig);

            Signal signal = impulse (kLength, kAt, 0.5f);
            rig.run (signal, kMaxBlock);

            const int latency = rig.plan.latency();
            Signal expected (kLength);
            expected.left[(std::size_t) (kAt + latency)] =
                expected.right[(std::size_t) (kAt + latency)] = 0.5f;

            std::printf ("  %s at %.0f: latency %d, peak %d\n", chain.label, rate, latency,
                         peakFrame (signal));
            check (peakFrame (signal) == latency && worstDifference (signal, expected) < 1.0e-6,
                   "an impulse through a chain of units lands on the reported latency");
        }
}

void testSummedLatency()
{
    const int shifter = kShifter.effect;
    const int reverb = kReverb.effect;

    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        Rig rig;
        check (rig.prepare (chainOf ({ kShifter, kReverb }), rate, kMaxBlock), "the plan prepares");

        const int expected =
            resamplerLatency (rate, getUnitDeviceRate (kShifter.unit, rate),
                              getUnitDeviceLatency (kShifter.unit, shifter, rate))
            + resamplerLatency (rate, getUnitDeviceRate (kReverb.unit, rate),
                                getUnitDeviceLatency (kReverb.unit, reverb, rate));
        std::printf ("  shifter into reverb at %.0f: %d, the two conversions add to %d\n", rate,
                     rig.plan.latency(), expected);
        check (rig.plan.latency() == expected,
               "an island that feeds another reports the latency of its blocks");
    }
}

void testMerges()
{
    // A path around the chain, and a second chain of another rate beside it, wait for the longest.
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        ChainGraph both = chainOf ({ kShifter, kReverb });
        check (both.toggleCable (kInputCell, kOutputCell), "In reaches Out around the chain");

        Rig chain, merged;
        check (chain.prepare (chainOf ({ kShifter, kReverb }), rate, kMaxBlock)
                   && merged.prepare (both, rate, kMaxBlock),
               "the merge plans prepare");
        dryOnly (chain);
        dryOnly (merged);
        check (merged.plan.latency() == chain.plan.latency(), "the merge adds no latency");

        Signal alone = impulse (kLength, kAt, 0.5f);
        Signal around = alone;
        chain.run (alone, kMaxBlock);
        merged.run (around, kMaxBlock);

        Signal direct = around;
        for (std::size_t i = 0; i < direct.left.size(); ++i)
        {
            direct.left[i] -= alone.left[i];
            direct.right[i] -= alone.right[i];
        }

        std::printf ("  merge at %.0f: latency %d, direct path peak %d\n", rate,
                     merged.plan.latency(), peakFrame (direct));
        check (peakFrame (direct) == merged.plan.latency()
                   && std::abs (direct.left[(std::size_t) (kAt + merged.plan.latency())] - 0.5f)
                          < 1.0e-6f,
               "the path around the chain waits for it");
    }

    for (const Block& branch : { kShifter, kChorus })
        for (const double rate : { 44100.0, 48000.0, 96000.0 })
        {
            const int first = cellIndex (1, 1);
            const int second = cellIndex (2, 1);
            const int third = cellIndex (2, 2);
            ChainGraph graph;
            graph.place (first, branch.unit, branch.effect);
            graph.place (second, kReverb.unit, kReverb.effect);
            graph.place (third, kShifter.unit, kShifter.effect);
            graph.toggleCable (kInputCell, first);
            graph.toggleCable (first, kOutputCell);
            graph.toggleCable (kInputCell, second);
            graph.toggleCable (second, third);
            graph.toggleCable (third, kOutputCell);

            for (int muted = 0; muted < 2; ++muted)
            {
                Rig rig;
                check (rig.prepare (graph, rate, kMaxBlock), "the side by side plan prepares");
                dryOnly (rig);

                for (ChainPlan::Block& block : rig.plan.blocks())
                    if ((block.cell == first) == (muted == 1))
                    {
                        for (auto& side : block.strip.channels)
                            side.outputDb = kStripOutputMin;
                        block.setStripTargets (false);
                    }

                Signal signal = impulse (kLength, kAt, 0.5f);
                rig.run (signal, kMaxBlock);
                std::printf ("  side by side at %.0f, %s: latency %d, peak %d\n", rate,
                             muted == 1 ? "short path muted" : "long path muted", rig.plan.latency(),
                             peakFrame (signal));
                check (peakFrame (signal) == rig.plan.latency(),
                       "each parallel arm reaches the same reported sample, even in one domain");
            }
        }
}

void testFoldedCell()
{
    // A cell patched between two blocks of one island: its plain wires add no frames, and the
    // block behind it renders after the block in front whichever cell comes first.
    const int reverb = kReverb.effect;
    const int front = cellIndex (2, 5);
    const int patch = cellIndex (1, 4);
    const int back = cellIndex (0, 2);

    for (const double rate : { 44100.0, 48000.0 })
    {
        ChainGraph graph;
        graph.place (front, kReverb.unit, reverb);
        graph.place (back, kReverb.unit, reverb);
        graph.toggleCable (kInputCell, front);
        graph.toggleCable (front, patch);
        graph.toggleCable (patch, back);
        graph.toggleCable (back, kOutputCell);

        Rig rig;
        check (rig.prepare (graph, rate, kMaxBlock), "the patched plan prepares");
        dryOnly (rig);

        Signal signal = impulse (kLength, kAt, 0.5f);
        rig.run (signal, kMaxBlock);

        const int expected = resamplerLatency (rate, getUnitDeviceRate (kReverb.unit, rate),
                                                2 * getUnitDeviceLatency (kReverb.unit, reverb, rate));
        std::printf ("  patched cell at %.0f: latency %d, peak %d\n", rate, rig.plan.latency(),
                     peakFrame (signal));
        check (rig.plan.latency() == expected && peakFrame (signal) == expected,
               "both blocks of a patched cell are part of the reported path");
    }

    ChainGraph plain;
    const int phaser = kPhaser.effect;
    plain.place (front, kPhaser.unit, phaser);
    plain.place (back, kPhaser.unit, phaser);
    plain.toggleCable (kInputCell, front);
    plain.toggleCable (front, patch);
    plain.toggleCable (patch, back);
    plain.toggleCable (back, kOutputCell);

    const int delay = 2 * getUnitDeviceLatency (kPhaser.unit, phaser, 44100.0);
    const Signal reference = impulse (kLength, kAt + delay, 0.5f);

    for (const int size : { 1, 64, kMaxBlock })
    {
        Rig rig;
        check (rig.prepare (plain, 44100.0, kMaxBlock), "the plain patched plan prepares");
        dryOnly (rig);

        Signal signal = impulse (kLength, kAt, 0.5f);
        rig.run (signal, size);
        check (rig.plan.latency() == delay && worstDifference (signal, reference) == 0.0,
               "the block behind a patched cell renders after the one in front");
    }
}

void testHostPath()
{
    // Plain wires through cells that touch no block add no frames of their own.
    const int chorus = kChorus.effect;
    const int before = cellIndex (3, 1);
    const int block = cellIndex (1, 3);
    const int after = cellIndex (3, 8);

    for (const double rate : { 44100.0, 96000.0 })
    {
        ChainGraph graph;
        graph.place (block, kChorus.unit, chorus);
        graph.toggleCable (kInputCell, before);
        graph.toggleCable (before, block);
        graph.toggleCable (block, after);
        graph.toggleCable (after, kOutputCell);

        Rig rig;
        check (rig.prepare (graph, rate, kMaxBlock), "the host path plan prepares");
        dryOnly (rig);

        Signal signal = impulse (kLength, kAt, 0.5f);
        rig.run (signal, kMaxBlock);

        const int expected =
            resamplerLatency (rate, getUnitDeviceRate (kChorus.unit, rate),
                              getUnitDeviceLatency (kChorus.unit, chorus, rate));
        std::printf ("  host path at %.0f: latency %d, peak %d\n", rate, rig.plan.latency(),
                     peakFrame (signal));
        check (rig.plan.latency() == expected && peakFrame (signal) == expected,
               "plain wires between cells are part of the reported path only through the block");
    }
}

void testHardwareDryOffset()
{
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
    {
        Rig rig;
        check (rig.prepare (chainOf ({ kShifter, kHall }), rate, kMaxBlock),
               "the delayed dry plan prepares");
        dryOnly (rig);

        Signal signal = impulse (kLength, kAt, 0.5f);
        rig.run (signal, kMaxBlock);

        check (peakFrame (signal) == rig.plan.latency(),
               "hardware dry offsets do not leak into the plugin strip");
    }
}

void testNativeMix (int unit, int effect)
{
    const double rate = getUnitDeviceRate (unit, 48000.0);
    const auto& info = getEffectInfo (unit, effect);
    const auto& wet = info.deviceLatency;
    const int latency = std::max (wet[0], wet[1]);
    Rig rig;
    if (! rig.prepare (chainOf ({ { unit, effect } }), rate, kMaxBlock))
    {
        check (false, info.key);
        return;
    }
    rig.setStrips (50.0);
    Signal input (kLength), raw (kLength), expected (kLength);
    for (std::size_t i = 0; i < input.left.size(); ++i)
    {
        input.left[i] = (float) std::sin (0.137 * (double) i) * 0.387f;
        input.right[i] = (float) std::cos (0.051 * (double) i) * 0.2f;
    }

    // The shadow has the same initial state as the active DSP, without the strip.
    for (int i = 0; i < kLength; i += 97)
        rig.shadows.front()->process (input.left.data() + i, input.right.data() + i,
                                      raw.left.data() + i, raw.right.data() + i,
                                      std::min (97, kLength - i));

    const float sign = getDevice (unit).invertDry ? -1.0f : 1.0f;
    for (int channel = 0; channel < 2; ++channel)
    {
        auto& output = channel ? expected.right : expected.left;
        const auto& dry = channel ? input.right : input.left;
        const auto& dsp = channel ? raw.right : raw.left;
        const auto delay = (std::size_t) (latency - wet[channel]);
        for (std::size_t i = 0; i < output.size(); ++i)
        {
            const float a = i >= (std::size_t) latency ? dry[i - (std::size_t) latency] : 0.0f;
            const float b = i >= delay ? sign * dsp[i - delay] : 0.0f;
            output[i] = 0.70710678f * a + 0.70710678f * b;
        }
    }

    rig.run (input, 97);
    check (rig.plan.latency() == latency && worstDifference (expected, input) < 1e-6, info.key);
}

void testFixedAndBypass()
{
    constexpr int lookahead = 72;
    for (const int padding : { 0, 1, lookahead - 1, lookahead, 960 })
    {
        Rig rig;
        check (rig.prepare (chainOf ({ kShifter }), 48000, kMaxBlock), "fixed plan prepares");
        dryOnly (rig);
        ChainPlan& plan = rig.plan;
        const int base = plan.graphLatency();
        plan.padTo (base + padding);
        for (const int limit : { lookahead, 0, lookahead })
        {
            plan.setLookahead (limit);
            const int total = base + std::max (padding, limit);
            check (plan.latency() + limit == total, "lookahead uses the remaining padding first");
            Signal signal = impulse (kLength, kAt, 0.125f);
            Signal master = signal;
            plan.delayDry (master.left.data(), master.right.data(), kLength);
            rig.run (signal, 73);
            const auto expected = impulse (kLength, kAt + total - limit, 0.125f);
            check (worstDifference (expected, master) == 0.0
                       && worstDifference (expected, signal) < 1e-6,
                   "both sides of master Mix arrive together before the limiter");
        }
    }

    ChainPlan a, b;
    for (auto* plan : { &a, &b })
    {
        check (plan->build (ChainGraph::makeDefault(), 48000, 256, {}), "plain plan prepares");
        plan->padTo (960);
    }
    Signal padded (1300);
    std::fill (padded.left.begin(), padded.left.end(), 0.25f);
    Signal dry = padded;
    a.process (padded.left.data(), padded.right.data(), 1177);
    a.delayDry (dry.left.data(), dry.right.data(), 1177);
    b.takeHistory (a);
    b.process (padded.left.data() + 1177, padded.right.data() + 1177, 123);
    b.delayDry (dry.left.data() + 1177, dry.right.data() + 1177, 123);
    check (std::all_of (padded.left.begin() + 960, padded.left.end(), [] (float x) { return x == 0.25f; })
               && dry.left == padded.left, "fixed padding and master dry stay filled on compatible swaps");

    ChainPlan* previous = nullptr;
    int position = 0;
    for (int history : { 700, 500, 1400, 500 })
    {
        ChainPlan* plan = previous == &a ? &b : &a;
        plan->padTo (390);
        plan->prepareBypass (history, kMaxBlock);
        if (previous)
            plan->takeHistory (*previous);
        previous = plan;
        for (int n : { 1, 73, 257, 201, 207, 111 })
        {
            Signal input (n);
            for (int i = 0; i < n; ++i)
            {
                input.left[(std::size_t) i] = (float) (position + i + 1);
                input.right[(std::size_t) i] = -input.left[(std::size_t) i];
            }
            plan->captureInput (input.left.data(), input.right.data(), n);
            plan->readBypass (input.left.data(), input.right.data(), n, lookahead);
            for (int i = 0; i < n; ++i)
            {
                const float value = (float) std::max (0, ++position - 390 - lookahead);
                check (input.left[(std::size_t) i] == value && input.right[(std::size_t) i] == -value,
                       "bypass keeps both channels across history wraps, growth and plan swaps");
            }
        }
    }
}

void testNeverLate()
{
    const Block kinds[] = { kShifter, kReverb, kRoom, kChorus, kPhaser };
    const double rates[] = { 44100.0, 48000.0, 96000.0 };
    int graphs = 0;
    int exact = 0;

    for (unsigned seed = 0; seed < 120; ++seed)
    {
        std::mt19937 random (seed);
        const double rate = rates[random() % 3];

        std::vector<int> pool;
        for (int cell = cellIndex (0, 1); cell < cellIndex (3, 9); ++cell)
            if (cell != kInputCell && cell != kOutputCell)
                pool.push_back (cell);

        std::shuffle (pool.begin(), pool.end(), random);

        const int blocks = 1 + (int) (random() % 4);
        const int patches = (int) (random() % 3);
        ChainGraph graph;
        std::vector<int> order;

        for (int i = 0; i < blocks + patches; ++i)
        {
            const int cell = pool[(std::size_t) i];
            if (i < blocks)
            {
                const Block& kind = kinds[random() % 5];
                graph.place (cell, kind.unit, kind.effect);
                if (random() % 4 == 0)
                    graph.setBypass (cell, true);
            }

            order.push_back (cell);
        }

        std::shuffle (order.begin(), order.end(), random);
        order.insert (order.begin(), kInputCell);
        order.push_back (kOutputCell);

        for (std::size_t i = 0; i + 1 < order.size(); ++i)
            graph.toggleCable (order[i], order[i + 1]);

        for (std::size_t i = 0; i + 2 < order.size(); ++i)
            if (random() % 4 == 0)
                graph.toggleCable (order[i], order[i + 2]);

        Rig rig;
        if (! rig.prepare (graph, rate, kMaxBlock))
            continue;

        dryOnly (rig);

        int level = 0;
        for (ChainPlan::Block& block : rig.plan.blocks())
        {
            ++level;
            for (auto& side : block.strip.channels)
                side.outputDb = -1.7 * (double) level;
            block.setStripTargets (false);
        }

        Signal signal = impulse (kLength + 2000, kAt, 0.5f);
        rig.run (signal, kMaxBlock);
        ++graphs;

        const std::size_t at = (std::size_t) (kAt + rig.plan.latency());
        Signal expected ((int) signal.left.size());
        if (at < signal.left.size() && signal.left[at] > 0.0f && signal.right[at] > 0.0f)
        {
            expected.left[at] = signal.left[at];
            expected.right[at] = signal.right[at];
            if (worstDifference (expected, signal) < 1e-6)
                ++exact;
        }
    }

    std::printf ("  random patches: %d graphs, %d exact\n", graphs, exact);
    check (graphs == 120 && exact == graphs, "both channels arrive only on the reported sample");
}
} // namespace

int main()
{
    std::printf ("Native dry/wet alignment\n");
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
            testNativeMix (unit, effect);

    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        std::printf ("%s converters\n", mode == ConverterMode::studio ? "Studio" : "Live");

        std::printf ("Chains\n");
        testChains();
        testSummedLatency();

        std::printf ("Merges\n");
        testMerges();

        std::printf ("Cells and wires\n");
        testFoldedCell();
        testHostPath();
        testHardwareDryOffset();
        testFixedAndBypass();

        std::printf ("Random patches\n");
        testNeverLate();
    }

    std::printf ("%s\n", failures == 0 ? "latency_report_test: PASS" : "latency_report_test: FAIL");
    return failures == 0 ? 0 : 1;
}
