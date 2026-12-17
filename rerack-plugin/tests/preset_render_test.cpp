// Every factory preset has to load strictly and render through the plan at any host rate, with the
// latency the island rules promise. The two hardest presets are timed as well.
#include "ChainGraph.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"
#include "MasterSection.h"
#include "ParamLayout.h"
#include "PresetFile.h"
#include "Resampler.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#ifndef PRESETS_DIR
 #error "PRESETS_DIR must be defined by the plugin build"
#endif

namespace
{
constexpr double kRates[] { 44100.0, 48000.0, 96000.0 };
constexpr int kBlock = 512;
// Of the noise a second of audio is rendered from.
constexpr double kPi = 3.14159265358979323846;

// The beat the plugin gives a block when the host plays no tempo of its own.
double presetBeatMs (const Preset& preset, int slot)
{
    const double bpm = preset.hasManualBpm ? preset.manualBpm : 120.0;
    return beatMsOf (tempoOf (preset.tempo[(std::size_t) slot], bpm));
}

int failures = 0;

void check (bool condition, const std::string& label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label.c_str());
        ++failures;
    }
}

struct Signal
{
    std::vector<float> left, right;

    explicit Signal (int frames)
        : left ((std::size_t) frames, 0.0f), right ((std::size_t) frames, 0.0f)
    {
    }

    void fill (double rate, unsigned seed)
    {
        for (std::size_t i = 0; i < left.size(); ++i)
        {
            const double t = (double) i / rate;
            left[i] = (float) (0.1 * std::sin (2.0 * kPi * 220.0 * t) + noise (seed + 1u, i));
            right[i] = (float) (0.1 * std::sin (2.0 * kPi * 330.0 * t) + noise (seed + 2u, i));
        }
    }

    float peak() const
    {
        float loudest = 0.0f;

        for (std::size_t i = 0; i < left.size(); ++i)
            loudest = std::max ({ loudest, std::abs (left[i]), std::abs (right[i]) });

        return loudest;
    }

    bool finite() const
    {
        for (std::size_t i = 0; i < left.size(); ++i)
            if (! std::isfinite (left[i]) || ! std::isfinite (right[i]))
                return false;

        return true;
    }

private:
    static double noise (unsigned seed, std::size_t frame)
    {
        seed = seed * 1664525u + 1013904223u + (unsigned) frame * 22695477u;
        return ((double) (seed >> 8) / 16777216.0 - 0.5) * 0.02;
    }
};

// A preset block's knobs as its engine runs them.
std::array<int, kMaxKnobs> engineValues (const Preset& preset, int slot, int unit, int effect)
{
    const EffectInfo& info = getEffectInfo (unit, effect);
    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] =
            engineRaw (info.knobs[knob], preset.knobs[(std::size_t) slot][(std::size_t) knob]);

    return values;
}

// The engines and the plan a plugin publishes for one preset.
struct Rig
{
    std::vector<std::unique_ptr<IEngine>> engines;
    std::vector<std::unique_ptr<IEngine>> shadows;
    ChainPlan plan;
    MasterSection master;
    MeterSide inputMeter;

    bool prepare (const Preset& preset, double hostRate, int frames)
    {
        std::vector<PlanBlockSpec> specs;

        for (int cell = 0; cell < kGridCells; ++cell)
        {
            if (! preset.graph.hasEffect (cell))
                continue;

            const GridBlock& block = preset.graph.cells[(std::size_t) cell];
            const std::array<int, kMaxKnobs> values = engineValues (preset, block.slot, block.unit,
                                                                    block.effect);

            engines.push_back (createEffectEngine (block.unit, block.effect));
            shadows.push_back (createEffectEngine (block.unit, block.effect));
            if (! engines.back() || ! shadows.back())
                return false;

            const auto context = getEngineContext (block.unit, hostRate);
            const double beatMs = presetBeatMs (preset, block.slot);
            engines.back()->prepare (context, values.data(), beatMs);
            shadows.back()->prepare (context, values.data(), beatMs);

            specs.emplace_back (cell, block, engines.back().get(), shadows.back().get());
        }

        if (! plan.build (preset.graph, hostRate, frames, specs))
            return false;

        master.prepare (hostRate, frames);
        master.setSettings (preset.master, false);

        for (ChainPlan::Block& block : plan.blocks())
        {
            block.values = engineValues (preset, block.slot, block.unit, block.effect);
            block.beatMs = presetBeatMs (preset, block.slot);
            block.strip = preset.strips[(std::size_t) block.slot];
            block.setStripTargets (false);
        }

        return true;
    }

