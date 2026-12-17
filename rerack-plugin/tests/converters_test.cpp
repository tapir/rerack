// The Live converters: minimum phase, the Studio converters' magnitude response, a fraction of
// their latency, and everything built on the reported latency still true.
#include "catalog_fixture.h"
#include "chain_rig.h"

#include "MinimumPhase.h"
#include "Resampler.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <utility>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr int kBlock = 257;
constexpr int kLength = 1 << 16;
constexpr int kFrom = 20000;
constexpr int kWindow = 32768;

using Conversion = fixture_cases::Conversion;

using fixture_cases::conversions;

// What comes out of the converters around a device that is a delay of its own latency.
struct Round
{
    std::vector<float> out;
    int latency = 0;
};

Round roundTrip (const Conversion& c, ConverterMode mode, const std::vector<float>& in,
                 int block = kBlock)
{
    Resampler resampler;
    resampler.prepare (c.host, c.device, block, c.latency, mode);

    Round result;
    result.latency = resampler.getLatencySamples();
    result.out.assign (in.size(), 0.0f);
    std::vector<float> other (in.size(), 0.0f);
    std::vector<float> line ((std::size_t) c.latency, 0.0f);
    std::size_t position = 0;

    for (std::size_t at = 0; at < in.size(); at += (std::size_t) block)
    {
        const int n = (int) std::min<std::size_t> ((std::size_t) block, in.size() - at);
        const int m = resampler.down (in.data() + at, in.data() + at, n);

        for (int i = 0; i < m; ++i)
        {
            float value = resampler.getDeviceIn (0)[i];

            if (! line.empty())
            {
                std::swap (value, line[position]);
                position = (position + 1) % line.size();
            }

            resampler.getDeviceOut (0)[i] = value;
            resampler.getDeviceOut (1)[i] = value;
        }

        resampler.up (m, result.out.data() + at, other.data() + at, n);
    }

    return result;
}

// Amplitude and phase of `frequency` in the window of `signal` at kFrom.
void tone (const std::vector<float>& signal, double frequency, double rate, double& amplitude,
           double& phase)
{
    double re = 0.0;
    double im = 0.0;
    double norm = 0.0;

    for (int i = 0; i < kWindow; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (i + 0.5) / kWindow);
        const double angle = 2.0 * kPi * frequency * (kFrom + i) / rate;
        const double s = (double) signal[(std::size_t) (kFrom + i)] * w;
        re += s * std::cos (angle);
        im += s * std::sin (angle);
        norm += w;
    }

    amplitude = 2.0 * std::sqrt (re * re + im * im) / norm;
    phase = std::atan2 (-im, re);
}

std::vector<float> sine (double frequency, double rate, float amplitude)
{
    std::vector<float> signal ((std::size_t) kLength);
    for (int i = 0; i < kLength; ++i)
        signal[(std::size_t) i] =
            (float) ((double) amplitude * std::sin (2.0 * kPi * frequency * i / rate));

    return signal;
}

// A frequency on a bin of the analysis window.
double snap (double frequency, double rate)
{
    const double bin = rate / kWindow;
    return std::round (frequency / bin) * bin;
}

double gainDb (const Conversion& c, ConverterMode mode, double frequency)
{
    const double f = snap (frequency, c.host);
    const Round round = roundTrip (c, mode, sine (f, c.host, 0.5f));
    double amplitude = 0.0;
    double phase = 0.0;
    tone (round.out, f, c.host, amplitude, phase);
    return 20.0 * std::log10 (amplitude / 0.5);
}

// The delay of a low tone, in host samples: the converters' delay at low frequencies.
double delayAtLowFrequencies (const Conversion& c, ConverterMode mode)
{
    const double f = snap (50.0, c.host);
    const std::vector<float> in = sine (f, c.host, 0.5f);
    const Round round = roundTrip (c, mode, in);
    double amplitude = 0.0;
    double before = 0.0;
    double after = 0.0;
    tone (in, f, c.host, amplitude, before);
    tone (round.out, f, c.host, amplitude, after);

    double delay = (before - after) / (2.0 * kPi * f) * c.host;
    const double period = c.host / f;
    while (delay < -0.5 * period)
        delay += period;
    while (delay > 0.5 * period)
        delay -= period;

    return delay;
}

