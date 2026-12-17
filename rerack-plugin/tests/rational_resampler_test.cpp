// The host-to-device round trip, including a fractional device clock.
#include "Resampler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>
#include <random>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeviceRate = 40000.0;
constexpr double kFractionalRate = 36000.5;
constexpr int kDeviceLatency = 24;
constexpr int kMaxHostFrames = 512;

int failures = 0;

void check (bool condition, const char* label)
{
    std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", label);
    if (! condition)
        ++failures;
}

double toDb (double ratio)
{
    return 20.0 * std::log10 (std::max (ratio, 1e-30));
}

// The stand-in device: what it is fed comes back on both sides kDeviceLatency frames later,
// the right side at half level, unless `source` replaces the input with a generated signal.
struct Device
{
    std::vector<float> line = std::vector<float> (kDeviceLatency, 0.0f);
    int position = 0;
    long frame = 0;
    std::function<float (long)> source;

    void process (const float* in, float* left, float* right, int m)
    {
        for (int i = 0; i < m; ++i, ++frame)
        {
            const float sample = source ? source (frame) : in[i];
            const float out = line[(std::size_t) position];
            line[(std::size_t) position] = sample;
            position = (position + 1) % kDeviceLatency;
            left[i] = out;
            right[i] = 0.5f * out;
        }
    }
};

struct Run
{
    std::vector<float> left, right, device;
    int maxM = 0;
    bool wroteAll = true;
};

Run run (double hostRate, const std::vector<float>& input, const std::vector<int>& blocks,
         std::function<float (long)> source = {})
{
    Resampler resampler;
    resampler.prepare (hostRate, kDeviceRate, kMaxHostFrames, kDeviceLatency);

    Device device;
    device.source = std::move (source);

    Run result;
    const float sentinel = std::numeric_limits<float>::quiet_NaN();
    result.left.assign (input.size(), sentinel);
    result.right.assign (input.size(), sentinel);

    const int total = (int) input.size();
    std::size_t blockIndex = 0;

    for (int position = 0; position < total;)
    {
        int n = blocks.empty() ? kMaxHostFrames : blocks[blockIndex++ % blocks.size()];
        n = std::min (n, total - position);

        const int m = resampler.down (input.data() + position, input.data() + position, n);
        result.maxM = std::max (result.maxM, m);
        result.device.insert (result.device.end(), resampler.getDeviceIn (0),
                              resampler.getDeviceIn (0) + m);
        device.process (resampler.getDeviceIn (0), resampler.getDeviceOut (0),
                        resampler.getDeviceOut (1), m);
        resampler.up (m, result.left.data() + position, result.right.data() + position, n);
        position += n;
    }

    for (std::size_t i = 0; i < input.size(); ++i)
        result.wroteAll = result.wroteAll && ! std::isnan (result.left[i]) && ! std::isnan (result.right[i]);

    return result;
}

std::vector<float> sine (double rate, double frequency, int frames, double amplitude = 0.5)
{
    std::vector<float> signal ((std::size_t) frames);
    for (int i = 0; i < frames; ++i)
        signal[(std::size_t) i] = (float) (amplitude * std::sin (2.0 * kPi * frequency * i / rate));
    return signal;
}

double rms (const std::vector<float>& signal, std::size_t start, std::size_t end)
{
    double sum = 0.0;
    for (std::size_t i = start; i < end; ++i)
        sum += (double) signal[i] * (double) signal[i];
    return std::sqrt (sum / (double) (end - start));
}

// Amplitude of the component at `frequency`, through a Hann window.
double amplitudeAt (const std::vector<float>& signal, std::size_t start, std::size_t end,
                    double frequency, double rate)
{
    double re = 0.0, im = 0.0, weights = 0.0;
    const double length = (double) (end - start);

    for (std::size_t i = start; i < end; ++i)
    {
        const double n = (double) (i - start);
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * n / length);
        const double phase = 2.0 * kPi * frequency * (double) i / rate;
        re += w * signal[i] * std::cos (phase);
        im -= w * signal[i] * std::sin (phase);
        weights += w;
    }

    return 2.0 * std::sqrt (re * re + im * im) / weights;
}

std::vector<int> randomBlocks (unsigned seed)
{
    std::mt19937 rng (seed);
    std::uniform_int_distribution<int> distribution (1, kMaxHostFrames);
    std::vector<int> blocks (4096);
    for (int& n : blocks)
        n = distribution (rng);
    return blocks;
}
struct StereoDevice
{
    explicit StereoDevice (int latency)
        : leftLine (static_cast<std::size_t> (latency), 0.0f), rightLine (leftLine)
    {
    }

    std::vector<float> leftLine, rightLine;
    int position = 0;

