#include "ChainPlan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <utility>

static double conversionDelay (int unit, int effect, double deviceRate)
{
    const auto delay = getDevice (unit).conversionDelay;
    return delay ? delay (effect, (unsigned) std::lround (deviceRate)) : 0.0;
}

int getUnitDeviceLatency (int unit, int effect, double hostRate)
{
    const double deviceRate = getUnitDeviceRate (unit, hostRate);
    const auto& frames = getEffectInfo (unit, effect).deviceLatency;
    return std::max (frames[0], frames[1]) + (int) std::ceil (conversionDelay (unit, effect, deviceRate));
}

float getUnitSilence (int unit)
{
    return std::ldexp (1.0f, 1 - unitResolutionBits (unit));
}

int getBlockSleepFrames (int unit, int effect, double deviceRate)
{
    return getEffectInfo (unit, effect).engine->sleepFrames (deviceRate);
}

AlignPolicy getAlignPolicy (int unit, int effect)
{
    const auto& api = *getEffectInfo (unit, effect).engine;
    return { api.glideSeconds, api.fadeSeconds };
}

namespace
{
void delayThrough (std::vector<float>& line, int& position, float* signal, int frames,
                   int advance = 0) noexcept
{
    const int size = (int) line.size();
    if (size == 0)
        return;

    int read = position + advance;
    if (read >= size)
        read -= size;
    for (int i = 0; i < frames; ++i)
    {
        const float input = signal[i];
        if (advance != size)
            signal[i] = line[(std::size_t) read];
        line[(std::size_t) position] = input;
        if (++position == size)
            position = 0;
        if (++read == size)
            read = 0;
    }
}

void sumWires (WireMask mask, const float* left, const float* right, float* outLeft,
               float* outRight, int frames) noexcept
{
    const auto add = [frames] (const float* in, float* out) {
        for (int i = 0; i < frames; ++i)
            out[i] += in[i];
    };
    if (mask & kWireLL) add (left, outLeft);
    if (mask & kWireLR) add (left, outRight);
    if (mask & kWireRL) add (right, outLeft);
    if (mask & kWireRR) add (right, outRight);
}

// The frames at the end of a call in which both input channels are under `inFloor` and both output
// channels under `outFloor`. A NaN is under neither.
int silentTail (const float* inLeft, const float* inRight, const float* outLeft,
                const float* outRight, int frames, float inFloor, float outFloor) noexcept
{
    int tail = 0;

    while (tail < frames)
    {
        const int i = frames - 1 - tail;
        if (! (std::abs (inLeft[i]) < inFloor && std::abs (inRight[i]) < inFloor
               && std::abs (outLeft[i]) < outFloor && std::abs (outRight[i]) < outFloor))
            break;

        ++tail;
    }

    return tail;
}

// The frames at the end of a call in which both channels are exactly zero.
int zeroTail (const float* left, const float* right, int frames) noexcept
{
    int tail = 0;
    while (tail < frames && left[frames - 1 - tail] == 0.0f && right[frames - 1 - tail] == 0.0f)
        ++tail;

    return tail;
}

// The first frame in which either channel reaches `floor`, or `frames`.
int firstLoud (const float* left, const float* right, int frames, float floor) noexcept
{
    int i = 0;
    while (i < frames && std::abs (left[i]) < floor && std::abs (right[i]) < floor)
        ++i;

    return i;
}
} // namespace

void ChainPlan::Block::setStripTargets (bool glide) noexcept
{
    for (std::size_t ch = 0; ch < gains.size(); ++ch)
        if (! glide || strip.channels[ch] != appliedStrip.channels[ch])
            gains[ch].set (strip.channels[ch], glide, glideFrames);
    appliedStrip = strip;
}

void ChainPlan::Block::prepareStrip (int maxFrames)
{
    stripLeft.assign ((std::size_t) maxFrames, 0.0f);
    stripRight.assign ((std::size_t) maxFrames, 0.0f);

    const auto& latency = getEffectInfo (unit, effect).deviceLatency;
    const int wet = std::max (latency[0], latency[1]);
    const double extra = conversionDelay (unit, effect, deviceRate);
    const int latest = wet + (int) std::ceil (extra);
    const double gap = latest - wet - extra;
    wetFraction.prepare (gap);
    wetSign = getDevice (unit).invertDry ? -1.0f : 1.0f;
    for (std::size_t ch = 0; ch < dryLines.size(); ++ch)
    {
        dryLines[ch].assign ((std::size_t) latest, 0.0f);
        wetLines[ch].assign ((std::size_t) (wet - latency[ch]), 0.0f);
    }
    wetPositions = {};
    dryPositions = {};
}

void ChainPlan::Block::resetStrip() noexcept
{
    wetFraction.reset();
    for (auto& line : wetLines)
        std::fill (line.begin(), line.end(), 0.0f);
    wetPositions = {};
    for (std::vector<float>& line : dryLines)
        std::fill (line.begin(), line.end(), 0.0f);

    dryPositions = {};
}

// The input gain, the effect, then the effect's output and its dry, each at its own gain. The dry
// lines always run, so a Mix turn finds the input that lines up with the effect's output.
void ChainPlan::Block::renderStrip (const float* inLeft, const float* inRight, float* outLeft,
                                    float* outRight, int frames, DryNetwork::Track* track) noexcept
{
    float* const left = stripLeft.data();
    float* const right = stripRight.data();

    for (int i = 0; i < frames; ++i)
    {
        left[i] = nextGain (gains[0].input) * inLeft[i];
        right[i] = nextGain (gains[1].input) * inRight[i];
        if (track)
            track->at (i).input = { gains[0].input.current, gains[1].input.current };
    }

    if (meter != nullptr)
        meter->in.note (peakOf (left, frames), peakOf (right, frames));

    render (left, right, outLeft, outRight, frames);
    delayThrough (wetLines[0], wetPositions[0], outLeft, frames);
    delayThrough (wetLines[1], wetPositions[1], outRight, frames);
    wetFraction.process (outLeft, outRight, frames);

    // The effect has read its input, so the dry takes its place.
    delayThrough (dryLines[0], dryPositions[0], left, frames);
    delayThrough (dryLines[1], dryPositions[1], right, frames);

    for (int i = 0; i < frames; ++i)
    {
        outLeft[i] = wetSign * nextGain (gains[0].wet) * outLeft[i] + nextGain (gains[0].dry) * left[i];
        outRight[i] = wetSign * nextGain (gains[1].wet) * outRight[i] + nextGain (gains[1].dry) * right[i];
        if (track)
            track->at (i).dry = { gains[0].dry.current, gains[1].dry.current };
    }

    if (meter != nullptr)
        meter->out.note (peakOf (outLeft, frames), peakOf (outRight, frames));
}

