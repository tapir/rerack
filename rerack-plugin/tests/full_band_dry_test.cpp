// A block's dry and a bypassed block pass the whole band, whatever the host rate.
#include "chain_rig.h"

#include "DryNetwork.h"
#include "catalog_fixture.h"
#include "Resampler.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <new>
#include <utility>

namespace
{
// Counts the allocations made while `armed`, which the audio thread must not make.
bool armed = false;
int allocations = 0;
} // namespace

void* operator new (std::size_t size)
{
    if (armed)
        ++allocations;

    if (void* memory = std::malloc (size))
        return memory;

    throw std::bad_alloc();
}

// GCC pairs these frees with the library's inlined allocators, not with the new above.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
void operator delete (void* memory) noexcept { std::free (memory); }

void operator delete (void* memory, std::size_t) noexcept { std::free (memory); }
#pragma GCC diagnostic pop

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr int kFrames = 16384;
constexpr int kSkip = 8192; // frames until every converter and delay line holds signal
constexpr int kWindow = 8192;

// Tones from 20 Hz up to `top` at their own phases, the right channel at three quarters of the
// left. Each sits on a bin of the analysis window, so no tone leaks into another's level.
struct Tones
{
    std::vector<double> freqs;
    double rate = 0.0;

    Tones (double hostRate, double top) : rate (hostRate)
    {
        const double bin = rate / kWindow;
        std::vector<double> wanted { 20.0,    60.0,    130.0,   250.0,   500.0,   1000.0,  2000.0,
                                    4000.0,  6000.0,  8000.0,  10000.0, 12000.0, 14000.0, 15000.0,
                                    16000.0, 16500.0, 17000.0, 17500.0, 18000.0, 18500.0, 19000.0,
                                    19500.0, 20000.0, 24000.0, 30000.0, 36000.0 };
        wanted.push_back (top);

        for (const double f : wanted)
        {
            const double snapped = std::round (f / bin) * bin;
            if (snapped <= top + 0.5 * bin
                && (freqs.empty() || snapped - freqs.back() > 3.0 * bin))
                freqs.push_back (snapped);
        }
    }

    double value (int channel, double at) const
    {
        double sum = 0.0;

        for (std::size_t i = 0; i < freqs.size(); ++i)
            sum +=
                0.0125
                * std::sin (2.0 * kPi * freqs[i] * at / rate + 0.7 * (double) i + (double) channel);

        return channel == 0 ? sum : 0.75 * sum;
    }

    Signal make (int frames) const
    {
        Signal signal (frames);

        for (int i = 0; i < frames; ++i)
        {
            signal.left[(std::size_t) i] = (float) value (0, i);
            signal.right[(std::size_t) i] = (float) value (1, i);
        }

        return signal;
    }

    // What a pure delay and a sign make of `make()`, each channel late by its own host samples.
    Signal delayed (int frames, double leftDelay, double rightDelay, double sign) const
    {
        Signal signal (frames);

        for (int i = 0; i < frames; ++i)
        {
            signal.left[(std::size_t) i] = (float) (sign * value (0, i - leftDelay));
            signal.right[(std::size_t) i] = (float) (sign * value (1, i - rightDelay));
        }

        return signal;
    }

    // The level of `frequency` in the frames [from, from + kWindow) of `signal`'s left channel.
    double level (const Signal& signal, double frequency, int from) const
    {
        double re = 0.0;
        double im = 0.0;
        double norm = 0.0;

        for (int i = 0; i < kWindow; ++i)
        {
            const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (i + 0.5) / kWindow);
            const double phase = 2.0 * kPi * frequency * (from + i) / rate;
            const double s = (double) signal.left[(std::size_t) (from + i)] * w;
            re += s * std::cos (phase);
            im += s * std::sin (phase);
            norm += w;
        }

        return 2.0 * std::sqrt (re * re + im * im) / norm;
    }
};

double worstError (const Signal& a, const Signal& b, int from)
{
    double worst = 0.0;

    for (std::size_t i = (std::size_t) from; i < a.left.size(); ++i)
        worst = std::max (worst, std::max (std::abs ((double) a.left[i] - (double) b.left[i]),
                                           std::abs ((double) a.right[i] - (double) b.right[i])));

    return worst;
}

bool identical (const Signal& a, const Signal& b)
{
    return a.left.size() == b.left.size()
           && std::memcmp (a.left.data(), b.left.data(), a.left.size() * sizeof (float)) == 0
           && std::memcmp (a.right.data(), b.right.data(), a.right.size() * sizeof (float)) == 0;
}

// In, then one block per effect in a chain, then Out.
ChainGraph chain (int unit, int effect, int blocks)
{
    ChainGraph graph;
    int from = kInputCell;

    for (int i = 0; i < blocks; ++i)
    {
        const int cell = cellIndex (1, 1 + i);
        graph.place (cell, unit, effect);
        graph.toggleCable (from, cell);
        from = cell;
    }

    graph.toggleCable (from, kOutputCell);
    return graph;
}

