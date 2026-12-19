#include "chain_rig.h"
#include "MasterSection.h"

#include <random>

namespace
{
constexpr int a = 11, b = 12, c = 13;

void testJunctions()
{
    std::mt19937 rng (42);
    constexpr std::array<int, 9> order { kInputCell, a, b, 4, c, 5, 6, 7, kOutputCell };
    for (int trial = 0; trial < 2500; ++trial)
    {
        ChainGraph graph;
        std::array<std::array<float, 2>, kGridCells> values {};
        values[kInputCell] = { 0.125f, -0.5f };
        for (std::size_t i = 0; i < order.size(); ++i)
            for (std::size_t j = i + 1; j < order.size(); ++j)
            {
                if (rng() % 3 != 0 && j != i + 1)
                    continue;
                check (graph.setConnected (order[i], order[j], true),
                       "a forward plain stereo cable is legal");
                const auto& from = values[(std::size_t) order[i]];
                auto& to = values[(std::size_t) order[j]];
                to[0] += from[0];
                to[1] += from[1];
            }
        ChainPlan plan;
        check (plan.build (graph, 48000, 13, {}) && plan.latency() == 0,
               "plain cables add no latency");
        auto pair = values[kInputCell];
        plan.process (&pair[0], &pair[1], 1);
        check (pair == values[kOutputCell],
               "every plain cable adds both stereo channels at unity");
    }
}

void testBypass()
{
    ChainGraph graph;
    check (graph.place (a, 0, 0), "place a block to bypass");
    check (graph.setBypass (a, true) && graph.setWetMode (a, RR_MODE_SWAP),
           "a bypassed block keeps a wet mode");
    check (graph.toggleCable (kInputCell, a) && graph.toggleCable (a, b)
               && graph.toggleCable (b, kOutputCell),
           "the bypassed block sits on a plain stereo path");
    check (graph.onSignalPath (a), "the bypassed block stays on the signal path");
    Rig rig;
    check (rig.prepare (graph, 48000, 64) && rig.plan.latency() == 0,
           "bypass needs no converters");
    Signal signal (261);
    signal.left[5] = 1.0f;
    signal.right[129] = -0.5f;
    rig.run (signal, 81);
    Signal expected (261);
    expected.left[5] = 1.0f;
    expected.right[129] = -0.5f;
    check (signal.left == expected.left && signal.right == expected.right,
           "bypass and empty junctions pass stereo untouched and ignore wet mode");
}

void testMaster()
{
    ChainGraph graph;
    graph.setConnected (kInputCell, kOutputCell, true);
    ChainPlan plan;
    check (plan.build (graph, 48000, 29, {}), "plain master plan builds");
    plan.padTo (17);
    MasterSection master;
    master.prepare (48000, 31);
    StereoStrip strip;
    strip.channels[0].inputDb = 6.0;
    strip.channels[0].mix = 0.0;
    strip.channels[1].outputDb = -6.0;
    master.setSettings (strip, false);
    Signal signal (201);
    signal.left[99] = 0.25f;
    signal.right[25] = 0.75f;
    MeterSide meter;
    master.process (&plan, signal.left.data(), signal.right.data(), 201, meter);
    const float dryGain = stripGains (strip.channels[0]).input;
    const float wetGain = stripGains (strip.channels[1]).wet;
    Signal expected (201);
    expected.left[(std::size_t) (99 + 17)] = 0.25f * dryGain;
    expected.right[(std::size_t) (25 + 17)] = 0.75f * wetGain;
    check (signal.left == expected.left && signal.right == expected.right,
           "master dry L and plain stereo wet R align with distinct gains while linked");
    check (meter.take (0) == 0.25f * stripGains (strip.channels[0]).input
               && meter.take (1) == 0.75f * stripGains (strip.channels[1]).input,
           "input meter follows both input gains");

    strip = StereoStrip {};
    master.setSettings (strip, false);
    strip.channels[1].outputDb = kStripOutputMin;
    master.setSettings (strip, true);
    Signal ramp (600);
    std::fill (ramp.left.begin(), ramp.left.end(), 0.5f);
    std::fill (ramp.right.begin(), ramp.right.end(), 0.25f);
    master.process (&plan, ramp.left.data(), ramp.right.data(), 600, meter);
    check (ramp.right[100] > ramp.right[200] && ramp.right[200] > 0.0f && ramp.right[479] == 0.0f
               && std::all_of (ramp.left.begin() + 17, ramp.left.end(),
                               [] (float v) { return v == 0.5f; }),
           "right automation glides for 10 ms without changing left or obeying the editor link");
}

void testRejoin (int unit, double rate)
{
    ChainGraph graph;
    graph.place (a, unit, 0);
    graph.toggleCable (kInputCell, a);
    graph.toggleCable (a, kOutputCell);
    graph.toggleCable (kInputCell, kOutputCell);
    Rig rig;
    if (! rig.prepare (graph, rate, kMaxBlock))
    {
        check (false, "parallel rate plan prepares");
        return;
    }
    rig.setStrips (0.0);
    const int latency = rig.plan.latency();
    constexpr int at = 9000;
    Signal signal (latency + at + 1024);
    signal.left[at] = 0.125f;
    signal.right[at] = -0.75f;
    rig.run (signal, 73);
    Signal expected (latency + at + 1024);
    expected.left[(std::size_t) (latency + at)] = 0.25f;
    expected.right[(std::size_t) (latency + at)] = -1.5f;
    double error = 0.0;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
    {
        error = std::max (error, std::abs ((double) signal.left[i] - expected.left[i]));
        error = std::max (error, std::abs ((double) signal.right[i] - expected.right[i]));
    }
    check (error < 0.002, "direct and rate-converted dry paths align on both channels");
}

void testIsland (int unit, int next, double rate)
{
    ChainGraph graph;
    graph.place (a, unit, 0);
    graph.place (b, next, 0);
    graph.toggleCable (kInputCell, a);
    graph.toggleCable (a, b);
    graph.toggleCable (b, kOutputCell);
    graph.setWetMode (a, RR_MODE_SWAP);
    graph.setWetMode (b, RR_MODE_LEFT);
    Rig rig;
    if (! rig.prepare (graph, rate, kMaxBlock))
    {
        check (false, "split rate plan prepares");
        return;
    }
    rig.setStrips (0.0);
    for (auto& block : rig.plan.blocks())
    {
        auto& live = block.strip.channels[0];
        auto& other = block.strip.channels[1];
        live.inputDb = -3.0;
        live.trimDb = 4.0;
        live.outputDb = 3.0;
        other.outputDb = kStripOutputMin;
        block.setStripTargets (false);
    }
    Signal signal (8192);
    signal.left[1024] = 0.25f;
    signal.right[47] = -0.375f;
    rig.run (signal, 67);
    double sum = 0.0, early = 0.0;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
    {
        sum += static_cast<double> (signal.left[i]);
        if (i < 700)
            early += std::abs (static_cast<double> (signal.left[i]));
    }
    check (early == 0.0 && std::abs (sum - 0.25) < 0.002
               && std::all_of (signal.right.begin(), signal.right.end(),
                               [] (float v) { return v == 0.0f; }),
           "plain stereo cables carry the live lane at unity through both strips and conversions "
           "without leaking the muted lane");
}
} // namespace

int main()
{
    testJunctions();
    testBypass();
    testMaster();
    for (double rate : { 44100.0, 48000.0, 88200.0, 96000.0 })
        for (int unit = 0; unit < kUnitCount; ++unit)
        {
            testRejoin (unit, rate);
            testIsland (unit, unit, rate);
            testIsland (unit, (unit + 1) % kUnitCount, rate);
        }
    std::printf ("stereo_routing_test: %d failures\n", failures);
    return failures != 0;
}