    void run (Signal& signal)
    {
        int position = 0;

        while (position < (int) signal.left.size())
        {
            const int size = std::min (kBlock, (int) signal.left.size() - position);
            master.process (&plan, signal.left.data() + position, signal.right.data() + position,
                            size, inputMeter);
            position += size;
        }
    }
};

int resamplerLatency (double hostRate, double deviceRate, int deviceLatency)
{
    Resampler resampler;
    resampler.prepare (hostRate, deviceRate, kBlock, deviceLatency);
    return resampler.getLatencySamples();
}

// What a plan can reach from a source cell and still reaches a sink from, either direction.
struct Reach
{
    const ChainGraph* graph = nullptr;
    std::array<bool, kGridCells> fed {};
    std::array<bool, kGridCells> sinkward {};

    bool onPath (int cell) const
    {
        return fed[(std::size_t) cell] && sinkward[(std::size_t) cell];
    }

    bool wired (int from, int to) const
    {
        return graph->connected (from, to) && onPath (from) && onPath (to);
    }
};

Reach reachability (const ChainGraph& graph)
{
    Reach reach;
    reach.graph = &graph;
    reach.fed[(std::size_t) kInputCell] = true;
    reach.sinkward[(std::size_t) kOutputCell] = true;

    for (bool changed = true; changed;)
    {
        changed = false;

        for (int from = 0; from < kGridCells; ++from)
            for (int to = 0; to < kGridCells; ++to)
            {
                if (! graph.connected (from, to))
                    continue;

                if (reach.fed[(std::size_t) from] && ! reach.fed[(std::size_t) to])
                {
                    reach.fed[(std::size_t) to] = true;
                    changed = true;
                }

                if (reach.sinkward[(std::size_t) to] && ! reach.sinkward[(std::size_t) from])
                {
                    reach.sinkward[(std::size_t) from] = true;
                    changed = true;
                }
            }
    }

    return reach;
}

