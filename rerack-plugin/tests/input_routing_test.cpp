#include "chain_plan_fixtures.h"
#include "chain_rig.h"

namespace
{
constexpr int target = cellIndex (1, 3);
constexpr int branch = cellIndex (0, 1);

Signal pulse (int frames, float left, float right)
{
    Signal signal (frames);
    signal.left[0] = left;
    signal.right[0] = right;
    return signal;
}

Signal noiseSignal (int frames, float scale = 0.2f)
{
    Signal signal (frames);
    unsigned seed = 23;
    for (int i = 0; i < frames; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        signal.left[(std::size_t) i] =
            (static_cast<float> (seed >> 8) / 16777216.0f - 0.5f) * scale;
        seed = seed * 1664525u + 1013904223u;
        signal.right[(std::size_t) i] =
            (static_cast<float> (seed >> 8) / 16777216.0f - 0.5f) * scale;
    }
    return signal;
}

Signal averageSignal (const Signal& input)
{
    Signal signal (static_cast<int> (input.left.size()));
    for (std::size_t i = 0; i < input.left.size(); ++i)
        signal.left[i] = signal.right[i] = 0.5f * (input.left[i] + input.right[i]);
    return signal;
}

Signal duplicateLeft (const Signal& input)
{
    Signal signal = input;
    signal.right = signal.left;
    return signal;
}

Signal duplicateRight (const Signal& input)
{
    Signal signal = input;
    signal.left = signal.right;
    return signal;
}

Signal swapChannels (const Signal& input)
{
    Signal signal = input;
    signal.left = input.right;
    signal.right = input.left;
    return signal;
}

double maxDifference (const Signal& a, const Signal& b)
{
    double worst = 0.0;
    for (std::size_t i = 0; i < a.left.size(); ++i)
    {
        worst = std::max (worst, std::abs ((double) a.left[i] - (double) b.left[i]));
        worst = std::max (worst, std::abs ((double) a.right[i] - (double) b.right[i]));
    }
    return worst;
}

Signal renderGraph (const ChainGraph& graph, const Signal& input, double mix, int& delay)
{
    Rig rig;
    check (rig.prepare (graph, 48000, kMaxBlock), "input routing plan prepares");
    rig.setStrips (mix);
    delay = rig.plan.latency();
    Signal signal = input;
    rig.run (signal, { 257, 33, 2, 79 });
    return signal;
}

void checkPulse (const ChainGraph& graph, double mix, float left, float right, const char* label)
{
    int delay;
    const auto signal = renderGraph (graph, pulse (16384, left, right), mix, delay);
    bool matches = true;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
    {
        const bool at = static_cast<int> (i) == delay;
        matches &= std::abs (signal.left[i] - (at ? left : 0.f)) < 1e-6f
                   && std::abs (signal.right[i] - (at ? right : 0.f)) < 1e-6f;
    }
    check (matches, label);
}

void cables()
{
    ChainGraph graph = ChainGraph::makeDefault();
    check (graph.connected (kInputCell, kOutputCell), "the default graph carries a plain stereo cable");
    int delay;
    const Signal input = pulse (16384, 0.5f, -0.25f);
    const auto direct = renderGraph (graph, input, 0.0, delay);
    check (delay == 0 && direct.left == input.left && direct.right == input.right,
           "a plain stereo cable passes asymmetric L and R untouched");

    ChainGraph fan;
    check (fan.setConnected (kInputCell, branch, true)
               && fan.setConnected (branch, kOutputCell, true)
               && fan.setConnected (kInputCell, kOutputCell, true),
           "two plain stereo paths meet at Out");
    Rig rig;
    check (rig.prepare (fan, 48000, 64) && rig.plan.latency() == 0,
           "empty stereo paths add no latency");
    const Signal noise = noiseSignal (512);
    Signal doubled = noise;
    rig.run (doubled, 37);
    bool sums = true;
    for (std::size_t i = 0; i < noise.left.size(); ++i)
        sums = sums && std::abs (doubled.left[i] - 2.0f * noise.left[i]) < 1e-7f
               && std::abs (doubled.right[i] - 2.0f * noise.right[i]) < 1e-7f;
    check (sums, "fan-in sums incoming L and R independently at unity");
}

void monoWet()
{
    const auto mono = chain_fixtures::reverb();
    ChainGraph graph;
    check (graph.place (target, mono.unit, mono.effect), "place a mono effect");
    check (graph.toggleCable (kInputCell, target) && graph.toggleCable (target, kOutputCell),
           "route the mono effect");

    check (graph.cells[(std::size_t) target].wetMode == RR_MODE_NONE,
           "a new block follows its effect's default wet mode");
    const Signal input = noiseSignal (16384, 0.8f);
    const auto renderMode = [&] (rr_input_mode mode, const Signal& source) {
        ChainGraph copy = graph;
        check (copy.setWetMode (target, mode), "set the block wet mode");
        int delay;
        return renderGraph (copy, source, 100.0, delay);
    };

    const auto defaults = renderMode (RR_MODE_NONE, input);
    const auto average = renderMode (RR_MODE_AVERAGE, input);
    check (maxDifference (defaults, average) < 1e-4
               && maxDifference (renderMode (RR_MODE_STEREO, input), defaults) < 1e-4
               && maxDifference (renderMode (RR_MODE_SWAP, input), defaults) < 1e-4,
           "a mono effect averages by default and for unsupported stereo or swap");
    check (maxDifference (renderMode (RR_MODE_LEFT, input), average) > 1e-4
               && maxDifference (renderMode (RR_MODE_RIGHT, input), average) > 1e-4,
           "left and right duplicate one input channel on a mono effect");
    check (maxDifference (renderMode (RR_MODE_LEFT, input),
                          renderMode (RR_MODE_AVERAGE, duplicateLeft (input))) < 1e-4
               && maxDifference (renderMode (RR_MODE_RIGHT, input),
                                 renderMode (RR_MODE_AVERAGE, duplicateRight (input))) < 1e-4,
           "mono wet modes duplicate the selected channel after the cable sum");

    ChainGraph dry = graph;
    check (dry.setWetMode (target, RR_MODE_LEFT), "set a wet mode for the dry check");
    checkPulse (dry, 0.0, 0.5f, -0.25f, "wet modes leave the stereo dry path aligned");
    check (dry.setWetMode (target, RR_MODE_SWAP), "set swap for the dry check");
    checkPulse (dry, 0.0, 0.5f, -0.25f, "swap leaves the stereo dry path aligned");
    ChainGraph bypass = dry;
    check (bypass.setBypass (target, true), "bypass the mono block");
    checkPulse (bypass, 100.0, 0.5f, -0.25f, "wet modes leave a bypassed block plain stereo");
}

void stereoWet()
{
    const auto stereo = chain_fixtures::chorus();
    ChainGraph graph;
    check (graph.place (target, stereo.unit, stereo.effect), "place a stereo effect");
    check (graph.toggleCable (kInputCell, target) && graph.toggleCable (target, kOutputCell),
           "route the stereo effect");
    const Signal input = noiseSignal (4096);
    const auto renderMode = [&] (rr_input_mode mode, const Signal& source) {
        ChainGraph copy = graph;
        check (copy.setWetMode (target, mode), "set the stereo wet mode");
        int delay;
        return renderGraph (copy, source, 100.0, delay);
    };

    const auto base = renderMode (RR_MODE_STEREO, input);
    check (maxDifference (renderMode (RR_MODE_NONE, input), base) < 1e-4,
           "stereo is the default wet mode for a stereo effect");
    const auto average = renderMode (RR_MODE_AVERAGE, input);
    const auto left = renderMode (RR_MODE_LEFT, input);
    const auto right = renderMode (RR_MODE_RIGHT, input);
    const auto swapped = renderMode (RR_MODE_SWAP, input);
    check (maxDifference (average, renderMode (RR_MODE_STEREO, averageSignal (input))) < 1e-4
               && maxDifference (left, renderMode (RR_MODE_STEREO, duplicateLeft (input))) < 1e-4
               && maxDifference (right, renderMode (RR_MODE_STEREO, duplicateRight (input))) < 1e-4
               && maxDifference (swapped, renderMode (RR_MODE_STEREO, swapChannels (input))) < 1e-4,
           "every wet mode transforms only the effect input of a stereo block");
    check (maxDifference (average, base) > 1e-4 && maxDifference (left, base) > 1e-4
               && maxDifference (right, base) > 1e-4 && maxDifference (swapped, base) > 1e-4,
           "asymmetric stereo signals expose every wet mode");

    ChainGraph dry = graph;
    check (dry.setWetMode (target, RR_MODE_SWAP), "set swap for the stereo dry check");
    checkPulse (dry, 0.0, 0.5f, -0.25f, "swap leaves the stereo dry path aligned");
    ChainGraph bypass = dry;
    check (bypass.setBypass (target, true), "bypass the stereo block");
    checkPulse (bypass, 100.0, 0.5f, -0.25f, "wet modes leave a bypassed stereo block plain stereo");

    ChainGraph fan = graph;
    check (fan.setConnected (kInputCell, branch, true) && fan.setConnected (branch, target, true)
               && fan.setWetMode (target, RR_MODE_AVERAGE),
           "two stereo paths feed one wet selector");
    auto sum = input;
    for (std::size_t i = 0; i < sum.left.size(); ++i)
        sum.left[i] = sum.right[i] = input.left[i] + input.right[i];
    int delay;
    check (maxDifference (renderGraph (fan, input, 100.0, delay),
                          renderMode (RR_MODE_STEREO, sum)) < 1e-4,
           "the block averages the channel sums without changing either cable");

    ChainGraph pair;
    const int later = cellIndex (1, 6);
    check (pair.place (target, stereo.unit, stereo.effect)
               && pair.place (later, stereo.unit, stereo.effect),
           "place two stereo blocks");
    check (pair.toggleCable (kInputCell, target) && pair.toggleCable (target, later)
               && pair.toggleCable (later, kOutputCell),
           "chain two stereo blocks");
    check (pair.setWetMode (target, RR_MODE_LEFT) && pair.setWetMode (later, RR_MODE_STEREO),
           "set independent wet modes");
    const auto firstLeft = renderGraph (pair, input, 100.0, delay);
    check (pair.setWetMode (target, RR_MODE_STEREO) && pair.setWetMode (later, RR_MODE_LEFT),
           "swap the independent wet modes");
    const auto secondLeft = renderGraph (pair, input, 100.0, delay);
    check (maxDifference (firstLeft, secondLeft) > 1e-4,
           "each block applies its own wet mode in order");
}

void requireInput()
{
    int count = 0;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            ChainGraph graph;
            check (graph.place (target, unit, effect), "place an effect");
            graph.toggleCable (target, kOutputCell);
            check (! graph.onSignalPath (target), "no effect generates audio without an input");
            graph.toggleCable (kInputCell, target);
            check (graph.onSignalPath (target), "an input completes the signal path");
            ++count;
        }
    check (count == 112, "all 112 plugin effects require audio input");
}
} // namespace

int main()
{
    cables();
    monoWet();
    stereoWet();
    requireInput();
    std::printf ("input_routing_test: %d failures\n", failures);
    return failures != 0;
}