int reportedLatency (const Conversion& c, ConverterMode mode)
{
    Resampler resampler;
    resampler.prepare (c.host, c.device, kBlock, c.latency, mode);
    return resampler.getLatencySamples();
}

// Whether the host runs at a power of two times the device, which the half-band stages convert.
bool halfband (const Conversion& c)
{
    const double octaves = std::log2 (c.host / c.device);
    return octaves > 0.5 && std::abs (octaves - std::round (octaves)) < 1.0e-9;
}

// The conversions' own part of the latency: what the device's frames do not account for.
double conversionLatency (const Conversion& c, int latency)
{
    return (double) latency - (double) c.latency * c.host / c.device;
}

void testMinimumPhase()
{
    // A zero outside the unit circle comes back inside it: the same magnitude, causal, and the
    // energy at the start.
    const std::vector<double> outside { 1.0, 2.5, 1.0 }; // zeros at -0.5 and -2
    const std::size_t size = 1024;
    const std::vector<double> bins = magnitudeSpectrum (outside, size);
    const std::vector<double> inside = minimumPhaseImpulse (bins, -200.0);

    check (inside.size() == size, "the minimum phase response is as long as the spectrum");
    check (std::abs (inside[0] - 2.0) < 1.0e-9 && std::abs (inside[1] - 2.0) < 1.0e-9
               && std::abs (inside[2] - 0.5) < 1.0e-9,
           "reflecting the outer zero gives the taps the theory does");

    double tail = 0.0;
    for (std::size_t n = 3; n < size; ++n)
        tail = std::max (tail, std::abs (inside[n]));

    check (tail < 1.0e-9, "and nothing after them");

    const std::vector<double> again = magnitudeSpectrum (inside, size);
    double worst = 0.0;
    for (std::size_t k = 0; k < bins.size(); ++k)
        worst = std::max (worst, std::abs (again[k] / bins[k] - 1.0));

    check (worst < 1.0e-9, "its magnitude is the one it was made from");
}

void testResponse()
{
    // Flat passband and the same stopband, in both modes, at every kind of conversion.
    for (const Conversion& c : conversions())
    {
        const double lower = std::min (c.host, c.device);
        const double top = halfband (c) ? 20000.0 : 0.45 * lower;
        double worstLive = 0.0;
        double worstDifference = 0.0;

        for (const double f :
             { 20.0, 300.0, 1000.0, 3000.0, 7000.0, 12000.0, 16000.0, 19000.0, 22000.0 })
        {
            if (f > top)
                continue;

            const double studio = gainDb (c, ConverterMode::studio, f);
            const double live = gainDb (c, ConverterMode::live, f);
            worstLive = std::max (worstLive, std::abs (live));
            worstDifference = std::max (worstDifference, std::abs (live - studio));
        }

        std::printf ("  %s: passband within %.4f dB, %.5f dB from the Studio converters\n",
                     c.label.c_str(), worstLive, worstDifference);
        check (worstLive < 0.01 && worstDifference < 0.005,
               "the Live passband is as flat as the Studio one");
    }
}

// The level of everything a tone leaves in the round trip, in dB below the tone it went in as.
double leftOver (const Conversion& c, ConverterMode mode, double frequency)
{
    const Round round = roundTrip (c, mode, sine (frequency, c.host, 0.5f));
    double energy = 0.0;

    for (int i = 0; i < kWindow; ++i)
    {
        const double sample = (double) round.out[(std::size_t) (kFrom + i)];
        energy += sample * sample;
    }

    return 20.0 * std::log10 (std::max (1.0e-12, std::sqrt (2.0 * energy / kWindow) / 0.5));
}