void ChainPlan::Block::updateKnobs (bool enabled)
{
    depop = enabled;
    if (fade.update (*engine, *shadow, values.data(), beatMs, depop && ! asleep, [] {}) && asleep)
    {
        // A knob can turn on an internal source without any incoming audio.
        asleep = false;
        silentFrames = 0;
        aligned = false;
        heard = false;
        wakePosition = std::numeric_limits<double>::quiet_NaN();
    }
}

namespace
{
// A glide is told its position again every piece this long, which keeps the steps between pieces
// small and each call's cost bounded: an align costs a few microseconds.
constexpr int kGlidePiece = 32;
// A glide over a long jump is stretched so the modulation's peak speed stays within this many
// times the song's, and a jump needing more than kMaxGlideSeconds is a seek.
constexpr double kMaxGlideSpeed = 3.0;
constexpr double kMaxGlideSeconds = 8.0;
constexpr double kHalfPi = 1.57079632679489661923;

double glideWeight (int done, int total) noexcept
{
    return 0.5 + 0.5 * std::cos (3.14159265358979323846 * (double) done / (double) total);
}
} // namespace

void ChainPlan::Block::followSong (double position, double step) noexcept
{
    songPosition = position;
    songStep = step;
    songFrames = 0;
}

double ChainPlan::Block::glideOffsetNow() const noexcept
{
    return gliding() ? glideOffset * glideWeight (glideDone, glideTotal) : 0.0;
}

void ChainPlan::Block::moveLfos (double position) noexcept
{
    engine->align (position);

    // A crossfade still runs the old state, which has to turn with the new one.
    if (fade.active())
        shadow->align (position);
}

void ChainPlan::Block::alignTo (double position)
{
    // A start from silence has no output to hide a jump in. A loop's restart is not told apart by
    // the tail alone: a tail near the floor would glide after a jump and jump after a glide.
    if (! aligned && (! heard || silentFrames >= (int) (0.015 * deviceRate)))
    {
        glideDone = glideTotal = 0;
        moveLfos (position);
        return;
    }

    if (alignPolicy.glideSeconds > 0.0 && aligned && songStep > 0.0)
    {
        const double offset = songPosition + songFrames * songStep + glideOffsetNow() - position;
        const double jumpSeconds = std::abs (offset) / (songStep * deviceRate);
        const double seconds = std::max (alignPolicy.glideSeconds, jumpSeconds * kHalfPi / kMaxGlideSpeed);

        if (seconds <= kMaxGlideSeconds)
        {
            glideOffset = offset;
            glideTotal = std::max (1, (int) std::lround (seconds * deviceRate));
            glideDone = 0;
            return;
        }
    }

    glideDone = glideTotal = 0;

    // A fade already running keeps its old state, which turns with the new one.
    const bool fading = fade.active();
    if (depop && ! fading)
        fade.startAlign (*engine, *shadow);

    engine->align (position);
    if (fading)
        shadow->align (position);
}

void ChainPlan::Block::render (const float* inLeft, const float* inRight, float* outLeft,
                               float* outRight, int frames) noexcept
{
    if (frames <= 0)
        return;

    int first = 0;

    if (asleep)
    {
        first = firstLoud (inLeft, inRight, frames, sleepFloor);
        std::fill_n (outLeft, first, 0.0f);
        std::fill_n (outRight, first, 0.0f);

        if (first == frames)
            return;

        asleep = false;
        silentFrames = 0;
        glideDone = glideTotal = 0;
        if (aligned)
            songFrames += first;

        if (wakePosition == wakePosition)
        {
            engine->align (wakePosition + (double) first * wakeStep);
            wakePosition = std::numeric_limits<double>::quiet_NaN();
        }
    }

    renderEngine (inLeft + first, inRight + first, outLeft + first, outRight + first,
                  frames - first);

    noteSilence (inLeft, inRight, outLeft, outRight, frames);
}

void ChainPlan::Block::noteSilence (const float* inLeft, const float* inRight,
                                    const float* outLeft, const float* outRight,
                                    int frames) noexcept
{
    // A fade renders the old state's output too, which this count knows nothing about.
    if (fade.active())
    {
        silentFrames = 0;
        return;
    }

    const int tail =
        silentTail (inLeft, inRight, outLeft, outRight, frames, sleepFloor, idleFloor);
    silentFrames = tail == frames ? std::min (silentFrames, std::numeric_limits<int>::max() - frames) + frames
                                  : tail;
    heard = heard || tail < frames;
    asleep = sleepAfter > 0 && silentFrames >= sleepAfter;
}

void ChainPlan::Block::renderEngine (const float* inLeft, const float* inRight, float* outLeft,
                                     float* outRight, int frames) noexcept
{
    while (frames > 0)
    {
        const bool moving = gliding();
        int count = moving ? std::min ({ frames, kGlidePiece, glideTotal - glideDone }) : frames;
        // A pending turn can reuse the shadow as soon as the previous fade finishes.
        const bool queued = fade.active() && fade.remaining() <= count
                            && engine->hasUpdate (values.data(), beatMs);
        if (queued)
            count = fade.remaining();

        if (moving)
            moveLfos (songPosition + songFrames * songStep + glideOffsetNow());

        processEngine (inLeft, inRight, outLeft, outRight, count);
        if (queued)
            updateKnobs (depop);
        if (aligned)
            songFrames += count;
        inLeft += count;
        inRight += count;
        outLeft += count;
        outRight += count;
        frames -= count;

        if (moving && (glideDone += count) == glideTotal)
            moveLfos (songPosition + songFrames * songStep);
    }
}

void ChainPlan::Block::processEngine (const float* inLeft, const float* inRight, float* outLeft,
                                      float* outRight, int frames) noexcept
{
    if (! fade.active())
    {
        engine->process (inLeft, inRight, outLeft, outRight, frames);
        return;
    }

    // The fading output is rendered first, so it reads the input before the live engine's in-place
    // write replaces it.
    fade.render (
        outLeft, outRight, frames,
        [&] (float* left, float* right, int count) {
            engine->process (inLeft, inRight, left, right, count);
        },
        [&] (float* left, float* right, int count) {
            shadow->process (inLeft, inRight, left, right, count);
        });
}

bool ChainPlan::build (const ChainGraph& graph, double hostRate, int frames,
                       const std::vector<PlanBlockSpec>& specs, ConverterMode mode)
{
    converters = mode;

    // Grouping same-rate blocks can create a circular dependency between otherwise
    // independent rate domains. Individual blocks always follow the graph's order.
    const bool built = buildPlan (graph, hostRate, frames, specs, true)
                       || buildPlan (graph, hostRate, frames, specs, false);

    padAdvance = 0;
    for (std::vector<float>& line : padLines)
        line.clear();

    padPositions = {};

    for (std::vector<float>& line : dryLines)
        line.assign (built ? (std::size_t) outLatency : 0, 0.0f);

    dryPositions = {};
    return built;
}

