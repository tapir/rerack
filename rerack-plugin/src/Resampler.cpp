#include "Resampler.h"

#include "MinimumPhase.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>

// The down and the up table of one rational conversion.
struct ResamplerTables
{
    std::vector<float> down, up;
};

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kStopbandDb = 100.0;
constexpr int kMaxHalfbandOrder = 256;

struct Halfband
{
    std::vector<double> taps;
    double ripple = 0.0;
};

// Equiripple halfband lowpass of 4 * order - 1 taps, flat up to `passband` (a
// fraction of its input rate, below 0.25). H(z) = (z^-(2 order - 1) + G(z^2)) / 2,
// so the Remez exchange designs the 2 * order-tap G against 1 over G's passband,
// and H's passband and stopband ripple are both half of G's error.
Halfband designHalfband (int order, double passband)
{
    const int gridSize = 32 * order + 1;
    const double edge = 4.0 * kPi * passband;

    // G's amplitude is cos (w / 2) P (cos w) with P a polynomial of degree order - 1,
    // so its error against 1 is weight * (desired - P).
    std::vector<double> x ((std::size_t) gridSize), weight ((std::size_t) gridSize),
        desired ((std::size_t) gridSize), error ((std::size_t) gridSize);

    for (int g = 0; g < gridSize; ++g)
    {
        const double w = edge * g / (gridSize - 1);
        x[(std::size_t) g] = std::cos (w);
        weight[(std::size_t) g] = std::cos (0.5 * w);
        desired[(std::size_t) g] = 1.0 / weight[(std::size_t) g];
    }

    std::vector<int> extremal ((std::size_t) order + 1);
    for (int i = 0; i <= order; ++i)
        extremal[(std::size_t) i] = (int) std::lround ((double) i * (gridSize - 1) / order);

    std::vector<double> nodes ((std::size_t) order), values ((std::size_t) order),
        bary ((std::size_t) order);

    const auto polynomial = [&] (double at) {
        double numerator = 0.0;
        double denominator = 0.0;

        for (std::size_t i = 0; i < nodes.size(); ++i)
        {
            if (at == nodes[i])
                return values[i];

            const double term = bary[i] / (at - nodes[i]);
            numerator += term * values[i];
            denominator += term;
        }

        return numerator / denominator;
    };

    double maxError = 0.0;

    for (int iteration = 0; iteration < 100; ++iteration)
    {
        double numerator = 0.0;
        double denominator = 0.0;

        for (int i = 0; i <= order; ++i)
        {
            const auto gi = (std::size_t) extremal[(std::size_t) i];
            double a = 1.0;
            for (int j = 0; j <= order; ++j)
                if (j != i)
                    a /= x[gi] - x[(std::size_t) extremal[(std::size_t) j]];

            numerator += a * desired[gi];
            denominator += ((i & 1) != 0 ? -a : a) / weight[gi];
        }

        const double delta = numerator / denominator;

        for (int i = 0; i < order; ++i)
        {
            const auto gi = (std::size_t) extremal[(std::size_t) i];
            nodes[(std::size_t) i] = x[gi];
            values[(std::size_t) i] = desired[gi] - ((i & 1) != 0 ? -delta : delta) / weight[gi];

            double b = 1.0;
            for (int j = 0; j < order; ++j)
                if (j != i)
                    b /= x[gi] - x[(std::size_t) extremal[(std::size_t) j]];

            bary[(std::size_t) i] = b;
        }

        maxError = 0.0;
        for (std::size_t g = 0; g < error.size(); ++g)
        {
            error[g] = weight[g] * (desired[g] - polynomial (x[g]));
            maxError = std::max (maxError, std::abs (error[g]));
        }

        if (maxError - std::abs (delta) <= 1.0e-9 * maxError)
            break;

        std::vector<int> next;
        for (int g = 0; g < gridSize; ++g)
        {
            const double e = error[(std::size_t) g];
            const bool aboveLeft = g == 0 || (e > 0.0 ? e >= error[(std::size_t) g - 1]
                                                      : e <= error[(std::size_t) g - 1]);
            const bool aboveRight = g == gridSize - 1 || (e > 0.0 ? e > error[(std::size_t) g + 1]
                                                                  : e < error[(std::size_t) g + 1]);
            if (! aboveLeft || ! aboveRight)
                continue;

            if (! next.empty() && (e > 0.0) == (error[(std::size_t) next.back()] > 0.0))
            {
                if (std::abs (e) > std::abs (error[(std::size_t) next.back()]))
                    next.back() = g;
            }
            else
            {
                next.push_back (g);
            }
        }

        while ((int) next.size() > order + 1)
        {
            if (std::abs (error[(std::size_t) next.front()]) < std::abs (error[(std::size_t) next.back()]))
                next.erase (next.begin());
            else
                next.pop_back();
        }

        if ((int) next.size() < order + 1)
            break;

        extremal = next;
    }

    // P's Chebyshev coefficients, from its values at the Chebyshev nodes.
    std::vector<double> chebyshev ((std::size_t) order + 1, 0.0);
    for (int m = 0; m < order; ++m)
    {
        double sum = 0.0;
        for (int j = 0; j < order; ++j)
        {
            const double angle = kPi * (j + 0.5) / order;
            sum += polynomial (std::cos (angle)) * std::cos (m * angle);
        }

        chebyshev[(std::size_t) m] = (m == 0 ? 1.0 : 2.0) * sum / order;
    }

    // cos (w / 2) P (cos w) = sum of b[n] cos ((n + 1/2) w), the amplitude of a G
    // with taps g[order - 1 - n] = g[order + n] = b[n] / 2.
    Halfband result;
    result.taps.assign ((std::size_t) (4 * order - 1), 0.0);
    result.taps[(std::size_t) (2 * order - 1)] = 0.5;
    result.ripple = 0.5 * maxError;

    for (int n = 0; n < order; ++n)
    {
        const double b = n == 0 ? chebyshev[0] + 0.5 * chebyshev[1]
                                : 0.5 * (chebyshev[(std::size_t) n] + chebyshev[(std::size_t) n + 1]);
        result.taps[(std::size_t) (2 * (order - 1 - n))] = 0.25 * b;
        result.taps[(std::size_t) (2 * (order + n))] = 0.25 * b;
    }

    return result;
}