using Block = chain_fixtures::Fixture;
const Block kHall = chain_fixtures::hall();
const Block kShifter = chain_fixtures::shifter();
const Block kReverb = chain_fixtures::reverb();
const Block kRoom = chain_fixtures::room();
const Block kChorus = chain_fixtures::chorus();
const Block kSplitDelay = chain_fixtures::splitDelay();

const Block kCases[] = { kHall, kReverb, kShifter };

constexpr double kRates[] = { 44100.0, 48000.0, 96000.0 };

// The top of the band a block has to pass: 20 kHz, or 0.45 of a host rate above 48 kHz.
double bandTop (double hostRate) { return hostRate > 48000.0 ? 0.45 * hostRate : 20000.0; }

// The gain of every tone, in dB, and the worst error against the delayed input.
struct Result
{
    double worstGainDb = 0.0;
    double error = 0.0;
    double delay = 0.0;
};

Result measure (Rig& rig, const Tones& tones, double delay, double sign)
{
    const Signal input = tones.make (kFrames);
    Signal output = input;
    rig.run (output, kMaxBlock);

    Result result;
    result.delay = delay;

    for (const double f : tones.freqs)
        result.worstGainDb = std::max (result.worstGainDb,
                                       std::abs (20.0
                                                 * std::log10 (tones.level (output, f, kSkip)
                                                               / tones.level (input, f, kSkip))));

    result.error = worstError (output, tones.delayed (kFrames, delay, delay, sign), kSkip);
    return result;
}

void testBlocksAtMixZero()
{
    for (const Block& c : kCases)
        for (const double rate : kRates)
        {
            const int effect = c.effect;
            check (effect >= 0, "the effect is in the catalog");

            for (const int blocks : { 1, 2 })
            {
                Rig rig;
                if (! rig.prepare (chain (c.unit, effect, blocks), rate, kMaxBlock))
                {
                    check (false, "the chain plan prepares");
                    continue;
                }

                rig.setStrips (0.0);

                const double delay = rig.plan.latency();
                const Tones tones (rate, bandTop (rate));
                const Result result = measure (rig, tones, delay, 1.0);
                check (result.worstGainDb < 0.1 && result.error < 1.0e-7,
                       "Mix 0 restores the full band at exactly the reported latency");
                std::printf ("  %s x%d at %.0f: latency %d, delay %.4f, flat within %.4f dB, "
                             "error %.3g\n",
                             c.key(), blocks, rate, rig.plan.latency(), delay, result.worstGainDb,
                             result.error);
            }
        }
}

void testHighRatesReachTheirBand()
{
    // At and above 88.2 kHz the restored band runs to 0.45 of the host rate.
    const struct
    {
        int unit;
        const char* key;
        double rate;
    } cases[] = { { kHall.unit, kHall.key(), 96000.0 },
                  { kReverb.unit, kReverb.key(), 96000.0 },
                  { kShifter.unit, kShifter.key(), 96000.0 },
                  { kShifter.unit, kShifter.key(), 176400.0 },
                  { kChorus.unit, kChorus.key(), 96000.0 },
                  { kChorus.unit, kChorus.key(), 192000.0 },
                  { kRoom.unit, kRoom.key(), 176400.0 },
                  { kRoom.unit, kRoom.key(), 192000.0 } };

    for (const auto& c : cases)
    {
        const int effect = findEffect (c.unit, c.key);
        Rig rig;
        check (effect >= 0 && rig.prepare (chain (c.unit, effect, 1), c.rate, kMaxBlock),
               "the high rate plan prepares");
        rig.setStrips (0.0);

        const Tones tones (c.rate, bandTop (c.rate));
        const Result result = measure (rig, tones, rig.plan.latency(), 1.0);
        std::printf ("  %s at %.0f: latency %d, flat within %.4f dB, error %.3g\n", c.key, c.rate,
                     rig.plan.latency(), result.worstGainDb, result.error);
        check (result.worstGainDb < 0.1 && result.error < 1.0e-4,
               "a block at Mix 0 passes up to 0.45 of a high host rate");
    }
}

void testBypassedBlock()
{
    // B is bypassed and shares an island with the live A, which is switched off at its output:
    // only the wire from In to B reaches Out.
    for (const Block& c : kCases)
        for (const double rate : kRates)
        {
            const int effect = c.effect;
            const int a = cellIndex (1, 1);
            const int b = cellIndex (1, 2);

            ChainGraph graph;
            graph.place (a, c.unit, effect);
            graph.place (b, c.unit, effect);
            graph.setBypass (b, true);
            graph.toggleCable (kInputCell, a);
            graph.toggleCable (a, b);
            graph.toggleCable (kInputCell, b);
            graph.toggleCable (b, kOutputCell);

            Rig rig;
            if (! rig.prepare (graph, rate, kMaxBlock))
            {
                check (false, "the bypass plan prepares");
                continue;
            }

            for (ChainPlan::Block& block : rig.plan.blocks())
                if (block.cell == a)
                {
                    for (auto& side : block.strip.channels)
                        side.outputDb = kStripOutputMin;
                    block.setStripTargets (false);
                }

            const double delay = rig.plan.latency();
            const Tones tones (rate, bandTop (rate));
            const Result result = measure (rig, tones, delay, 1.0);

            char label[160];
            std::snprintf (
                label, sizeof (label),
                "%s bypassed in a live island at %.0f Hz: flat within 0.1 dB, error 1e-4", c.key(),
                rate);
            check (result.worstGainDb < 0.1 && result.error < 1.0e-4, label);
            std::printf ("  %s bypassed at %.0f: delay %.4f, flat within %.4f dB, error %.3g\n",
                         c.key(), rate, delay, result.worstGainDb, result.error);
        }
}

