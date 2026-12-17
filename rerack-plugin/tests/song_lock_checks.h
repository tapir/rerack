#pragma once

#include "chain_rig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <random>
#include <string>
#include <vector>

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 512;
constexpr double kTwoPi = 6.283185307179586;

struct Kind
{
    int unit;
    const char* key;
};

struct Override
{
    const char* field;
    int raw;
};

struct Case
{
    Kind kind;
    double maxDb;
    std::vector<Override> knobs;
    double repeatDb = -100.0; // how closely a running engine told the position again repeats it
    bool moves = true;        // whether the engine's modulation must move when told the position
};

ChainGraph single (const Kind& kind)
{
    ChainGraph graph;
    const int cell = cellIndex (1, 1);
    graph.place (cell, kind.unit, findEffect (kind.unit, kind.key));
    graph.toggleCable (kInputCell, cell);
    graph.toggleCable (cell, kOutputCell);
    return graph;
}

Signal noiseBurst (int frames, unsigned seed, float level)
{
    Signal signal (frames);
    std::mt19937 random (seed);

    for (int i = 0; i < frames; ++i)
    {
        signal.left[(std::size_t) i] = level * ((float) (random() >> 8) / 8388608.0f - 1.0f);
        signal.right[(std::size_t) i] = level * ((float) (random() >> 8) / 8388608.0f - 1.0f);
    }

    return signal;
}

// Two low tones for `burst` frames, then silence up to `frames`.
Signal tonesThenSilence (int frames, int burst, double rate)
{
    Signal signal (frames);
    for (int i = 0; i < burst; ++i)
    {
        const double t = (double) i / rate;
        signal.left[(std::size_t) i] =
            (float) (0.2 * std::sin (kTwoPi * 220.0 * t) + 0.1 * std::sin (kTwoPi * 587.0 * t));
        signal.right[(std::size_t) i] =
            (float) (0.2 * std::sin (kTwoPi * 247.0 * t) + 0.1 * std::sin (kTwoPi * 659.0 * t));
    }

    return signal;
}

// The level of `a - b` against the level of `b`, in dB.
double differenceDb (const Signal& a, const Signal& b, int from, int to)
{
    double difference = 0.0;
    double reference = 0.0;
    for (int i = from; i < to; ++i)
    {
        const double dl = (double) a.left[(std::size_t) i] - (double) b.left[(std::size_t) i];
        const double dr = (double) a.right[(std::size_t) i] - (double) b.right[(std::size_t) i];
        difference += dl * dl + dr * dr;
        reference += (double) b.left[(std::size_t) i] * (double) b.left[(std::size_t) i]
                     + (double) b.right[(std::size_t) i] * (double) b.right[(std::size_t) i];
    }

    return 10.0 * std::log10 (std::max (difference, 1e-30) / std::max (reference, 1e-30));
}

enum class Start
{
    played,   // ran silence from its rest state up to the position
    locked,   // fresh, told the position
    free,     // fresh, told nothing
    warm,     // ran silence, then told the position
    realigned // told the position, ran silence, then told it again
};

// What a 3 s noise burst sounds like out of an engine on its own, at the device
// rate, after `start`.
Signal burstOut (const Case& entry, long frames, Start start)
{
    const Kind& kind = entry.kind;
    const int effect = findEffect (kind.unit, kind.key);
    const EffectInfo& info = getEffectInfo (kind.unit, effect);
    auto values = engineDefaults (info);

    for (const Override& set : entry.knobs)
        for (int knob = 0; knob < info.knobCount; ++knob)
            if (std::strcmp (info.knobs[knob].field, set.field) == 0)
                values[(std::size_t) knob] = set.raw;

    const auto context = getEngineContext (kind.unit, kRate);
    const double rate = (double) context.sample_rate;

    auto engine = createEffectEngine (kind.unit, effect);
    engine->prepare (context, values.data(), kNoBeat);

    constexpr int kChunk = 256;
    if (start == Start::played)
    {
        std::vector<float> silence (kChunk, 0.0f), scratchL (kChunk), scratchR (kChunk);
        for (long done = 0; done < frames; done += kChunk)
            engine->process (silence.data(), silence.data(), scratchL.data(), scratchR.data(),
                             (int) std::min<long> (kChunk, frames - done));
    }
    else if (start == Start::locked)
    {
        engine->align ((double) frames / rate);
    }
    else if (start == Start::warm)
    {
        std::vector<float> silence (kChunk, 0.0f), scratchL (kChunk), scratchR (kChunk);
        const long warm = 3L * context.sample_rate;
        for (long done = 0; done < warm; done += kChunk)
            engine->process (silence.data(), silence.data(), scratchL.data(), scratchR.data(),
                             (int) std::min<long> (kChunk, warm - done));

        engine->align ((double) frames / rate);
    }
    else if (start == Start::realigned)
    {
        engine->align ((double) frames / rate);
        std::vector<float> silence (kChunk, 0.0f), scratchL (kChunk), scratchR (kChunk);
        const long warm = 3L * context.sample_rate;
        for (long done = 0; done < warm; done += kChunk)
            engine->process (silence.data(), silence.data(), scratchL.data(), scratchR.data(),
                             (int) std::min<long> (kChunk, warm - done));

        engine->align ((double) frames / rate);
    }

    const int burstFrames = (int) (3.0 * rate);
    const Signal burst = noiseBurst (burstFrames, 11, 0.25f);
    Signal out (burstFrames);
    for (int at = 0; at < burstFrames; at += kChunk)
        engine->process (burst.left.data() + at, burst.right.data() + at, out.left.data() + at,
                         out.right.data() + at, std::min (kChunk, burstFrames - at));

    return out;
}

