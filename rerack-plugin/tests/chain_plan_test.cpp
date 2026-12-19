#include "ChainGraph.h"
#include "ChainPlan.h"
#include "EffectCatalog.h"
#include "MasterSection.h"
#include "Resampler.h"
#include "chain_plan_fixtures.h"
#include "chain_rig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;

Signal noise (int frames, unsigned seed)
{
    Signal signal (frames);

    for (int i = 0; i < frames; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        const double t = (double) i / 96000.0;
        const double value = ((double) (seed >> 8) / 16777216.0 - 0.5) * 0.2
                             + 0.2 * std::sin (2.0 * kPi * 123.0 * t);
        signal.left[(std::size_t) i] = (float) value;
        signal.right[(std::size_t) i] = (float) (value * 0.75);
    }

    return signal;
}

bool identical (const Signal& a, const Signal& b)
{
    return a.left.size() == b.left.size()
           && std::memcmp (a.left.data(), b.left.data(), a.left.size() * sizeof (float)) == 0
           && std::memcmp (a.right.data(), b.right.data(), a.right.size() * sizeof (float)) == 0;
}

int resamplerLatency (double hostRate, double deviceRate, int deviceLatency)
{
    Resampler resampler;
    resampler.prepare (hostRate, deviceRate, kMaxBlock, deviceLatency);
    return resampler.getLatencySamples();
}

std::vector<int> oddBlocks (int frames)
{
    std::vector<int> blocks;
    const int sizes[] = { 1, 3, 17, 64, 255, 256, 257, 63, 511 };
    int total = 0;

    while (total < frames)
        for (const int size : sizes)
        {
            blocks.push_back (size);
            total += size;
            if (total >= frames)
                break;
        }

    return blocks;
}

void testDrySplit()
{
    ChainGraph graph = ChainGraph::makeDefault();
    const int through = cellIndex (1, 1);
    check (graph.toggleCable (kInputCell, through) && graph.toggleCable (through, kOutputCell),
           "a free cell joins the default cable");

    Rig rig;
    check (rig.prepare (graph, 48000.0, kMaxBlock), "the dry split prepares");
    check (rig.plan.latency() == 0, "cells without an effect add no latency");

    const Signal input = noise (2048, 0x11u);
    Signal signal = input;
    rig.run (signal, { kMaxBlock });

    bool doubled = true;
    for (std::size_t i = 0; i < input.left.size(); ++i)
        doubled = doubled && signal.left[i] == 2.0f * input.left[i]
                  && signal.right[i] == 2.0f * input.right[i];

    check (doubled, "a split and merge of two dry paths sums to twice the input");
}

void testLatencyAlignment()
{
    constexpr double kRate = 96000.0;
    constexpr int kAt = 512;
    constexpr int kFrames = 4096;
    const int chorus = chain_fixtures::chorus().effect;
    check (chorus >= 0, "the chorus is in the catalog");

    ChainGraph merged = ChainGraph::makeDefault();
    const int wet = cellIndex (1, 3);
    merged.place (wet, chain_fixtures::chorus().unit, chorus);
    merged.toggleCable (kInputCell, wet);
    merged.toggleCable (wet, kOutputCell);

    ChainGraph wetOnly = merged;
    check (wetOnly.toggleCable (kInputCell, kOutputCell), "the direct cable toggles off");

    Rig mergedRig, wetRig;
    check (mergedRig.prepare (merged, kRate, kMaxBlock)
               && wetRig.prepare (wetOnly, kRate, kMaxBlock),
           "the merged and the wet-only plans prepare");

    const int latency = mergedRig.plan.latency();
    check (latency > 0, "the resampled branch adds latency");
    check (wetRig.plan.latency() == latency, "the merge adds no latency of its own");
    check (latency == resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::chorus().unit, kRate),
                                         getUnitDeviceLatency (chain_fixtures::chorus().unit, chorus, kRate)),
           "the reported latency is one bridge plus the effect's own");

    const Signal input = impulse (kFrames, kAt, 0.5f);
    Signal mergedSignal = input;
    Signal wetSignal = input;
    mergedRig.run (mergedSignal, { kMaxBlock });
    wetRig.run (wetSignal, { kMaxBlock });

    bool causal = true;
    for (int i = 0; i < kAt; ++i)
        causal = causal && mergedSignal.left[(std::size_t) i] == 0.0f
                 && mergedSignal.right[(std::size_t) i] == 0.0f;
    check (causal, "nothing arrives before the input does");

    double error = 0.0;
    for (std::size_t i = 0; i < input.left.size(); ++i)
    {
        const float dry = (int) i >= latency ? input.left[i - (std::size_t) latency] : 0.0f;
        error = std::max (error, std::abs ((double) mergedSignal.left[i]
                                           - ((double) wetSignal.left[i] + (double) dry)));
    }

    check (error < 1.0e-6, "the merged output is the wet branch plus the delayed dry one");

    int peakIndex = 0;
    float loudest = 0.0f;
    for (int i = 0; i < kFrames; ++i)
    {
        const float value = std::abs (mergedSignal.left[(std::size_t) i]);
        if (value > loudest)
        {
            loudest = value;
            peakIndex = i;
        }
    }

    check (peakIndex == kAt + latency, "both arms peak on the reported latency");
    check (loudest >= 0.5f, "the dry arm arrives at full level");

    // The resampler's linear-phase FIR rings before its latency; the backdrop stays tiny.
    float ringing = 0.0f;
    for (int i = 0; i < kAt + latency - 40; ++i)
        ringing = std::max (ringing, std::abs (mergedSignal.left[(std::size_t) i]));

    check (ringing < 1.0e-3f, "the arm before the merge is quiet until its latency");
    std::printf ("  alignment: latency %d, peak %d, error %.9f\n", latency, peakIndex - kAt, error);
}

void testSharedGroup()
{
    constexpr double kRate = 96000.0;
    const int chorus = chain_fixtures::chorus().effect;
    const int roomEffect = chain_fixtures::room().effect;
    check (chorus >= 0 && roomEffect >= 0, "the two effects are in the catalog");

    ChainGraph one = ChainGraph::makeDefault();
    const int first = cellIndex (0, 1);
    const int second = cellIndex (2, 4);
    one.place (first, chain_fixtures::chorus().unit, chorus);
    one.toggleCable (kInputCell, first);
    one.toggleCable (first, kOutputCell);

    ChainGraph two = one;
    check (two.place (second, chain_fixtures::chorus().unit, chorus) && two.toggleCable (first, second)
               && two.toggleCable (first, kOutputCell) && two.toggleCable (second, kOutputCell),
           "the second block joins the serial chain");

    ChainGraph mixed = one;
    const int secondCell = cellIndex (2, 4);
    check (mixed.place (secondCell, chain_fixtures::room().unit, roomEffect) && mixed.toggleCable (first, secondCell)
               && mixed.toggleCable (first, kOutputCell) && mixed.toggleCable (secondCell, kOutputCell),
           "a second-unit block joins the serial chain");

    Rig oneRig, twoRig, mixedRig;
    check (oneRig.prepare (one, kRate, kMaxBlock) && twoRig.prepare (two, kRate, kMaxBlock)
               && mixedRig.prepare (mixed, kRate, kMaxBlock),
           "the three plans prepare");

    const int single = resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::chorus().unit, kRate),
                                         getUnitDeviceLatency (chain_fixtures::chorus().unit, chorus, kRate));
    check (oneRig.plan.latency() == single, "one block reports one bridge");
    check (twoRig.plan.latency() == single, "two blocks at one device rate share one bridge");
    check (mixedRig.plan.latency()
               == single + resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::room().unit, kRate),
                                             getUnitDeviceLatency (chain_fixtures::room().unit, roomEffect, kRate)),
           "a second device rate pays for a second bridge");
    std::printf ("  groups: %d, %d, %d\n", oneRig.plan.latency(), twoRig.plan.latency(),
                 mixedRig.plan.latency());
}

ChainGraph singleEffect (int unit, int effect)
{
    ChainGraph graph;
    const int cell = cellIndex (1, 1);
    check (graph.place (cell, unit, effect) && graph.toggleCable (kInputCell, cell)
               && graph.toggleCable (cell, kOutputCell), "the single effect is on the signal path");
    return graph;
}

void testCatalogBlockSizes()
{
    constexpr int kFrames = 16384;
    const Signal input = noise (kFrames, 0x71u);
    const auto sizes = oddBlocks (kFrames);
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
            for (const auto mode : { ConverterMode::studio, ConverterMode::live })
            {
                const auto graph = singleEffect (unit, effect);
                Rig fixed, varied;
                const bool ready = fixed.prepare (graph, 48000.0, kMaxBlock, mode)
                                   && varied.prepare (graph, 48000.0, kMaxBlock, mode);
                Signal a = input, b = input;
                if (ready)
                {
                    fixed.run (a, 256);
                    varied.run (b, sizes);
                }
                if (! ready || ! identical (a, b))
                {
                    std::printf ("  %s %s (%s)\n", getUnitName (unit), getEffectInfo (unit, effect).key,
                                 mode == ConverterMode::studio ? "Studio" : "Live");
                    check (false, ready ? "output depends on host block size" : "plan failed to prepare");
                }
            }
}