void ChainPlan::padTo (int frames)
{
    padAdvance = 0;
    const int padFrames = std::max (0, frames - outLatency);

    for (std::vector<float>& line : padLines)
        line.assign ((std::size_t) padFrames, 0.0f);

    padPositions = {};

    for (std::vector<float>& line : dryLines)
        line.assign ((std::size_t) latency(), 0.0f);

    dryPositions = {};
}

void ChainPlan::delayDry (float* left, float* right, int frames) noexcept
{
    delayThrough (dryLines[0], dryPositions[0], left, frames, padAdvance);
    delayThrough (dryLines[1], dryPositions[1], right, frames, padAdvance);
}

// Host bypass skips both strips and the limiter, but not their combined latency.
void ChainPlan::prepareBypass (int history, int frames)
{
    bypassLine.assign ((std::size_t) (history + frames), {});
    bypassWrite = 0;
}

void ChainPlan::takeHistory (ChainPlan& previous) noexcept
{
    if (dryLines[0].size() == previous.dryLines[0].size())
    {
        dryLines.swap (previous.dryLines);
        dryPositions = previous.dryPositions;
    }
    if (padLines[0].size() == previous.padLines[0].size() && outLatency == previous.outLatency)
    {
        padLines.swap (previous.padLines);
        padPositions = previous.padPositions;
    }

    if (previous.bypassLine.size() >= bypassLine.size())
    {
        bypassLine.swap (previous.bypassLine);
        bypassWrite = previous.bypassWrite;
        return;
    }

    // Only an over-budget graph can outgrow the reserved history.
    const auto middle = previous.bypassLine.begin() + (std::ptrdiff_t) previous.bypassWrite;
    const auto next = std::copy (middle, previous.bypassLine.end(), bypassLine.begin());
    std::copy (previous.bypassLine.begin(), middle, next);
    bypassWrite = previous.bypassLine.size();
}

void ChainPlan::captureInput (const float* left, const float* right, int frames) noexcept
{
    for (int i = 0; i < frames; ++i)
    {
        bypassLine[bypassWrite] = { left[i], right[i] };
        if (++bypassWrite == bypassLine.size())
            bypassWrite = 0;
    }
}

void ChainPlan::readBypass (float* left, float* right, int frames, int lookahead) const noexcept
{
    std::size_t read = bypassWrite + bypassLine.size() - (std::size_t) (latency() + lookahead + frames);
    if (read >= bypassLine.size())
        read -= bypassLine.size();

    for (int i = 0; i < frames; ++i)
    {
        left[i] = bypassLine[read][0];
        right[i] = bypassLine[read][1];
        if (++read == bypassLine.size())
            read = 0;
    }
}

// One attempt at a plan: what the graph's analysis found, and the steps that turn it into the
// plan. analyse() decides whether the graph can be rendered and prepares nothing that plays.
struct ChainPlan::Build
{
    Build (ChainPlan& plan, const ChainGraph& graphToBuild, double rate, int maxFrames,
           const std::vector<PlanBlockSpec>& blockSpecs)
        : graph (graphToBuild)
        , hostRate (rate)
        , frames (maxFrames)
        , specs (blockSpecs)
        , converters (plan.converters)
        , planBlocks (plan.planBlocks)
        , islands (plan.islands)
        , hostNodes (plan.hostNodes)
        , renderOrder (plan.renderOrder)
        , outSources (plan.outSources)
        , outLatency (plan.outLatency)
    {
    }

    bool analyse (bool group);

    bool indexSpecs();
    bool placeBlocks();
    bool prepareIslands();
    void prepareDry();
    void lineUpSources();
    void setAlignOffsets();
    void prepareLines();
    void sizeRest();

private:
    void findReach();
    void findIslands (bool group);
    void mergeIslands();
    void foldCells();
    void orderIslands();
    void addHostNodes();
    bool connectIslands();
    void wireHost();
    bool orderHost();

    bool inIsland (int cell) const { return islandOf[(std::size_t) cell] >= 0; }

    bool onPath (int cell) const { return live[(std::size_t) cell]; }

    WireMask keptCable (int from, int to) const
    {
        return routes[(std::size_t) from][(std::size_t) to];
    }

    static int outputFor (Island& island, int cell)
    {
        for (std::size_t i = 0; i < island.outputs.size(); ++i)
            if (island.outputs[i].cell == cell)
                return (int) i;

        island.outputs.emplace_back();
        island.outputs.back().cell = cell;
        return (int) island.outputs.size() - 1;
    }

    // The stream that carries a block's output across the host level: the block's own island's
    // output to `to`.
    HostSource sourceOfCell (int from, int to) const
    {
        HostSource source;

        if (inIsland (from))
        {
            source.island = islandOf[(std::size_t) from];

            for (std::size_t i = 0;
                 i < islands[(std::size_t) source.island].outputs.size(); ++i)
                if (islands[(std::size_t) source.island].outputs[i].cell == to)
                    source.output = (int) i;

            return source;
        }

        if (! isSourceCell (from))
            source.node = nodeOfCell[(std::size_t) from];

        return source;
    }

    static bool sameSource (const HostSource& a, const HostSource& b)
    {
        return a.island == b.island && a.output == b.output && a.node == b.node;
    }

    static int inputFor (Island& island, const HostSource& source)
    {
        for (std::size_t i = 0; i < island.inputs.size(); ++i)
            if (sameSource (island.inputs[i].source, source))
                return (int) i;

        IslandInput input;
        input.source = source;
        island.inputs.push_back (std::move (input));
        return (int) island.inputs.size() - 1;
    }

    const ChainGraph& graph;
    const double hostRate;
    const int frames;
    const std::vector<PlanBlockSpec>& specs;
    const ConverterMode converters;

    std::vector<Block>& planBlocks;
    std::vector<Island>& islands;
    std::vector<HostNode>& hostNodes;
    std::vector<int>& renderOrder;
    std::vector<HostSource>& outSources;
    int& outLatency;

    std::array<int, kGridCells> specIndex {};
    std::array<int, kGridCells> order {};
    WireTable routes {};
    std::array<bool, kGridCells> live {};
    std::array<int, kGridCells> islandOf {};
    std::vector<std::vector<int>> islandCells;
    std::array<int, kGridCells> offsetOf {}, arrivalOf {}, rankOf {};
    std::array<int, kGridCells> planOfCell {};
    std::array<int, kGridCells> nodeOfCell {};
    std::vector<int> islandNode;
};