    void process (const float* inL, const float* inR, float* outL, float* outR, int m)
    {
        if (leftLine.empty())
        {
            std::copy_n (inL, m, outL);
            std::copy_n (inR, m, outR);
            return;
        }

        for (int i = 0; i < m; ++i)
        {
            outL[i] = leftLine[(std::size_t) position];
            outR[i] = rightLine[(std::size_t) position];
            leftLine[(std::size_t) position] = inL[i];
            rightLine[(std::size_t) position] = inR[i];
            position = (position + 1) % static_cast<int> (leftLine.size());
        }
    }
};

struct StereoRun
{
    std::vector<float> left, right;
    int maxM = 0;
    bool wroteAll = true;
};

StereoRun runStereo (double hostRate, const std::vector<float>& leftIn,
                     const std::vector<float>& rightIn, const std::vector<int>& blocks,
                     double deviceRate, int deviceLatency)
{
    Resampler resampler;
    resampler.prepare (hostRate, deviceRate, kMaxHostFrames, deviceLatency);

    StereoDevice device (deviceLatency);
    StereoRun result;
    const float sentinel = std::numeric_limits<float>::quiet_NaN();
    result.left.assign (leftIn.size(), sentinel);
    result.right.assign (rightIn.size(), sentinel);

    const int total = (int) leftIn.size();
    std::size_t blockIndex = 0;

    for (int position = 0; position < total;)
    {
        int n = blocks.empty() ? kMaxHostFrames : blocks[blockIndex++ % blocks.size()];
        n = std::min (n, total - position);

        const int m = resampler.down (leftIn.data() + position, rightIn.data() + position, n);
        result.maxM = std::max (result.maxM, m);
        device.process (resampler.getDeviceIn (0), resampler.getDeviceIn (1),
                        resampler.getDeviceOut (0), resampler.getDeviceOut (1), m);
        resampler.up (m, result.left.data() + position, result.right.data() + position, n);
        position += n;
    }

    for (std::size_t i = 0; i < leftIn.size(); ++i)
        result.wroteAll = result.wroteAll && ! std::isnan (result.left[i]) && ! std::isnan (result.right[i]);

    return result;
}

void checkStereo (double hostRate, double deviceRate, int deviceLatency)
{
    char label[160];
    std::printf ("stereo host %.2f Hz, device %.2f Hz\n", hostRate, deviceRate);

    Resampler probe;
    probe.prepare (hostRate, deviceRate, kMaxHostFrames, deviceLatency);
    const int latency = probe.getLatencySamples();
    const int frames = (int) hostRate;
    const auto settled = (std::size_t) (2 * latency + 2048);

    {
        std::vector<float> left ((std::size_t) (4 * latency + 4096), 0.0f);
        std::vector<float> right (left.size(), 0.0f);
        const int at = 1000;
        left[(std::size_t) at] = 1.0f;
        const StereoRun out = runStereo (hostRate, left, right, {}, deviceRate, deviceLatency);

        const auto peak = std::max_element (out.left.begin(), out.left.end(),
                                            [] (float a, float b) { return std::abs (a) < std::abs (b); });
        const int peakAt = (int) (peak - out.left.begin());
        bool silentRight = true;
        for (const float sample : out.right)
            silentRight = silentRight && sample == 0.0f;

        std::snprintf (label, sizeof (label), "an impulse on the left peaks at the reported latency (%d)",
                       peakAt - at);
        check (peakAt - at == latency && silentRight, label);
    }

    {
        std::vector<float> leftIn = sine (hostRate, 1000.0, frames, 0.4);
        std::vector<float> rightIn = sine (hostRate, 7000.0, frames, 0.3);
        const StereoRun out = runStereo (hostRate, leftIn, rightIn, {}, deviceRate, deviceLatency);

        std::vector<float> referenceLeft (leftIn.size(), 0.0f), referenceRight (rightIn.size(), 0.0f);
        std::vector<float> residualLeft (leftIn.size(), 0.0f), residualRight (rightIn.size(), 0.0f);
        for (std::size_t i = settled; i < leftIn.size(); ++i)
        {
            referenceLeft[i] = leftIn[i - (std::size_t) latency];
            referenceRight[i] = rightIn[i - (std::size_t) latency];
            residualLeft[i] = out.left[i] - referenceLeft[i];
            residualRight[i] = out.right[i] - referenceRight[i];
        }

        const double gainLeft = toDb (rms (out.left, settled, leftIn.size()) / rms (referenceLeft, settled, leftIn.size()));
        const double gainRight = toDb (rms (out.right, settled, rightIn.size()) / rms (referenceRight, settled, rightIn.size()));
        const double errorLeft = toDb (rms (residualLeft, settled, leftIn.size()) / rms (referenceLeft, settled, leftIn.size()));
        const double errorRight = toDb (rms (residualRight, settled, rightIn.size()) / rms (referenceRight, settled, rightIn.size()));

        std::snprintf (label, sizeof (label), "left and right pass 1 kHz and 7 kHz (gain %+.5f / %+.5f dB)",
                       gainLeft, gainRight);
        check (std::abs (gainLeft) <= 0.01 && std::abs (gainRight) <= 0.01 && errorLeft <= -80.0
                   && errorRight <= -80.0,
               label);
    }

    {
        std::vector<float> leftIn = sine (hostRate, 1234.0, frames, 0.4);
        std::vector<float> rightIn = sine (hostRate, 5678.0, frames, 0.3);
        std::vector<float> silence ((std::size_t) frames, 0.0f);

        const StereoRun both = runStereo (hostRate, leftIn, rightIn, {}, deviceRate, deviceLatency);
        const StereoRun leftOnly = runStereo (hostRate, leftIn, silence, {}, deviceRate, deviceLatency);
        const StereoRun rightOnly = runStereo (hostRate, silence, rightIn, {}, deviceRate, deviceLatency);
        const StereoRun varied = runStereo (hostRate, leftIn, rightIn, { 1, 2, 1, 7, 512, 3 },
                                           deviceRate, deviceLatency);

        check (both.left == leftOnly.left && both.right == rightOnly.right,
               "the two input channels are independent");
        check (both.wroteAll && both.maxM <= probe.getMaxDeviceFrames(),
               "the stereo path writes every host frame within getMaxDeviceFrames()");
        check (varied.left == both.left && varied.right == both.right, "stereo is block-size independent");
    }
}