void testBlockSizes()
{
    constexpr double kRate = 96000.0;
    constexpr int kFrames = 4096;
    const int chorus = chain_fixtures::chorus().effect;

    ChainGraph graph = ChainGraph::makeDefault();
    const int first = cellIndex (1, 1);
    const int second = cellIndex (2, 4);
    graph.place (first, chain_fixtures::chorus().unit, chorus);
    graph.place (second, chain_fixtures::chorus().unit, chorus);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);

    const Signal input = noise (kFrames, 0x71u);

    Rig whole, odd;
    check (whole.prepare (graph, kRate, kMaxBlock) && odd.prepare (graph, kRate, kMaxBlock),
           "the block size plans prepare");

    Signal wholeSignal = input;
    Signal oddSignal = input;
    whole.run (wholeSignal, { kFrames });
    odd.run (oddSignal, oddBlocks (kFrames));

    check (identical (wholeSignal, oddSignal), "the plan ignores the host block size");

    const Signal silent (kFrames);
    check (! identical (wholeSignal, silent), "the chain is not silent");

    // A plan's own blocks are all shorter than its maximum, so a longer call is sliced.
    Rig sliced, direct;
    check (sliced.prepare (graph, kRate, 64) && direct.prepare (graph, kRate, 64), "the sliced plans prepare");

    Signal slicedSignal = input;
    Signal directSignal = input;
    sliced.run (slicedSignal, { kFrames });
    direct.run (directSignal, oddBlocks (kFrames));
    check (identical (slicedSignal, directSignal), "a call longer than the maximum is sliced");
}

void testStereoSum()
{
    // This unit sums its two inputs itself, so both of them reach the library, including
    // through a block to block wire inside its island.
    constexpr double kRate = 48000.0;
    constexpr int kAt = 128;
    // Past the reverb's predelay, since the strips leave no dry to carry the impulse sooner.
    constexpr int kFrames = 16384;
    const int reverb = chain_fixtures::reverb().effect;
    const int chorus = chain_fixtures::voiceChorus().effect;
    check (reverb >= 0 && chorus >= 0, "the two effects are in the catalog");

    ChainGraph graph = ChainGraph::makeDefault();
    const int first = cellIndex (1, 2);
    const int second = cellIndex (2, 4);
    graph.place (first, chain_fixtures::reverb().unit, reverb);
    graph.place (second, chain_fixtures::voiceChorus().unit, chorus);
    graph.toggleCable (kInputCell, kOutputCell);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);

    Rig leftRig, rightRig;
    check (leftRig.prepare (graph, kRate, kMaxBlock)
               && rightRig.prepare (graph, kRate, kMaxBlock),
           "the two chained plans prepare");

    // The strips' dry keeps the channels apart, so only the effects' own output is compared.
    leftRig.setStrips (StripSettings {});
    rightRig.setStrips (StripSettings {});

    const int expected = resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::reverb().unit, kRate),
                                           getUnitDeviceLatency (chain_fixtures::reverb().unit, reverb, kRate)
                                               + getUnitDeviceLatency (chain_fixtures::voiceChorus().unit, chorus, kRate));
    check (leftRig.plan.latency() == expected, "the unit latency includes both its blocks");

    Signal leftOnly (kFrames);
    leftOnly.left[(std::size_t) kAt] = 0.5f;
    Signal rightOnly (kFrames);
    rightOnly.right[(std::size_t) kAt] = 0.5f;

    leftRig.run (leftOnly, { kMaxBlock });
    rightRig.run (rightOnly, { kMaxBlock });

    float loudest = 0.0f;
    for (std::size_t i = 0; i < rightOnly.left.size(); ++i)
        loudest = std::max (loudest, std::max (std::abs (rightOnly.left[i]),
                                               std::abs (rightOnly.right[i])));

    check (loudest > 0.001f, "an impulse on the right alone reaches the library and comes out");
    check (identical (leftOnly, rightOnly), "the two inputs reach the library as one mean");
    std::printf ("  stereo sum: latency %d, right only peak %.4f\n", rightRig.plan.latency(),
                 loudest);
}

void testBypassPair()
{
    // Two bypassed blocks are plain stereo wires: no conversion, no mixing, and both branches sum.
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 2048;
    const int reverb = chain_fixtures::reverb().effect;
    check (reverb >= 0, "the fixture effect is in the catalog");

    ChainGraph graph;
    const int first = cellIndex (1, 2);
    const int second = cellIndex (2, 4);
    check (graph.place (first, chain_fixtures::reverb().unit, reverb)
               && graph.place (second, chain_fixtures::reverb().unit, reverb)
               && graph.setBypass (first, true) && graph.setBypass (second, true),
           "two bypassed blocks sit between In and Out");
    check (graph.toggleCable (kInputCell, first) && graph.toggleCable (first, kOutputCell)
               && graph.toggleCable (kInputCell, second) && graph.toggleCable (second, kOutputCell),
           "their wires branch from In and sum at Out");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the bypassed plan prepares");
    check (rig.plan.latency() == 0, "all-bypassed islands collapse to plain wires");

    Signal signal (kFrames);
    for (int i = 0; i < kFrames; ++i)
        signal.left[(std::size_t) i] =
            0.5f * (float) std::sin (2.0 * kPi * 300.0 * (double) i / kRate);
    const Signal input = signal;

    rig.run (signal, { kMaxBlock });

    bool exact = true;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
        exact = exact && signal.left[i] == 2.0f * input.left[i] && signal.right[i] == 0.0f;

    check (exact, "bypassed blocks keep the stereo channels apart and sum both branches");
    std::printf ("  bypassed branches: latency %d, left peak %.4f, right %s\n", rig.plan.latency(),
                 peakOf (signal.left.data(), kFrames),
                 signal.right[(std::size_t) (kFrames / 8)] == 0.0f ? "silent" : "filled");
}

void testBypassWire()
{
    // A lone bypassed block is a wire: no conversion, no converter latency, bit for bit the input.
    // Both fixture units run at a rate of their own at 44.1 kHz.
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 512;
    const chain_fixtures::Fixture fixtures[] { chain_fixtures::hall(), chain_fixtures::reverb() };
    check (fixtures[0].valid() && fixtures[1].valid(), "the two fixture effects are in the catalog");

    const Signal input = noise (kFrames, 0xd1u);

    for (int which = 0; which < 2; ++which)
    {
        ChainGraph graph = ChainGraph::makeDefault();
        const int cell = cellIndex (1, 3);
        const chain_fixtures::Fixture& fixture = fixtures[which];
        check (graph.place (cell, fixture.unit, fixture.effect) && graph.setBypass (cell, true),
               "a bypassed block sits in the middle of the grid");
        check (graph.toggleCable (kInputCell, kOutputCell), "the direct cable toggles off");
        check (graph.toggleCable (kInputCell, cell) && graph.toggleCable (cell, kOutputCell),
               "the bypassed block is the only path from In to Out");

        Rig rig;
        check (rig.prepare (graph, kRate, kMaxBlock), "the bypassed plan prepares");
        check (rig.plan.latency() == 0, "a lone bypassed block adds no latency");

        Signal signal = input;
        rig.run (signal, { kMaxBlock });
        check (identical (signal, input), "a lone bypassed block passes its input bit for bit");
        std::printf ("  bypass wire: %s, latency %d\n",
                     getEffectInfo (fixture.unit, fixture.effect).key, rig.plan.latency());
    }
}

void testBypassIslandKept()
{
    // A bypassed block that shares its island with a live block of its rate keeps that island: it
    // costs no extra conversion, and the island still counts the live block's frames.
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 512;
    const int reverb = chain_fixtures::reverb().effect;
    const int chorus = chain_fixtures::voiceChorus().effect;
    check (reverb >= 0 && chorus >= 0, "the two effects are in the catalog");

    ChainGraph graph;
    const int live = cellIndex (1, 1);
    const int muted = cellIndex (1, 2);
    graph.place (live, chain_fixtures::reverb().unit, reverb);
    check (graph.place (muted, chain_fixtures::voiceChorus().unit, chorus) && graph.setBypass (muted, true),
           "a bypassed block follows a live one of its rate");
    check (graph.toggleCable (kInputCell, live) && graph.toggleCable (live, muted)
               && graph.toggleCable (muted, kOutputCell),
           "the two blocks form one island from In to Out");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the mixed plan prepares");
    check (rig.plan.latency()
               == resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::reverb().unit, kRate),
                                    getUnitDeviceLatency (chain_fixtures::reverb().unit, reverb, kRate)),
           "the island keeps its conversion, and the bypassed block none of its frames");

    const Signal input = noise (kFrames, 0xe1u);
    Signal signal = input;
    rig.run (signal, { kMaxBlock });
    check (! identical (signal, input), "the island still converts what reaches it");
    std::printf ("  bypassed in an island: latency %d\n", rig.plan.latency());
}

void testAlignmentOffsets()
{
    constexpr double kRate = 44100.0;
    const int chorus = chain_fixtures::chorus().effect;
    const int shifter = chain_fixtures::shifter().effect;
    check (chorus >= 0 && shifter >= 0, "the chorus and the shifter are in the catalog");

    ChainGraph graph = ChainGraph::makeDefault();
    const int firstCell = cellIndex (1, 2);
    const int secondCell = cellIndex (2, 5);
    graph.place (firstCell, chain_fixtures::shifter().unit, shifter);
    graph.place (secondCell, chain_fixtures::chorus().unit, chorus);
    graph.toggleCable (kInputCell, firstCell);
    graph.toggleCable (firstCell, secondCell);
    graph.toggleCable (secondCell, kOutputCell);

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the shared-rate plan prepares");

    const ChainPlan::Block* first = rig.blockOf (chain_fixtures::shifter().unit, shifter);
    const ChainPlan::Block* second = rig.blockOf (chain_fixtures::chorus().unit, chorus);
    check (first != nullptr && second != nullptr, "both blocks are on the plan");
    if (first != nullptr && second != nullptr)
    {
        check (first->alignOffset == 0.0, "the first block starts at the plan's input");
        check (second->alignOffset == (double) getUnitDeviceLatency (chain_fixtures::shifter().unit, shifter, kRate),
               "a later block aligns at the device frames before it");
        std::printf ("  offsets: %.1f, %.1f\n", first->alignOffset, second->alignOffset);
    }
}

// The input `frames` later and scaled, as a block's dry at Mix 0 passes it.
Signal delayed (const Signal& input, int frames, float gain)
{
    Signal out ((int) input.left.size());
    for (std::size_t i = (std::size_t) frames; i < input.left.size(); ++i)
    {
        out.left[i] = gain * input.left[i - (std::size_t) frames];
        out.right[i] = gain * input.right[i - (std::size_t) frames];
    }

    return out;
}