bool ChainPlan::buildPlan (const ChainGraph& graph, double hostRate, int frames,
                           const std::vector<PlanBlockSpec>& specs, bool group)
{
    outLatency = 0;
    maxHostFrames = 0;
    planBlocks.clear();
    islands.clear();
    hostNodes.clear();
    renderOrder.clear();
    outSources.clear();

    if (! std::isfinite (hostRate) || hostRate <= 0.0 || frames <= 0)
        return false;

    Build build (*this, graph, hostRate, frames, specs);
    if (! build.indexSpecs() || ! build.analyse (group) || ! build.placeBlocks()
        || ! build.prepareIslands())
        return false;

    build.prepareDry();
    build.lineUpSources();
    build.setAlignOffsets();
    build.prepareLines();
    build.sizeRest();

    mixLeft.assign ((std::size_t) frames, 0.0f);
    mixRight.assign ((std::size_t) frames, 0.0f);
    maxHostFrames = frames;
    return true;
}

bool ChainPlan::Build::analyse (bool group)
{
    if (! graph.validateAndOrder (order))
        return false;

    findReach();
    findIslands (group);
    if (group)
        mergeIslands();

    // A fully bypassed group needs neither a converter nor its latency.
    islandOf.fill (-1);
    for (std::size_t i = 0; i < islandCells.size();)
    {
        const auto& cells = islandCells[i];
        if (std::all_of (cells.begin(), cells.end(), [&] (int cell) {
                return graph.cells[(std::size_t) cell].bypass;
            }))
        {
            islandCells.erase (islandCells.begin() + (std::ptrdiff_t) i);
            islands.erase (islands.begin() + (std::ptrdiff_t) i);
            continue;
        }

        for (const int cell : cells)
            islandOf[(std::size_t) cell] = (int) i;
        ++i;
    }

    if (group)
        foldCells();

    orderIslands();
    addHostNodes();

    if (! connectIslands())
        return false;

    wireHost();
    return orderHost();
}

// Where each cell's spec sits. False for a spec that names no block of the graph, or a cell twice.
bool ChainPlan::Build::indexSpecs()
{
    specIndex.fill (-1);

    for (std::size_t i = 0; i < specs.size(); ++i)
    {
        const PlanBlockSpec& spec = specs[i];

        if (spec.cell < 0 || spec.cell >= kGridCells || specIndex[(std::size_t) spec.cell] >= 0
            || spec.engine == nullptr || spec.shadow == nullptr || ! graph.hasEffect (spec.cell)
            || graph.cells[(std::size_t) spec.cell].slot != spec.slot
            || graph.cells[(std::size_t) spec.cell].unit != spec.unit
            || graph.cells[(std::size_t) spec.cell].effect != spec.effect)
            return false;

        specIndex[(std::size_t) spec.cell] = (int) i;
    }

    return true;
}

void ChainPlan::Build::findReach()
{
    routes = graph.liveRoutes (order);
    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
            if (keptCable (from, to))
                live[(std::size_t) from] = live[(std::size_t) to] = true;
}

// Islands: kept blocks of one device rate that block to block cables join, either direction.
void ChainPlan::Build::findIslands (bool group)
{
    islandOf.fill (-1);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.hasEffect (cell) || ! onPath (cell) || inIsland (cell))
            continue;

        const int index = (int) islands.size();
        islands.push_back (Island {});
        islandCells.emplace_back();
        Island& island = islands.back();
        island.rate = getUnitDeviceRate (graph.cells[(std::size_t) cell].unit, hostRate);

        std::vector<int> pending { cell };
        islandOf[(std::size_t) cell] = index;

        for (std::size_t head = 0; head < pending.size(); ++head)
        {
            const int at = pending[head];
            islandCells[(std::size_t) index].push_back (at);
            if (! group)
                continue;

            for (int other = 0; other < kGridCells; ++other)
            {
                if (! graph.hasEffect (other) || inIsland (other))
                    continue;

                if (! keptCable (at, other) && ! keptCable (other, at))
                    continue;

                if (getUnitDeviceRate (graph.cells[(std::size_t) other].unit, hostRate)
                    != island.rate)
                    continue;

                islandOf[(std::size_t) other] = index;
                pending.push_back (other);
            }
        }
    }
}

// Independent chains can share a converter when they run at the same rate.
void ChainPlan::Build::mergeIslands()
{
    for (bool joined = true; joined;)
    {
        joined = false;

        const int islandCount = (int) islands.size();
        std::vector<std::vector<char>> reaches ((std::size_t) islandCount,
                                                std::vector<char> ((std::size_t) islandCount, 0));

        for (std::size_t from = 0; from < islands.size(); ++from)
            for (const int cell : islandCells[from])
                for (int to = 0; to < kGridCells; ++to)
                {
                    if (! graph.hasEffect (to) || ! keptCable (cell, to))
                        continue;

                    const int at = islandOf[(std::size_t) cell];
                    const int into = islandOf[(std::size_t) to];
                    if (at >= 0 && into >= 0 && at != into)
                        reaches[(std::size_t) at][(std::size_t) into] = 1;
                }

        for (int via = 0; via < islandCount; ++via)
            for (int from = 0; from < islandCount; ++from)
                if (reaches[(std::size_t) from][(std::size_t) via] != 0)
                    for (int to = 0; to < islandCount; ++to)
                        reaches[(std::size_t) from][(std::size_t) to] =
                            (char) (reaches[(std::size_t) from][(std::size_t) to]
                                    || reaches[(std::size_t) via][(std::size_t) to]);

        int keep = -1;
        int drop = -1;

        for (int i = 0; i < islandCount && keep < 0; ++i)
        {
            for (int j = i + 1; j < islandCount; ++j)
            {
                if (islands[(std::size_t) j].rate != islands[(std::size_t) i].rate
                    || reaches[(std::size_t) i][(std::size_t) j] != 0
                    || reaches[(std::size_t) j][(std::size_t) i] != 0)
                    continue;

                keep = i;
                drop = j;
                break;
            }
        }

        if (keep < 0)
            continue;

        islandCells[(std::size_t) keep].insert (islandCells[(std::size_t) keep].end(),
                                               islandCells[(std::size_t) drop].begin(),
                                               islandCells[(std::size_t) drop].end());
        for (int& index : islandOf)
            if (index == drop)
                index = keep;
            else if (index > drop)
                --index;

        islands.erase (islands.begin() + drop);
        islandCells.erase (islandCells.begin() + drop);
        joined = true;
    }
}

