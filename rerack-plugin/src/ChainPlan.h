#pragma once

#include "BlockStrip.h"
#include "ChainGraph.h"
#include "DryNetwork.h"
#include "EffectEngine.h"
#include "KnobCrossfade.h"
#include "LevelMeter.h"
#include "Resampler.h"

#include <array>
#include <cstddef>
#include <limits>
#include <vector>

// Fixed processing delay in device frames at the given host rate.
int getUnitDeviceLatency (int unit, int effect, double hostRate);

// The level a unit hears as silence at its input: the least significant bit of its word.
float getUnitSilence (int unit);
// Allow idle DC and limit cycles below -72 dBFS.
inline constexpr float kIdleFloor = 0x1p-12f;
// Zero disables sleep.
int getBlockSleepFrames (int unit, int effect, double deviceRate);

// How a block takes a jump of the song position. With glideSeconds the effect's modulation glides
// to the new position, for longer when the jump is long so its speed stays moderate. Without one,
// and for a jump too long to glide or from a position the block never followed, the output
// crossfades from the old phase over fadeSeconds while the modulation jumps.
struct AlignPolicy
{
    double glideSeconds = 0.0;
    double fadeSeconds = 0.1;
};

AlignPolicy getAlignPolicy (int unit, int effect);

// A gain that ramps to its target over a fixed number of frames.
struct GainGlide
{
    float current = 1.0f;
    float target = 1.0f;
    float step = 0.0f;
    int remaining = 0;
};

// Moves the gain to `target` at once, or ramps it there over `frames` calls of nextGain.
inline void setGlide (GainGlide& glide, float target, bool ramp, int frames) noexcept
{
    if (! ramp)
    {
        glide.target = target;
        glide.current = target;
        glide.step = 0.0f;
        glide.remaining = 0;
        return;
    }

    if (target == glide.target)
        return;

    glide.target = target;
    glide.step = (target - glide.current) / (float) frames;
    glide.remaining = frames;
}

inline float nextGain (GainGlide& glide) noexcept
{
    if (glide.remaining > 0)
    {
        glide.current += glide.step;
        if (--glide.remaining == 0)
            glide.current = glide.target;
    }

    return glide.current;
}

struct StripGlide
{
    GainGlide input, wet;
    GainGlide dry { 0.0f, 0.0f };

    void set (const StripSettings& settings, bool glide, int frames) noexcept
    {
        const auto gains = stripGains (settings);
        setGlide (input, gains.input, glide, frames);
        setGlide (wet, gains.wet, glide, frames);
        setGlide (dry, gains.dry, glide, frames);
    }

    bool moving() const noexcept { return input.remaining || wet.remaining || dry.remaining; }
};

// What the plugin resolved for one block of the graph: its effect and the engines it runs on.
struct PlanBlockSpec
{
    PlanBlockSpec (int index, const GridBlock& block, IEngine* live = nullptr,
                   IEngine* copy = nullptr, BlockMeter* levels = nullptr)
        : cell (index), slot (block.slot), unit (block.unit), effect (block.effect),
          engine (live), shadow (copy), meter (levels)
    {
    }

    int cell;
    int slot;
    int unit;
    int effect;
    IEngine* engine;
    IEngine* shadow;
    BlockMeter* meter;
};

// Align before each sum in its own clock domain. Every output pair then has a single
// arrival time, even when the two pins took different paths.
class ChainPlan
{
public:
    // One effect of the graph. A bypassed block that acts as a plain wire is listed but never
    // rendered, so the plugin keeps its engine. The audio thread fills the
    // knob values, the strip and the beat length from the parameters before the plan renders.
    struct Block : PlanBlockSpec
    {
        explicit Block (const PlanBlockSpec& spec) : PlanBlockSpec (spec) {}

        rr_input_mode monoMode = RR_MODE_NONE;
        int glideFrames = 1;
        double alignOffset = 0.0; // host frames from the plan's input to this block's input
        std::array<int, kMaxKnobs> values {};
        StereoStrip strip;
        // The tempo the block runs at: its own, or the rack's. `songBeats` is the beat count its LFOs
        // follow while it counts its own, NaN while they follow the rack's count.
        double bpm = std::numeric_limits<double>::quiet_NaN();
        double beatMs = std::numeric_limits<double>::quiet_NaN();
        double songBeats = std::numeric_limits<double>::quiet_NaN();
        KnobCrossfade fade;
        AlignPolicy alignPolicy;
        double nextPosition = 0.0; // the song position the block's LFOs expect next
        bool aligned = false;
        bool bypass = false; // stored but switched off: passes its input through, runs no engine