void testStrip()
{
    constexpr int kFrames = 1024;
    const int chorus = chain_fixtures::chorus().effect;
    const int shifter = chain_fixtures::shifter().effect;
    const int reverb = chain_fixtures::reverb().effect;
    const int phaser = chain_fixtures::phaser().effect;
    const int roomEffect = chain_fixtures::room().effect;
    check (chorus >= 0 && shifter >= 0 && reverb >= 0 && phaser >= 0 && roomEffect >= 0,
           "the strip test's effects are in the catalog");

    // At its device rate and the plain strip, a block renders exactly what its engine does.
    {
        Rig rig;
        const double deviceRate = getUnitDeviceRate (chain_fixtures::equalizer().unit, 44100.0);
        check (rig.prepare (singleEffect (chain_fixtures::chorus().unit, chorus), deviceRate, kMaxBlock),
               "the chorus plan prepares");
        rig.setStrips (StripSettings {});

        const Signal input = noise (kFrames, 0x31u);
        Signal signal = input;
        rig.run (signal, { kMaxBlock });

        const EffectInfo& info = getEffectInfo (chain_fixtures::chorus().unit, chorus);
        const auto values = engineDefaults (info);
        const auto context = getEngineContext (chain_fixtures::chorus().unit, deviceRate);
        auto engine = createEffectEngine (chain_fixtures::chorus().unit, chorus);
        engine->prepare (context, values.data(), kNoBeat);

        Signal expected (kFrames);
        for (int at = 0; at < kFrames; at += kMaxBlock)
        {
            const int count = std::min (kMaxBlock, kFrames - at);
            engine->process (input.left.data() + at, input.right.data() + at,
                             expected.left.data() + at, expected.right.data() + at, count);
        }

        check (rig.plan.latency() == 0 && identical (signal, expected),
               "a block at the plain strip renders its effect untouched");
    }

    const struct
    {
        int unit;
        int effect;
        double rate;
    } dryCases[] = { { chain_fixtures::shifter().unit, shifter, getUnitDeviceRate (chain_fixtures::shifter().unit, 48000.0) }, { chain_fixtures::reverb().unit, reverb, getUnitDeviceRate (chain_fixtures::reverb().unit, 48000.0) } };

    for (const auto& dry : dryCases)
    {
        Rig rig;
        check (rig.prepare (singleEffect (dry.unit, dry.effect), dry.rate, kMaxBlock), "the dry plan prepares");

        StripSettings strip;
        strip.mix = 0.0;
        rig.setStrips (strip);

        const Signal input = noise (kFrames, 0x41u);
        Signal signal = input;
        rig.run (signal, { kMaxBlock });

        const int lag = getUnitDeviceLatency (dry.unit, dry.effect, dry.rate);
        check (rig.plan.latency() == lag && identical (signal, delayed (input, lag, 1.0f)),
               "Mix 0 preserves polarity and the effect's processing latency");
    }

    // Output Off silences a block inside an island it shares with another.
    ChainGraph chained;
    const int firstCell = cellIndex (1, 1);
    const int secondCell = cellIndex (2, 3);
    chained.place (firstCell, chain_fixtures::phaser().unit, phaser);
    chained.place (secondCell, chain_fixtures::room().unit, roomEffect);
    chained.toggleCable (kInputCell, firstCell);
    chained.toggleCable (firstCell, secondCell);
    chained.toggleCable (secondCell, kOutputCell);

    Rig mutedRig;
    check (mutedRig.prepare (chained, 44100.0, kMaxBlock), "the muted plan prepares");
    ChainPlan::Block* mutedBlock = mutedRig.blockOf (chain_fixtures::phaser().unit, phaser);
    check (mutedBlock != nullptr, "the first block is on the muted plan");

    if (mutedBlock != nullptr)
    {
        for (auto& side : mutedBlock->strip.channels)
            side.outputDb = kStripOutputMin;
        mutedBlock->setStripTargets (false);

        Signal muted = noise (kFrames, 0x31u);
        mutedRig.run (muted, { kMaxBlock });

        float loudest = 0.0f;
        for (std::size_t i = 0; i < muted.left.size(); ++i)
            loudest = std::max (loudest, std::max (std::abs (muted.left[i]), std::abs (muted.right[i])));
        check (loudest < 1.0e-9f, "Output Off silences the block within its island");
    }
}

void testBlockFade()
{
    constexpr double kRate = 48000.0;
    constexpr int kFrames = 257;
    const int eq = chain_fixtures::equalizer().effect;
    check (eq >= 0, "the EQ is in the catalog");

    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, chain_fixtures::equalizer().unit, eq);
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);
    graph.toggleCable (kInputCell, kOutputCell);

    // The test needs a control whose change is audible on the next frame.
    const int gain1 = chain_fixtures::fadeGain;
    const int gainMax = getEffectInfo (chain_fixtures::equalizer().unit, eq).knobs[gain1].max;

    Rig faded, abrupt;
    check (faded.prepare (graph, kRate, kFrames) && abrupt.prepare (graph, kRate, kFrames),
           "the two fade plans prepare");

    ChainPlan::Block* fadeBlock = faded.blockOf (chain_fixtures::equalizer().unit, eq);
    ChainPlan::Block* jumpBlock = abrupt.blockOf (chain_fixtures::equalizer().unit, eq);
    check (fadeBlock != nullptr && jumpBlock != nullptr, "both plans hold the block");

    if (fadeBlock == nullptr || jumpBlock == nullptr)
        return;

    const Signal settle = noise (kFrames * 4, 0x91u);
    Signal fadeWarm = settle;
    Signal jumpWarm = settle;
    faded.run (fadeWarm, { kFrames });
    abrupt.run (jumpWarm, { kFrames });
    check (identical (fadeWarm, jumpWarm), "two fresh plans render alike");
    check (! fadeBlock->fade.active(), "a fresh plan does not fade");

    fadeBlock->values[(std::size_t) gain1] = gainMax;
    jumpBlock->values[(std::size_t) gain1] = gainMax;

    check (fadeBlock->fade.update (*fadeBlock->engine, *fadeBlock->shadow,
                                   fadeBlock->values.data(), fadeBlock->beatMs, true, [] {}),
           "the fader commits the knob change");
    check (fadeBlock->fade.active(), "the fader starts a crossfade");
    check (jumpBlock->fade.update (*jumpBlock->engine, *jumpBlock->shadow,
                                   jumpBlock->values.data(), jumpBlock->beatMs, false, [] {}),
           "the abrupt plan commits the same change");
    check (! jumpBlock->fade.active(), "De-pop off jumps instead of fading");

    const Signal input = noise (kFrames * 6, 0x93u);
    Signal fadedSignal = input;
    Signal abruptSignal = input;
    faded.run (fadedSignal, { kFrames });
    abrupt.run (abruptSignal, { kFrames });
    check (! fadeBlock->fade.active(), "the crossfade ends inside three blocks");

    // The knob crossfade lasts 15 ms of device frames, which is where the exact path takes over.
    const int fadeFrames = (int) std::lround (0.015 * fadeBlock->deviceRate);
    bool held = true;
    bool blended = false;
    for (std::size_t i = 0; i < input.left.size(); ++i)
    {
        const bool exact = fadedSignal.left[i] == abruptSignal.left[i]
                           && fadedSignal.right[i] == abruptSignal.right[i];
        if (i < (std::size_t) fadeFrames)
            blended = blended || ! exact;
        else
            held = held && exact;
    }

    check (blended, "the fade blends the shadow engine's output in");
    check (held, "the fade hands over to the exact path");

    const auto& gain = getEffectInfo (fadeBlock->unit, eq).knobs[gain1];
    fadeBlock->values[(std::size_t) gain1] = gain.min;
    fadeBlock->updateKnobs (true);
    Signal turning = noise (kFrames, 0x94u);
    faded.run (turning, { kFrames });
    fadeBlock->values[(std::size_t) gain1] = gainMax;
    fadeBlock->updateKnobs (true);
    Signal queued = noise (fadeFrames - kFrames + 1, 0x96u);
    faded.run (queued, { kFrames });
    check (fadeBlock->fade.active()
               && ! fadeBlock->engine->hasUpdate (fadeBlock->values.data(), fadeBlock->beatMs),
           "a queued knob turn starts as the previous fade ends, even inside a host buffer");
}

void testWetInputFade()
{
    const auto eq = chain_fixtures::equalizer();
    const int cell = cellIndex (1, 1);
    ChainGraph graph = ChainGraph::makeDefault();
    graph.insert (cell, eq.unit, eq.effect);
    for (double mix : { 0.0, 100.0 })
    {
        Rig faded, unchanged, abrupt;
        for (auto* rig : { &faded, &unchanged, &abrupt })
        {
            if (! rig->prepare (graph, 48000.0, kMaxBlock))
            {
                check (false, "wet input fade plan prepares");
                return;
            }
            rig->setStrips (mix);
            auto warm = noise (2048, 41);
            rig->run (warm, kMaxBlock);
        }
        auto& block = faded.plan.blocks().front();
        auto& jump = abrupt.plan.blocks().front();
        block.wetMode = jump.wetMode = RR_MODE_SWAP;
        block.updateKnobs (true);
        jump.updateKnobs (false);
        check (block.fade.active() && ! jump.fade.active(), "wet input changes respect De-pop");

        auto actual = noise (2048, 69);
        auto old = actual, next = actual;
        faded.run (actual, kMaxBlock);
        unchanged.run (old, kMaxBlock);
        abrupt.run (next, kMaxBlock);
        if (mix == 0.0)
            check (identical (actual, old) && identical (next, old),
                   "wet input edits leave every dry sample untouched");
        else
            check (! identical (actual, old) && ! identical (actual, next)
                       && std::equal (actual.left.end() - 256, actual.left.end(), next.left.end() - 256)
                       && std::equal (actual.right.end() - 256, actual.right.end(), next.right.end() - 256),
                   "wet input fades from the old selection to the new one");
    }
}