// The shortest equiripple halfband that meets kStopbandDb.
std::vector<double> shortestHalfband (double passband)
{
    const double maxRipple = std::pow (10.0, -kStopbandDb / 20.0);
    Halfband design;

    for (int order = 1; order <= kMaxHalfbandOrder; ++order)
    {
        design = designHalfband (order, passband);
        if (design.ripple <= maxRipple)
            break;
    }

    return design.taps;
}

constexpr double kPassband = 0.45; // of the lower rate
constexpr double kStopband = 0.5;
constexpr int kMaxPhases = 1024;
constexpr double kKaiserBeta = 0.1102 * (kStopbandDb - 8.7);

double besselI0 (double x)
{
    double sum = 1.0;
    double term = 1.0;

    for (int k = 1; term > 1e-12 * sum; ++k)
    {
        const double factor = x / (2.0 * k);
        term *= factor * factor;
        sum += term;
    }

    return sum;
}

double lowpassTap (double x, double centre, double fc, double norm)
{
    const double sinc = x == 0.0 ? fc : std::sin (kPi * fc * x) / (kPi * x);
    const double r = x / centre;
    return sinc * (besselI0 (kKaiserBeta * std::sqrt (std::max (0.0, 1.0 - r * r))) / norm);
}

std::vector<double> designLowpass (int taps, double cutoff, double rate)
{
    const double centre = 0.5 * (taps - 1);
    const double fc = 2.0 * cutoff / rate;
    const double norm = besselI0 (kKaiserBeta);

    std::vector<double> h ((std::size_t) taps);
    double sum = 0.0;

    for (int n = 0; n < taps; ++n)
    {
        h[(std::size_t) n] = lowpassTap (n - centre, centre, fc, norm);
        sum += h[(std::size_t) n];
    }

    for (double& tap : h)
        tap /= sum;

    return h;
}

// Polyphase table of `phases` rows: row p holds gain * h[p + t * phases], newest tap last.
std::vector<float> polyphase (const std::vector<double>& h, int phases, int taps, double gain)
{
    std::vector<float> table ((std::size_t) phases * (std::size_t) taps, 0.0f);

    for (int p = 0; p < phases; ++p)
    {
        for (int t = 0; t < taps; ++t)
        {
            const std::size_t n = (std::size_t) p + (std::size_t) t * (std::size_t) phases;
            if (n < h.size())
                table[(std::size_t) p * (std::size_t) taps + (std::size_t) (taps - 1 - t)] =
                    (float) (gain * h[n]);
        }
    }

    return table;
}

// Interpolate the filter, not the clock: the extra row is phase 1 in the same tap window.
std::vector<float> sampledPolyphase (double order, double fc, int64_t step, int taps)
{
    const int phases = static_cast<int> (std::min<int64_t> (step, kMaxPhases));
    const int rows = phases + (step > kMaxPhases ? 1 : 0);
    const double centre = 0.5 * order;
    const double norm = besselI0 (kKaiserBeta);
    std::vector<float> table (static_cast<std::size_t> (rows) * static_cast<std::size_t> (taps));

    for (int p = 0; p < rows; ++p)
    {
        const double frac = static_cast<double> (p) / phases;
        for (int t = 0; t < taps && t + frac <= order; ++t)
            table[static_cast<std::size_t> (p) * static_cast<std::size_t> (taps)
                  + static_cast<std::size_t> (taps - 1 - t)] =
                static_cast<float> (lowpassTap (t + frac - centre, centre, fc, norm));
    }

    return table;
}

// The minimum phase kernels of the Live converters: the Kaiser windowed sinc of the linear phase
// ones, as a causal function of time with the same magnitude response. Sampling a minimum phase
// sequence at the input rate and reading it between samples would put its tail before time zero,
// so the kernel is made on a grid kFinePhases times finer and the rows read from that grid.
constexpr int kFinePhases = 16;
constexpr double kLiveFloorDb = -120.0;