// Keep junctions surrounded by one island at its device rate. Render each sum once
// rather than expanding every possible path through a branched patch.
void ChainPlan::Build::foldCells()
{
    std::array<bool, kGridCells> seen {};
    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (inIsland (cell) || isFixedCell (cell) || ! onPath (cell) || seen[(std::size_t) cell])
            continue;

        int island = -1;
        bool inside = true;
        std::vector<int> junctions { cell };
        seen[(std::size_t) cell] = true;

        for (std::size_t i = 0; i < junctions.size(); ++i)
        {
            const int at = junctions[i];
            for (int other = 0; other < kGridCells; ++other)
            {
                if (! keptCable (at, other) && ! keptCable (other, at))
                    continue;

                if (isFixedCell (other))
                    inside = false;
                else if (inIsland (other))
                {
                    if (island >= 0 && island != islandOf[(std::size_t) other])
                        inside = false;
                    island = islandOf[(std::size_t) other];
                }
                else if (! seen[(std::size_t) other])
                {
                    seen[(std::size_t) other] = true;
                    junctions.push_back (other);
                }
            }
        }

        if (inside && island >= 0)
            for (const int at : junctions)
                islandOf[(std::size_t) at] = island;
    }
}

void ChainPlan::Build::orderIslands()
{
    for (auto& cells : islandCells)
        cells.clear();

    for (const int cell : order)
    {
        if (! inIsland (cell))
            continue;

        const auto index = (std::size_t) islandOf[(std::size_t) cell];
        auto& cells = islandCells[index];
        rankOf[(std::size_t) cell] = (int) cells.size();
        cells.push_back (cell);

        const GridBlock& block = graph.cells[(std::size_t) cell];
        const int latency = graph.hasEffect (cell) && ! block.bypass
                                ? getUnitDeviceLatency (block.unit, block.effect, hostRate)
                                : 0;
        const int arrival = offsetOf[(std::size_t) cell] + latency;
        arrivalOf[(std::size_t) cell] = arrival;
        islands[index].deviceLatency = std::max (islands[index].deviceLatency, arrival);
        for (int to = 0; to < kGridCells; ++to)
            if (islandOf[(std::size_t) to] == (int) index && keptCable (cell, to))
            {
                int& offset = offsetOf[(std::size_t) to];
                offset = std::max (offset, arrival);
            }
    }
}

void ChainPlan::Build::addHostNodes()
{
    nodeOfCell.fill (-1);

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! onPath (cell) || inIsland (cell) || isFixedCell (cell))
            continue;

        HostNode node;
        nodeOfCell[(std::size_t) cell] = (int) hostNodes.size();
        hostNodes.push_back (std::move (node));
    }

    islandNode.assign (islands.size(), -1);

    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        HostNode node;
        node.island = (int) index;
        islandNode[index] = (int) hostNodes.size();
        hostNodes.push_back (std::move (node));
    }
}

bool ChainPlan::Build::connectIslands()
{
    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        Island& island = islands[index];
        island.parts.resize (islandCells[index].size());
        for (const int cell : islandCells[index])
            for (int to = 0; to < kGridCells; ++to)
            {
                if (! keptCable (cell, to))
                    continue;

                const auto source = (std::size_t) cell;
                const auto target = (std::size_t) to;
                const bool internal = islandOf[target] == (int) index;
                const int reach = internal ? offsetOf[target] : island.deviceLatency;
                auto& feeds = internal ? island.parts[(std::size_t) rankOf[target]].sources
                                       : island.outputs[(std::size_t) outputFor (island, to)].sources;
                feeds.emplace_back (rankOf[source], keptCable (cell, to), reach - arrivalOf[source]);
            }
    }

    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        Island& island = islands[index];
        for (const int cell : islandCells[index])
        {
            auto& inputs = island.parts[(std::size_t) rankOf[(std::size_t) cell]].inputs;
            for (int from = 0; from < kGridCells; ++from)
            {
                if (! keptCable (from, cell) || islandOf[(std::size_t) from] == (int) index)
                    continue;

                const HostSource source = sourceOfCell (from, cell);
                if (source.island >= 0 && source.output < 0)
                    return false;

                // One upstream island already sums all its branches to this cell.
                const int input = inputFor (island, source);
                if (std::none_of (inputs.begin(), inputs.end(),
                                  [input] (const Feed& feed) { return feed.index == input; }))
                    inputs.emplace_back (input, source.island < 0 ? keptCable (from, cell) : kWireStereo,
                                         offsetOf[(std::size_t) cell]);
            }
        }
    }

    return true;
}

// What takes an island's output: a sink, or the cell that sums its sum on.
void ChainPlan::Build::wireHost()
{
    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        Island& island = islands[index];

        for (std::size_t i = 0; i < island.outputs.size(); ++i)
        {
            const int cell = island.outputs[i].cell;

            HostSource source;
            source.island = (int) index;
            source.output = (int) i;

            if (isSinkCell (cell))
                outSources.push_back (source);
            else if (nodeOfCell[(std::size_t) cell] >= 0)
                hostNodes[(std::size_t) nodeOfCell[(std::size_t) cell]]
                    .sources.push_back (source);
        }
    }

    for (int from = 0; from < kGridCells; ++from)
        for (int to = 0; to < kGridCells; ++to)
        {
            if (! keptCable (from, to) || inIsland (from) || inIsland (to))
                continue;

            HostSource source = sourceOfCell (from, to);
            source.mask = keptCable (from, to);
            if (isSinkCell (to))
                outSources.push_back (std::move (source));
            else
                hostNodes[(std::size_t) nodeOfCell[(std::size_t) to]]
                    .sources.push_back (std::move (source));
        }

    // The sink as a host node, so the plan writes the output pair after everything it reads.
    HostNode outNode;
    outNode.sink = true;
    outNode.sources = std::move (outSources);
    hostNodes.push_back (std::move (outNode));
}

bool ChainPlan::Build::orderHost()
{
    std::vector<bool> placed (hostNodes.size(), false);

    for (bool progress = true; progress && (int) renderOrder.size() < (int) hostNodes.size();)
    {
        progress = false;

        for (int index = 0; index < (int) hostNodes.size(); ++index)
        {
            if (placed[(std::size_t) index])
                continue;

            const HostNode& node = hostNodes[(std::size_t) index];
            bool ready = true;

            const auto blocked = [&] (const HostSource& source) {
                return (source.island >= 0
                        && ! placed[(std::size_t) islandNode[(std::size_t) source.island]])
                       || (source.node >= 0 && ! placed[(std::size_t) source.node]);
            };

            for (const HostSource& source : node.sources)
                ready = ready && ! blocked (source);

            if (node.island >= 0)
                for (const IslandInput& input : islands[(std::size_t) node.island].inputs)
                    ready = ready && ! blocked (input.source);

            if (! ready)
                continue;

            placed[(std::size_t) index] = true;
            renderOrder.push_back (index);
            progress = true;
        }
    }

    return renderOrder.size() == hostNodes.size();
}