void testRandomGraphs()
{
    unsigned seed = 0x51f15e77u;
    const auto pick = [&seed] (int count) {
        seed = seed * 1664525u + 1013904223u;
        return (int) ((seed >> 8) % (unsigned) count);
    };

    for (int trial = 0; trial < 80; ++trial)
    {
        const int length = 2 + pick (4);
        std::vector<int> pool;
        for (int cell = 0; cell < kGridCells; ++cell)
            if (! isFixedCell (cell))
                pool.push_back (cell);
        for (int i = (int) pool.size() - 1; i > 0; --i)
            std::swap (pool[(std::size_t) i], pool[(std::size_t) pick (i + 1)]);

        ChainGraph graph;
        std::vector<int> order { kInputCell };
        for (int position = 0; position < length; ++position)
        {
            const int cell = pool[(std::size_t) position];
            const int unit = pick (3) == 0 ? pick (kUnitCount) : chain_fixtures::hall().unit;
            const chain_fixtures::Fixture block = chain_fixtures::sampleForUnit (unit);
            check (graph.place (cell, block.unit, block.effect), "the random block is placed");
            if (pick (4) == 0)
                graph.setBypass (cell, true);
            order.push_back (cell);
        }
        order.push_back (kOutputCell);

        for (int i = 1; i < (int) order.size() - 1; ++i)
            std::swap (order[(std::size_t) i],
                       order[(std::size_t) (1 + pick ((int) order.size() - 2))]);

        for (std::size_t i = 0; i + 1 < order.size(); ++i)
            graph.toggleCable (order[i], order[i + 1]);
        for (std::size_t i = 0; i + 2 < order.size(); ++i)
            if (pick (3) == 0)
                graph.toggleCable (order[i], order[i + 2]);
        if (pick (3) == 0)
            graph.toggleCable (kInputCell, kOutputCell);

        check (graph.isValid(), "every random acyclic graph is valid");
        const double rate = pick (3) == 0 ? 44100.0 : pick (2) == 0 ? 48000.0 : 96000.0;
        Rig rig;
        check (rig.prepare (graph, rate, 64), "every valid acyclic graph builds");
    }
}

// The fade counts frames of the block's device, which the host's rate says nothing about.
void testBlockFadeLength()
{
    const int hall = chain_fixtures::hall().effect;
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    graph.place (cell, chain_fixtures::hall().unit, hall);
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);
    graph.toggleCable (kInputCell, kOutputCell);

    for (const double rate : { 44100.0, 96000.0, 192000.0 })
    {
        Rig rig;
        check (rig.prepare (graph, rate, 64), "the block plan prepares");
        ChainPlan::Block* block = rig.blockOf (chain_fixtures::hall().unit, hall);
        if (block == nullptr)
            return;

        Signal warm = noise (2048, 0x95u);
        rig.run (warm, { 64 });

        Rig clean;
        check (clean.prepare (graph, rate, 64), "a clean engine prepares");
        rig.plan.reset();
        Signal afterReset (8192), fromClean (8192);
        rig.run (afterReset, { 64 });
        clean.run (fromClean, { 64 });
        check (identical (afterReset, fromClean), "the output guard clears effect history too");

        block->values[0] += 1;
        block->updateKnobs (true);
        check (block->fade.active(), "a knob turn starts a crossfade");

        int frames = 0;
        while (block->fade.active() && frames < (int) rate)
        {
            Signal piece = noise (16, 0x97u);
            rig.run (piece, { 16 });
            frames += 16;
        }

        // 15 ms of device frames, and the host frames one converter chunk may hold back.
        check (frames >= (int) (0.013 * rate) && frames <= (int) (0.018 * rate),
               "a knob crossfade lasts 15 ms at every host rate");
    }
}

void testPlainWires()
{
    // Plain stereo wires branch and sum without swapping or mixing the channels.
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 1024;
    const int phaser = chain_fixtures::phaser().effect;
    check (phaser >= 0, "the fixture effect is in the catalog");

    ChainGraph graph;
    const int leftBranch = cellIndex (1, 1);
    const int rightBranch = cellIndex (2, 2);
    const int join = cellIndex (2, 4);
    graph.place (leftBranch, chain_fixtures::phaser().unit, phaser);
    graph.place (rightBranch, chain_fixtures::phaser().unit, phaser);
    graph.setBypass (leftBranch, true);
    graph.setBypass (rightBranch, true);
    check (graph.toggleCable (kInputCell, leftBranch) && graph.toggleCable (leftBranch, join)
               && graph.toggleCable (kInputCell, rightBranch) && graph.toggleCable (rightBranch, join)
               && graph.toggleCable (join, kOutputCell),
           "two plain branches split from In and sum at a patch cell");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the plain wire plan prepares");
    check (rig.plan.latency() == 0, "plain wires and bypassed blocks add no latency");

    Signal input = noise (kFrames, 0x21u);
    for (int i = 0; i < kFrames; ++i)
    {
        const float left = input.left[(std::size_t) i];
        input.left[(std::size_t) i] = input.right[(std::size_t) i];
        input.right[(std::size_t) i] = -left;
    }

    Signal signal = input;
    rig.run (signal, { kMaxBlock });

    bool exact = true;
    for (int i = 0; i < kFrames; ++i)
        exact = exact && signal.left[(std::size_t) i] == 2.0f * input.left[(std::size_t) i]
                && signal.right[(std::size_t) i] == 2.0f * input.right[(std::size_t) i];

    check (exact, "plain wires keep both channels apart and sum the branches exactly");
    std::printf ("  plain wires: latency %d, %s\n", rig.plan.latency(),
                 exact ? "exact" : "off");
}

void testFoldedCell()
{
    // Empty cells pass a sum on as plain wires: no conversion, no frames, and no channel mixing.
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 512;
    const int phaser = chain_fixtures::phaser().effect;
    const int hall = chain_fixtures::hall().effect;
    check (phaser >= 0 && hall >= 0, "the two fixture effects are in the catalog");

    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int empty = cellIndex (1, 2);
    const int last = cellIndex (1, 3);
    graph.place (first, chain_fixtures::phaser().unit, phaser);
    graph.place (last, chain_fixtures::phaser().unit, phaser);
    graph.setBypass (first, true);
    graph.setBypass (last, true);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, empty);
    graph.toggleCable (empty, last);
    graph.toggleCable (last, kOutputCell);

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the patched plan prepares");
    check (rig.plan.latency() == 0, "a bypassed patched cell adds no latency");

    const Signal input = noise (kFrames, 0xa1u);
    Signal signal = input;
    rig.run (signal, { kMaxBlock });
    check (identical (signal, input), "a bypassed path through an empty cell is bit for bit the input");

    // Two patched cells in a row stay plain wires as well.
    ChainGraph chain;
    const int second = cellIndex (2, 2);
    chain.place (first, chain_fixtures::phaser().unit, phaser);
    chain.place (last, chain_fixtures::phaser().unit, phaser);
    chain.setBypass (first, true);
    chain.setBypass (last, true);
    check (chain.toggleCable (kInputCell, first) && chain.toggleCable (first, empty)
               && chain.toggleCable (empty, second) && chain.toggleCable (second, last)
               && chain.toggleCable (last, kOutputCell),
           "a second patched cell joins the path");

    Rig chained;
    check (chained.prepare (chain, kRate, kMaxBlock), "the two cell patch prepares");
    check (chained.plan.latency() == 0, "both patched cells stay plain wires");

    Signal patched = input;
    chained.run (patched, { kMaxBlock });
    check (identical (patched, signal), "a second patched cell changes nothing of the path");

    // A cell patched between two live islands carries the signal from one to the other.
    ChainGraph mixed;
    const int firstCell = cellIndex (1, 1);
    const int patch = cellIndex (2, 2);
    const int reverb = cellIndex (3, 3);
    mixed.place (firstCell, chain_fixtures::phaser().unit, phaser);
    mixed.place (reverb, chain_fixtures::hall().unit, hall);
    check (mixed.toggleCable (kInputCell, firstCell) && mixed.toggleCable (firstCell, patch)
               && mixed.toggleCable (patch, reverb) && mixed.toggleCable (reverb, kOutputCell),
           "a patched cell joins two live blocks");

    Rig bridged;
    check (bridged.prepare (mixed, kRate, kMaxBlock), "the bridged plan prepares");

    Signal crossed = input;
    bridged.run (crossed, { kMaxBlock });

    float loudest = 0.0f;
    for (std::size_t i = 0; i < crossed.left.size(); ++i)
        loudest = std::max (loudest, std::abs (crossed.left[i]));

    check (loudest > 1.0e-3f, "the signal crosses both islands through the patched cell");

    // No self wire and no loop through a patch cell.
    ChainGraph looped = graph;
    check (! looped.toggleCable (empty, empty), "a cell that only passes a sum on cannot feed itself");
    check (! looped.toggleCable (last, first), "a wire back through a patched cell cannot close a loop");
}