void testHalfMix()
{
    // Above the stopband only the dry reaches the output, at the equal-power half.
    const struct
    {
        int unit;
        const char* key;
        double rate;
        double tone;
    } cases[] = { { kHall.unit, kHall.key(), 44100.0, 19800.0 },
                  { kHall.unit, kHall.key(), 48000.0, 19800.0 },
                  { kReverb.unit, kReverb.key(), 48000.0, 19900.0 },
                  { kReverb.unit, kReverb.key(), 96000.0, 30000.0 },
                  { kShifter.unit, kShifter.key(), 96000.0, 30000.0 } };

    for (const auto& c : cases)
    {
        const int effect = findEffect (c.unit, c.key);
        Rig rig;
        check (rig.prepare (chain (c.unit, effect, 1), c.rate, kMaxBlock),
               "the half mix plan prepares");
        rig.setStrips (50.0);

        const Tones tones (c.rate, 20000.0);
        Tones single = tones;
        single.freqs = { c.tone };
        const Signal input = single.make (kFrames);
        Signal output = input;
        rig.run (output, kMaxBlock);

        const double gain =
            single.level (output, c.tone, kSkip) / single.level (input, c.tone, kSkip);
        const double db = 20.0 * std::log10 (gain / std::sqrt (0.5));
        std::printf ("  half mix: %s at %.0f, %.0f Hz: %.4f dB off equal power\n",
                     getEffectInfo (c.unit, effect).key, c.rate, c.tone, db);
        check (std::abs (db) < 0.1,
               "at Mix 50 % a tone above the stopband passes at the dry's half power");
    }
}

void testCrossRate()
{
    for (const double rate : { 48000.0, 96000.0 })
    {
        ChainGraph graph;
        const int first = cellIndex (1, 1);
        const int middle = cellIndex (1, 2);
        const int lastCell = cellIndex (1, 3);
        const int shifter = kShifter.effect;
        const int reverb = kReverb.effect;
        const int hall = kHall.effect;
        graph.place (first, kShifter.unit, shifter);
        graph.place (middle, kReverb.unit, reverb);
        graph.place (lastCell, kHall.unit, hall);
        graph.toggleCable (kInputCell, first);
        graph.toggleCable (first, middle);
        graph.toggleCable (middle, lastCell);
        graph.toggleCable (lastCell, kOutputCell);

        Rig rig;
        check (rig.prepare (graph, rate, kMaxBlock), "the three rate plan prepares");
        rig.setStrips (0.0);

        const Tones tones (rate, bandTop (rate));
        const Result result = measure (rig, tones, rig.plan.latency(), 1.0);
        check (result.worstGainDb < 0.1 && result.error < 1.0e-4,
               "blocks of three rates at Mix 0 pass the whole band");
        std::printf ("  three rates at %.0f: latency %d, flat within %.4f dB, error %.3g\n", rate,
                     rig.plan.latency(), result.worstGainDb, result.error);
    }
}

void testPaths()
{
    // A second wire from In to B: two paths of different length meet in one island, whole host
    // samples apart or not.
    const struct
    {
        int unit;
        const char* key;
    } cases[] = { { kHall.unit, kHall.key() }, { kShifter.unit, kShifter.key() } };

    for (const auto& c : cases)
    {
        const int effect = findEffect (c.unit, c.key);
        ChainGraph graph = chain (c.unit, effect, 2);
        check (graph.toggleCable (kInputCell, cellIndex (1, 2)), "In reaches B directly too");

        constexpr double kRate = 48000.0;
        Rig rig;
        check (rig.prepare (graph, kRate, kMaxBlock), "the two path plan prepares");
        rig.setStrips (0.0);

        const double delay = rig.plan.latency();
        const Tones tones (kRate, bandTop (kRate));
        Signal output = tones.make (kFrames);
        rig.run (output, kMaxBlock);
        const Signal sum = tones.delayed (kFrames, delay, delay, 2.0);
        check (worstError (output, sum, kSkip) < 1.0e-7,
               "two paths of different lengths sum on one sample across the whole band");
    }
}

void testChannelDelays()
{
    const int effect = kSplitDelay.effect;
    constexpr double kRate = 48000.0;
    Rig rig;
    check (rig.prepare (chain (kSplitDelay.unit, effect, 1), kRate, kMaxBlock),
           "the pitch shift plan prepares");
    rig.setStrips (0.0);

    const Tones tones (kRate, bandTop (kRate));
    const Result result = measure (rig, tones, rig.plan.latency(), 1.0);
    check (result.error < 1.0e-7, "native asymmetric dry taps are not strip delays");
}