void testRejection()
{
    // What the converters keep out: a tone past the stopband edge comes back at -95 dB or better,
    // and no worse than the Studio converters let it by.
    for (const Conversion& c : conversions())
    {
        const double lower = std::min (c.host, c.device);
        double worstLive = -300.0;
        double worstStudio = -300.0;

        for (const double step : { 0.0, 0.25, 0.5, 0.75, 1.0 })
        {
            // The half-band stages stop from 20 kHz under the device rate, the others at 0.5 of the
            // lower one.
            const double wanted = halfband (c) ? c.device - 20000.0 + 1500.0 + 8000.0 * step
                                               : (0.52 + 0.33 * step) * lower;
            const double f = snap (wanted, c.host);
            if (f > 0.495 * c.host)
                continue;

            worstLive = std::max (worstLive, leftOver (c, ConverterMode::live, f));
            worstStudio = std::max (worstStudio, leftOver (c, ConverterMode::studio, f));
        }

        std::printf ("  %s: stopband tones return at %.1f dB, Studio %.1f dB\n", c.label.c_str(),
                     worstLive, worstStudio);
        check (worstLive < -95.0 && (worstLive < -130.0 || worstLive < worstStudio + 3.0),
               "the Live stopband keeps out what the Studio one does");
    }
}

void testLatency()
{
    for (const Conversion& c : conversions())
    {
        const int studioLatency = reportedLatency (c, ConverterMode::studio);
        const int liveLatency = reportedLatency (c, ConverterMode::live);
        const double studioDelay = delayAtLowFrequencies (c, ConverterMode::studio);
        const double liveDelay = delayAtLowFrequencies (c, ConverterMode::live);
        const double studioPart = conversionLatency (c, studioLatency);
        const double livePart = conversionLatency (c, liveLatency);

        std::printf ("  %s: latency %d Studio (low tones %.2f late), %d Live (%.2f late), "
                     "conversions %.1f against %.1f\n",
                     c.label.c_str(), studioLatency, studioDelay, liveLatency, liveDelay,
                     studioPart, livePart);
        check (std::abs (studioDelay - (double) studioLatency) < 0.01,
               "Studio converters are late by the latency they report, to a hundredth");
        check (std::abs (liveDelay - (double) liveLatency) < 0.02,
               "Live converters align low frequencies to the reported whole sample");
        check (livePart < 0.25 * studioPart,
               "Live converters take under a quarter of the Studio latency");
    }
}

void testBlockSizes()
{
    // Whatever the block sizes the host calls with, the same samples come out.
    std::vector<float> noise ((std::size_t) 6000);
    unsigned state = 12345u;
    for (float& sample : noise)
    {
        state = state * 1664525u + 1013904223u;
        sample = (float) ((double) (state >> 8) / 8388608.0 - 1.0) * 0.4f;
    }

    for (const Conversion& c : conversions())
    {
        const Round whole = roundTrip (c, ConverterMode::live, noise, kBlock);
        bool same = true;

        for (const int block : { 1, 7, 64, 500 })
            same = same && roundTrip (c, ConverterMode::live, noise, block).out == whole.out;

        check (same, "Live converters give the same samples for every block size");
    }
}

void testDesignCost()
{
    // The first conversion of a rate pair designs its kernels; a plan prepares in well under a
    // second even then.
    Resampler converter;
    const auto begin = std::chrono::steady_clock::now();
    converter.prepare (50000.0, 33333.0, kBlock, 0, ConverterMode::live);
    const double seconds =
        std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count();

    std::printf ("  50 kHz to 33.3 kHz: a Live converter prepares in %.3f s\n", seconds);
    check (seconds < 2.0, "a Live design takes under two seconds");
}

void testManyRates()
{
    // More rate pairs than the kernel cache keeps, so the first pair's kernels are designed again.
    std::vector<float> noise ((std::size_t) 3000);
    unsigned state = 2463534242u;
    for (float& sample : noise)
    {
        state = state * 1664525u + 1013904223u;
        sample = (float) ((double) (state >> 8) / 8388608.0 - 1.0) * 0.4f;
    }

    const Conversion pair { "50 kHz to 33.3 kHz", 50000.0, 33333.0, 0 };
    const Round before = roundTrip (pair, ConverterMode::live, noise);

    for (int step = 0; step < 40; ++step)
    {
        Resampler other;
        other.prepare (40000.0 + 137.0 * step, 33333.0, kBlock, 0, ConverterMode::live);
    }

    const Round after = roundTrip (pair, ConverterMode::live, noise);
    check (after.latency == before.latency && after.out == before.out,
           "a rate pair converts the same after forty others were prepared");
}

