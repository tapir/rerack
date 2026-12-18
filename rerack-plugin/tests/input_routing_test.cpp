#include "chain_plan_fixtures.h"
#include "chain_rig.h"

namespace
{
constexpr int target = cellIndex (1, 3);
constexpr int branch = cellIndex (0, 1);

Signal render (const ChainGraph& graph, double mix, int& delay)
{
    Rig rig;
    check (rig.prepare (graph, 48000, kMaxBlock), "input routing plan prepares");
    rig.setStrips (mix);
    delay = rig.plan.latency();
    Signal signal (16384);
    signal.left[0] = 0.5f;
    signal.right[0] = -0.25f;
    rig.run (signal, { 257, 33, 2, 79 });
    return signal;
}

void checkImpulse (const ChainGraph& graph, float left, float right)
{
    int delay;
    const auto signal = render (graph, 0, delay);
    bool matches = true;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
    {
        const bool at = static_cast<int> (i) == delay;
        matches &= std::abs (signal.left[i] - (at ? left : 0.f)) < 1e-6f
                   && std::abs (signal.right[i] - (at ? right : 0.f)) < 1e-6f;
    }
    check (matches, "cable gains and dry channels survive alignment and rate conversion");
}

void roundTrip (const ChainGraph& graph)
{
    std::vector<uint8_t> bytes;
    graph.serialize (bytes);
    ChainGraph restored;
    check (bytes[1] == 7 && restored.unserialize (bytes.data(), bytes.size()) == (int) bytes.size()
           && restored == graph, "extended routes survive state recall");
    bytes[1] = 6;
    check (restored.unserialize (bytes.data(), bytes.size()) < 0 && restored == graph,
           "legacy state cannot reinterpret extended channel flags");
}

void cables()
{
    ChainGraph graph;
    check (graph.setRoute (kInputCell, kOutputCell, kWireAll), "unity sum");
    checkImpulse (graph, 0.25f, 0.25f);
    check (! graph.setRoute (kInputCell, kOutputCell, kWireStereo | wireHalf (1)),
           "a single pin cannot be averaged");
    check (graph.setRoute (kInputCell, kOutputCell, kWireAverage), "normalized mono");
    checkImpulse (graph, 0.125f, 0.125f);
    roundTrip (graph);
    const auto original = graph;
    const auto mono = chain_fixtures::reverb();
    check (graph.insert (target, mono.unit, mono.effect), "splice averaged input");
    checkImpulse (graph, 0.125f, 0.125f);
    check (graph.remove (target) && graph == original, "splicing retains normalized gain");

    graph = {};
    graph.place (target, mono.unit, mono.effect);
    graph.setRoute (kInputCell, target, wireLane (0) | kWireLR);
    graph.setRoute (target, kOutputCell, kWireAll);
    check (graph.remove (target) && ! graph.hasEffect (target) && graph.connected (kInputCell, target),
           "a junction retains the gains when collapsing it would lose a half channel");
    checkImpulse (graph, 0.625f, 0.625f);

    graph = {};
    graph.setRoute (kInputCell, branch, kWireLL);
    graph.setRoute (branch, kOutputCell, kWireAverage);
    checkImpulse (graph, 0.25f, 0.25f);
}

void monoWet()
{
    const auto mono = chain_fixtures::reverb();
    auto graph = ChainGraph::makeDefault();
    graph.insert (target, mono.unit, mono.effect);
    int delay;
    const auto defaults = render (graph, 100, delay);
    for (auto mode : { RR_MODE_AVERAGE, RR_MODE_LEFT, RR_MODE_RIGHT })
    {
        check (graph.setMonoMode (target, mode), "set a wet-only channel");
        const auto wet = render (graph, 100, delay);
        const bool unchanged = wet.left == defaults.left && wet.right == defaults.right;
        check (unchanged == (mode == RR_MODE_AVERAGE), "default is average; L/R change wet audio");
        checkImpulse (graph, 0.5f, -0.25f);
        graph.setBypass (target, true);
        checkImpulse (graph, 0.5f, -0.25f);
        roundTrip (graph);
        graph.setBypass (target, false);
    }
    check (! graph.setMonoMode (target, RR_MODE_SWAP), "a mono selector cannot swap channels");
}

void roles (int unit, int effect)
{
    auto graph = ChainGraph::makeDefault();
    check (graph.insert (target, unit, effect), "insert a block with two roles");
    graph.setRoute (kInputCell, branch, kWireLR | kWireRL);
    check (graph.setRoleInput (target, 0, kInputCell, RR_MODE_AVERAGE)
           && graph.setRoleInput (target, 1, branch, RR_MODE_RIGHT)
           && graph.roleSource (target, 0) == kInputCell && graph.roleSource (target, 1) == branch,
           "assign independent feeds to both roles");
    checkImpulse (graph, 0.125f, 0.5f);
    roundTrip (graph);
    graph.setRoleInput (target, 1, kInputCell, RR_MODE_LEFT);
    check (! graph.connected (branch, target) && graph.route (kInputCell, target) == (wireLane (0) | kWireLR),
           "one cable can carry average and left without crosstalk");
    checkImpulse (graph, 0.125f, 0.5f);
    graph.setRoute (target, branch, kWireStereo);
    const auto before = graph;
    check (! graph.setRoleInput (target, 0, branch, RR_MODE_LEFT) && graph == before,
           "a rejected loop leaves both roles untouched");
    check (graph.setRoleInput (target, 0, -1, RR_MODE_NONE) && graph.roleSource (target, 0) == -1
           && graph.route (kInputCell, target) == kWireLR, "disconnect one role only");
}

void generator (int unit, int effect)
{
    ChainGraph graph;
    check (graph.place (target, unit, effect), "place a generator");
    graph.toggleCable (target, kOutputCell);
    check (graph.onSignalPath (target), "a generator needs only an output cable");
    int delay;
    const auto wet = render (graph, 100, delay);
    check (std::any_of (wet.left.begin(), wet.left.end(), [] (float x) { return x != 0; }),
           "standalone generator produces audio");
    checkImpulse (graph, 0, 0);
    graph.toggleCable (kInputCell, target);
    checkImpulse (graph, 0.5f, -0.25f);
    graph.setBypass (target, true);
    checkImpulse (graph, 0.5f, -0.25f);
    graph.toggleCable (kInputCell, target);
    check (! graph.onSignalPath (target), "bypassed generator with no input is silent");
}
} // namespace

int main()
{
    cables();
    monoWet();
    bool sawRoles = false, sawGenerator = false;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const auto rate = getEngineContext (unit, 48000).sample_rate;
            const auto layout = getDevice (unit).channels (effect, nullptr, rate)->layout;
            if (layout == RR_INPUT_SPECIALIZED)
            {
                roles (unit, effect);
                sawRoles = true;
            }
            if (layout == RR_INPUT_GENERATOR)
            {
                generator (unit, effect);
                sawGenerator = true;
            }
        }
    check (sawRoles && sawGenerator, "covered specialized and generator inputs");
    std::printf ("input_routing_test: %d failures\n", failures);
    return failures != 0;
}