void testPathCompensation()
{
    // Parallel branches of different rates and intrinsic latencies, beside a direct wire: every
    // path is aligned to the plan's latency at the sink.
    constexpr double kRate = 48000.0;
    constexpr int kAt = 512;
    constexpr int kFrames = 4096;
    const int shifter = chain_fixtures::shifter().effect;
    const int reverb = chain_fixtures::reverb().effect;
    check (shifter >= 0 && reverb >= 0, "the two fixture effects are in the catalog");

    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (2, 3);
    graph.place (first, chain_fixtures::shifter().unit, shifter);
    graph.place (second, chain_fixtures::reverb().unit, reverb);
    check (graph.toggleCable (kInputCell, kOutputCell)
               && graph.toggleCable (kInputCell, first) && graph.toggleCable (first, kOutputCell)
               && graph.toggleCable (kInputCell, second) && graph.toggleCable (second, kOutputCell),
           "a direct wire and two rate branches reach Out");

    const auto render = [&] (bool muteFirst, bool muteSecond) {
        Rig rig;
        check (rig.prepare (graph, kRate, kMaxBlock), "the compensation plan prepares");
        for (ChainPlan::Block& block : rig.plan.blocks())
        {
            StripSettings strip;
            strip.mix = 0.0;
            if ((block.cell == first && muteFirst) || (block.cell == second && muteSecond))
                strip.outputDb = kStripOutputMin;
            block.strip = strip;
            block.setStripTargets (false);
        }
        Signal signal = impulse (kFrames, kAt, 0.5f);
        rig.run (signal, { kMaxBlock });
        return signal;
    };

    const int expected = std::max (
        resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::shifter().unit, kRate),
                          getUnitDeviceLatency (chain_fixtures::shifter().unit, shifter, kRate)),
        resamplerLatency (kRate, getUnitDeviceRate (chain_fixtures::reverb().unit, kRate),
                          getUnitDeviceLatency (chain_fixtures::reverb().unit, reverb, kRate)));
    const Signal direct = render (true, true);
    const Signal withFirst = render (false, true);
    const Signal withSecond = render (true, false);

    const auto peakIndex = [] (const Signal& signal) {
        int peak = 0;
        for (std::size_t i = 0; i < signal.left.size(); ++i)
            if (std::abs (signal.left[i]) > std::abs (signal.left[(std::size_t) peak]))
                peak = (int) i;
        return peak;
    };

    auto checkPeak = [&] (const Signal& signal, const char* label) {
        const int peak = peakIndex (signal);
        check (peak == kAt + expected
                   && std::abs (signal.left[(std::size_t) peak]) > 0.4f,
               label);
    };

    check (direct.left[(std::size_t) (kAt + expected)] == 0.5f
               && peakIndex (direct) == kAt + expected,
           "the direct wire waits for the longest branch");

    Signal firstOnly = withFirst;
    Signal secondOnly = withSecond;
    for (int i = 0; i < kFrames; ++i)
    {
        firstOnly.left[(std::size_t) i] -= direct.left[(std::size_t) i];
        firstOnly.right[(std::size_t) i] -= direct.right[(std::size_t) i];
        secondOnly.left[(std::size_t) i] -= direct.left[(std::size_t) i];
        secondOnly.right[(std::size_t) i] -= direct.right[(std::size_t) i];
    }

    checkPeak (firstOnly, "the first branch alone aligns to the plan latency");
    checkPeak (secondOnly, "the second branch alone aligns to the plan latency");
    std::printf ("  path compensation: latency %d\n", expected);
}

void testCyclesRejected()
{
    // A wire that would close a loop is refused by the graph and leaves the graph unchanged.
    constexpr double kRate = 44100.0;
    const int eq = chain_fixtures::equalizer().effect;
    check (eq >= 0, "the EQ is in the catalog");

    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int third = cellIndex (1, 3);
    graph.place (first, chain_fixtures::equalizer().unit, eq);
    graph.place (second, chain_fixtures::equalizer().unit, eq);
    graph.place (third, chain_fixtures::equalizer().unit, eq);
    check (graph.toggleCable (kInputCell, first) && graph.toggleCable (first, second)
               && graph.toggleCable (second, third) && graph.toggleCable (third, kOutputCell),
           "a chain of blocks wires from In to Out");
    check (graph.isValid(), "the chain is valid");

    check (! graph.canConnect (third, first)
               && graph.cableProblem (third, first) != nullptr,
           "a wire closing a loop reports a problem");
    check (! graph.toggleCable (third, first) && ! graph.connected (third, first),
           "the rejected loop changes nothing");
    check (! graph.toggleCable (first, first) && ! graph.connected (first, first),
           "a self wire is rejected unchanged");
    check (! graph.toggleCable (first, kInputCell) && ! graph.connected (first, kInputCell),
           "nothing feeds In");
    check (! graph.toggleCable (kOutputCell, first) && ! graph.connected (kOutputCell, first),
           "nothing leaves Out");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the acyclic chain prepares");
    Signal signal = noise (512, 0x71u);
    rig.run (signal, { kMaxBlock });
    bool finite = true;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
        finite = finite && std::isfinite (signal.left[i]) && std::isfinite (signal.right[i]);
    check (finite, "the acyclic chain renders finitely");
}

void testBackwardWires()
{
    // A wire may run backwards across the grid as long as the graph stays acyclic.
    constexpr double kRate = 44100.0;
    const int eq = chain_fixtures::equalizer().effect;
    const int later = cellIndex (2, 3);
    const int earlier = cellIndex (0, 1);

    ChainGraph graph;
    graph.place (later, chain_fixtures::equalizer().unit, eq);
    graph.place (earlier, chain_fixtures::equalizer().unit, eq);
    check (graph.canConnect (later, earlier)
               && graph.cableProblem (later, earlier) == nullptr,
           "a backward wire reports no problem");
    check (graph.toggleCable (kInputCell, later) && graph.toggleCable (later, earlier)
               && graph.toggleCable (earlier, kOutputCell),
           "the backward acyclic chain wires");
    check (graph.isValid() && graph.onSignalPath (later) && graph.onSignalPath (earlier),
           "both backward wired blocks are on the signal path");
    check (! graph.canConnect (earlier, later)
               && graph.cableProblem (earlier, later) != nullptr,
           "a wire back would close a loop");
    check (! graph.toggleCable (earlier, later) && ! graph.connected (earlier, later),
           "closing the backward chain changes nothing");
    check (! graph.toggleCable (later, later) && ! graph.connected (later, later),
           "a block cannot feed itself");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the backward chain prepares");
    Signal signal = noise (1024, 0x91u);
    rig.run (signal, { kMaxBlock });
    Signal silent (1024);
    check (! identical (signal, silent), "the backward chain renders audio");
    std::printf ("  backward wires: latency %d\n", rig.plan.latency());
}

void testMeters()
{
    constexpr double kRate = 44100.0;
    const int eq = chain_fixtures::equalizer().effect;

    ChainGraph graph;
    const int cell = cellIndex (1, 1);
    graph.place (cell, chain_fixtures::equalizer().unit, eq);
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);

    Signal source = noise (4000, 0x9u);
    for (std::size_t i = 0; i < source.left.size(); ++i)
        source.left[i] *= 2.0f; // about 0.9 at most

    const auto run = [&] (double inputDb, double outputDb, bool bypass, double trimDb = 0.0) {
        ChainGraph variant = graph;
        variant.setBypass (cell, bypass);

        auto rig = std::make_unique<Rig>();
        check (rig->prepare (variant, kRate, kMaxBlock), "the metered block prepares");

        StripSettings strip;
        strip.inputDb = inputDb;
        strip.outputDb = outputDb;
        strip.trimDb = trimDb;
        rig->setStrips (strip);

        Signal signal = source;
        rig->run (signal, { 100 });
        return rig;
    };

    float sent = 0.0f;
    for (std::size_t i = 0; i < source.left.size(); ++i)
        sent = std::max ({ sent, std::abs (source.left[i]), std::abs (source.right[i]) });

    check (sent > 0.5f && sent < 1.0f, "the test signal is hot but under full scale");

    auto rig = run (0.0, 0.0, false);
    BlockMeter& meter = rig->meters[0];
    check (! meter.in.clipped() && ! meter.out.clipped(), "a signal under full scale clips nowhere");
    const float left = meter.in.take (0);
    const float right = meter.in.take (1);
    check (std::max (left, right) == sent, "the input meter reads the strip's output peak");
    check (meter.out.take (0) > 0.0f, "the output meter reads the block's output");

    rig = run (12.0, 0.0, false);
    check (rig->meters[0].in.clipped(), "raising Input Gain clips the effect input");

    rig = run (0.0, 12.0, false);
    check (! rig->meters[0].in.clipped() && rig->meters[0].out.clipped(),
           "a raised Output clips the block output but not its effect input");

    rig = run (0.0, 0.0, false, 12.0);
    check (rig->meters[0].in.clipped() && ! rig->meters[0].out.clipped(),
           "a raised Trim clips inside the unit and leaves the output under full scale");

    rig = run (0.0, 0.0, false, -24.0);
    check (rig->meters[0].in.take (0) < 0.1f * sent, "a lowered Trim shows on the input meter");

    rig = run (24.0, 0.0, true);
    check (! rig->meters[0].in.clipped() && ! rig->meters[0].out.clipped()
               && rig->meters[0].in.take (0) == 0.0f && rig->meters[0].out.take (0) == 0.0f,
           "a bypassed block meters nothing");
}

