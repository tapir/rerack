#pragma once

#include "ChainGraph.h"

// Old projects and presets stored a pin matrix per cable. Only a common selection
// across all incoming cables can be moved to the receiving block.
class LegacyInputs
{
public:
    enum { LL = 1, LR = 2, RL = 4, RR = 8, stereo = LL | RR, sum = LL | LR | RL | RR,
           halfL = 16, halfR = 32, average = sum | halfL | halfR };

    bool add (int to, int pins)
    {
        if (pins <= 0 || pins > average
            || ((pins & halfL) && (pins & (LL | RL)) != (LL | RL))
            || ((pins & halfR) && (pins & (LR | RR)) != (LR | RR)))
            return false;

        auto& common = inputs[(std::size_t) to];
        if (common == 0)
            common = pins;
        else if (common != pins)
            common = stereo;
        return true;
    }

    void apply (ChainGraph& graph) const
    {
        for (std::size_t i = 0; i < inputs.size(); ++i)
        {
            auto& block = graph.cells[i];
            if (block.slot < 0 || block.wetMode != RR_MODE_NONE)
                continue;
            switch (inputs[i])
            {
                case LL | LR: block.wetMode = RR_MODE_LEFT; break;
                case RL | RR: block.wetMode = RR_MODE_RIGHT; break;
                case LR | RL: block.wetMode = RR_MODE_SWAP; break;
                case sum:
                case average: block.wetMode = RR_MODE_AVERAGE; break;
            }
        }
    }

private:
    std::array<int, kGridCells> inputs {};
};