// One plan block per kept cell, in cell order, so a slot keeps its place between builds.
bool ChainPlan::Build::placeBlocks()
{
    planOfCell.fill (-1);
    planBlocks.reserve (specs.size());

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.hasEffect (cell) || ! onPath (cell))
            continue;

        const int spec = specIndex[(std::size_t) cell];
        if (spec < 0)
            return false;

        planOfCell[(std::size_t) cell] = (int) planBlocks.size();
        auto& block = planBlocks.emplace_back (specs[(std::size_t) spec]);
        block.bypass = graph.cells[(std::size_t) cell].bypass;
    }

    return true;
}

bool ChainPlan::Build::prepareIslands()
{
    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        Island& island = islands[index];

        for (IslandInput& input : island.inputs)
            input.resampler.prepare (hostRate, island.rate, frames, island.deviceLatency,
                                     converters);

        for (IslandOutput& output : island.outputs)
            output.resampler.prepare (hostRate, island.rate, frames, island.deviceLatency,
                                      converters);

        if (island.inputs.empty() || island.outputs.empty())
            return false;

        const int maxDeviceFrames = island.inputs[0].resampler.getMaxDeviceFrames();
        for (const int cell : islandCells[index])
        {
            IslandBlock& part = island.parts[(std::size_t) rankOf[(std::size_t) cell]];
            part.block = planOfCell[(std::size_t) cell];
            part.outLeft.resize ((std::size_t) maxDeviceFrames);
            part.outRight.resize ((std::size_t) maxDeviceFrames);
            if (part.block < 0)
                continue;

            part.inLeft.resize ((std::size_t) maxDeviceFrames);
            part.inRight.resize ((std::size_t) maxDeviceFrames);

            Block& block = planBlocks[(std::size_t) part.block];
            block.glideFrames = std::max (1, (int) std::lround (island.rate * 0.01));
            block.deviceRate = island.rate;
            block.sleepFloor = getUnitSilence (block.unit);
            block.idleFloor = kIdleFloor;
            block.sleepAfter = getBlockSleepFrames (block.unit, block.effect, island.rate);
            block.alignPolicy = getAlignPolicy (block.unit, block.effect);
            block.fade.prepare (island.rate, maxDeviceFrames,
                                (std::size_t) std::lround (block.alignPolicy.fadeSeconds * island.rate));
            block.prepareStrip (maxDeviceFrames);
        }
    }

    return true;
}

void ChainPlan::Build::prepareDry()
{
    for (std::size_t index = 0; index < islands.size(); ++index)
    {
        Island& island = islands[index];
        std::vector<DryNetwork::Timing> times;
        for (const int cell : islandCells[index])
            times.push_back ({ offsetOf[(std::size_t) cell], arrivalOf[(std::size_t) cell] });
        std::vector<DryNetwork::Wire> wires;
        for (std::size_t i = 0; i < island.parts.size(); ++i)
        {
            const IslandBlock& part = island.parts[i];
            for (const auto& source : part.sources)
                wires.push_back ({ false, source.index, false, (int) i, source.mask });
            for (const auto& input : part.inputs)
                wires.push_back ({ true, input.index, false, (int) i, input.mask });
        }
        for (std::size_t i = 0; i < island.outputs.size(); ++i)
            for (const auto& source : island.outputs[i].sources)
                wires.push_back ({ false, source.index, true, (int) i, source.mask });

        island.dry.prepare (times, island.deviceLatency, wires, (int) island.inputs.size(),
                            (int) island.outputs.size(), island.inputs[0].resampler, frames,
                            island.inputs[0].resampler.getMaxDeviceFrames());
    }
}

// Latencies: an island's sources are lined up to the latest of them, and the sink to the
// longest path of the whole plan.
void ChainPlan::Build::lineUpSources()
{
    std::vector<int> latencies (hostNodes.size(), 0);

    const auto sourceLatency = [&] (const HostSource& source) {
        if (source.island >= 0)
            return islands[(std::size_t) source.island].latency;

        if (source.node >= 0)
            return latencies[(std::size_t) source.node];

        return 0;
    };

    for (const int index : renderOrder)
    {
        HostNode& node = hostNodes[(std::size_t) index];

        if (node.island >= 0)
        {
            Island& island = islands[(std::size_t) node.island];

            for (const IslandInput& input : island.inputs)
                island.inputLatency = std::max (island.inputLatency, sourceLatency (input.source));

            island.latency =
                island.inputLatency
                + (island.inputs.empty() ? 0 : island.inputs[0].resampler.getLatencySamples());

            for (IslandInput& input : island.inputs)
                input.source.delay = island.inputLatency - sourceLatency (input.source);

            for (IslandOutput& output : island.outputs)
            {
                output.left.assign ((std::size_t) frames, 0.0f);
                output.right.assign ((std::size_t) frames, 0.0f);
            }

            latencies[(std::size_t) index] = island.latency;
            continue;
        }

        int reach = 0;
        for (const HostSource& source : node.sources)
            reach = std::max (reach, sourceLatency (source));
        for (HostSource& source : node.sources)
            source.delay = reach - sourceLatency (source);

        if (node.sink)
            outLatency = reach;
        else
        {
            latencies[(std::size_t) index] = reach;
            node.left.resize ((std::size_t) frames);
            node.right.resize ((std::size_t) frames);
        }
    }
}

// Where the signal reaches each block, for modulation alignment.
void ChainPlan::Build::setAlignOffsets()
{
    for (const Island& island : islands)
    {
        const double downDelay = island.inputs.front().resampler.getInputDelay();

        for (const IslandBlock& part : island.parts)
        {
            if (part.block < 0)
                continue;
            Block& planned = planBlocks[(std::size_t) part.block];
            planned.alignOffset =
                (double) island.inputLatency
                + (double) offsetOf[(std::size_t) planned.cell] * hostRate / island.rate
                + downDelay;
        }
    }
}

// The host level's alignment lines, now that every delay is known.
void ChainPlan::Build::prepareLines()
{
    const auto prepareLine = [&] (HostSource& source) {
        if (source.delay <= 0)
            return;

        source.left.resize ((std::size_t) source.delay);
        source.right.resize ((std::size_t) source.delay);
        // All aligned inputs stay live until the island has read them.
        source.alignedLeft.resize ((std::size_t) frames);
        source.alignedRight.resize ((std::size_t) frames);
    };

    for (HostNode& node : hostNodes)
    {
        for (HostSource& source : node.sources)
            prepareLine (source);

        if (node.island >= 0)
            for (IslandInput& input : islands[(std::size_t) node.island].inputs)
                prepareLine (input.source);
    }
}