// The latency the island rules promise, worked out a second way: the blocks of one rate form an
// island, its longest path is the frames it adds, and the sinks line up to the longest of them.
int expectedLatency (const ChainGraph& graph, double hostRate)
{
    const Reach reach = reachability (graph);

    // Every kept block of one device rate is one island: a factory preset holds a single unit, so
    // the merge that shares the domain's conversion always applies.
    std::vector<std::vector<int>> islands;
    std::vector<int> rates;

    for (int cell = 0; cell < kGridCells; ++cell)
    {
        if (! graph.hasEffect (cell) || ! reach.onPath (cell))
            continue;

        const int rate = (int) std::lround (getUnitDeviceRate (graph.cells[(std::size_t) cell].unit,
                                                              hostRate));
        const auto found = std::find (rates.begin(), rates.end(), rate);
        int index = (int) (found - rates.begin());

        if (found == rates.end())
        {
            index = (int) rates.size();
            rates.push_back (rate);
            islands.emplace_back();
        }

        islands[(std::size_t) index].push_back (cell);
    }

    int latency = 0;

    for (const std::vector<int>& cells : islands)
    {
        const bool anyLive = std::any_of (cells.begin(), cells.end(), [&] (int cell) {
            return ! graph.cells[(std::size_t) cell].bypass;
        });
        if (! anyLive)
            continue;

        const int count = (int) cells.size();
        std::vector<char> pairs ((std::size_t) (count * count), 0);

        for (int i = 0; i < count; ++i)
            for (int j = 0; j < count; ++j)
                if (i != j && reach.wired (cells[(std::size_t) i], cells[(std::size_t) j]))
                    pairs[(std::size_t) (i * count + j)] = 1;

        std::vector<int> incoming ((std::size_t) count, 0);

        for (int from = 0; from < count; ++from)
            for (int to = 0; to < count; ++to)
                if (pairs[(std::size_t) (from * count + to)] != 0)
                    ++incoming[(std::size_t) to];

        std::vector<int> outOffset ((std::size_t) count, 0);
        std::vector<int> inOffset ((std::size_t) count, 0);

        for (bool progress = true; progress;)
        {
            progress = false;

            for (int block = 0; block < count; ++block)
            {
                if (incoming[(std::size_t) block] != 0)
                    continue;

                incoming[(std::size_t) block] = -1;
                progress = true;

                const int cell = cells[(std::size_t) block];

                for (int from = 0; from < count; ++from)
                    if (pairs[(std::size_t) (from * count + block)] != 0)
                        inOffset[(std::size_t) block] =
                            std::max (inOffset[(std::size_t) block],
                                      outOffset[(std::size_t) from]);

                const GridBlock& placed = graph.cells[(std::size_t) cell];
                outOffset[(std::size_t) block] =
                    inOffset[(std::size_t) block]
                    + (placed.bypass ? 0 : getUnitDeviceLatency (placed.unit, placed.effect, hostRate));

                for (int to = 0; to < count; ++to)
                    if (pairs[(std::size_t) (block * count + to)] != 0)
                        --incoming[(std::size_t) to];
            }
        }

        int deviceLatency = 0;
        for (int block = 0; block < count; ++block)
            deviceLatency = std::max (deviceLatency, outOffset[(std::size_t) block]);

        latency = std::max (latency,
                            resamplerLatency (hostRate,
                                              getUnitDeviceRate (
                                                  graph.cells[(std::size_t) cells[0]].unit, hostRate),
                                              deviceLatency));
    }

    return latency;
}

// The blocks a plan has to hold: fed from a source and reaching a sink, either direction.
int expectedBlocks (const ChainGraph& graph)
{
    const Reach reach = reachability (graph);

    int blocks = 0;
    for (int cell = 0; cell < kGridCells; ++cell)
        if (graph.hasEffect (cell) && reach.onPath (cell))
            ++blocks;

    return blocks;
}

bool readFile (const std::filesystem::path& path, std::string& text)
{
    std::FILE* file = std::fopen (path.c_str(), "rb");
    if (file == nullptr)
        return false;

    char chunk[4096];
    for (std::size_t read = std::fread (chunk, 1, sizeof (chunk), file); read > 0;
         read = std::fread (chunk, 1, sizeof (chunk), file))
        text.append (chunk, read);

    std::fclose (file);
    return true;
}

std::vector<std::filesystem::path> presetFiles()
{
    std::vector<std::filesystem::path> files;
    std::error_code error;
    const std::filesystem::path folder (PRESETS_DIR);

    if (! std::filesystem::is_directory (folder, error))
        return files;

    for (const auto& entry : std::filesystem::recursive_directory_iterator (folder, error))
        if (entry.is_regular_file() && entry.path().extension() == ".json")
            files.push_back (entry.path());

    std::sort (files.begin(), files.end());
    return files;
}