        // The engine rests once its input stays under `sleepFloor` and its output under
        // `idleFloor` for `sleepAfter` device frames: it stops running, its output is zero, and
        // the first input frame at or over the floor wakes it. 0 frames never rests.
        int sleepAfter = 0;
        float sleepFloor = 0.0f;
        float idleFloor = 0.0f;
        double deviceRate = 0.0;
        // Where the engine's LFOs belong at the first frame of the call it wakes in, and what a
        // device frame adds to it; beats or seconds, as required by the engine. NaN when
        // the transport does not run.
        double wakePosition = std::numeric_limits<double>::quiet_NaN();
        double wakeStep = 0.0;

        bool sleeping() const noexcept { return asleep; }
        bool gliding() const noexcept { return glideDone < glideTotal; }
        // The knobs the audio thread read, applied: with De-pop a crossfade, except to a sleeping
        // engine, whose silent output has nothing to fade.
        void updateKnobs (bool enabled);
        // glide false snaps the strip's gains to `strip`, true ramps them there.
        void setStripTargets (bool glide) noexcept;
        void render (const float* inLeft, const float* inRight, float* outLeft, float* outRight,
                     int frames) noexcept;

    private:
        friend class ChainPlan;

        void prepareStrip (int maxFrames);
        void resetStrip() noexcept;
        // The song position at the block's input for the first frame of this call, and what a
        // device frame adds to it.
        void followSong (double position, double step) noexcept;
        // Puts the LFOs where the song position `position` belongs: glides there, crossfades there
        // or jumps there.
        void alignTo (double position);
        void moveLfos (double position) noexcept;
        double glideOffsetNow() const noexcept;
        void processEngine (const float* inLeft, const float* inRight, float* outLeft,
                            float* outRight, int frames) noexcept;
        void renderEngine (const float* inLeft, const float* inRight, float* outLeft,
                           float* outRight, int frames) noexcept;
        void noteSilence (const float* inLeft, const float* inRight, const float* outLeft,
                          const float* outRight, int frames) noexcept;
        void renderStrip (const float* inLeft, const float* inRight, float* outLeft,
                          float* outRight, int frames, DryNetwork::Track* track) noexcept;

        // The plain strip's gains until the first setStripTargets.
        StereoStrip appliedStrip;
        std::array<StripGlide, 2> gains;
        std::vector<float> stripLeft, stripRight; // what reaches the effect, one call
        std::array<std::vector<float>, 2> dryLines, wetLines;
        std::array<int, 2> wetPositions {};
        FractionalDelay wetFraction;
        float wetSign = 1.0f;
        std::array<int, 2> dryPositions {};
        bool depop = true; // as of the last updateKnobs

        // The glide to the song position: the engine is told songPosition plus what is left of
        // glideOffset before each short piece, so its modulation never steps.
        double songPosition = 0.0;
        double songStep = 0.0;
        int songFrames = 0; // device frames of this call rendered so far
        double glideOffset = 0.0;
        int glideTotal = 0;
        int glideDone = 0;
        bool asleep = false;
        int silentFrames = 0; // the frames in a row the input and the output stayed under the floor
        bool heard = false; // a sound has reached the block since it was reset
    };

    bool build (const ChainGraph& graph, double hostRate, int maxHostFrames,
                const std::vector<PlanBlockSpec>& specs,
                ConverterMode mode = ConverterMode::studio);
    void reset() noexcept;
    // left and right hold the input pair and are overwritten by the output pair.
    void process (float* left, float* right, int frames) noexcept;
    // Where the song stands at the first frame of a call.
    struct SongPosition
    {
        bool playing = false;
        double beats = std::numeric_limits<double>::quiet_NaN();   // NaN when the host gives none
        double bpm = std::numeric_limits<double>::quiet_NaN();
        double seconds = std::numeric_limits<double>::quiet_NaN(); // from the host's project time
        double hostRate = 44100.0;
    };

    // Puts each block's free-running modulation where the song position puts it at the block's
    // input, on a start, after a jump and when its latency changed. A resting block waits for its wake. Call it before process().
    void alignToSong (const SongPosition& song, int frames) noexcept;

    // Delays the host's input pair, in place, by exactly the plan's latency: the master dry, as
    // late as the chain's own output.
    void delayDry (float* left, float* right, int frames) noexcept;

    void prepareBypass (int history, int frames);
    void takeHistory (ChainPlan& previous) noexcept;
    void captureInput (const float* left, const float* right, int frames) noexcept;
    void readBypass (float* left, float* right, int frames, int lookahead) const noexcept;

    // An island whose blocks all rest, whose gains stand still and whose inputs have held exact
    // zeros for as long as it remembers skips its conversions: what it would play is zeros too.
    bool restIslands = true;