void checkRate (double hostRate)
{
    char label[160];
    std::printf ("host %.0f Hz\n", hostRate);

    Resampler probe;
    probe.prepare (hostRate, kDeviceRate, kMaxHostFrames, kDeviceLatency);
    const int latency = probe.getLatencySamples();
    const double lower = std::min (hostRate, kDeviceRate);
    const int frames = (int) hostRate;
    const auto settled = (std::size_t) (2 * latency + 2048);
    std::printf ("  latency %d samples\n", latency);

    {
        std::vector<float> impulse ((std::size_t) (4 * latency + 4096), 0.0f);
        const int at = 1000;
        impulse[(std::size_t) at] = 1.0f;
        const Run out = run (hostRate, impulse, {});

        const auto peak = std::max_element (out.left.begin(), out.left.end(),
                                            [] (float a, float b) { return std::abs (a) < std::abs (b); });
        const int peakAt = (int) (peak - out.left.begin());

        double asymmetry = 0.0;
        for (int d = 1; d < latency / 2; ++d)
            asymmetry = std::max (asymmetry, (double) std::abs (out.left[(std::size_t) (peakAt - d)]
                                                                - out.left[(std::size_t) (peakAt + d)]));

        std::snprintf (label, sizeof (label), "an impulse peaks at the reported latency (%d)", peakAt - at);
        check (peakAt - at == latency, label);
        std::snprintf (label, sizeof (label), "the impulse response is symmetric (%.1f dB)", toDb (asymmetry / *peak));
        check (asymmetry / *peak < 1e-4, label);
    }

    for (const double frequency : { 100.0, 1000.0, 10000.0, 0.44 * lower })
    {
        if (frequency > 0.44 * lower)
            continue;

        const std::vector<float> input = sine (hostRate, frequency, frames);
        const Run out = run (hostRate, input, {});

        std::vector<float> residual (input.size(), 0.0f);
        std::vector<float> reference (input.size(), 0.0f);
        for (std::size_t i = settled; i < input.size(); ++i)
        {
            reference[i] = input[i - (std::size_t) latency];
            residual[i] = out.left[i] - reference[i];
        }

        const double gainDb = toDb (rms (out.left, settled, input.size()) / rms (reference, settled, input.size()));
        const double errorDb = toDb (rms (residual, settled, input.size()) / rms (reference, settled, input.size()));
        std::snprintf (label, sizeof (label), "%.0f Hz: gain %+.5f dB, residual %.1f dB", frequency, gainDb, errorDb);
        check (std::abs (gainDb) <= 0.01 && errorDb <= -80.0, label);
    }

    if (hostRate > kDeviceRate)
    {
        double worst = 0.0;
        for (double frequency = 0.505 * kDeviceRate; frequency < 0.5 * hostRate; frequency += 0.04 * hostRate)
        {
            const Run out = run (hostRate, sine (hostRate, frequency, frames), {});
            worst = std::max (worst, rms (out.device, out.device.size() / 4, out.device.size()) / (0.5 / std::sqrt (2.0)));
        }

        std::snprintf (label, sizeof (label), "tones above %.1f kHz do not alias into the device (%.1f dB)",
                       0.5 * kDeviceRate / 1000.0, toDb (worst));
        check (worst <= std::pow (10.0, -100.0 / 20.0), label);
    }
    else if (hostRate < kDeviceRate)
    {
        const double frequency = 0.4 * hostRate;
        const Run out = run (hostRate, sine (hostRate, frequency, frames), {});
        const std::size_t start = out.device.size() / 4;
        const double image = std::max (amplitudeAt (out.device, start, out.device.size(), hostRate - frequency, kDeviceRate),
                                       amplitudeAt (out.device, start, out.device.size(), hostRate + frequency, kDeviceRate));
        std::snprintf (label, sizeof (label), "upsampling to the device leaves no images (%.1f dB)", toDb (image / 0.5));
        check (image / 0.5 <= std::pow (10.0, -100.0 / 20.0), label);
    }

    if (hostRate != kDeviceRate)
    {
        const std::vector<float> silence ((std::size_t) frames, 0.0f);
        const double tone = hostRate > kDeviceRate ? 0.4 * kDeviceRate : 0.505 * hostRate + 0.3 * (0.5 * kDeviceRate - 0.505 * hostRate);
        const auto source = [tone] (long frame) { return (float) (0.5 * std::sin (2.0 * kPi * tone * (double) frame / kDeviceRate)); };
        const Run out = run (hostRate, silence, {}, source);

        double worst = 0.0;
        if (hostRate > kDeviceRate)
        {
            for (int r = 1; r * kDeviceRate - tone < 0.5 * hostRate; ++r)
                for (const double image : { r * kDeviceRate - tone, r * kDeviceRate + tone })
                    if (image < 0.5 * hostRate)
                        worst = std::max (worst, amplitudeAt (out.left, settled, out.left.size(), image, hostRate));
        }
        else
        {
            worst = rms (out.left, settled, out.left.size()) * std::sqrt (2.0);
        }

        std::snprintf (label, sizeof (label), "a %.0f Hz device tone images or aliases %.1f dB on the host side", tone, toDb (worst / 0.5));
        check (worst / 0.5 <= std::pow (10.0, -100.0 / 20.0), label);
    }

    {
        std::mt19937 rng (7);
        std::uniform_real_distribution<float> noise (-0.5f, 0.5f);
        std::vector<float> input ((std::size_t) frames);
        for (float& sample : input)
            sample = noise (rng);

        const Run fixed = run (hostRate, input, {});
        const Run varied = run (hostRate, input, randomBlocks (11));
        check (fixed.left == varied.left && fixed.right == varied.right, "random block sizes give the same output");
        check (fixed.wroteAll && varied.wroteAll, "up() writes every host frame");
        check (std::max (fixed.maxM, varied.maxM) <= probe.getMaxDeviceFrames(), "down() stays within getMaxDeviceFrames()");

        const double expected = (double) frames * kDeviceRate / hostRate;
        check (std::abs ((double) varied.device.size() - expected) <= 2.0, "device frames follow the rate ratio");
    }
}
} // namespace