struct LiveKernel
{
    std::vector<double> fine; // the kernel at 1 / kFinePhases of an input sample, summing to 1
    int taps = 0;             // input samples it spans
    double delay = 0.0;       // its centroid, in input samples: the delay at low frequencies
};

// The same taps as the linear phase kernel and the same magnitude response, in minimum phase.
std::vector<double> minimumPhaseTaps (const std::vector<double>& linear)
{
    std::size_t size = 1;
    while (size < 16 * linear.size())
        size <<= 1;

    std::vector<double> impulse =
        minimumPhaseImpulse (magnitudeSpectrum (linear, size), kLiveFloorDb);
    impulse.resize (linear.size());
    return impulse;
}

double centroid (const std::vector<double>& taps, double spacing)
{
    double weighted = 0.0;
    double sum = 0.0;

    for (std::size_t n = 0; n < taps.size(); ++n)
    {
        weighted += (double) n * spacing * taps[n];
        sum += taps[n];
    }

    return weighted / sum;
}

std::shared_ptr<const LiveKernel> liveKernel (double inputRate, double lowerRate)
{
    // A session uses a few rate pairs, a few tens of kB each. Past this many the designs start
    // over, so a host that sweeps through rates does not grow the cache for good.
    constexpr std::size_t kMaxKernels = 32;
    static std::mutex lock;
    static std::map<std::pair<int64_t, int64_t>, std::shared_ptr<const LiveKernel>> cache;

    const std::pair<int64_t, int64_t> key { std::llround (inputRate * 1000.0),
                                           std::llround (lowerRate * 1000.0) };
    const std::lock_guard<std::mutex> guard (lock);

    if (const auto found = cache.find (key); found != cache.end())
        return found->second;

    if (cache.size() >= kMaxKernels)
        cache.clear();

    // The linear phase converters' length in input samples, and their cutoff.
    const double span =
        (kStopbandDb - 7.95) / (14.36 * (kStopband - kPassband) * lowerRate / inputRate);
    const double centre = 0.5 * span;
    const double fc = 2.0 * 0.5 * (kPassband + kStopband) * lowerRate / inputRate;
    const double norm = besselI0 (kKaiserBeta);

    auto result = std::make_shared<LiveKernel>();
    result->taps = static_cast<int> (std::ceil (span)) + 1;

    const int count = result->taps * kFinePhases;
    std::vector<double> linear (static_cast<std::size_t> (count), 0.0);

    for (int j = 0; j < count; ++j)
    {
        const double x = static_cast<double> (j) / kFinePhases - centre;
        if (std::abs (x) <= centre)
            linear[static_cast<std::size_t> (j)] = lowpassTap (x, centre, fc, norm);
    }

    result->fine = minimumPhaseTaps (linear);

    double sum = 0.0;
    for (const double tap : result->fine)
        sum += tap;

    for (double& tap : result->fine)
        tap /= sum;

    result->delay = centroid (result->fine, 1.0 / kFinePhases);
    cache[key] = result;
    return result;
}

// Row p holds the kernel read p / phases of an input sample later than the newest sample, newest
// tap last, like sampledPolyphase: Lagrange interpolation of the fine grid through six points.
std::vector<float> liveTable (const LiveKernel& kernel, int64_t step)
{
    const int phases = static_cast<int> (std::min<int64_t> (step, kMaxPhases));
    const int rows = phases + (step > kMaxPhases ? 1 : 0);
    const int length = static_cast<int> (kernel.fine.size());
    std::vector<float> table (static_cast<std::size_t> (rows)
                              * static_cast<std::size_t> (kernel.taps));

    for (int p = 0; p < rows; ++p)
    {
        const double frac = static_cast<double> (p) / phases;

        for (int t = 0; t < kernel.taps; ++t)
        {
            const double at = (t + frac) * kFinePhases;
            const int base = static_cast<int> (std::floor (at));
            const double u = at - base;
            double value = 0.0;

            for (int node = -2; node <= 3; ++node)
            {
                const int index = base + node;
                if (index < 0 || index >= length)
                    continue;

                double weight = 1.0;
                for (int other = -2; other <= 3; ++other)
                    if (other != node)
                        weight *= (u - other) / static_cast<double> (node - other);

                value += weight * kernel.fine[static_cast<std::size_t> (index)];
            }

            table[static_cast<std::size_t> (p) * static_cast<std::size_t> (kernel.taps)
                  + static_cast<std::size_t> (kernel.taps - 1 - t)] =
                static_cast<float> (value * kFinePhases);
        }
    }

    return table;
}

// The tables of the designs in use. A converter keeps its own alive and the next one of the same
// design takes them from here: another input of its island, or the plan an edit builds beside the
// live one. A design nothing holds any more is made again.
std::shared_ptr<const ResamplerTables> sharedTables (const std::array<int64_t, 4>& key,
                                                     const std::function<ResamplerTables ()>& design)
{
    static std::mutex lock;
    static std::map<std::array<int64_t, 4>, std::weak_ptr<const ResamplerTables>> cache;
    const std::lock_guard<std::mutex> guard (lock);

    if (const auto found = cache.find (key); found != cache.end())
        if (auto tables = found->second.lock())
            return tables;

    for (auto entry = cache.begin(); entry != cache.end();)
        entry = entry->second.expired() ? cache.erase (entry) : std::next (entry);

    auto tables = std::make_shared<const ResamplerTables> (design());
    cache[key] = tables;
    return tables;
}