double nanosPerFrame (ConverterMode mode, const Conversion& c)
{
    Resampler resampler;
    resampler.prepare (c.host, c.device, 256, c.latency, mode);
    const std::vector<float> in = sine (997.0, c.host, 0.3f);
    std::vector<float> out (256), other (256);
    double best = 1.0e30;

    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const auto begin = std::chrono::steady_clock::now();
        constexpr int kCalls = 400;

        for (int call = 0; call < kCalls; ++call)
        {
            const int m = resampler.down (in.data(), in.data(), 256);
            for (int i = 0; i < m; ++i)
                resampler.getDeviceOut (0)[i] = resampler.getDeviceOut (1)[i] =
                    resampler.getDeviceIn (0)[i];

            resampler.up (m, out.data(), other.data(), 256);
        }

        const auto elapsed = std::chrono::steady_clock::now() - begin;
        best = std::min (
            best, (double) std::chrono::duration_cast<std::chrono::nanoseconds> (elapsed).count()
                      / (double) (kCalls * 256));
    }

    return best;
}

void testCost()
{
    const std::vector<Conversion>& all = conversions();
    std::vector<const Conversion*> picked;
    const auto add = [&] (const auto& matches) {
        for (const Conversion& c : all)
            if (matches (c) && std::find (picked.begin(), picked.end(), &c) == picked.end())
            {
                picked.push_back (&c);
                return;
            }
    };

    add ([] (const Conversion& c) { return halfband (c); });
    add ([] (const Conversion& c) {
        return ! halfband (c) && c.host > c.device && std::abs (c.device - std::round (c.device)) > 1.0e-9;
    });
    add ([] (const Conversion& c) { return ! halfband (c) && c.host > c.device; });
    add ([] (const Conversion& c) { return ! halfband (c) && c.host < c.device; });
    if (picked.empty() && ! all.empty())
        picked.push_back (&all.front());

    for (const Conversion* c : picked)
    {
        const double studio = nanosPerFrame (ConverterMode::studio, *c);
        const double live = nanosPerFrame (ConverterMode::live, *c);
        std::printf ("  %s: %.1f ns per frame Studio, %.1f Live\n", c->label.c_str(), studio, live);
        check (live < 1.5 * studio + 20.0, "Live converters cost what Studio ones do");
    }
}

struct Chain
{
    const char* label;
    std::vector<std::pair<int, const char*>> blocks;
};

// In, the blocks in a row, then Out.
ChainGraph chainOf (const std::vector<std::pair<int, const char*>>& blocks)
{
    ChainGraph graph;
    int from = kInputCell;

    for (std::size_t i = 0; i < blocks.size(); ++i)
    {
        const int cell = cellIndex (1, 1 + (int) i);
        graph.place (cell, blocks[i].first, findEffect (blocks[i].first, blocks[i].second));
        graph.toggleCable (from, cell);
        from = cell;
    }

    graph.toggleCable (from, kOutputCell);
    return graph;
}

// Frames from `at` to the loudest sample of the left channel.
int peakFrame (const Signal& signal, int at)
{
    int peak = 0;
    for (int i = 0; i < (int) signal.left.size(); ++i)
        if (std::abs (signal.left[(std::size_t) i]) > std::abs (signal.left[(std::size_t) peak]))
            peak = i;

    return peak - at;
}

