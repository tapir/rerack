#pragma once

#include "ChainGraph.h"
#include "Resampler.h"

#include <array>
#include <vector>

// Every dry route between the island boundaries has the same compensated delay.
// Subtract the converted copy and restore the original host samples with the
// gains each sample encountered on its way through the graph.
class DryNetwork
{
public:
    using Pair = std::array<float, 2>;
    struct Wire
    {
        bool fromInput = false;
        int source = -1;
        bool toOutput = false;
        int dest = -1;
        WireMask mask = kWireStereo;
    };

    struct Timing
    {
        int input, output;
    };

    struct Levels
    {
        Pair input { 1.0f, 1.0f };
        Pair dry { 1.0f, 1.0f };
    };

    struct Track
    {
        Timing timing {};
        std::vector<Levels> history;
        unsigned position = 0;
        unsigned mask = 0;

        Levels& at (int i) noexcept { return history[(position + (unsigned) i) & mask]; }
    };

    bool prepare (const std::vector<Timing>& times, int deviceFrames,
                  const std::vector<Wire>& wires, int inputCount, int outputCount,
                  const Resampler& converter, int maxHostFrames, int maxDeviceFrames);
    bool ready() const noexcept { return prepared; }
    void reset() noexcept;
    Track& track (std::size_t index) noexcept { return tracks[index]; }
    void push (int input, const float* hostLeft, const float* hostRight, int hostFrames,
               const float* deviceLeft, const float* deviceRight, int deviceFrames) noexcept;
    void render (int hostFrames, int deviceFrames) noexcept;
    void advanceClock (int hostFrames, int deviceFrames) noexcept;
    void removeDevice (int output, float* left, float* right, int frames) const noexcept;
    void addHost (int output, float* left, float* right, int frames) const noexcept;

private:
    struct Ring
    {
        std::vector<Pair> data;
        unsigned mask = 0;
        unsigned position = 0;
        unsigned start = 0;
        void prepare (int reach, int frames);
        void clear() noexcept;
        void write (const float* left, const float* right, int frames) noexcept;
    };

    struct Input { Ring host, device; };
    struct Output { std::vector<Pair> host, device; };

    Pair gather (const std::vector<Wire>& wires) const noexcept;
    void renderClock (int frames, bool host) noexcept;

    std::vector<std::vector<Wire>> intoBlock, intoOutput;
    std::vector<Track> tracks;
    std::vector<Pair> source, passed;
    std::vector<Input> inputs;
    std::vector<Output> outputs;
    int deviceDelay = 0;
    int hostDelay = 0;
    double devicePerHost = 1.0;
    double inputDelay = 0;
    double phase = 0;
    bool prepared = false;
};