struct PhaseRow
{
    const float* taps;
    float weight;
};

PhaseRow phaseRow (const std::vector<float>& table, int taps, int64_t phase, int64_t step) noexcept
{
    if (step <= kMaxPhases)
        return { table.data() + phase * taps, 0.0f };

    const int64_t scaled = phase * kMaxPhases;
    return { table.data() + (scaled / step) * taps,
             static_cast<float> (scaled % step) / static_cast<float> (step) };
}

float dot (const float* a, const float* b, int n) noexcept
{
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
    int i = 0;

    for (; i + 4 <= n; i += 4)
    {
        s0 += a[i] * b[i];
        s1 += a[i + 1] * b[i + 1];
        s2 += a[i + 2] * b[i + 2];
        s3 += a[i + 3] * b[i + 3];
    }

    for (; i < n; ++i)
        s0 += a[i] * b[i];

    return (s0 + s1) + (s2 + s3);
}

void dot2 (const float* a, const float* left, const float* right, int n, float& outLeft,
           float& outRight) noexcept
{
    float l0 = 0.0f, l1 = 0.0f, r0 = 0.0f, r1 = 0.0f;
    int i = 0;

    for (; i + 2 <= n; i += 2)
    {
        l0 += a[i] * left[i];
        r0 += a[i] * right[i];
        l1 += a[i + 1] * left[i + 1];
        r1 += a[i + 1] * right[i + 1];
    }

    for (; i < n; ++i)
    {
        l0 += a[i] * left[i];
        r0 += a[i] * right[i];
    }

    outLeft = l0 + l1;
    outRight = r0 + r1;
}

float filter (PhaseRow row, const float* input, int taps) noexcept
{
    const float first = dot (row.taps, input, taps);
    return row.weight == 0.0f ? first : first + row.weight * (dot (row.taps + taps, input, taps) - first);
}

void filterStereo (PhaseRow row, const float* left, const float* right, int taps,
                   float& outLeft, float& outRight) noexcept
{
    dot2 (row.taps, left, right, taps, outLeft, outRight);
    if (row.weight != 0.0f)
    {
        float nextLeft, nextRight;
        dot2 (row.taps + taps, left, right, taps, nextLeft, nextRight);
        outLeft += row.weight * (nextLeft - outLeft);
        outRight += row.weight * (nextRight - outRight);
    }
}
} // namespace

void Resampler::prepare (double hostRate, double deviceRate, int maxHostFrames,
                         int deviceLatencyFrames, ConverterMode mode)
{
    const int64_t host = std::max (1000LL, std::llround (hostRate * 1000.0));
    const int64_t device = std::max (1000LL, std::llround (deviceRate * 1000.0));
    const int hostFrames = std::max (1, maxHostFrames);

    int ratio = 0;
    for (int candidate = 2; candidate <= 64; candidate <<= 1)
        if (host == device * candidate)
        {
            ratio = candidate;
            break;
        }

    // Only the kernel this preparation picks holds buffers.
    stages.clear();
    stageLeft.clear();
    stageRight.clear();
    fifoLeft.clear();
    fifoRight.clear();
    tables.reset();
    hostHistory.clear();
    hostHistoryRight.clear();
    deviceHistoryLeft.clear();
    deviceHistoryRight.clear();
    downTaps = 0;
    upTaps = 0;

    factor = std::max (ratio, 1);
    halfbandKernel = ratio > 0;
    live = mode == ConverterMode::live;
    deviceLatency = deviceLatencyFrames;

    if (halfbandKernel)
        prepareHalfband (deviceRate, deviceLatencyFrames, hostFrames);
    else
        prepareRational (host, device, deviceLatencyFrames, hostFrames);

    if (live && ! passThrough)
        historyFrames += 320;
    reset();
}