// How long every input has to stay zero before nothing in an island still rings: the filters of
// both conversions, every frame of delay it holds, and the dry network's history.
void ChainPlan::Build::sizeRest()
{
    for (Island& island : islands)
    {
        long delays = 0;
        for (const IslandBlock& part : island.parts)
            if (part.block >= 0)
                for (const auto& line : planBlocks[(std::size_t) part.block].dryLines)
                    delays += (long) line.size();

        const int filters =
            island.inputs.empty() ? 0 : island.inputs[0].resampler.getHistoryFrames();
        island.restFrames =
            filters
            + (int) std::ceil ((double) (delays + island.deviceLatency) * hostRate / island.rate)
            + 2 * frames + 64;
        island.sourceLeft.assign (island.inputs.size(), nullptr);
        island.sourceRight.assign (island.inputs.size(), nullptr);
    }
}

void ChainPlan::reset() noexcept
{
    std::fill (bypassLine.begin(), bypassLine.end(), std::array<float, 2> {});
    bypassWrite = 0;
    for (Island& island : islands)
    {
        for (IslandInput& input : island.inputs)
        {
            input.resampler.reset();
            std::fill (input.source.left.begin(), input.source.left.end(), 0.0f);
            std::fill (input.source.right.begin(), input.source.right.end(), 0.0f);
            input.source.position = 0;
        }

        for (IslandOutput& output : island.outputs)
        {
            output.resampler.reset();
            for (Feed& feed : output.sources)
                feed.reset();
        }

        for (IslandBlock& part : island.parts)
        {
            for (Feed& feed : part.sources)
                feed.reset();
            for (Feed& feed : part.inputs)
                feed.reset();
            std::fill (part.inLeft.begin(), part.inLeft.end(), 0.0f);
            std::fill (part.inRight.begin(), part.inRight.end(), 0.0f);
            std::fill (part.outLeft.begin(), part.outLeft.end(), 0.0f);
            std::fill (part.outRight.begin(), part.outRight.end(), 0.0f);
        }

        island.dry.reset();
        island.silentFrames = 0;
        island.resting = false;
    }

    for (HostNode& node : hostNodes)
    {
        std::fill (node.left.begin(), node.left.end(), 0.0f);
        std::fill (node.right.begin(), node.right.end(), 0.0f);

        for (HostSource& source : node.sources)
        {
            std::fill (source.left.begin(), source.left.end(), 0.0f);
            std::fill (source.right.begin(), source.right.end(), 0.0f);
            source.position = 0;
        }
    }

    for (std::vector<float>& line : dryLines)
        std::fill (line.begin(), line.end(), 0.0f);

    for (std::vector<float>& line : padLines)
        std::fill (line.begin(), line.end(), 0.0f);

    dryPositions = {};
    padPositions = {};

    for (Block& block : planBlocks)
    {
        block.fade.reset();
        block.engine->reset();
        block.resetStrip();
        block.aligned = false;
        block.nextPosition = 0.0;
        block.glideDone = block.glideTotal = 0;
        block.songFrames = 0;
        block.asleep = false;
        block.silentFrames = 0;
        block.heard = false;
        block.wakePosition = std::numeric_limits<double>::quiet_NaN();
    }
}

void ChainPlan::alignToSong (const SongPosition& song, int frames) noexcept
{
    const bool secondsKnown = std::isfinite (song.seconds);

    for (Block& block : planBlocks)
    {
        if (block.bypass)
            continue;

        const bool byBeats = getEffectInfo (block.unit, block.effect).engine->alignInBeats != 0;
        // A block with its own tempo counts its own beats at it.
        const double bpm = std::isfinite (block.bpm) ? block.bpm : song.bpm;
        const double beats = std::isfinite (block.songBeats) ? block.songBeats : song.beats;
        const bool beatsKnown = std::isfinite (beats) && std::isfinite (bpm) && bpm > 0.0;

        if (! song.playing || ! block.engine->isValid() || ! (byBeats ? beatsKnown : secondsKnown))
        {
            block.aligned = false;
            block.glideDone = block.glideTotal = 0;
            block.wakePosition = std::numeric_limits<double>::quiet_NaN();
            continue;
        }

        // The LFOs run where the block's input is, which the plan's own latency delays.
        const double perFrame = byBeats ? bpm / (60.0 * song.hostRate) : 1.0 / song.hostRate;
        const double position = (byBeats ? beats : song.seconds) - block.alignOffset * perFrame;

        if (block.sleeping())
        {
            // A resting engine's LFOs stand still, so the block aligns them as it wakes.
            block.wakePosition = position;
            block.wakeStep = byBeats ? bpm / (60.0 * block.deviceRate) : 1.0 / block.deviceRate;
        }
        else if (! block.aligned || std::abs (position - block.nextPosition) > (byBeats ? 0.01 : 0.005))
        {
            block.alignTo (position);
        }

        block.followSong (position, byBeats ? bpm / (60.0 * block.deviceRate) : 1.0 / block.deviceRate);
        block.nextPosition = position + frames * perFrame;
        block.aligned = true;
    }
}

void ChainPlan::process (float* left, float* right, int frames) noexcept
{
    if (left == nullptr || right == nullptr || maxHostFrames <= 0)
        return;

    for (int position = 0; position < frames; position += maxHostFrames)
    {
        const int count = std::min (maxHostFrames, frames - position);

        mainLeft = left + position;
        mainRight = right + position;

        for (const int index : renderOrder)
            renderNode (hostNodes[(std::size_t) index], count);

        delayThrough (padLines[0], padPositions[0], mainLeft, count, padAdvance);
        delayThrough (padLines[1], padPositions[1], mainRight, count, padAdvance);
    }
}

void ChainPlan::renderNode (HostNode& node, int frames) noexcept
{
    if (node.sink)
    {
        std::fill_n (mixLeft.data(), frames, 0.0f);
        std::fill_n (mixRight.data(), frames, 0.0f);

        for (HostSource& source : node.sources)
            addSource (source, mixLeft.data(), mixRight.data(), frames);

        std::copy_n (mixLeft.data(), frames, mainLeft);
        std::copy_n (mixRight.data(), frames, mainRight);
        return;
    }

    if (node.island >= 0)
    {
        renderIsland (islands[(std::size_t) node.island], frames);
        return;
    }

    std::fill_n (node.left.data(), frames, 0.0f);
    std::fill_n (node.right.data(), frames, 0.0f);

    for (HostSource& source : node.sources)
        addSource (source, node.left.data(), node.right.data(), frames);
}

