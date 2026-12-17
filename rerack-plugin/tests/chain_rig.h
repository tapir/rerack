// The engines and the plan a plugin would publish for one graph, and the signals the plan tests
// feed it.
#pragma once

#include "ChainGraph.h"
#include "ChainPlan.h"
#include "engine_defaults.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

inline constexpr double kNoBeat = std::numeric_limits<double>::quiet_NaN();
inline constexpr int kMaxBlock = 257;

// The converters every Rig is prepared with, so a test can run again with the other ones.
inline ConverterMode rigConverters = ConverterMode::studio;

inline int failures = 0;

inline void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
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
};

inline Signal impulse (int frames, int at, float amplitude)
{
    Signal signal (frames);
    signal.left[(std::size_t) at] = amplitude;
    signal.right[(std::size_t) at] = amplitude;
    return signal;
}

// The engines and the plan a plugin would publish for one graph.
struct Rig
{
    ChainGraph graph;
    std::vector<std::unique_ptr<IEngine>> engines;
    std::vector<std::unique_ptr<IEngine>> shadows;
    std::array<BlockMeter, kBlockSlots> meters;
    ChainPlan plan;

    bool prepare (const ChainGraph& source, double hostRate, int maxFrames,
                  ConverterMode mode = rigConverters)
    {
        graph = source;
        engines.clear();
        shadows.clear();

        if (! graph.isValid())
            return false;

        std::vector<PlanBlockSpec> specs;

        for (int cell = 0; cell < kGridCells; ++cell)
        {
            if (! graph.hasEffect (cell))
                continue;

            const GridBlock& block = graph.cells[(std::size_t) cell];
            const auto values = engineDefaults (getEffectInfo (block.unit, block.effect));

            engines.push_back (createEffectEngine (block.unit, block.effect));
            shadows.push_back (createEffectEngine (block.unit, block.effect));
            if (! engines.back() || ! shadows.back())
                return false;

            const auto context = getEngineContext (block.unit, hostRate);
            engines.back()->prepare (context, values.data(), kNoBeat);
            shadows.back()->prepare (context, values.data(), kNoBeat);

            specs.emplace_back (cell, block, engines.back().get(), shadows.back().get(),
                                &meters[(std::size_t) block.slot]);
        }

        if (! plan.build (graph, hostRate, maxFrames, specs, mode))
            return false;

        for (ChainPlan::Block& block : plan.blocks())
        {
            block.values = engineDefaults (getEffectInfo (block.unit, block.effect));

            block.strip = defaultStereoStrip (block.unit, block.effect);
            block.setStripTargets (false);
        }

        return true;
    }

    void run (Signal& signal, int blockSize)
    {
        for (int position = 0; position < (int) signal.left.size(); position += blockSize)
            plan.process (signal.left.data() + position, signal.right.data() + position,
                          std::min (blockSize, (int) signal.left.size() - position));
    }

    void run (Signal& signal, const std::vector<int>& blocks)
    {
        int position = 0;
        std::size_t index = 0;

        while (position < (int) signal.left.size())
        {
            const int size = std::min (blocks[index++ % blocks.size()],
                                       (int) signal.left.size() - position);
            plan.process (signal.left.data() + position, signal.right.data() + position, size);
            position += size;
        }
    }

    void setStrips (double mix)
    {
        StripSettings strip;
        strip.mix = mix;
        setStrips (strip);
    }

    void setStrips (const StripSettings& strip)
    {
        for (ChainPlan::Block& block : plan.blocks())
        {
            block.strip = strip;
            block.setStripTargets (false);
        }
    }

    ChainPlan::Block* blockOf (int unit, int effect)
    {
        for (ChainPlan::Block& block : plan.blocks())
            if (block.unit == unit && block.effect == effect)
                return &block;

        return nullptr;
    }
};