void Resampler::prepareHalfband (double deviceRate, int deviceLatencyFrames, int hostFrames)
{
    passThrough = false;

    int stageCount = 0;
    for (int f = factor; f > 1; f >>= 1)
        ++stageCount;

    const std::size_t stageSize = static_cast<std::size_t> (stageCount);
    stages.assign (stageSize, Stage {});
    stageLeft.assign (stageSize, std::vector<float> {});
    stageRight.assign (stageSize, std::vector<float> {});

    const double fp = std::min (20000.0, 0.4535 * deviceRate);

    latency = 0;
    historyFrames = 2 * factor;
    double liveDelay = 0.0; // host samples the stages take at low frequencies

    for (int s = 0; s < stageCount; ++s)
    {
        const double inputRate = deviceRate * static_cast<double> (1 << (stageCount - s));
        std::vector<double> coeff = shortestHalfband (fp / inputRate);
        const int taps = static_cast<int> (coeff.size());
        const int delay = (taps - 1) / 2;
        Stage& stage = stages[static_cast<std::size_t> (s)];
        stage.taps = taps;
        stage.delay = delay;

        // A stage's kernel twice over, once to decimate and once to interpolate, at its own rate.
        if (live)
        {
            coeff = minimumPhaseTaps (coeff);
            liveDelay += 2.0 * centroid (coeff, 1.0) * static_cast<double> (1 << s);
        }

        historyFrames += 3 * taps * (1 << s);

        double sum = 0.0;
        for (const double c : coeff)
            sum += c;

        stage.h.resize (static_cast<std::size_t> (taps));
        for (int n = 0; n < taps; ++n)
            stage.h[static_cast<std::size_t> (n)] =
                static_cast<float> (coeff[static_cast<std::size_t> (n)] / sum);

        stage.decLeft.assign (static_cast<std::size_t> (taps), 0.0f);
        stage.decRight.assign (static_cast<std::size_t> (taps), 0.0f);
        stage.upLeft.assign (static_cast<std::size_t> (delay + 1), 0.0f);
        stage.upRight.assign (static_cast<std::size_t> (delay + 1), 0.0f);

        stageLeft[static_cast<std::size_t> (s)].assign (
            static_cast<std::size_t> ((hostFrames >> s) + factor + 2), 0.0f);
        stageRight[static_cast<std::size_t> (s)].assign (
            static_cast<std::size_t> ((hostFrames >> s) + factor + 2), 0.0f);

        latency += (1 << (s + 1)) * delay;
    }

    // Decimation takes the last frame of each group. The output FIFO restores that offset.
    inputDelay = 0.5 * (live ? liveDelay : (double) latency) - (factor - 1);
    if (live)
        alignLive (liveDelay);

    latency += deviceLatencyFrames * factor;

    maxDeviceFrames = hostFrames / factor + 1;
    deviceIn.assign (static_cast<std::size_t> (maxDeviceFrames), 0.0f);
    deviceInRight.assign (static_cast<std::size_t> (maxDeviceFrames), 0.0f);
    deviceOutLeft.assign (static_cast<std::size_t> (maxDeviceFrames), 0.0f);
    deviceOutRight.assign (static_cast<std::size_t> (maxDeviceFrames), 0.0f);

    const int fifoCapacity = factor - 1 + factor * maxDeviceFrames;
    fifoLeft.assign (static_cast<std::size_t> (fifoCapacity), 0.0f);
    fifoRight.assign (static_cast<std::size_t> (fifoCapacity), 0.0f);
}

void Resampler::prepareRational (int64_t host, int64_t device, int deviceLatencyFrames,
                                 int hostFrames)
{
    const int64_t g = std::gcd (host, device);

    passThrough = host == device;
    hostStep = device / g;
    deviceStep = host / g;

    if (passThrough)
    {
        downTaps = upTaps = 1;
        maxDeviceFrames = hostFrames;
        latency = deviceLatencyFrames;
        inputDelay = 0.0;
    }
    else if (live)
    {
        const double lower = (double) std::min (host, device) / 1000.0;
        const auto down = liveKernel ((double) host / 1000.0, lower);
        const auto up = liveKernel ((double) device / 1000.0, lower);
        downTaps = down->taps;
        upTaps = up->taps;
        tables = sharedTables ({ 1, host, device, 0 }, [&] {
            return ResamplerTables { liveTable (*down, hostStep), liveTable (*up, deviceStep) };
        });
        maxDeviceFrames =
            (int) (((int64_t) hostFrames * hostStep + deviceStep - 1) / deviceStep) + 1;

        inputDelay = down->delay;
        alignLive (inputDelay + (up->delay + deviceLatencyFrames) * (double) deviceStep / (double) hostStep);
    }
    else
    {
        const double rate = (double) host * (double) hostStep;
        const double lower = (double) std::min (host, device);
        const double transition = (kStopband - kPassband) * lower;
        const double cutoff = 0.5 * (kPassband + kStopband) * lower;

        int64_t order = static_cast<int64_t> (std::ceil ((kStopbandDb - 7.95) * rate / (14.36 * transition)));

        // The two linear-phase passes plus device latency must land on a whole host sample.
        const int64_t deviceDelay = deviceLatencyFrames * deviceStep;
        order += (hostStep - (order + deviceDelay) % hostStep) % hostStep;
        downTaps = static_cast<int> (order / hostStep) + 1;
        upTaps = static_cast<int> (order / deviceStep) + 1;

        // The order moves with the device's latency, so it is part of what names the design.
        tables = sharedTables ({ 0, host, device, order }, [&] {
            if (hostStep <= kMaxPhases && deviceStep <= kMaxPhases)
            {
                const auto h = designLowpass (static_cast<int> (order) + 1, cutoff, rate);
                return ResamplerTables {
                    polyphase (h, static_cast<int> (hostStep), downTaps, static_cast<double> (hostStep)),
                    polyphase (h, static_cast<int> (deviceStep), upTaps, static_cast<double> (deviceStep))
                };
            }

            return ResamplerTables {
                sampledPolyphase (static_cast<double> (order) / static_cast<double> (hostStep),
                                  2.0 * cutoff / static_cast<double> (host), hostStep, downTaps),
                sampledPolyphase (static_cast<double> (order) / static_cast<double> (deviceStep),
                                  2.0 * cutoff / static_cast<double> (device), deviceStep, upTaps)
            };
        });

        maxDeviceFrames =
            (int) (((int64_t) hostFrames * hostStep + deviceStep - 1) / deviceStep) + 1;
        latency = (int) ((order + deviceDelay) / hostStep);
        inputDelay = 0.5 * (double) order / (double) hostStep;
    }

    historyFrames =
        passThrough
            ? 0
            : downTaps + (int) std::ceil ((double) upTaps * (double) deviceStep / (double) hostStep)
                  + 2;

    hostHistory.assign ((std::size_t) (downTaps - 1 + hostFrames), 0.0f);
    hostHistoryRight.assign ((std::size_t) (downTaps - 1 + hostFrames), 0.0f);
    deviceHistoryLeft.assign ((std::size_t) (upTaps + maxDeviceFrames), 0.0f);
    deviceHistoryRight.assign ((std::size_t) (upTaps + maxDeviceFrames), 0.0f);
    deviceIn.assign ((std::size_t) maxDeviceFrames, 0.0f);
    deviceInRight.assign ((std::size_t) maxDeviceFrames, 0.0f);
    deviceOutLeft.assign ((std::size_t) maxDeviceFrames, 0.0f);
    deviceOutRight.assign ((std::size_t) maxDeviceFrames, 0.0f);
}