void testPlanLatency()
{
    const auto first = chain_fixtures::hall();
    const auto second = chain_fixtures::reverb();
    const std::string label = std::string (getUnitName (first.unit)) + " into "
                              + getUnitName (second.unit);
    const Chain chain { label.c_str(),
                        { { first.unit, first.key() }, { second.unit, second.key() } } };
    Rig studio, live;
    check (studio.prepare (chainOf (chain.blocks), 48000.0, kMaxBlock, ConverterMode::studio)
               && live.prepare (chainOf (chain.blocks), 48000.0, kMaxBlock, ConverterMode::live),
           "the plans prepare");

    const double device =
        getUnitDeviceLatency (first.unit, first.effect, 48000.0) * 48000.0
            / getUnitDeviceRate (first.unit, 48000.0)
        + getUnitDeviceLatency (second.unit, second.effect, 48000.0) * 48000.0
              / getUnitDeviceRate (second.unit, 48000.0);
    std::printf ("  %s at 48 kHz: %d samples Studio (%.1f ms), %d Live (%.1f ms), %.1f of them "
                 "the devices' own frames\n",
                 label.c_str(), studio.plan.latency(), 1000.0 * studio.plan.latency() / 48000.0,
                 live.plan.latency(), 1000.0 * live.plan.latency() / 48000.0, device);
    const auto expected = [&] (ConverterMode mode) {
        return reportedLatency (fixture_cases::conversion (first, 48000.0), mode)
               + reportedLatency (fixture_cases::conversion (second, 48000.0), mode);
    };
    check (studio.plan.latency() == expected (ConverterMode::studio),
           "the Studio plan reports both rate conversions");
    check (live.plan.latency() == expected (ConverterMode::live)
               && live.plan.latency() >= (int) device && live.plan.latency() - device < 18.0,
           "the Live converters add fewer than 18 samples to the devices' frames");
    check (studio.plan.converterMode() == ConverterMode::studio
               && live.plan.converterMode() == ConverterMode::live,
           "a plan says which converters it has");

    // Master Mix lines the input up with the chain's output by the same report.
    Signal input = impulse (2048, 100, 0.5f);
    live.plan.delayDry (input.left.data(), input.right.data(), 2048);
    check (peakFrame (input, 100) == live.plan.latency(),
           "the Live plan delays the master's dry by its latency");
}

void testDryInLive()
{
    // The full band dry and the merges stand on the reported latency, not on the converters' phase:
    // Mix 0 % is the input, late by the report, flat, in Live too.
    using namespace chain_fixtures;
    for (const auto& c : { shifter(), reverb(), chorus(), hall(), room() })
        for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        {
            Rig rig;
            check (rig.prepare (chainOf ({ { c.unit, c.key() }, { c.unit, c.key() } }), rate,
                                kMaxBlock, ConverterMode::live),
                   "the Live chain prepares");
            rig.setStrips (0.0);

            const double expected = rig.plan.latency();

            Signal input (8192);
            for (int i = 0; i < 8192; ++i)
                input.left[(std::size_t) i] = input.right[(std::size_t) i] =
                    (float) (0.3 * std::sin (2.0 * kPi * 1013.0 * i / rate)
                             + 0.2 * std::sin (2.0 * kPi * 0.41 * rate * i / rate));

            Signal output = input;
            rig.run (output, kMaxBlock);

            double worst = 0.0;
            for (int i = 4096; i < 8192; ++i)
            {
                const double ideal = 0.3 * std::sin (2.0 * kPi * 1013.0 * (i - expected) / rate)
                                     + 0.2 * std::sin (2.0 * kPi * 0.41 * (i - expected));
                worst = std::max (worst, std::abs ((double) output.left[(std::size_t) i] - ideal));
            }

            std::printf ("  %s twice at %.0f in Live: latency %d, error %.3g\n", c.key(), rate,
                         rig.plan.latency(), worst);
            check (worst < 1.0e-4, "Mix 0 % passes the input, late by the report");
        }
}
} // namespace

int main()
{
    std::printf ("Minimum phase\n");
    testMinimumPhase();

    std::printf ("Response\n");
    testResponse();
    testRejection();

    std::printf ("Latency\n");
    testLatency();
    testBlockSizes();
    testPlanLatency();

    std::printf ("Dry\n");
    testDryInLive();

    std::printf ("Cost\n");
    testDesignCost();
    testManyRates();
    testCost();

    std::printf ("%s\n", failures == 0 ? "converters_test: PASS" : "converters_test: FAIL");
    return failures == 0 ? 0 : 1;
}