    // The islands that skipped their conversions in the last call.
    int restingIslands() const noexcept;

    // What the plan delays the host's pair by: the longest path, plus the padding.
    int latency() const noexcept { return outLatency + (int) padLines[0].size() - padAdvance; }
    // Reserve room in the fixed budget for the limiter without reallocating on a toggle.
    void setLookahead (int frames) noexcept
    {
        padAdvance = std::min (frames, (int) padLines[0].size());
    }
    int graphLatency() const noexcept { return outLatency; }
    // Delays the output so latency() is at least `frames`, at the host rate; a graph that already
    // needs more is left alone. Allocates, so it belongs on the main thread.
    void padTo (int frames);
    ConverterMode converterMode() const noexcept { return converters; }
    std::vector<Block>& blocks() noexcept { return planBlocks; }
    const std::vector<Block>& blocks() const noexcept { return planBlocks; }

    // The link of the list the plugin's audio thread retires its plans on.
    ChainPlan* nextRetired = nullptr;

private:
    // Only automatic latency alignment buffers a host source.
    struct HostSource
    {
        WireMask mask = kWireStereo;
        int node = -1;     // the host node that feeds it, -1 for the host's own pair
        int island = -1;   // the island whose output feeds it, -1 for a node or a pair
        int output = -1;
        int delay = 0;
        std::vector<float> left, right;
        std::vector<float> alignedLeft, alignedRight;
        int position = 0;
    };

    struct IslandInput
    {
        HostSource source;
        Resampler resampler;
    };

    struct Feed
    {
        int index;
        WireMask mask;
        std::vector<std::array<float, 2>> delay;
        std::size_t position = 0;

        Feed (int source, WireMask pins, int frames)
            : index (source), mask (pins), delay ((std::size_t) frames) {}
        void reset() noexcept;
        void add (const float* left, const float* right, float* outLeft, float* outRight,
                  int frames) noexcept;
    };

    struct IslandOutput
    {
        int cell = -1;
        Resampler resampler;
        std::vector<Feed> sources;
        std::vector<float> left, right;
    };

    struct IslandBlock
    {
        int block = -1; // -1 for a junction inside the island
        std::vector<Feed> sources, inputs;
        std::vector<float> inLeft, inRight;
        std::vector<float> outLeft, outRight;
    };

    struct Island
    {
        double rate = 0.0;
        int deviceLatency = 0; // its longest forward path, device frames
        int inputLatency = 0; // host frames the external sources are lined up to
        int latency = 0; // host frames from the plan input through this island
        std::vector<IslandBlock> parts; // in render order
        std::vector<IslandInput> inputs;
        std::vector<IslandOutput> outputs;
        DryNetwork dry; // restores the dry paths the conversions band-limit
        std::vector<const float*> sourceLeft, sourceRight; // what each input reads this call
        int restFrames = 0; // host frames of silent inputs after which nothing in it still rings
        int silentFrames = 0; // the host frames in a row its blocks rested and its inputs were zero
        bool resting = false;
    };

    // One host-level processor, in render order: an island, a cell that sums and passes its sum
    // on, or the sink that writes the host's output pair.
    struct HostNode
    {
        int island = -1;
        bool sink = false;
        std::vector<HostSource> sources;
        std::vector<float> left, right;
    };

    void renderNode (HostNode& node, int frames) noexcept;
    void renderIsland (Island& island, int frames) noexcept;
    bool islandRests (const Island& island) const noexcept;
    void addSource (HostSource& source, float* outLeft, float* outRight, int frames) noexcept;
    void resolveSource (HostSource& source, int frames, const float*& left,
                        const float*& right) noexcept;

    struct Build;

    bool buildPlan (const ChainGraph& graph, double hostRate, int frames,
                    const std::vector<PlanBlockSpec>& specs, bool group);

    ConverterMode converters = ConverterMode::studio;
    std::vector<Block> planBlocks;
    std::vector<Island> islands;
    std::vector<HostNode> hostNodes;
    std::vector<int> renderOrder; // host node indices, sources first
    std::vector<HostSource> outSources;

    std::array<std::vector<float>, 2> dryLines; // delayDry's, one per channel
    std::array<int, 2> dryPositions {};
    std::vector<float> mixLeft, mixRight; // the sink's sum of its sources
    // The host's pair of this call: In is read from it and the sink writes it.
    float* mainLeft = nullptr;
    float* mainRight = nullptr;
    int maxHostFrames = 0;
    int outLatency = 0;
    int padAdvance = 0;
    std::array<std::vector<float>, 2> padLines;
    std::array<int, 2> padPositions {};
    std::vector<std::array<float, 2>> bypassLine;
    std::size_t bypassWrite = 0;
};
