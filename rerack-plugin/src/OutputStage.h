#pragma once

#include <cstdint>
#include <vector>

// Writes 0 over every sample that is not finite; returns whether it wrote any.
bool zeroNonFinite (float* samples, int frames) noexcept;

// The last stage before the host. A call that holds a non-finite sample leaves as silence, and the
// output fades back in. A stereo-linked lookahead peak limiter sits ahead of that when asked: its
// output never passes the ceiling, and its lookahead is the latency it adds while it runs.
class OutputStage
{
public:
    // Just under full scale, so a converter's overshoot stays below it.
    static constexpr float kCeiling = 0.96605f; // -0.3 dBFS
    // Long enough to spread a peak's gain change over a few cycles of a low note, short enough to
    // cost a tight player nothing.
    static constexpr double kLookaheadSeconds = 0.0015;
    // Slow enough that the gain does not ripple at the pitch of bass, quick enough to recover
    // between hits.
    static constexpr double kReleaseSeconds = 0.1;
    static constexpr double kFadeSeconds = 0.005;

    // Allocates; main thread, while the audio thread is stopped. Also resets.
    void prepare (double hostRate);
    void reset() noexcept;

    int lookahead() const noexcept { return lookaheadFrames; }

    // Returns true when the call held a non-finite sample.
    bool process (float* left, float* right, int frames, bool limit) noexcept;

private:
    void limitFrames (float* left, float* right, int frames) noexcept;

    int lookaheadFrames = 1;
    int fadeFrames = 1;
    int fadePosition = 1;
    double releaseStep = 0.0;

    std::vector<float> delayLeft, delayRight; // the signal, lookaheadFrames late
    int delayPosition = 0;

    // The window minimum of the gain each sample needs, as a deque of indices that only
    // increases from its front to its back.
    std::vector<float> minValues;
    std::vector<int64_t> minIndices;
    int minHead = 0;
    int minCount = 0;
    int64_t frameIndex = 0;

    // The box average of that minimum over the lookahead, which turns a gain step into a ramp
    // that ends as its sample leaves the delay.
    std::vector<float> averageRing;
    double averageSum = 0.0;
    int averagePosition = 0;
    double gain = 1.0; // double, so the release reaches unity instead of stalling below it
};