int main()
{
    for (const double rate : { 22050.0, 32000.0, kDeviceRate, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0, 47999.0 })
        checkRate (rate);

    for (const double rate : { kDeviceRate, 44100.0, 48000.0, 96000.0 })
        checkStereo (rate, kDeviceRate, kDeviceLatency);

    for (const double rate : { 32000.0, kFractionalRate, 44100.0, 48000.0, 96000.0 })
        checkStereo (rate, kFractionalRate, 0);

    // Non-power-of-two host rates reach standard device rates this way.
    checkStereo (16000.0, 48000.0, 0);
    checkStereo (32000.0, 48000.0, 0);
    checkStereo (22050.0, 44100.0, 0);

    {
        Resampler resampler;
        resampler.prepare (48000.0, kFractionalRate, 1, 0);
        const float silence = 0.0f;
        int deviceFrames = 0;
        // At this boundary a clock rounded to whole Hz has already produced one more frame.
        for (int i = 0; i < 12001; ++i)
            deviceFrames += resampler.down (&silence, &silence, 1);
        check (deviceFrames == 9001, "the fractional device clock runs at exactly its rate");
    }

    {
        std::printf ("pass-through\n");
        std::vector<float> input (4096);
        for (std::size_t i = 0; i < input.size(); ++i)
            input[i] = (float) i;

        const Run out = run (kDeviceRate, input, randomBlocks (3));
        bool delayed = true;
        for (std::size_t i = 0; i < input.size(); ++i)
            delayed = delayed && out.left[i] == (i < (std::size_t) kDeviceLatency ? 0.0f : input[i - kDeviceLatency]);
        check (delayed, "the device rate passes through, only the device's latency later");
    }

    std::printf ("%s\n", failures == 0 ? "rational_resampler_test: PASS" : "rational_resampler_test: FAIL");
    return failures == 0 ? 0 : 1;
}