// Whether a block's effect itself puts sound on the test signal. A long delay that has not
// arrived yet, or a patch that does not route its input to an output, is silent by its settings,
// so a silent plan for that block is not a lost path.
bool blockAudible (const Preset& preset, double hostRate, int latency, unsigned seed, int cell)
{
    const GridBlock& block = preset.graph.cells[(std::size_t) cell];
    if (block.bypass)
        return true;
    const auto& strip = preset.strips[(std::size_t) block.slot];
    const auto l = stripGains (strip.channels[0]);
    const auto r = stripGains (strip.channels[1]);
    if (l.dry != 0.0f || r.dry != 0.0f)
        return true;
    if (l.wet == 0.0f && r.wet == 0.0f)
        return false;

    const double deviceRate = getUnitDeviceRate (block.unit, hostRate);
    const auto context = getEngineContext (block.unit, hostRate);

    auto engine = createEffectEngine (block.unit, block.effect);
    if (! engine)
        return false;

    const std::array<int, kMaxKnobs> values =
        engineValues (preset, block.slot, block.unit, block.effect);
    engine->prepare (context, values.data(), presetBeatMs (preset, block.slot));
    if (! engine->isValid())
        return true;

    const int hostFrames = (int) std::lround (hostRate);
    const int usable = std::max (0, hostFrames - latency);
    const int deviceFrames = (int) std::floor ((double) usable * deviceRate / hostRate);
    Signal input (deviceFrames);
    input.fill (deviceRate, seed);
    std::vector<float> left (input.left.size()), right (input.right.size());
    std::vector<float> outLeft (input.left.size()), outRight (input.right.size());
    for (std::size_t i = 0; i < input.left.size(); ++i)
    {
        left[i] = input.left[i] * l.input;
        right[i] = input.right[i] * r.input;
    }

    for (std::size_t at = 0; at < left.size(); at += (std::size_t) kBlock)
    {
        const int count = (int) std::min ((std::size_t) kBlock, left.size() - at);
        engine->process (left.data() + at, right.data() + at, outLeft.data() + at,
                         outRight.data() + at, count);
    }

    for (std::size_t i = 0; i < outLeft.size(); ++i)
        if (outLeft[i] * l.wet != 0.0f || outRight[i] * r.wet != 0.0f)
            return true;

    return false;
}

void testPresets()
{
    std::error_code error;
    const std::filesystem::path folder (PRESETS_DIR);
    const bool present = std::filesystem::is_directory (folder, error);
    if (! present)
        std::printf ("  [FAIL] the factory preset folder %s is missing\n", PRESETS_DIR);
    check (present, "the factory preset folder exists");

    const std::vector<std::filesystem::path> files = presetFiles();
    check (! files.empty(), "the factory preset folder holds presets");

    int filesRead = 0;
    int renders = 0;

    for (const std::filesystem::path& path : files)
    {
        std::string text;
        if (! readFile (path, text))
        {
            check (false, path.string());
            continue;
        }

        Preset preset;
        PresetDiagnostics diagnostics;
        const bool read = readPreset (text, true, preset, diagnostics);
        if (! read)
            std::printf ("  [FAIL] %s: %s\n", path.c_str(), diagnostics.error.c_str());

        check (read, path.string() + " reads strictly");
        if (! read)
            continue;

        ++filesRead;
        const int blocks = expectedBlocks (preset.graph);

        for (const double rate : kRates)
        {
            Rig rig;
            const bool built = rig.prepare (preset, rate, kBlock);
            check (built, path.string() + " builds at " + std::to_string ((int) rate));
            if (! built)
                continue;

            check ((int) rig.plan.blocks().size() == blocks,
                   path.string() + " holds every block on the signal path");

            const int expected = expectedLatency (preset.graph, rate);
            if (rig.plan.latency() != expected)
                std::printf ("  [FAIL] %s at %d: latency %d, expected %d\n", path.c_str(),
                             (int) rate, rig.plan.latency(), expected);

            check (rig.plan.latency() == expected,
                   path.string() + " reports the longest path at " + std::to_string ((int) rate));

            Signal signal ((int) std::lround (rate));
            signal.fill (rate, (unsigned) (filesRead * 7 + (int) rate));

            rig.run (signal);
            ++renders;

            if (! signal.finite())
                std::printf ("  [FAIL] %s at %d: the render is not finite\n", path.c_str(),
                             (int) rate);

            check (signal.finite(), path.string() + " renders finitely at "
                                        + std::to_string ((int) rate));

            // A preset whose block is fed and reaches Out has to be heard: silence there means a
            // wire, a knob or the unit's own mixer word got lost on the way. A block whose own
            // effect gives nothing on the test signal is expected to be silent.
            if (blocks > 0 && signal.peak() <= 0.0f)
            {
                const unsigned seed = (unsigned) (filesRead * 7 + (int) rate);
                bool shouldHear = false;
                for (int cell = 0; cell < kGridCells && ! shouldHear; ++cell)
                    if (preset.graph.hasEffect (cell) && preset.graph.onSignalPath (cell))
                        shouldHear = blockAudible (preset, rate, rig.plan.latency(), seed, cell);

                check (! shouldHear,
                       path.string() + " carries audio at " + std::to_string ((int) rate));
            }
        }
    }

    std::printf ("  %d preset file(s), %d plan(s) rendered\n", filesRead, renders);
    check (filesRead == (int) files.size(), "every file reads strictly");
}

