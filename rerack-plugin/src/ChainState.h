#pragma once

#include "BlockStrip.h"
#include "BlockTempo.h"
#include "ChainGraph.h"
#include "TimeSync.h"

#include <cstdint>
#include <vector>

// The plugin's parameters, as the state functions see them: the value of one, and a setter.
struct ChainParams
{
    void* context = nullptr;
    int count = 0;
    double (*get) (void* context, int param) = nullptr;
    void (*set) (void* context, int param, double value) = nullptr;

    void setStrip (int slot, const StereoStrip& strip, bool includeMix = true) const;
};

// The parameter blob and the versioned graph blob a saved state holds, then the sync notes and the
// Own BPMs when there are any. Only use the output on success.
bool writeState (const ChainParams& params, const ChainGraph& graph, std::vector<uint8_t>& out,
                 const SyncSettings* sync = nullptr, const TempoSettings* tempo = nullptr);

// Reads a state into the parameters and the graph. Returns the bytes read, the bypass flag that
// follows them excluded, or -1 for data that is not a state this build reads, an older layout
// included. A state without sync notes leaves `sync` empty; one with them gets only those its
// graph's blocks can sync. A state with no tempo of its own leaves `tempo` Follow.
int readState (const ChainParams& params, ChainGraph& graph, const uint8_t* data, int size,
               SyncSettings* sync = nullptr, TempoSettings* tempo = nullptr,
               bool requireBypass = false);