void Resampler::alignLive (double delay)
{
    // Leave at least 0.2 samples for the all-pass: |pole| <= 2/3, so its
    // tail decays below float precision within the extra 320 history frames.
    latency = (int) std::ceil (delay + 0.2);
    liveAlignment.prepare (latency - delay);
}

void FractionalDelay::prepare (double frames) noexcept
{
    fractionalTap = (1.0 - frames) / (1.0 + frames);
    reset();
}

void FractionalDelay::process (float* left, float* right, int frames) noexcept
{
    if (fractionalTap == 1.0)
        return;
    for (int i = 0; i < frames; ++i)
    {
        const double l = (double) left[i] * fractionalTap + stateL;
        const double r = (double) right[i] * fractionalTap + stateR;
        stateL = (double) left[i] - fractionalTap * l;
        stateR = (double) right[i] - fractionalTap * r;
        left[i] = (float) l;
        right[i] = (float) r;
    }
}

void Resampler::reset() noexcept
{
    liveAlignment.reset();
    for (Stage& stage : stages)
    {
        std::fill (stage.decLeft.begin(), stage.decLeft.end(), 0.0f);
        std::fill (stage.decRight.begin(), stage.decRight.end(), 0.0f);
        std::fill (stage.upLeft.begin(), stage.upLeft.end(), 0.0f);
        std::fill (stage.upRight.begin(), stage.upRight.end(), 0.0f);
        stage.decPos = 0;
        stage.decPhase = 0;
        stage.upPos = 0;
    }

    std::fill (fifoLeft.begin(), fifoLeft.end(), 0.0f);
    std::fill (fifoRight.begin(), fifoRight.end(), 0.0f);
    fifoRead = 0;
    fifoWrite = factor - 1;

    std::fill (hostHistory.begin(), hostHistory.end(), 0.0f);
    std::fill (hostHistoryRight.begin(), hostHistoryRight.end(), 0.0f);
    std::fill (deviceHistoryLeft.begin(), deviceHistoryLeft.end(), 0.0f);
    std::fill (deviceHistoryRight.begin(), deviceHistoryRight.end(), 0.0f);
    std::fill (deviceIn.begin(), deviceIn.end(), 0.0f);
    std::fill (deviceInRight.begin(), deviceInRight.end(), 0.0f);
    std::fill (deviceOutLeft.begin(), deviceOutLeft.end(), 0.0f);
    std::fill (deviceOutRight.begin(), deviceOutRight.end(), 0.0f);

    downNext = 0;
    downPhase = 0;
    upNext = 0;
    upPhase = 0;
}

// Offset of the next device frame from the current host boundary, in host samples.
// Halfband input delay already includes the initial decimation phase.
double Resampler::nextDeviceOffset() const noexcept
{
    if (halfbandKernel)
    {
        int phase = 0;
        for (auto it = stages.rbegin(); it != stages.rend(); ++it)
            phase = 2 * phase + it->decPhase;
        return -phase;
    }
    return passThrough ? 0.0 : downNext + (double) downPhase / (double) hostStep;
}

int Resampler::getLatencySamples() const noexcept
{
    return latency;
}

int Resampler::getMaxDeviceFrames() const noexcept
{
    return maxDeviceFrames;
}

Resampler::PathDelay Resampler::getPathDelay (int deviceFrames) const noexcept
{
    const int64_t extra = (int64_t) deviceFrames - deviceLatency;

    if (halfbandKernel || passThrough)
        return { (int) (latency + extra * (halfbandKernel ? factor : 1)), 0, 1 };

    const int64_t ticks = (int64_t) latency * hostStep + extra * deviceStep;
    return { (int) (ticks / hostStep), ticks % hostStep, hostStep };
}