void testMaster()
{
    constexpr double kRate = 96000.0;
    constexpr int kAt = 512;
    constexpr int kFrames = 4096;
    const int chorus = chain_fixtures::chorus().effect;

    // The chain: one chorus with no dry wire, so the plan has a latency to line the dry up to.
    ChainGraph graph;
    const int cell = cellIndex (1, 3);
    graph.place (cell, chain_fixtures::chorus().unit, chorus);
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);

    Rig delayed;
    check (delayed.prepare (graph, kRate, kMaxBlock), "the chain prepares");
    const int latency = delayed.plan.latency();
    check (latency > 0, "the chain has a latency");

    Rig wire;
    check (wire.prepare (ChainGraph::makeDefault(), kRate, kMaxBlock), "the wire prepares");
    check (wire.plan.latency() == 0, "In wired to Out adds none");

    const auto render = [&] (Rig& rig, double inputDb, double mix, double outputDb, const Signal& input,
                             const std::vector<int>& blocks, MeterSide* meter = nullptr) {
        MasterSection master;
        master.prepare (kRate, kMaxBlock);
        StripSettings settings;
        settings.inputDb = inputDb;
        settings.mix = mix;
        settings.outputDb = outputDb;
        master.setSettings (settings, false);

        MeterSide ignored;
        Signal signal = input;
        int position = 0;
        std::size_t index = 0;
        while (position < (int) signal.left.size())
        {
            const int size = std::min (blocks[index++ % blocks.size()], (int) signal.left.size() - position);
            master.process (&rig.plan, signal.left.data() + position, signal.right.data() + position, size,
                            meter != nullptr ? *meter : ignored);
            position += size;
        }

        return signal;
    };

    const Signal noisy = noise (kFrames, 0x33u);
    const Signal pulse = impulse (kFrames, kAt, 0.5f);

    const Signal dry = render (delayed, 0.0, 0.0, 0.0, noisy, oddBlocks (kFrames));
    bool bitExact = true;
    for (int i = 0; i < kFrames; ++i)
    {
        const float expected = i >= latency ? noisy.left[(std::size_t) (i - latency)] : 0.0f;
        const float expectedRight = i >= latency ? noisy.right[(std::size_t) (i - latency)] : 0.0f;
        bitExact = bitExact && dry.left[(std::size_t) i] == expected
                   && dry.right[(std::size_t) i] == expectedRight;
    }

    check (bitExact, "Mix 0 % at 0 dB is the input delayed by the chain's latency, bit for bit");

    const Signal arrival = render (delayed, 0.0, 0.0, 0.0, pulse, { kMaxBlock });
    int peak = 0;
    for (int i = 0; i < kFrames; ++i)
        if (std::abs (arrival.left[(std::size_t) i]) > std::abs (arrival.left[(std::size_t) peak]))
            peak = i;

    check (peak == kAt + latency && arrival.left[(std::size_t) peak] == 0.5f,
           "the dry lands on the reported latency at full level");

    const Signal through = render (wire, 0.0, 100.0, 0.0, noisy, oddBlocks (kFrames));
    check (identical (through, noisy), "Mix 100 % at 0 dB passes a wire chain untouched");

    // Input Gain and Output multiply, Output Off mutes, Mix is equal power against the dry.
    const double louder = std::pow (10.0, 6.0 / 20.0);
    const Signal gained = render (wire, 6.0, 100.0, -6.0, noisy, { 64 });
    double worst = 0.0;
    for (int i = 0; i < kFrames; ++i)
        worst = std::max (worst, std::abs ((double) gained.left[(std::size_t) i] - noisy.left[(std::size_t) i]));

    check (worst < 1.0e-6, "+6 dB in and -6 dB out cancel");

    const Signal doubled = render (wire, 6.0, 100.0, 0.0, noisy, { 64 });
    worst = 0.0;
    for (int i = 0; i < kFrames; ++i)
        worst = std::max (worst, std::abs ((double) doubled.left[(std::size_t) i]
                                           - louder * noisy.left[(std::size_t) i]));

    check (worst < 1.0e-6, "Master Input Gain is in dB");

    const Signal muted = render (wire, 0.0, 100.0, kStripOutputMin, noisy, { 64 });
    check (peakOf (muted.left.data(), kFrames) == 0.0f && peakOf (muted.right.data(), kFrames) == 0.0f,
           "Master Output at Off is silence");

    const Signal blended = render (wire, 0.0, 25.0, 0.0, noisy, { 64 });
    const double law = std::sin (25.0 * kPi / 200.0) + std::cos (25.0 * kPi / 200.0);
    worst = 0.0;
    for (int i = 0; i < kFrames; ++i)
        worst = std::max (worst, std::abs ((double) blended.left[(std::size_t) i]
                                           - law * noisy.left[(std::size_t) i]));

    check (worst < 1.0e-6, "Mix is the strip's equal power law against the dry");

    // The gains glide: a step to Off does not cut on the first sample.
    {
        MasterSection master;
        master.prepare (kRate, kMaxBlock);
        master.setSettings (StripSettings {}, false);
        StripSettings off;
        off.outputDb = kStripOutputMin;
        master.setSettings (off, true);

        Signal ones (2000);
        std::fill (ones.left.begin(), ones.left.end(), 1.0f);
        std::fill (ones.right.begin(), ones.right.end(), 1.0f);
        MeterSide ignored;
        master.process (&wire.plan, ones.left.data(), ones.right.data(), 2000, ignored);

        const int glide = (int) std::lround (kRate * MasterSection::kGlideSeconds);
        check (ones.left[0] > 0.99f && ones.left[(std::size_t) (glide / 2)] > 0.4f
                   && ones.left[(std::size_t) (glide / 2)] < 0.6f && ones.left[(std::size_t) glide] == 0.0f,
               "a step in Master Output ramps over 10 ms");
    }

    MeterSide meter;
    render (wire, 6.0, 100.0, 0.0, noisy, { 100 }, &meter);
    const float expected = peakOf (noisy.left.data(), kFrames) * (float) louder;
    const float seen = std::max (meter.take (0), meter.take (1));
    check (std::abs (seen - expected) < 1.0e-4f,
           "the master input meter reads the level the chain receives");
    check (meter.clipped() == (expected >= 1.0f), "and latches when that reaches full scale");

    // A plan that is reset forgets the dry too.
    MasterSection master;
    master.prepare (kRate, kMaxBlock);
    StripSettings dryOnly;
    dryOnly.mix = 0.0;
    master.setSettings (dryOnly, false);
    Signal loud = noisy;
    MeterSide ignored;
    master.process (&delayed.plan, loud.left.data(), loud.right.data(), 1024, ignored);
    delayed.plan.reset();
    Signal silence (1024);
    master.process (&delayed.plan, silence.left.data(), silence.right.data(), 1024, ignored);
    check (peakOf (silence.left.data(), 1024) == 0.0f, "a reset plan holds no dry from before");

    Signal untouched = noisy;
    master.process (nullptr, untouched.left.data(), untouched.right.data(), 8, ignored);
    check (untouched.left == noisy.left, "without a plan the pair passes untouched");
}

int peakIndexOf (const Signal& signal)
{
    int peak = 0;
    for (std::size_t i = 0; i < signal.left.size(); ++i)
        if (std::abs (signal.left[i]) > std::abs (signal.left[(std::size_t) peak]))
            peak = (int) i;

    return peak;
}

void testFixedLatency()
{
    constexpr double kRate = 96000.0;
    constexpr int kAt = 512;
    constexpr int kFrames = 8192;
    const int chorus = chain_fixtures::chorus().effect;
    const int hall = chain_fixtures::hall().effect;
    check (chorus >= 0 && hall >= 0, "the effects are in the catalog");

    // A wire, a chorus beside a direct wire, and the chorus into a second device's rate.
    ChainGraph wire = ChainGraph::makeDefault();

    ChainGraph one = ChainGraph::makeDefault();
    one.place (cellIndex (1, 3), chain_fixtures::chorus().unit, chorus);
    one.toggleCable (kInputCell, cellIndex (1, 3));
    one.toggleCable (cellIndex (1, 3), kOutputCell);

    ChainGraph two = one;
    two.place (cellIndex (1, 5), chain_fixtures::hall().unit, hall);
    two.toggleCable (cellIndex (1, 3), cellIndex (1, 5));
    two.toggleCable (cellIndex (1, 5), kOutputCell);

    Rig rigs[3];
    const ChainGraph* graphs[3] { &wire, &one, &two };
    int natural[3] {};
    for (int i = 0; i < 3; ++i)
    {
        check (rigs[i].prepare (*graphs[i], kRate, kMaxBlock), "the graph prepares");
        natural[i] = rigs[i].plan.latency();
        check (rigs[i].plan.graphLatency() == natural[i], "an unpadded plan's graph latency is its latency");
    }

    check (natural[0] == 0 && natural[1] > 0 && natural[2] > natural[1],
           "the three graphs need three different latencies");

    const int fixed = natural[2] + 321;
    const Signal pulse = impulse (kFrames, kAt, 0.5f);
    const Signal noisy = noise (kFrames, 0x77u);

    for (int i = 0; i < 3; ++i)
    {
        Rig& rig = rigs[i];
        rig.plan.padTo (fixed);
        check (rig.plan.latency() == fixed && rig.plan.graphLatency() == natural[i],
               "every graph reports the same fixed latency");

        MasterSection master;
        master.prepare (kRate, kMaxBlock);
        StripSettings dryOnly;
        dryOnly.mix = 0.0;
        master.setSettings (dryOnly, false);

        // The dry lands on the reported latency, whatever the graph.
        Signal dry = pulse;
        MeterSide ignored;
        for (int position = 0; position < kFrames; position += 250)
            master.process (&rig.plan, dry.left.data() + position, dry.right.data() + position,
                            std::min (250, kFrames - position), ignored);

        check (peakIndexOf (dry) == kAt + fixed && dry.left[(std::size_t) (kAt + fixed)] == 0.5f,
               "an impulse lands exactly on the fixed latency");
    }

    // A wire has nothing to line up but the padding: its output is the input delayed by it.
    Rig& wireRig = rigs[0];
    wireRig.plan.reset();
    Signal delayedNoise = noisy;
    wireRig.run (delayedNoise, oddBlocks (kFrames));
    bool exact = true;
    for (int i = 0; i < kFrames; ++i)
        exact = exact && delayedNoise.left[(std::size_t) i]
                             == (i >= fixed ? noisy.left[(std::size_t) (i - fixed)] : 0.0f);

    check (exact, "the padding is a plain delay, whatever the host's block sizes");

    // The same impulse through the unpadded merged plan lands on its own latency: the fixed mode
    // moves nothing but the arrival.
    Rig follow;
    check (follow.prepare (one, kRate, kMaxBlock), "the merged graph prepares again");
    Signal followed = pulse;
    follow.run (followed, { kMaxBlock });
    check (peakIndexOf (followed) == kAt + natural[1], "following the graph lands on the graph's latency");

    // A graph that needs more than the fixed latency keeps its own.
    rigs[2].plan.padTo (natural[2] - 1);
    check (rigs[2].plan.latency() == natural[2], "a graph past the fixed latency reports its own");

    // Padding for less, then more, starts the line from the plan's own latency each time.
    rigs[1].plan.padTo (natural[1] + 10);
    rigs[1].plan.padTo (natural[1] + 25);
    check (rigs[1].plan.latency() == natural[1] + 25, "padding again replaces the padding");

    // A reset plan forgets what the padding held.
    wireRig.plan.padTo (500);
    Signal loud = noisy;
    wireRig.run (loud, { 100 });
    wireRig.plan.reset();
    Signal silence (1000);
    wireRig.run (silence, { 100 });
    check (peakOf (silence.left.data(), 1000) == 0.0f, "a reset plan holds no padded signal");
}