void testEngines (std::initializer_list<Case> cases)
{
    constexpr long kFrames = 32L * 9000;
    for (const Case& entry : cases)
    {
        const Signal played = burstOut (entry, kFrames, Start::played);
        const Signal locked = burstOut (entry, kFrames, Start::locked);
        const Signal again = burstOut (entry, kFrames, Start::locked);
        const Signal free = burstOut (entry, kFrames, Start::free);
        const Signal warm = burstOut (entry, kFrames, Start::warm);
        const Signal realigned = burstOut (entry, kFrames, Start::realigned);
        const int frames = (int) played.left.size();

        const double lockedDb = differenceDb (locked, played, 0, frames);
        const double freeDb = differenceDb (free, played, 0, frames);
        const double moveDb = differenceDb (locked, free, 0, frames);
        std::printf ("  %-20s engine: locked %7.1f dB   free-running %7.1f dB   "
                     "align moved %7.1f dB\n",
                     entry.kind.key, lockedDb, freeDb, moveDb);

        const std::string name = entry.kind.key;
        const double repeatDb = differenceDb (realigned, warm, 0, frames);
        std::printf ("  %-20s    running, told the position again: %7.1f dB off\n", entry.kind.key, repeatDb);

        check (repeatDb <= entry.repeatDb,
               (name + " told the position again repeats what it did the first time").c_str());
        // Where the config makes the modulation audible, the call has to move it.
        if (entry.moves)
            check (moveDb > -40.0, (name + " is moved by the call").c_str());

        if (entry.maxDb < 0.0)
        {
            check (lockedDb <= entry.maxDb,
                   (name + " told a position sounds like one that ran up to it").c_str());
            check (freeDb > lockedDb + 15.0, (name + " free-running is further off").c_str());
        }
    }
}

// A looped section: the plan plays the song from `start` for `length` frames,
// then the host jumps back and it plays the section again.
void testLoop (const Case& entry)
{
    const int length = 4 * (int) kRate / kBlock * kBlock;
    const ChainGraph graph = single (entry.kind);
    const Signal section = tonesThenSilence (length, length / 2, kRate);
    const double start = 90.0;

    const auto pass = [&] (Rig& rig, bool align)
    {
        Signal signal = section;
        for (int position = 0; position < length; position += kBlock)
        {
            ChainPlan::SongPosition song;
            song.playing = align;
            song.seconds = start + (double) position / kRate;
            song.hostRate = kRate;
            rig.plan.alignToSong (song, kBlock);
            rig.plan.process (signal.left.data() + position, signal.right.data() + position, kBlock);
        }

        return signal;
    };

    Rig locked;
    Rig free;
    if (!locked.prepare (graph, kRate, kBlock) || !free.prepare (graph, kRate, kBlock))
    {
        check (false, "the loop plans prepare");
        return;
    }

    locked.setStrips (100.0);
    free.setStrips (100.0);

    // Both plans have already run, as a song that loops has: an engine's own
    // smoothers settle.
    const auto warmUp = [&] (Rig& rig)
    {
        Signal silence (length);
        for (int position = 0; position < length; position += kBlock)
            rig.plan.process (silence.left.data() + position, silence.right.data() + position, kBlock);
    };
    warmUp (locked);
    warmUp (free);

    // The first pass starts from rest and the second glides or fades from the
    // first's end, so the third is the first that starts from a state the loop
    // has already left behind.
    pass (locked, true);
    const Signal second = pass (locked, true);
    const Signal third = pass (locked, true);
    pass (free, false);
    const Signal freeSecond = pass (free, false);
    const Signal freeThird = pass (free, false);

    const double lockedDb = differenceDb (third, second, 0, 2 * (int) kRate);
    const double freeDb = differenceDb (freeThird, freeSecond, 0, 2 * (int) kRate);
    std::printf ("  %-20s loop: third pass %7.1f dB off the second, free-running "
                 "%7.1f dB\n",
                 entry.kind.key, lockedDb, freeDb);

    // What rings on from one pass into the next keeps it from being identical.
    check (lockedDb <= -20.0 && freeDb > lockedDb + 15.0,
           (std::string (entry.kind.key) + " sounds the same on every pass after the second").c_str());
}
} // namespace