void ChainPlan::resolveSource (HostSource& source, int frames, const float*& left,
                               const float*& right) noexcept
{
    if (source.island >= 0)
    {
        const IslandOutput& output =
            islands[(std::size_t) source.island].outputs[(std::size_t) source.output];
        left = output.left.data();
        right = output.right.data();
    }
    else if (source.node >= 0)
    {
        const HostNode& node = hostNodes[(std::size_t) source.node];
        left = node.left.data();
        right = node.right.data();
    }
    else
    {
        // In is the only fixed cell that feeds a cable.
        left = mainLeft;
        right = mainRight;
    }

    if (source.delay <= 0)
        return;

    float* ringLeft = source.left.data();
    float* ringRight = source.right.data();
    const int size = (int) source.left.size();
    int index = source.position;

    for (int i = 0; i < frames; ++i)
    {
        source.alignedLeft[(std::size_t) i] = ringLeft[index];
        source.alignedRight[(std::size_t) i] = ringRight[index];
        ringLeft[index] = left[i];
        ringRight[index] = right[i];

        if (++index == size)
            index = 0;
    }

    source.position = index;
    left = source.alignedLeft.data();
    right = source.alignedRight.data();
}

void ChainPlan::addSource (HostSource& source, float* outLeft, float* outRight,
                           int frames) noexcept
{
    const float* left = nullptr;
    const float* right = nullptr;
    resolveSource (source, frames, left, right);
    sumWires (source.mask, left, right, outLeft, outRight, frames);
}

void ChainPlan::Feed::reset() noexcept
{
    std::fill (delay.begin(), delay.end(), std::array<float, 2> {});
    position = 0;
}

void ChainPlan::Feed::add (const float* left, const float* right, float* outLeft, float* outRight,
                           int frames) noexcept
{
    if (delay.empty())
    {
        sumWires (mask, left, right, outLeft, outRight, frames);
        return;
    }

    // Delay the source once even when a pin feeds both destinations.
    for (int i = 0; i < frames; ++i)
    {
        const auto pair = delay[position];
        delay[position] = { left[i], right[i] };
        if (++position == delay.size())
            position = 0;

        if (mask & kWireLL) outLeft[i] += pair[0];
        if (mask & kWireLR) outRight[i] += pair[0];
        if (mask & kWireRL) outLeft[i] += pair[1];
        if (mask & kWireRR) outRight[i] += pair[1];
    }
}

void ChainPlan::renderIsland (Island& island, int frames) noexcept
{
    if (island.inputs.empty())
        return;

    int deviceFrames = 0;
    const bool restore = island.dry.ready();
    int quiet = frames;

    for (std::size_t index = 0; index < island.inputs.size(); ++index)
    {
        resolveSource (island.inputs[index].source, frames, island.sourceLeft[index],
                       island.sourceRight[index]);
        quiet = std::min (quiet, zeroTail (island.sourceLeft[index], island.sourceRight[index],
                                           frames));
    }

    // The conversions and delay lines hold zeros once every block has rested, and every input has
    // been zero, for as long as they remember.
    const bool idle = quiet == frames && islandRests (island);
    island.resting = restIslands && idle && island.silentFrames >= island.restFrames;
    island.silentFrames = idle ? std::min (island.silentFrames + frames, island.restFrames) : 0;

    if (island.resting)
    {
        for (IslandInput& input : island.inputs)
            deviceFrames = input.resampler.skipDown (frames);

        if (restore)
            island.dry.advanceClock (frames, deviceFrames);

        for (IslandOutput& output : island.outputs)
        {
            output.resampler.skipUp (deviceFrames, frames);
            std::fill_n (output.left.data(), frames, 0.0f);
            std::fill_n (output.right.data(), frames, 0.0f);
        }

        return;
    }

    const auto& clock = island.inputs.front().resampler;
    const double phase = clock.nextDeviceOffset() * clock.getDevicePerHost();

    for (std::size_t index = 0; index < island.inputs.size(); ++index)
    {
        IslandInput& input = island.inputs[index];
        deviceFrames = input.resampler.down (island.sourceLeft[index], island.sourceRight[index],
                                             frames);

        if (restore)
            island.dry.push ((int) index, island.sourceLeft[index], island.sourceRight[index],
                             frames, input.resampler.getDeviceIn (0),
                             input.resampler.getDeviceIn (1), deviceFrames);
    }

    const auto sumBlocks = [&] (std::vector<Feed>& sources, float* left, float* right) {
        std::fill_n (left, deviceFrames, 0.0f);
        std::fill_n (right, deviceFrames, 0.0f);
        for (auto& feed : sources)
        {
            const IslandBlock& source = island.parts[(std::size_t) feed.index];
            feed.add (source.outLeft.data(), source.outRight.data(), left, right, deviceFrames);
        }
    };

    for (std::size_t i = 0; i < island.parts.size(); ++i)
    {
        IslandBlock& part = island.parts[i];
        const bool pass = part.block < 0 || planBlocks[(std::size_t) part.block].bypass;
        float* left = pass ? part.outLeft.data() : part.inLeft.data();
        float* right = pass ? part.outRight.data() : part.inRight.data();
        sumBlocks (part.sources, left, right);
        for (auto& feed : part.inputs)
        {
            const Resampler& input = island.inputs[(std::size_t) feed.index].resampler;
            feed.add (input.getDeviceIn (0), input.getDeviceIn (1), left, right, deviceFrames);
        }

        if (! pass && deviceFrames > 0)
        {
            auto& block = planBlocks[(std::size_t) part.block];
            if (block.sleeping())
                block.wakePosition += phase * block.wakeStep;
            block.renderStrip (left, right, part.outLeft.data(), part.outRight.data(), deviceFrames,
                               restore ? &island.dry.track (i) : nullptr);
        }
    }

    if (restore)
        island.dry.render (frames, deviceFrames);

    for (std::size_t index = 0; index < island.outputs.size(); ++index)
    {
        IslandOutput& output = island.outputs[index];
        sumBlocks (output.sources, output.resampler.getDeviceOut (0),
                   output.resampler.getDeviceOut (1));

        if (restore)
            island.dry.removeDevice ((int) index, output.resampler.getDeviceOut (0),
                                     output.resampler.getDeviceOut (1), deviceFrames);

        output.resampler.up (deviceFrames, output.left.data(), output.right.data(), frames);

        if (restore)
            island.dry.addHost ((int) index, output.left.data(), output.right.data(), frames);
    }
}

int ChainPlan::restingIslands() const noexcept
{
    return (int) std::count_if (islands.begin(), islands.end(),
                                [] (const Island& island) { return island.resting; });
}

bool ChainPlan::islandRests (const Island& island) const noexcept
{
    for (const IslandBlock& part : island.parts)
    {
        if (part.block < 0)
            continue;
        const Block& block = planBlocks[(std::size_t) part.block];

        if (! block.bypass
            && (! block.asleep || block.gains[0].moving() || block.gains[1].moving()))
            return false;
    }

    return true;
}