// The first file whose graph holds what the benchmark asks for.
std::filesystem::path firstPreset (const std::function<bool (const Preset&)>& accept)
{
    for (const std::filesystem::path& path : presetFiles())
    {
        std::string text;
        Preset preset;
        PresetDiagnostics diagnostics;

        if (! readFile (path, text) || ! readPreset (text, true, preset, diagnostics))
            continue;

        if (accept (preset))
            return path;
    }

    return {};
}

double framesPerSecond (const Preset& preset, double rate)
{
    Rig rig;
    const int frames = (int) std::lround (rate); // one second per plan
    if (! rig.prepare (preset, rate, kBlock))
        return 0.0;

    Signal signal (frames);
    signal.fill (rate, 0x9eu);

    const auto start = std::chrono::steady_clock::now();
    rig.run (signal);
    const auto stop = std::chrono::steady_clock::now();

    const double nanoseconds =
        (double) std::chrono::duration_cast<std::chrono::nanoseconds> (stop - start).count();
    return nanoseconds / (double) frames;
}

void testBenchmark()
{
    const double rate = 48000.0;

    const auto parallel = [] (const Preset& preset) -> bool {
        int blocks = 0;
        std::array<int, kGridCells> outCount {};
        std::array<int, kGridCells> inCount {};

        for (int cell = 0; cell < kGridCells; ++cell)
            blocks += preset.graph.hasEffect (cell) ? 1 : 0;

        for (int from = 0; from < kGridCells; ++from)
            for (int to = 0; to < kGridCells; ++to)
                if (preset.graph.connected (from, to))
                {
                    ++outCount[(std::size_t) from];
                    ++inCount[(std::size_t) to];
                }

        bool branched = false;
        for (int cell = 0; cell < kGridCells; ++cell)
            branched = branched || outCount[(std::size_t) cell] > 1
                       || inCount[(std::size_t) cell] > 1;

        int unit = -1;
        for (int cell = 0; cell < kGridCells; ++cell)
        {
            if (! preset.graph.hasEffect (cell))
                continue;

            const int next = preset.graph.cells[(std::size_t) cell].unit;
            if (unit < 0)
                unit = next;
            else if (unit != next)
                return false;
        }

        return blocks >= 4 && branched;
    };

    const auto measure = [rate] (const char* what,
                                 const std::function<bool (const Preset&)>& accept) {
        const std::filesystem::path path = firstPreset (accept);
        if (path.empty())
        {
            std::printf ("  %s: no such preset under %s\n", what, PRESETS_DIR);
            return;
        }

        std::string text;
        Preset preset;
        PresetDiagnostics diagnostics;
        if (! readFile (path, text) || ! readPreset (text, true, preset, diagnostics))
            return;

        const double nanoseconds = framesPerSecond (preset, rate);
        check (nanoseconds > 0.0, std::string (what) + " renders");

        int blocks = 0;
        for (int cell = 0; cell < kGridCells; ++cell)
            blocks += preset.graph.hasEffect (cell) ? 1 : 0;

        std::printf ("  %s: %.1f ns per frame at %d Hz (%d blocks, %s)\n", what, nanoseconds,
                     (int) rate, blocks, path.filename().c_str());
    };

    measure ("Single-unit parallel preset", parallel);
}
} // namespace

int main()
{
    std::printf ("Factory presets through the plan\n");
    testPresets();

    std::printf ("Timing\n");
    testBenchmark();

    std::printf ("%s\n", failures == 0 ? "preset_render_test: PASS" : "preset_render_test: FAIL");
    return failures == 0 ? 0 : 1;
}