void testCrossedDry()
{
    constexpr int hostFrames = 1024;
    constexpr int deviceFrames = hostFrames / 2;
    Resampler converter;
    converter.prepare (96000.0, 48000.0, hostFrames, 6, rigConverters);
    const std::vector<DryNetwork::Wire> wires {
        { true, 0, false, 0, kWireLL | kWireRL | kWireLR },
        { false, 0, false, 1, kWireLR | kWireRL },
        { false, 1, true, 0, kWireLL | kWireLR | kWireRL },
    };
    const std::array<float, 2> gains[] { { 0.5f, -1.0f }, { 0.25f, 2.0f } };
    DryNetwork network;
    if (! network.prepare ({ { 0, 3 }, { 3, 6 } }, 6, wires, 1, 1, converter,
                           hostFrames, deviceFrames))
    {
        check (false, "the crossed dry network prepares");
        return;
    }

    // L through R then L reaches both outputs at -1/4; L + R through L then R adds to L.
    Signal host (hostFrames), device (deviceFrames);
    host.left[0] = 1.0f;
    host.right[0] = 4.0f;
    device.left[0] = 2.0f;
    device.right[0] = 8.0f;
    Signal restored (hostFrames), removed (deviceFrames);
    removed.left[6] = 9.5f;
    removed.right[6] = -0.5f;

    armed = true;
    allocations = 0;
    network.push (0, host.left.data(), host.right.data(), hostFrames, device.left.data(),
                  device.right.data(), deviceFrames);
    for (std::size_t j = 0; j < 2; ++j)
        for (int i = 0; i < deviceFrames; ++i)
            network.track (j).at (i).dry = gains[j];
    network.render (hostFrames, deviceFrames);
    network.removeDevice (0, removed.left.data(), removed.right.data(), deviceFrames);
    network.addHost (0, restored.left.data(), restored.right.data(), hostFrames);
    armed = false;

    Signal expected (hostFrames);
    const auto latency = (std::size_t) converter.getLatencySamples();
    expected.left[latency] = 4.75f;
    expected.right[latency] = -0.25f;
    check (identical (removed, Signal (deviceFrames)), "crossed device dry cancels exactly");
    check (identical (restored, expected), "crossed host dry preserves pin gains, delays and sums");
    check (allocations == 0, "crossed dry composition and rendering allocate nothing");
}

void testCrossedStrip()
{
    constexpr double rate = 48000.0;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    ChainGraph graph = chain (kSplitDelay.unit, kSplitDelay.effect, 2);
    check (graph.setRoute (first, second, kWireLR | kWireRL), "the dry pins cross between blocks");
    Rig rig;
    check (rig.prepare (graph, rate, kMaxBlock), "the crossed strip plan prepares");
    rig.setStrips (0.0);
    for (auto& block : rig.plan.blocks())
    {
        block.strip.linked[kStripOutput] = false;
        block.strip.channels[block.cell == first ? 1 : 0].outputDb = kStripOutputMin;
        block.setStripTargets (false);
    }

    const double delay = rig.plan.latency();
    const Tones tones (rate, bandTop (rate));
    Signal output = tones.make (kFrames);
    rig.run (output, kMaxBlock);
    Signal expected (kFrames);
    for (int i = 0; i < kFrames; ++i)
        expected.right[(std::size_t) i] = (float) tones.value (0, i - delay);
    check (worstError (output, expected, kSkip) < 1.0e-4,
           "only left to right passes the whole band through opposite strip mutes");
}

void testWireStereo()
{
    // Plain wires keep the channels apart between blocks and through the restored dry.
    const int effect = kHall.effect;
    ChainGraph graph = chain (kHall.unit, effect, 2);

    constexpr double kRate = 44100.0;
    Rig leftRig, rightRig;
    check (leftRig.prepare (graph, kRate, kMaxBlock)
               && rightRig.prepare (graph, kRate, kMaxBlock),
           "the stereo wire plans prepare");
    leftRig.setStrips (0.0);
    rightRig.setStrips (0.0);

    const double delay = leftRig.plan.latency();
    const Tones tones (kRate, bandTop (kRate));
    Signal leftOnly (kFrames);
    Signal rightOnly (kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        leftOnly.left[(std::size_t) i] = (float) tones.value (0, i);
        rightOnly.right[(std::size_t) i] = (float) tones.value (1, i);
    }

    leftRig.run (leftOnly, kMaxBlock);
    rightRig.run (rightOnly, kMaxBlock);

    Signal expectedLeft (kFrames);
    Signal expectedRight (kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        expectedLeft.left[(std::size_t) i] = (float) tones.value (0, i - delay);
        expectedRight.right[(std::size_t) i] = (float) tones.value (1, i - delay);
    }

    const double leftError = worstError (leftOnly, expectedLeft, kSkip);
    const double rightError = worstError (rightOnly, expectedRight, kSkip);
    std::printf ("  stereo wires: delay %.4f, errors %.3g and %.3g\n", delay, leftError, rightError);
    check (leftError < 1.0e-4 && rightError < 1.0e-4,
           "plain wires carry each channel untouched through the restored dry");
}

