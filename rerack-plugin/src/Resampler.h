#pragma once

#include <cstdint>
#include <memory>
#include <vector>

// Studio aligns the whole passband; Live aligns low frequencies and preserves filter dispersion.
enum class ConverterMode
{
    studio,
    live
};

struct ResamplerTables;

class FractionalDelay
{
public:
    void prepare (double frames) noexcept;
    void reset() noexcept { stateL = stateR = 0.0; }
    void process (float* left, float* right, int frames) noexcept;

private:
    double fractionalTap = 1.0;
    double stateL = 0.0, stateR = 0.0;
};

// Runs a fixed-rate device from a host at another rate: a rational polyphase FIR down to the device
// rate and the same prototype back up, or, when the host rate is a power of two times it,
// equiripple linear-phase half-band FIR stages. The round trip plus the device's own latency is a
// whole number of host samples.
class Resampler
{
public:
    // Allocates. deviceLatencyFrames is the device's latency at its own rate, counted in
    // getLatencySamples(). Equal rates convert nothing.
    void prepare (double hostRate, double deviceRate, int maxHostFrames, int deviceLatencyFrames,
                  ConverterMode mode = ConverterMode::studio);
    void reset() noexcept;

    // Host samples from an input sample to its output, the device's latency included.
    int getLatencySamples() const noexcept;
    double getInputDelay() const noexcept { return inputDelay; }
    double nextDeviceOffset() const noexcept;
    double getDevicePerHost() const noexcept
    {
        return halfbandKernel ? 1.0 / factor : (double) hostStep / (double) deviceStep;
    }
    // The most device frames one down() call returns.
    int getMaxDeviceFrames() const noexcept;
    // The host frames of input that down() and up() still hold, so zeros fed for that long leave
    // nothing of the signal behind.
    int getHistoryFrames() const noexcept { return historyFrames; }
    // False when the host runs at the device rate and down() and up() copy.
    bool convertsRate() const noexcept { return ! passThrough; }

    // Where a signal that spends `deviceFrames` frames in the device domain comes out, in host
    // samples after its input: whole + numerator / denominator. The device's own latency
    // frames land on getLatencySamples().
    struct PathDelay
    {
        int whole = 0;
        int64_t numerator = 0;
        int64_t denominator = 1;
    };

    PathDelay getPathDelay (int deviceFrames) const noexcept;

    // n <= maxHostFrames. Returns m, the device frames now in getDeviceIn(0) and getDeviceIn(1).
    int down (const float* left, const float* right, int n) noexcept;
    const float* getDeviceIn (int channel) const noexcept;
    float* getDeviceOut (int channel) noexcept;
    // Takes the m device frames written to getDeviceOut() and writes n host frames.
    void up (int m, float* left, float* right, int n) noexcept;

    // Move the clocks down() and up() would move over n host frames of silence, which the filters
    // already hold, without filtering: what a run of them would leave, to the bit. skipDown returns
    // the device frames down() would, skipUp takes them.
    int skipDown (int n) noexcept;
    void skipUp (int m, int n) noexcept;

private:
    struct Stage
    {
        std::vector<float> h;
        int taps = 0;
        int delay = 0;
        std::vector<float> decLeft, decRight;
        std::vector<float> upLeft, upRight;
        int decPos = 0;
        int decPhase = 0;
        int upPos = 0;
    };

    void prepareHalfband (double deviceRate, int deviceLatencyFrames, int hostFrames);
    void prepareRational (int64_t host, int64_t device, int deviceLatencyFrames, int hostFrames);
    int downHalfband (const float* left, const float* right, int n) noexcept;
    void upHalfband (int m, float* left, float* right, int n) noexcept;

    int decimateStage (Stage& stage, const float* left, const float* right, int n,
                       float* outLeft, float* outRight) noexcept;
    void interpolateStage (Stage& stage, const float* left, const float* right, int n,
                           float* outLeft, float* outRight) noexcept;

    // In units of the prototype's rate, the least common multiple of both rates.
    int64_t hostStep = 1;
    int64_t deviceStep = 1;
    bool passThrough = true;

    // Each phase's taps, oldest sample first, so a tap window is one forward dot product. The
    // converters of one design share them.
    std::shared_ptr<const ResamplerTables> tables;
    int downTaps = 0;
    int upTaps = 0;

    std::vector<float> hostHistory, hostHistoryRight;
    std::vector<float> deviceHistoryLeft, deviceHistoryRight;
    // The device frames of a call or, in a half-band run, the base-rate frames between the stages.
    std::vector<float> deviceIn, deviceInRight, deviceOutLeft, deviceOutRight;

    // The next output's newest input, relative to the current call's first input, and its phase.
    int downNext = 0;
    int64_t downPhase = 0;
    int upNext = 0;
    int64_t upPhase = 0;

    // The half-band cascade: one stage per halving, in host first order.
    std::vector<Stage> stages;
    std::vector<std::vector<float>> stageLeft, stageRight;
    std::vector<float> fifoLeft, fifoRight;
    int factor = 1;
    int fifoRead = 0;
    int fifoWrite = 0;

    bool halfbandKernel = false;
    bool live = false;
    double inputDelay = 0.0;
    FractionalDelay liveAlignment;
    void alignLive (double delay);

    int latency = 0;
    int deviceLatency = 0;
    int historyFrames = 0;
    int maxDeviceFrames = 0;
};