int Resampler::down (const float* left, const float* right, int n) noexcept
{
    if (n <= 0)
        return 0;

    if (halfbandKernel)
        return downHalfband (left, right, n);

    if (passThrough)
    {
        std::copy (left, left + n, deviceIn.begin());
        std::copy (right, right + n, deviceInRight.begin());
        return n;
    }

    float* historyLeft = hostHistory.data();
    float* historyRight = hostHistoryRight.data();
    std::copy (left, left + n, historyLeft + downTaps - 1);
    std::copy (right, right + n, historyRight + downTaps - 1);

    int m = 0;
    while (downNext < n)
    {
        const auto row = phaseRow (tables->down, downTaps, downPhase, hostStep);
        deviceIn[(std::size_t) m] = filter (row, historyLeft + downNext, downTaps);
        deviceInRight[(std::size_t) m] = filter (row, historyRight + downNext, downTaps);
        ++m;

        downPhase += deviceStep;
        downNext += static_cast<int> (downPhase / hostStep);
        downPhase %= hostStep;
    }

    downNext -= n;
    std::copy (historyLeft + n, historyLeft + n + downTaps - 1, historyLeft);
    std::copy (historyRight + n, historyRight + n + downTaps - 1, historyRight);
    return m;
}

int Resampler::downHalfband (const float* left, const float* right, int n) noexcept
{
    const float* inLeft = left;
    const float* inRight = right;
    int count = n;

    for (std::size_t s = 0; s < stages.size(); ++s)
    {
        float* outLeft = s + 1 == stages.size() ? deviceIn.data() : stageLeft[s].data();
        float* outRight = s + 1 == stages.size() ? deviceInRight.data() : stageRight[s].data();

        count = decimateStage (stages[s], inLeft, inRight, count, outLeft, outRight);
        inLeft = outLeft;
        inRight = outRight;
    }

    return count;
}

int Resampler::decimateStage (Stage& stage, const float* left, const float* right, int n,
                              float* outLeft, float* outRight) noexcept
{
    int outCount = 0;

    for (int k = 0; k < n; ++k)
    {
        stage.decLeft[static_cast<std::size_t> (stage.decPos)] = left[k];
        stage.decRight[static_cast<std::size_t> (stage.decPos)] = right[k];

        if (stage.decPhase != 0)
        {
            double sumLeft = 0.0;
            double sumRight = 0.0;
            int index = stage.decPos;

            for (int i = 0; i < stage.taps; ++i)
            {
                const float tap = stage.h[static_cast<std::size_t> (i)];
                sumLeft += static_cast<double> (tap)
                           * static_cast<double> (stage.decLeft[static_cast<std::size_t> (index)]);
                sumRight += static_cast<double> (tap)
                            * static_cast<double> (stage.decRight[static_cast<std::size_t> (index)]);

                if (--index < 0)
                    index = stage.taps - 1;
            }

            outLeft[outCount] = static_cast<float> (sumLeft);
            outRight[outCount] = static_cast<float> (sumRight);
            ++outCount;
        }

        stage.decPhase ^= 1;
        if (++stage.decPos == stage.taps)
            stage.decPos = 0;
    }

    return outCount;
}

void Resampler::interpolateStage (Stage& stage, const float* left, const float* right, int n,
                                  float* outLeft, float* outRight) noexcept
{
    const int historySize = stage.delay + 1;
    int outCount = 0;

    for (int k = 0; k < n; ++k)
    {
        stage.upLeft[static_cast<std::size_t> (stage.upPos)] = left[k];
        stage.upRight[static_cast<std::size_t> (stage.upPos)] = right[k];

        double evenLeft = 0.0;
        double evenRight = 0.0;
        double oddLeft = 0.0;
        double oddRight = 0.0;
        int index = stage.upPos;

        for (int j = 0; j <= stage.delay; ++j)
        {
            const float zl = stage.upLeft[static_cast<std::size_t> (index)];
            const float zr = stage.upRight[static_cast<std::size_t> (index)];
            const double evenTap = static_cast<double> (stage.h[static_cast<std::size_t> (2 * j)]);
            evenLeft += evenTap * static_cast<double> (zl);
            evenRight += evenTap * static_cast<double> (zr);

            if (j < stage.delay)
            {
                const double oddTap =
                    static_cast<double> (stage.h[static_cast<std::size_t> (2 * j + 1)]);
                oddLeft += oddTap * static_cast<double> (zl);
                oddRight += oddTap * static_cast<double> (zr);
            }

            if (--index < 0)
                index = historySize - 1;
        }

        outLeft[outCount] = static_cast<float> (2.0 * evenLeft);
        outRight[outCount] = static_cast<float> (2.0 * evenRight);
        ++outCount;
        outLeft[outCount] = static_cast<float> (2.0 * oddLeft);
        outRight[outCount] = static_cast<float> (2.0 * oddRight);
        ++outCount;

        if (++stage.upPos == historySize)
            stage.upPos = 0;
    }
}

const float* Resampler::getDeviceIn (int channel) const noexcept
{
    return channel == 0 ? deviceIn.data() : deviceInRight.data();
}