void testRateFanIn()
{
    // Two live blocks of one rate feeding one block of another rate: the upstream island sums
    // them once, so the other rate's block receives their sum and not twice it.
    constexpr double kRate = 48000.0;
    constexpr int length = 4096;
    const int hall = kHall.effect;
    const int reverb = kReverb.effect;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int target = cellIndex (2, 4);

    ChainGraph single;
    single.place (first, kHall.unit, hall);
    single.place (target, kReverb.unit, reverb);
    single.toggleCable (kInputCell, first);
    single.toggleCable (first, target);
    single.toggleCable (target, kOutputCell);

    ChainGraph both;
    both.place (first, kHall.unit, hall);
    both.place (second, kHall.unit, hall);
    both.place (target, kReverb.unit, reverb);
    both.toggleCable (kInputCell, first);
    both.toggleCable (kInputCell, second);
    both.toggleCable (first, target);
    both.toggleCable (second, target);
    both.toggleCable (target, kOutputCell);

    Rig one, two;
    check (one.prepare (single, kRate, kMaxBlock) && two.prepare (both, kRate, kMaxBlock),
           "the fan-in plans prepare");
    one.setStrips (0.0);
    two.setStrips (0.0);

    const Tones tones (kRate, bandTop (kRate));
    const Signal input = tones.make (length);
    Signal singleOut = input;
    Signal bothOut = input;
    one.run (singleOut, kMaxBlock);
    two.run (bothOut, kMaxBlock);

    Signal expected (length);
    for (int i = 0; i < length; ++i)
    {
        expected.left[(std::size_t) i] = 2.0f * singleOut.left[(std::size_t) i];
        expected.right[(std::size_t) i] = 2.0f * singleOut.right[(std::size_t) i];
    }

    const double error = worstError (bothOut, expected, 0);
    std::printf ("  rate fan in: latency %d, error %.3g\n", two.plan.latency(), error);
    check (error < 1.0e-4, "two blocks of one rate feed another rate once, not twice");
}

void testPathDelay()
{
    // The delay the plan restores the dry at is the one the converters give a device frame stream.
    for (const auto& c : fixture_cases::conversions())
        for (const int frames : { 0, 1, 2, 9, c.latency, c.latency + 5 })
        {
            Resampler converter;
            converter.prepare (c.host, c.device, 256, c.latency, rigConverters);
            const Resampler::PathDelay path = converter.getPathDelay (frames);
            const double expected =
                converter.getLatencySamples() + (double) (frames - c.latency) * c.host / c.device;
            check (std::abs ((double) path.whole
                             + (double) path.numerator / (double) path.denominator - expected)
                       < 1.0e-9,
                   "the path delay follows the latency and the device frames");

            // A minimum phase round trip is late by its latency at low frequencies only.
            if (rigConverters == ConverterMode::live)
                continue;

            const Tones tones (c.host, std::min (12000.0, 0.35 * std::min (c.host, c.device)));
            const Signal input = tones.make (kFrames);
            Signal output (kFrames);
            std::vector<float> lineLeft ((std::size_t) frames, 0.0f),
                lineRight ((std::size_t) frames, 0.0f);
            std::size_t position = 0;

            for (int at = 0; at < kFrames; at += 256)
            {
                const int count = std::min (256, kFrames - at);
                const int m =
                    converter.down (input.left.data() + at, input.right.data() + at, count);

                for (int i = 0; i < m; ++i)
                {
                    float inLeft = converter.getDeviceIn (0)[i];
                    float inRight = converter.getDeviceIn (1)[i];

                    if (frames > 0)
                    {
                        std::swap (inLeft, lineLeft[position]);
                        std::swap (inRight, lineRight[position]);
                        position = (position + 1) % (std::size_t) frames;
                    }

                    converter.getDeviceOut (0)[i] = inLeft;
                    converter.getDeviceOut (1)[i] = inRight;
                }

                converter.up (m, output.left.data() + at, output.right.data() + at, count);
            }

            const double error =
                worstError (output, tones.delayed (kFrames, expected, expected, 1.0), kSkip);
            if (error >= 2.0e-5)
                std::printf ("  path delay %.0f to %.0f, %d frames: error %.3g\n", c.host, c.device,
                             frames, error);

            check (error < 2.0e-5,
                   "a signal delayed in the device domain comes out where the path delay says");
        }
}

