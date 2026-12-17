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
                const auto mask = static_cast<WireMask> (1 + rng() % 15);
                check (graph.setRoute (order[i], order[j], mask), "a forward bundle is legal");
                const auto& from = values[(std::size_t) order[i]];
                auto& to = values[(std::size_t) order[j]];
                if (mask & kWireLL) to[0] += from[0];
                if (mask & kWireLR) to[1] += from[0];
                if (mask & kWireRL) to[0] += from[1];
                if (mask & kWireRR) to[1] += from[1];
            }
        ChainPlan plan;
        check (plan.build (graph, 48000, 13, {}) && plan.latency() == 0, "plain pins add no latency");
        auto pair = values[kInputCell];
        plan.process (&pair[0], &pair[1], 1);
        check (pair == values[kOutputCell], "every wire adds only its own source at unity");
    }
}

void testBypass()
{
    ChainGraph graph;
    graph.place (a, 0, 0);
    graph.setBypass (a, true);
    graph.setRoute (kInputCell, a, kWireRL);
    graph.setRoute (a, b, kWireLL);
    graph.setRoute (b, kOutputCell, kWireLR | kWireLL);
    Rig rig;
    check (rig.prepare (graph, 48000, 64) && rig.plan.latency() == 0, "bypass needs no converters");
    Signal signal (261);
    signal.left[5] = 1.0f;
    signal.right[129] = -0.5f;
    rig.run (signal, 81);
    const auto expected = impulse (261, 129, -0.5f);
    check (signal.left == expected.left && signal.right == expected.right,
           "cross, bypass, empty junction and visible duplication preserve the selected lane");
    graph.setRoute (a, b, kWireRR);
    check (! graph.onSignalPath (a) && rig.prepare (graph, 48000, 64) && rig.plan.blocks().empty(),
           "incompatible pins through a bypass do not keep a processing path alive");
}

void testMaster()
{
    ChainGraph graph;
    graph.setRoute (kInputCell, kOutputCell, kWireLR | kWireRL);
    ChainPlan plan;
    check (plan.build (graph, 48000, 29, {}), "crossed master plan builds");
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
    const float gained = 0.25f * stripGains (strip.channels[0]).input;
    const float passed = gained * stripGains (strip.channels[1]).wet;
    check (signal.left == impulse (201, 116, gained).left && signal.right == impulse (201, 116, passed).right,
           "master dry L and crossed wet R align with distinct gains while linked");
    check (meter.take (0) == gained && meter.take (1) == 0.75f, "input meter follows both input gains");

    strip = StereoStrip {};
    master.setSettings (strip, false);
    strip.channels[1].outputDb = kStripOutputMin;
    master.setSettings (strip, true);
    Signal ramp (600);
    std::fill (ramp.left.begin(), ramp.left.end(), 0.5f);
    std::fill (ramp.right.begin(), ramp.right.end(), 0.25f);
    master.process (&plan, ramp.left.data(), ramp.right.data(), 600, meter);
    check (ramp.right[100] > ramp.right[200] && ramp.right[200] > 0.0f && ramp.right[479] == 0.0f
               && std::all_of (ramp.left.begin() + 17, ramp.left.end(), [] (float v) { return v == 0.25f; }),
           "right automation glides for 10 ms without changing left or obeying the editor link");
}

void testRejoin (int unit, double rate)
{
    ChainGraph graph;
    graph.place (a, unit, 0);
    graph.setRoute (kInputCell, a, kWireLL);
    graph.setRoute (a, kOutputCell, kWireLR);
    graph.setRoute (kInputCell, kOutputCell, kWireRL);
    Rig rig;
    if (! rig.prepare (graph, rate, kMaxBlock))
    {
        check (false, "parallel rate plan prepares");
        return;
    }
    rig.setStrips (0.0);
    const int latency = rig.plan.latency();
    Signal signal (latency + 2048);
    signal.left[256] = 0.125f;
    signal.right[256] = -0.75f;
    rig.run (signal, 73);
    check (signal.left == impulse (latency + 2048, latency + 256, -0.75f).left,
           "the direct lane is delayed to match the opposite rate-converted lane");
    check (std::abs (std::accumulate (signal.right.begin(), signal.right.end(), 0.0)
                     - 0.125) < 0.002,
           "the converted lane retains only its own signal");
}

void testIsland (int unit, int next, double rate)
{
    ChainGraph graph;
    graph.place (a, unit, 0);
    graph.place (b, next, 0);
    graph.setRoute (kInputCell, a, kWireRL);
    graph.setRoute (a, b, kWireLR);
    graph.setRoute (b, kOutputCell, kWireRL);
    Rig rig;
    if (! rig.prepare (graph, rate, kMaxBlock))
    {
        check (false, "split rate plan prepares");
        return;
    }
    rig.setStrips (0.0);
    for (auto& block : rig.plan.blocks())
    {
        auto& live = block.strip.channels[block.cell == a ? 0 : 1];
        auto& other = block.strip.channels[block.cell == a ? 1 : 0];
        live.inputDb = -3.0;
        live.trimDb = 4.0;
        live.outputDb = 3.0;
        other.outputDb = kStripOutputMin;
        block.setStripTargets (false);
    }
    Signal signal (8192);
    signal.left[47] = -0.375f;
    signal.right[1024] = 0.25f;
    rig.run (signal, 67);
    double sum = 0.0, early = 0.0;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
    {
        sum += static_cast<double> (signal.left[i]);
        if (i < 700) early += std::abs (static_cast<double> (signal.left[i]));
    }
    check (early == 0.0 && std::abs (sum - 0.25) < 0.002
               && std::all_of (signal.right.begin(), signal.right.end(), [] (float v) { return v == 0.0f; }),
           "crosses before, between and after effects carry one dry lane at the correct gain and polarity");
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