float* Resampler::getDeviceOut (int channel) noexcept
{
    return channel == 0 ? deviceOutLeft.data() : deviceOutRight.data();
}

void Resampler::up (int m, float* left, float* right, int n) noexcept
{
    if (n <= 0)
        return;

    if (halfbandKernel)
    {
        upHalfband (m, left, right, n);
        if (live)
            liveAlignment.process (left, right, n);
        return;
    }

    if (passThrough)
    {
        for (int i = 0; i < n; ++i)
        {
            const bool valid = i < m;
            left[i] = valid ? deviceOutLeft[(std::size_t) i] : 0.0f;
            right[i] = valid ? deviceOutRight[(std::size_t) i] : 0.0f;
        }
        return;
    }

    // A call's first host frame can need the previous call's newest device frame (upNext is
    // then -1), so the history keeps upTaps old frames, one more than a tap window.
    m = std::max (0, m);
    float* historyLeft = deviceHistoryLeft.data();
    float* historyRight = deviceHistoryRight.data();
    std::copy (deviceOutLeft.begin(), deviceOutLeft.begin() + m, historyLeft + upTaps);
    std::copy (deviceOutRight.begin(), deviceOutRight.begin() + m, historyRight + upTaps);

    for (int j = 0; j < n; ++j)
    {
        filterStereo (phaseRow (tables->up, upTaps, upPhase, deviceStep),
                      historyLeft + 1 + upNext, historyRight + 1 + upNext, upTaps, left[j], right[j]);

        upPhase += hostStep;
        upNext += static_cast<int> (upPhase / deviceStep);
        upPhase %= deviceStep;
    }

    upNext -= m;
    if (m > 0)
    {
        std::copy (historyLeft + m, historyLeft + m + upTaps, historyLeft);
        std::copy (historyRight + m, historyRight + m + upTaps, historyRight);
    }
    if (live)
        liveAlignment.process (left, right, n);
}

int Resampler::skipDown (int n) noexcept
{
    if (n <= 0)
        return 0;

    if (halfbandKernel)
    {
        // A stage keeps every second sample, the one its phase names first.
        int count = n;

        for (Stage& stage : stages)
        {
            const int out = (count + stage.decPhase) / 2;
            stage.decPhase = (stage.decPhase + count) & 1;
            count = out;
        }

        return count;
    }

    if (passThrough)
        return n;

    int m = 0;

    while (downNext < n)
    {
        ++m;
        downPhase += deviceStep;
        downNext += static_cast<int> (downPhase / hostStep);
        downPhase %= hostStep;
    }

    downNext -= n;
    return m;
}

void Resampler::skipUp (int m, int n) noexcept
{
    if (n <= 0)
        return;

    m = std::max (0, m);

    if (halfbandKernel)
    {
        // The stages write twice what they read; the silence goes into the FIFO as zeros.
        const int size = static_cast<int> (fifoLeft.size());
        const int count = m << stages.size();

        for (int i = 0; i < count; ++i)
        {
            fifoLeft[static_cast<std::size_t> (fifoWrite)] = 0.0f;
            fifoRight[static_cast<std::size_t> (fifoWrite)] = 0.0f;

            if (++fifoWrite == size)
                fifoWrite = 0;
        }

        fifoRead = static_cast<int> ((static_cast<int64_t> (fifoRead) + n) % size);
        return;
    }

    if (passThrough)
        return;

    for (int j = 0; j < n; ++j)
    {
        upPhase += hostStep;
        upNext += static_cast<int> (upPhase / deviceStep);
        upPhase %= deviceStep;
    }

    upNext -= m;
}

void Resampler::upHalfband (int m, float* left, float* right, int n) noexcept
{
    if (m < 0)
        m = 0;

    const float* inLeft = deviceOutLeft.data();
    const float* inRight = deviceOutRight.data();
    int count = m;

    for (int s = static_cast<int> (stages.size()) - 1; s >= 0; --s)
    {
        float* outLeft = stageLeft[static_cast<std::size_t> (s)].data();
        float* outRight = stageRight[static_cast<std::size_t> (s)].data();

        interpolateStage (stages[static_cast<std::size_t> (s)], inLeft, inRight, count,
                          outLeft, outRight);
        count *= 2;
        inLeft = outLeft;
        inRight = outRight;
    }

    const float* finalLeft = stageLeft[0].data();
    const float* finalRight = stageRight[0].data();

    for (int i = 0; i < count; ++i)
    {
        fifoLeft[static_cast<std::size_t> (fifoWrite)] = finalLeft[i];
        fifoRight[static_cast<std::size_t> (fifoWrite)] = finalRight[i];

        if (++fifoWrite == static_cast<int> (fifoLeft.size()))
            fifoWrite = 0;
    }

    for (int i = 0; i < n; ++i)
    {
        left[i] = fifoLeft[static_cast<std::size_t> (fifoRead)];
        right[i] = fifoRight[static_cast<std::size_t> (fifoRead)];

        if (++fifoRead == static_cast<int> (fifoLeft.size()))
            fifoRead = 0;
    }
}