void testBypassedWires()
{
    // An island of bypassed blocks collapses to plain host wires: no conversion, no frames, and
    // branching sums both channels exactly.
    constexpr double kRate = 44100.0;
    const int reverb = kReverb.effect;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int join = cellIndex (2, 3);
    ChainGraph graph;
    graph.place (first, kReverb.unit, reverb);
    graph.place (second, kReverb.unit, reverb);
    graph.setBypass (first, true);
    graph.setBypass (second, true);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (kInputCell, second);
    graph.toggleCable (first, join);
    graph.toggleCable (second, join);
    graph.toggleCable (join, kOutputCell);

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the bypassed wire plan prepares");
    check (rig.plan.latency() == 0, "an all-bypassed island adds no conversion or frames");

    const Tones tones (kRate, bandTop (kRate));
    const Signal input = tones.make (kFrames);
    Signal output = input;
    rig.run (output, kMaxBlock);

    Signal expected (kFrames);
    for (int i = 0; i < kFrames; ++i)
    {
        expected.left[(std::size_t) i] = 2.0f * input.left[(std::size_t) i];
        expected.right[(std::size_t) i] = 2.0f * input.right[(std::size_t) i];
    }

    const double error = worstError (output, expected, 0);
    std::printf ("  bypassed wires: latency %d, error %.3g\n", rig.plan.latency(), error);
    check (error < 1.0e-7, "bypassed blocks pass the whole band as plain wires");
}

[[gnu::noinline]] int touchHeap (int size)
{
    std::vector<int> heap ((std::size_t) size, 1);
    return heap[(std::size_t) size / 2];
}

void testNoAllocation()
{
    // Rendering, with the strips moving and the gains composing again, allocates nothing.
    armed = true;
    allocations = 0;
    touchHeap (64);
    armed = false;
    check (allocations == 1, "the counter sees an allocation");

    const int hall = kHall.effect;
    const int reverb = kReverb.effect;

    for (const auto& c :
         { std::pair<int, int> { kHall.unit, hall }, std::pair<int, int> { kReverb.unit, reverb } })
    {
        Rig rig;
        ChainGraph graph = chain (c.first, c.second, 3);
        graph.setBypass (cellIndex (1, 2), true);
        check (rig.prepare (graph, 48000.0, kMaxBlock), "the allocation plan prepares");

        const Tones tones (48000.0, 20000.0);
        Signal signal = tones.make (kMaxBlock);
        armed = true;
        allocations = 0;

        for (int block = 0; block < 64; ++block)
        {
            for (ChainPlan::Block& planned : rig.plan.blocks())
            {
                for (auto& side : planned.strip.channels)
                {
                    side.mix = (double) (block * 7 % 101);
                    side.inputDb = (double) (block % 5) - 2.0;
                }
                planned.setStripTargets (true);
            }

            rig.plan.process (signal.left.data(), signal.right.data(), kMaxBlock);
        }

        armed = false;
        check (allocations == 0, "the audio path allocates nothing");
    }
}

void testDensePaths()
{
    constexpr int kBlocks = 10;
    const int hall = kHall.effect;
    ChainGraph graph;
    for (int i = 0; i < kBlocks; ++i)
        graph.place (cellIndex (0, i), kHall.unit, hall);
    for (int i = 0; i < kBlocks; ++i)
    {
        const int cell = cellIndex (0, i);
        graph.toggleCable (kInputCell, cell);
        graph.toggleCable (cell, kOutputCell);
        for (int j = i + 1; j < kBlocks; ++j)
            graph.toggleCable (cell, cellIndex (0, j));
    }
    check (graph.isValid(), "the branched graph is valid");

    Rig rig;
    const auto begin = std::chrono::steady_clock::now();
    check (rig.prepare (graph, 48000.0, kMaxBlock), "the plan prepares");
    const double seconds =
        std::chrono::duration<double> (std::chrono::steady_clock::now() - begin).count();
    rig.setStrips (0.0);

    const Tones tones (48000.0, 20000.0);
    Signal output = tones.make (kFrames);
    rig.run (output, kMaxBlock);

    const double delay = rig.plan.latency();
    const Signal sum = tones.delayed (kFrames, delay, delay, (1 << kBlocks) - 1);
    check (worstError (output, sum, kSkip) < 1.0e-4 && seconds < 5.0,
           "over 512 dry paths still sum at full bandwidth without enumerating paths");
}

void testFullMixUntouched()
{
    // At Mix 100 % the plan is the converters around the effect and nothing else.
    constexpr int kLength = 4096;
    const int hall = kHall.effect;
    constexpr double kRate = 48000.0;

    Rig rig;
    check (rig.prepare (chain (kHall.unit, hall, 1), kRate, kLength), "the full mix plan prepares");
    rig.setStrips (100.0);

    const Tones tones (kRate, 20000.0);
    const Signal input = tones.make (kLength);
    Signal output = input;
    rig.run (output, kLength);

    Resampler converter;
    converter.prepare (kRate, getUnitDeviceRate (kHall.unit, kRate), kLength,
                       getUnitDeviceLatency (kHall.unit, hall, kRate), rigConverters);
    const int frames = converter.down (input.left.data(), input.right.data(), kLength);

    const EffectInfo& info = getEffectInfo (kHall.unit, hall);
    const auto values = engineDefaults (info);
    const auto context = getEngineContext (kHall.unit, kRate);
    auto engine = createEffectEngine (kHall.unit, hall);
    engine->prepare (context, values.data(), kNoBeat);
    engine->process (converter.getDeviceIn (0), converter.getDeviceIn (1),
                     converter.getDeviceOut (0), converter.getDeviceOut (1), frames);

    Signal expected (kLength);
    converter.up (frames, expected.left.data(), expected.right.data(), kLength);
    check (identical (output, expected),
           "a block at Mix 100 % renders its effect between the converters, bit for bit");
}