void testNativeReference()
{
    // What the library's own entry point gives for the same input is what the plan publishes.
    constexpr int kFrames = 2048;
    const chain_fixtures::Fixture fixture = chain_fixtures::hall();
    check (fixture.valid(), "the native reference effect is in the catalog");

    ChainGraph graph;
    const int cell = cellIndex (1, 2);
    check (graph.place (cell, fixture.unit, fixture.effect), "the block is placed");
    check (graph.toggleCable (kInputCell, cell) && graph.toggleCable (cell, kOutputCell),
           "the block sits between In and Out");

    Rig rig;
    check (rig.prepare (graph, getUnitDeviceRate (fixture.unit, 48000.0), kMaxBlock),
           "the main pair plan prepares");
    rig.setStrips (StripSettings {});

    const Signal input = noise (kFrames, 0x35u);
    Signal signal = input;
    rig.run (signal, { kMaxBlock });

    Signal expected (kFrames);
    check (chain_fixtures::renderReference (fixture, input.left.data(), input.right.data(),
                                            expected.left.data(), expected.right.data(), kFrames),
           "the native reference renders");
    check (identical (signal, expected),
           "a block renders what the library's own float entry point renders");
}

void testBypass()
{
    constexpr double kRate = 44100.0;
    constexpr int kFrames = 512;
    const int eq = chain_fixtures::equalizer().effect;
    const int chorus = chain_fixtures::chorus().effect;

    ChainGraph straight = ChainGraph::makeDefault();
    const int first = cellIndex (1, 1);
    const int last = cellIndex (1, 3);
    straight.place (first, chain_fixtures::equalizer().unit, eq);
    straight.place (last, chain_fixtures::chorus().unit, chorus);
    straight.toggleCable (kInputCell, kOutputCell);
    straight.toggleCable (kInputCell, first);
    straight.toggleCable (first, last);
    straight.toggleCable (last, kOutputCell);

    ChainGraph bypassed = straight;
    const int middle = cellIndex (1, 2);
    check (bypassed.insert (middle, chain_fixtures::equalizer().unit, eq) && bypassed.setBypass (middle, true),
           "a bypassed block sits between the two others");

    Rig plain, muted;
    check (plain.prepare (straight, kRate, kMaxBlock) && muted.prepare (bypassed, kRate, kMaxBlock),
           "both plans prepare");
    check (plain.plan.latency() == muted.plan.latency(), "a bypassed block adds no latency");

    ChainPlan::Block* blocked = nullptr;
    for (ChainPlan::Block& block : muted.plan.blocks())
        if (block.bypass)
            blocked = &block;

    check (blocked != nullptr, "the plan knows the middle block is bypassed");

    if (blocked != nullptr)
    {
        // Whatever the bypassed block's knobs say, it runs no engine.
        const EffectInfo& info = getEffectInfo (chain_fixtures::equalizer().unit, eq);
        for (int knob = 0; knob < info.knobCount; ++knob)
            blocked->values[(std::size_t) knob] = info.knobs[knob].max;

        for (auto& side : blocked->strip.channels)
            side.outputDb = kStripOutputMin;
        blocked->setStripTargets (false);
    }

    const Signal input = noise (kFrames, 0x51u);
    Signal a = input;
    Signal b = input;
    plain.run (a, { kMaxBlock });
    muted.run (b, { kMaxBlock });

    check (identical (a, b), "a bypassed block leaves the chain's output untouched");
    check (! identical (a, input), "the chain runs its two other blocks");
}

void testLockstep()
{
    // One island with two external sources, at a host rate that is neither the island's rate nor a
    // multiple of it: the two conversions have to advance together, so the paths add exactly.
    constexpr double kRate = 48000.0;
    constexpr int kFrames = 2048;
    const int reverb = chain_fixtures::hall().effect;
    check (reverb >= 0, "the fixture effect is in the catalog");

    ChainGraph graph;
    const int branch = cellIndex (1, 4); // an empty cell, which passes its sum on at the host level
    const int cell = cellIndex (2, 4);
    graph.place (cell, chain_fixtures::hall().unit, reverb);
    graph.toggleCable (kInputCell, branch);
    graph.toggleCable (branch, cell);
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);

    StripSettings dry;
    dry.mix = 0.0;

    Rig doubled;
    check (doubled.prepare (graph, kRate, kMaxBlock), "the two source island prepares");
    doubled.setStrips (dry);
    check (doubled.plan.latency() > 0, "a rate of its own costs a conversion");

    const Signal input = noise (kFrames, 0x81u);
    Signal both = input;
    doubled.run (both, { kMaxBlock });

    ChainGraph one = graph;
    check (one.toggleCable (branch, cell), "the second path into the island toggles off");

    Rig singleRig;
    check (singleRig.prepare (one, kRate, kMaxBlock), "the one source plan prepares");
    singleRig.setStrips (dry);
    Signal single = input;
    singleRig.run (single, { kMaxBlock });

    double error = 0.0;
    for (int i = 0; i < kFrames; ++i)
    {
        const float expected = single.left[(std::size_t) i] + single.left[(std::size_t) i];
        error = std::max (error, std::abs ((double) both.left[(std::size_t) i] - (double) expected));
        error = std::max (error, std::abs ((double) both.right[(std::size_t) i]
                                           - (double) (single.right[(std::size_t) i]
                                                       + single.right[(std::size_t) i])));
    }

    check (error < 1.0e-6, "the island's sources and destinations advance in lockstep");
}

void testLatencyReport()
{
    constexpr double kRate = 96000.0;
    constexpr int kFrames = 4096;
    constexpr int kAt = 1024;
    const int chorus = chain_fixtures::voiceChorus().effect;
    const int reverb = chain_fixtures::reverb().effect;
    check (chorus >= 0 && reverb >= 0, "the two fixture effects are in the catalog");

    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    graph.place (first, chain_fixtures::voiceChorus().unit, chorus);
    graph.place (second, chain_fixtures::reverb().unit, reverb);
    graph.toggleCable (kInputCell, first);
    graph.toggleCable (first, second);
    graph.toggleCable (second, kOutputCell);

    Rig plain;
    check (plain.prepare (graph, kRate, kMaxBlock), "the two block plan prepares");
    const double deviceRate = getUnitDeviceRate (chain_fixtures::reverb().unit, kRate);
    const int frames = getUnitDeviceLatency (chain_fixtures::voiceChorus().unit, chorus, kRate)
                       + getUnitDeviceLatency (chain_fixtures::reverb().unit, reverb, kRate);
    check (plain.plan.latency() == resamplerLatency (kRate, deviceRate, frames),
           "two blocks of one rate report one conversion and their own frames");

    ChainGraph dropped = graph;
    check (dropped.setBypass (first, true), "the first block is bypassed");

    Rig bypassed;
    check (bypassed.prepare (dropped, kRate, kMaxBlock), "the bypassed plan prepares");
    check (bypassed.plan.latency()
               == resamplerLatency (kRate, deviceRate,
                                    getUnitDeviceLatency (chain_fixtures::reverb().unit, reverb, kRate)),
           "a bypassed block adds none of its own");

    // The sink lines up too: a host level path straight to Out waits for the island's conversion.
    ChainGraph mixed = graph;
    check (mixed.toggleCable (kInputCell, kOutputCell), "In reaches Out around the islands");

    Rig aligned;
    check (aligned.prepare (mixed, kRate, kMaxBlock), "the merged plan prepares");

    const int latency = aligned.plan.latency();
    check (latency == resamplerLatency (kRate, deviceRate, frames),
           "the main path's conversion is the report");

    for (ChainPlan::Block& block : aligned.plan.blocks())
    {
        StripSettings off;
        off.outputDb = kStripOutputMin;
        block.strip = off;
        block.setStripTargets (false);
    }

    Signal direct = impulse (kFrames, kAt, 0.5f);
    aligned.run (direct, { kMaxBlock });

    int peak = 0;
    float loudest = 0.0f;
    for (int i = 0; i < kFrames; ++i)
        if (std::abs (direct.left[(std::size_t) i]) > loudest)
        {
            loudest = std::abs (direct.left[(std::size_t) i]);
            peak = i;
        }

    check (peak == kAt + latency, "the direct path waits for the island's conversion");
    std::printf ("  latency: %d, direct peak %d\n", latency, peak - kAt);
}