void testBlockSizes()
{
    const int hall = kHall.effect;
    const int reverb = kReverb.effect;

    for (const auto& c :
         { std::pair<int, int> { kHall.unit, hall }, std::pair<int, int> { kReverb.unit, reverb } })
    {
        Rig whole, odd;
        const ChainGraph graph = chain (c.first, c.second, 2);
        check (whole.prepare (graph, 48000.0, 512) && odd.prepare (graph, 48000.0, 512),
               "the block size plans prepare");
        whole.setStrips (30.0);
        odd.setStrips (30.0);

        const Tones tones (48000.0, 20000.0);
        Signal a = tones.make (kFrames);
        Signal b = a;
        whole.run (a, 512);

        const int sizes[] = { 1, 3, 17, 64, 255, 256, 257, 63, 511 };
        int position = 0;
        for (std::size_t i = 0; position < kFrames; ++i)
        {
            const int size = std::min (sizes[i % 9], kFrames - position);
            odd.plan.process (b.left.data() + position, b.right.data() + position, size);
            position += size;
        }

        check (worstError (a, b, 0) < 1.0e-6, "the restored dry does not depend on the block size");
        std::printf ("  block sizes: %s worst %.3g\n", getEffectInfo (c.first, c.second).key,
                     worstError (a, b, 0));
    }
}

void testDryAutomation()
{
    const auto test = [] (const Block& ref, ConverterMode mode) {
        const auto run = [&] (int chunk) {
            Rig rig;
            check (rig.prepare (chain (ref.unit, ref.effect, 3), 192000.0, kMaxBlock, mode),
                   "the automated dry chain prepares");
            rig.setStrips (0.0);
            constexpr int before = 1023;
            constexpr int at = 1073;
            Signal audio = impulse (kFrames, at, 0.125f);
            audio.left[before] = audio.right[before] = -0.125f;
            for (int i = 0; i < kFrames;)
            {
                if (i == 1024)
                    for (auto& block : rig.plan.blocks())
                    {
                        block.strip.channels[0].inputDb = 8.0;
                        block.strip.channels[1].outputDb = -17.0;
                        block.setStripTargets (true);
                    }
                const int n = std::min (chunk, (i < 1024 ? 1024 : kFrames) - i);
                rig.plan.process (audio.left.data() + i, audio.right.data() + i, n);
                i += n;
            }
            const auto peak = (std::size_t) (at + rig.plan.latency());
            Signal expected (kFrames);
            const auto prior = (std::size_t) (before + rig.plan.latency());
            expected.left[prior] = audio.left[prior];
            expected.right[prior] = audio.right[prior];
            check (expected.left[prior] < 0 && expected.right[prior] < 0,
                   "an impulse already in flight survives the gain change");
            expected.left[peak] = audio.left[peak];
            expected.right[peak] = audio.right[peak];
            check (expected.left[peak] > 0.125f && expected.right[peak] < 0.125f
                       && expected.right[peak] > 0.0f && worstError (audio, expected, 0) < 1e-7,
                   "automating dry levels preserves both full-band impulses at the reported latency");
            return audio;
        };
        check (worstError (run (1), run (kMaxBlock), 0) < 1e-6,
               "dry gain timing does not depend on buffer size");
    };
    for (const auto mode : { ConverterMode::studio, ConverterMode::live })
        for (const Block& ref : kCases)
            test (ref, mode);
}

void testMixMove()
{
    const Block eq = chain_fixtures::parametricEq();
    Rig rig;
    check (rig.prepare (chain (eq.unit, eq.effect, 1), 48000.0, kMaxBlock),
           "the mix move plan prepares");
    // A flat, attenuated wet tone leaves headroom for the equal-power mix with its dry copy.
    auto& eqBlock = rig.plan.blocks().front();
    eqBlock.values[chain_fixtures::eqBassGain] = 0;
    eqBlock.values[chain_fixtures::eqTrebleGain] = 0;
    eqBlock.values[chain_fixtures::eqInputTrim] = -12;
    eqBlock.updateKnobs (false);
    rig.setStrips (100.0);

    Tones tones (48000.0, 20000.0);
    tones.freqs = { 1000.0 };
    Signal signal = tones.make (kFrames);

    int position = 0;
    while (position < kFrames)
    {
        for (ChainPlan::Block& block : rig.plan.blocks())
        {
            for (auto& side : block.strip.channels)
                side.mix = position >= 11000 ? 40.0 : position >= 6000 ? 0.0 : 100.0;
            block.setStripTargets (true);
        }

        const int size = std::min (kMaxBlock, kFrames - position);
        rig.plan.process (signal.left.data() + position, signal.right.data() + position, size);
        position += size;
    }

    float peak = 0.0f;
    float step = 0.0f;
    for (int i = 1; i < kFrames; ++i)
    {
        peak = std::max (peak, std::abs (signal.left[(std::size_t) i]));
        step = std::max (
            step, std::abs (signal.left[(std::size_t) i] - signal.left[(std::size_t) i - 1]));
    }

    const double stepLimit = 2.0 * kPi * 1000.0 / 48000.0 * 0.0125 * 1.2;
    check (std::isfinite ((double) peak) && peak < 0.0125f * 1.2f && (double) step < stepLimit,
           "moving Mix across its range adds no click");
    std::printf ("  mix move: peak %.4f, step %.5f of %.5f\n", (double) peak, (double) step,
                 stepLimit);
}

double nanosPerFrame (Rig& rig, int blockSize)
{
    const Tones tones (48000.0, 20000.0);
    Signal signal = tones.make (blockSize);
    constexpr int kBlocks = 300;
    double best = 1.0e30;

    for (int attempt = 0; attempt < 3; ++attempt)
    {
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 0; i < kBlocks; ++i)
            rig.plan.process (signal.left.data(), signal.right.data(), blockSize);

        const auto elapsed = std::chrono::steady_clock::now() - begin;
        best = std::min (
            best, (double) std::chrono::duration_cast<std::chrono::nanoseconds> (elapsed).count()
                      / (double) (kBlocks * blockSize));
    }

    return best;
}

void testCost()
{
    // Three blocks in one island at 48 kHz: what the island costs at a half mix, then what the
    // restored dry adds to it on its own.
    for (const Block& c : kCases)
    {
        const int effect = c.effect;
        Rig rig;
        check (rig.prepare (chain (c.unit, effect, 3), 48000.0, 256), "the cost plan prepares");
        rig.setStrips (50.0);
        std::printf ("  three %s blocks at 48 kHz and Mix 50 %%: %.1f ns per frame\n", c.key(),
                     nanosPerFrame (rig, 256));
    }

    for (const int dry : { 0, 1 })
    {
        Resampler converter;
        converter.prepare (48000.0, getUnitDeviceRate (kHall.unit, 48000.0), 256, dry, rigConverters);
        std::vector<DryNetwork::Wire> wires;
        for (int i = 0; i <= 3; ++i)
        {
            DryNetwork::Wire wire;
            wire.fromInput = i == 0;
            wire.source = i == 0 ? 0 : i - 1;
            wire.toOutput = i == 3;
            wire.dest = i == 3 ? 0 : i;
            wires.push_back (wire);
        }

        DryNetwork network;
        check (
            network.prepare ({ { 0, 0 }, { 0, 0 }, { 0, dry } }, dry, wires, 1, 1,
                             converter, 256, converter.getMaxDeviceFrames()),
            "the dry network prepares");

        const Tones tones (48000.0, 20000.0);
        const Signal signal = tones.make (256);
        const int deviceFrames = converter.down (signal.left.data(), signal.right.data(), 256);
        Signal out (256);
        double best = 1.0e30;

        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const auto begin = std::chrono::steady_clock::now();
            for (int i = 0; i < 300; ++i)
            {
                network.push (0, signal.left.data(), signal.right.data(), 256,
                              converter.getDeviceIn (0), converter.getDeviceIn (1), deviceFrames);
                network.render (256, deviceFrames);
                network.removeDevice (0, converter.getDeviceOut (0), converter.getDeviceOut (1),
                                      deviceFrames);
                network.addHost (0, out.left.data(), out.right.data(), 256);
            }

            best = std::min (best, (double) std::chrono::duration_cast<std::chrono::nanoseconds> (
                                       std::chrono::steady_clock::now() - begin)
                                           .count()
                                       / (300.0 * 256.0));
        }

        std::printf ("  the restored dry of three blocks %s: %.1f ns per frame\n",
                     dry == 0 ? "without device delay" : "with device delay", best);
        check (best < 2000.0, "the restored dry costs a small part of one effect");
    }
}
} // namespace

int main()
{
    // The whole of full band dry, with each kind of converter.
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        std::printf ("%s converters\n", mode == ConverterMode::studio ? "Studio" : "Live");

        std::printf ("Mix 0\n");
        testBlocksAtMixZero();
        testHighRatesReachTheirBand();

        std::printf ("Bypass\n");
        testBypassedBlock();

        std::printf ("Mix 50\n");
        testHalfMix();

        std::printf ("Paths and channels\n");
        testPaths();
        testChannelDelays();
        testCrossedDry();
        testCrossedStrip();
        testWireStereo();
        testBypassedWires();
        testRateFanIn();
        testDensePaths();
        testPathDelay();

        std::printf ("Other rates and edges\n");
        testCrossRate();
        testFullMixUntouched();
        testBlockSizes();
        testDryAutomation();
        testMixMove();
        testNoAllocation();
    }

    std::printf ("Cost\n");
    rigConverters = ConverterMode::studio;
    testCost();

    std::printf ("%s\n", failures == 0 ? "full_band_dry_test: PASS" : "full_band_dry_test: FAIL");
    return failures == 0 ? 0 : 1;
}