void testOneIslandPerRate()
{
    // Disconnected branches share a converter but still need padding before they sum.
    constexpr double kRate = 48000.0;
    constexpr int kFrames = 2048;
    const int phaser = chain_fixtures::phaser().effect;
    const int shifter = chain_fixtures::shifter().effect;
    check (phaser >= 0 && shifter >= 0, "the two fixture effects are in the catalog");

    const int first = cellIndex (1, 1);
    const int second = cellIndex (2, 2);

    ChainGraph split;
    split.place (first, chain_fixtures::phaser().unit, phaser);
    split.place (second, chain_fixtures::shifter().unit, shifter);
    check (split.toggleCable (kInputCell, first) && split.toggleCable (first, kOutputCell),
           "the short branch wires from In to Out");
    check (split.toggleCable (kInputCell, second) && split.toggleCable (second, kOutputCell),
           "the long branch wires from In to Out too");

    ChainGraph series;
    series.place (first, chain_fixtures::phaser().unit, phaser);
    series.place (second, chain_fixtures::shifter().unit, shifter);
    check (series.toggleCable (kInputCell, first) && series.toggleCable (first, second)
               && series.toggleCable (first, kOutputCell) && series.toggleCable (second, kOutputCell),
           "the series reference wires the same paths");

    StripSettings dry;
    dry.mix = 0.0;

    Rig apart, together;
    check (apart.prepare (split, kRate, kMaxBlock) && together.prepare (series, kRate, kMaxBlock),
           "the two plans prepare");
    apart.setStrips (dry);
    together.setStrips (dry);

    const double deviceRate = getUnitDeviceRate (chain_fixtures::phaser().unit, kRate);
    const int shortPath = getUnitDeviceLatency (chain_fixtures::phaser().unit, phaser, kRate);
    const int longPath = getUnitDeviceLatency (chain_fixtures::shifter().unit, shifter, kRate);
    check (apart.plan.latency() == resamplerLatency (kRate, deviceRate, longPath)
               && together.plan.latency() == resamplerLatency (kRate, deviceRate, shortPath + longPath),
           "one conversion per domain around the longest path");

    const Signal input = noise (kFrames, 0xb1u);
    Signal splitOut = input;
    Signal seriesOut = input;
    apart.run (splitOut, { kMaxBlock });
    together.run (seriesOut, { kMaxBlock });

    for (const Rig* rig : { &apart, &together })
    {
        const auto& output = rig == &apart ? splitOut : seriesOut;
        Signal expected (kFrames);
        for (int i = rig->plan.latency(); i < kFrames; ++i)
        {
            const auto from = (std::size_t) (i - rig->plan.latency());
            expected.left[(std::size_t) i] = 2.0f * input.left[from];
            expected.right[(std::size_t) i] = 2.0f * input.right[from];
        }
        check (identical (output, expected), "both dry branches sum at the domain's latency");
    }

    Rig byDevice;
    check (byDevice.prepare (split, deviceRate, kMaxBlock), "the device rate plan prepares");
    byDevice.setStrips (dry);
    check (byDevice.plan.latency() == longPath,
           "the device rate reports the longer intrinsic path");

    Signal pulse = impulse (kFrames, 64, 0.5f);
    byDevice.run (pulse, { kMaxBlock });

    check (identical (pulse, impulse (kFrames, 64 + byDevice.plan.latency(), 1.0f)),
           "both impulses sum exactly on the reported sample at native rate");
}

void testCrossRate()
{
    // Two islands of different rates in series: the host level carries the result of the first
    // to the second.
    constexpr double kRate = 48000.0;
    constexpr int kFrames = 8192;
    constexpr int kAt = 1024;
    const int phaser = chain_fixtures::phaser().effect;
    const int roomEffect = chain_fixtures::room().effect;
    check (phaser >= 0 && roomEffect >= 0, "the two fixture effects are in the catalog");

    ChainGraph graph;
    const int firstCell = cellIndex (1, 1);
    const int secondCell = cellIndex (2, 3);
    graph.place (firstCell, chain_fixtures::phaser().unit, phaser);
    graph.place (secondCell, chain_fixtures::room().unit, roomEffect);
    check (graph.toggleCable (kInputCell, firstCell) && graph.toggleCable (firstCell, secondCell)
               && graph.toggleCable (secondCell, kOutputCell),
           "the two rate blocks are wired in series");

    Rig rig;
    check (rig.prepare (graph, kRate, kMaxBlock), "the two rate plan prepares");
    StripSettings dry;
    dry.mix = 0.0;
    rig.setStrips (dry);
    check (rig.plan.latency() > 0, "two rates cost their conversions");

    const int latency = rig.plan.latency();
    Signal signal = impulse (kFrames, kAt, 0.5f);
    rig.run (signal, { kMaxBlock });

    float loudest = 0.0f;
    int peak = 0;
    for (int i = 0; i < kFrames; ++i)
        if (std::abs (signal.left[(std::size_t) i]) > loudest)
        {
            loudest = std::abs (signal.left[(std::size_t) i]);
            peak = i;
        }

    check (loudest > 1.0e-3f, "the signal crosses both islands");
    check (std::abs (peak - (kAt + latency)) <= 2, "it arrives on the reported latency");
    std::printf ("  two rates: latency %d, peak %d\n", latency, peak - kAt);
}

void testUnreachable()
{
    const int chorus = chain_fixtures::chorus().effect;

    ChainGraph graph = ChainGraph::makeDefault();
    const int lost = cellIndex (3, 6);
    graph.place (lost, chain_fixtures::chorus().unit, chorus);
    graph.toggleCable (kInputCell, lost);

    Rig rig;
    check (rig.prepare (graph, 96000.0, kMaxBlock), "a graph with a dead end prepares");
    check (rig.plan.latency() == 0, "a block that never reaches Out adds no latency");

    const Signal input = noise (1024, 0x51u);
    Signal signal = input;
    rig.run (signal, { kMaxBlock });
    check (identical (input, signal), "the dead end is not rendered");

    ChainGraph unconnected;
    Rig silent;
    check (silent.prepare (unconnected, 48000.0, kMaxBlock), "an unconnected graph prepares");
    Signal output = input;
    silent.run (output, { kMaxBlock });
    check (identical (output, Signal (1024)), "an unconnected Out is silent");
}

void testEveryWire()
{
    // One graph with a bypassed block, a block fed from two cells, an empty patch cell and three
    // blocks: nothing may go missing or come out as a number that is not one.
    ChainGraph graph;
    const int first = cellIndex (1, 1);
    const int second = cellIndex (1, 2);
    const int third = cellIndex (2, 4);
    const int branch = cellIndex (3, 2);
    const chain_fixtures::Fixture firstFixture = chain_fixtures::numberedFirst();
    const chain_fixtures::Fixture secondFixture = chain_fixtures::numberedSecond();
    const chain_fixtures::Fixture thirdFixture = chain_fixtures::numberedThird();
    graph.place (first, firstFixture.unit, firstFixture.effect);
    graph.place (second, secondFixture.unit, secondFixture.effect);
    graph.place (third, thirdFixture.unit, thirdFixture.effect);

    check (graph.toggleCable (kInputCell, first) && graph.toggleCable (first, second)
               && graph.toggleCable (second, kOutputCell),
           "the bypassed block sits on a wired path");
    graph.setBypass (second, true);
    check (graph.toggleCable (kInputCell, branch) && graph.toggleCable (branch, third)
               && graph.toggleCable (first, third) && graph.toggleCable (third, kOutputCell),
           "the branch cell joins a block fed from two cells");
    check (graph.isValid(), "the graph with a bypass, a branch and three blocks is valid");

    Rig rig;
    check (rig.prepare (graph, 48000.0, kMaxBlock), "the plan builds around every wire");

    Signal signal = noise (512, 11);
    rig.run (signal, { kMaxBlock });

    bool finite = true;
    for (int i = 0; i < 512; ++i)
        finite = finite && std::isfinite (signal.left[(std::size_t) i])
                 && std::isfinite (signal.right[(std::size_t) i]);

    check (finite, "the render stays finite");
    check (rig.plan.blocks().size() == 3, "every block on the signal path is on the plan");
}

void testLimits()
{
    ChainPlan plan;
    const std::vector<PlanBlockSpec> specs;

    check (! plan.build (ChainGraph::makeDefault(), 0.0, kMaxBlock, specs),
           "a zero host rate is rejected");
    check (! plan.build (ChainGraph::makeDefault(), 48000.0, 0, specs), "a zero block size is rejected");

    ChainGraph backwards;
    backwards.cells[(std::size_t) kInputCell] = GridBlock { 0, 0, 0 };
    check (! backwards.isValid(), "the hand built graph is invalid");
    check (! plan.build (backwards, 48000.0, kMaxBlock, specs), "an invalid graph is rejected");

    Rig rig;
    ChainGraph graph = ChainGraph::makeDefault();
    const int cell = cellIndex (1, 1);
    const chain_fixtures::Fixture fixture = chain_fixtures::equalizer();
    graph.place (cell, fixture.unit, fixture.effect);
    check (rig.prepare (graph, 48000.0, kMaxBlock), "the graph with an unwired block prepares");

    PlanBlockSpec wrongSlot { cell, graph.cells[(std::size_t) cell],
                              rig.engines.front().get(), rig.shadows.front().get() };
    wrongSlot.slot = kBlockSlots;
    check (! plan.build (graph, 48000.0, kMaxBlock, { wrongSlot }),
           "a spec cannot reference another slot's automation bank");

    ChainPlan unbuilt;
    check (unbuilt.latency() == 0, "an unbuilt plan reports no latency");
    Signal signal (64);
    unbuilt.process (signal.left.data(), signal.right.data(), 64);
    check (identical (signal, Signal (64)), "an unbuilt plan renders nothing");
}
} // namespace

int main()
{
    std::printf ("Dry routing\n");
    testDrySplit();

    std::printf ("Latency alignment\n");
    testLatencyAlignment();
    testAlignmentOffsets();

    std::printf ("Groups and blocks\n");
    testSharedGroup();
    testBlockSizes();
    testCatalogBlockSizes();
    testStrip();

    std::printf ("Random acyclic graphs\n");
    testRandomGraphs();

    std::printf ("De-pop inside a group\n");
    testBlockFade();
    testWetInputFade();
    testBlockFadeLength();

    std::printf ("Stereo sum and dead ends\n");
    testStereoSum();
    testUnreachable();

    std::printf ("Plain wires inside an island\n");
    testPlainWires();
    testFoldedCell();
    testPathCompensation();
    testCyclesRejected();
    testBackwardWires();
    testMaster();
    testFixedLatency();
    testMeters();

    std::printf ("Native reference block\n");
    testNativeReference();

    std::printf ("Bypass as a wire\n");
    testBypassWire();
    testBypassPair();
    testBypassIslandKept();

    std::printf ("Bypass and lockstep\n");
    testBypass();
    testLockstep();
    testLatencyReport();
    testOneIslandPerRate();
    testCrossRate();

    std::printf ("Every wire together\n");
    testEveryWire();

    std::printf ("Limits\n");
    testLimits();

    std::printf ("%s\n", failures == 0 ? "chain_plan_test: PASS" : "chain_plan_test: FAIL");
    return failures == 0 ? 0 : 1;
}
