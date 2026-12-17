// A host that loops a section jumps the song position back while the effect
// still rings. Locking the effect's modulation to the song must not put a step
// in the output that the same render without the jump does not have, for every
// effect that locks, at any block size and host rate.
#include "chain_rig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr double kTwoPi = 6.283185307179586;
// How far above the no-jump render's largest step the jump's may rise, in dB.
constexpr double kMaxExcessDb = 3.0;
// Steps this far below full scale are not heard against anything.
constexpr double kInaudibleDb = -80.0;

struct Kind
{
    int unit;
    const char* key;
};

struct Config
{
    double rate;
    int block;
    double loopSeconds;
    bool noise;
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

// Five sines: steady, so an effect has something to ring on, and any step in
// the output comes from the effect.
Signal chord (int frames, double rate)
{
    Signal signal (frames);
    const double hertz[] = { 220.0, 330.0, 523.0, 1250.0, 3100.0 };
    const double level[] = { 0.2, 0.15, 0.1, 0.05, 0.03 };
    for (int i = 0; i < frames; ++i)
        for (int k = 0; k < 5; ++k)
        {
            const double phase = kTwoPi * hertz[k] * i / rate;
            signal.left[(std::size_t) i] += (float) (level[k] * std::sin (phase));
            signal.right[(std::size_t) i] += (float) (level[k] * std::sin (phase + 0.7 * k));
        }

    return signal;
}

// Low-passed noise at about -14 dBFS: dense material with no tonal gaps.
Signal noise (int frames)
{
    Signal signal (frames);
    std::mt19937 random (5);
    double left[2]{};
    double right[2]{};
    for (int i = 0; i < frames; ++i)
    {
        const double l = (double) (random() >> 8) / 8388608.0 - 1.0;
        const double r = (double) (random() >> 8) / 8388608.0 - 1.0;
        left[0] += 0.25 * (l - left[0]);
        left[1] += 0.25 * (left[0] - left[1]);
        right[0] += 0.25 * (r - right[0]);
        right[1] += 0.25 * (right[0] - right[1]);
        signal.left[(std::size_t) i] = (float) (1.2 * left[1]);
        signal.right[(std::size_t) i] = (float) (1.2 * right[1]);
    }

    return signal;
}

double largestStep (const Signal& signal, int from, int to)
{
    double step = 0.0;
    for (int i = from; i < to; ++i)
        step = std::max (
            { step, (double) std::fabs (signal.left[(std::size_t) i] - signal.left[(std::size_t) i - 1]),
              (double) std::fabs (signal.right[(std::size_t) i] - signal.right[(std::size_t) i - 1]) });

    return step;
}

double decibels (double level)
{
    return 20.0 * std::log10 (std::max (level, 1e-12));
}

// Two passes of the section through one effect, the second starting where the
// host's jump put the song, or where the song would be had it kept going. Wet
// only, so the effect is all there is.
Signal render (const Kind& kind, const Config& config, const Signal& section, bool jump)
{
    const int length = (int) section.left.size();
    Rig rig;
    Signal out (2 * length);
    if (!rig.prepare (single (kind), config.rate, config.block))
        return out;

    rig.setStrips (100.0);

    // A beat-clocked unit's LFOs lock only to a tempo synced speed.
    for (ChainPlan::Block& block : rig.plan.blocks())
    {
        const EffectInfo& info = getEffectInfo (block.unit, block.effect);
        const bool beatClock = info.engine->alignInBeats != 0;
        for (int knob = 0; knob < info.knobCount; ++knob)
        {
            const KnobDef& def = info.knobs[knob];
            if (beatClock && def.device->role && def.device->role (&def) == RR_DIVISION)
                block.values[(std::size_t) knob] = parseKnobValue (def, "1/4");
        }

        block.beatMs = 500.0;
        block.updateKnobs (false);
        block.updateKnobs (true);
    }

    for (int pass = 0; pass < 2; ++pass)
    {
        Signal signal = section;
        for (int position = 0; position < length; position += config.block)
        {
            const int count = std::min (config.block, length - position);
            ChainPlan::SongPosition song;
            song.playing = true;
            song.seconds = 90.0 + (double) ((jump ? 0 : pass * length) + position) / config.rate;
            song.beats = song.seconds * 2.0;
            song.bpm = 120.0;
            song.hostRate = config.rate;
            rig.plan.alignToSong (song, count);
            rig.plan.process (signal.left.data() + position, signal.right.data() + position, count);
        }

        std::copy (signal.left.begin(), signal.left.end(), out.left.begin() + pass * length);
        std::copy (signal.right.begin(), signal.right.end(), out.right.begin() + pass * length);
    }

    return out;
}

// How far the jump's largest step rises above the straight run's, over the 40
// ms the effect's direct path takes and over the next 1.6 s, where what it fed
// back comes round again.
double excessDb (const Kind& kind, const Config& config)
{
    const int length = (int) std::lround (config.loopSeconds * config.rate);
    const Signal section = config.noise ? noise (length) : chord (length, config.rate);
    const Signal jumped = render (kind, config, section, true);
    const Signal straight = render (kind, config, section, false);

    const int near = (int) (0.04 * config.rate);
    const int far = (int) (std::min (1.6, config.loopSeconds - 0.05) * config.rate);
    double excess = -100.0;
    for (const auto& window : { std::pair<int, int>{ 0, near }, std::pair<int, int>{ near, far } })
    {
        const double with = largestStep (jumped, length + window.first + 1, length + window.second);
        const double without = largestStep (straight, length + window.first + 1, length + window.second);
        if (decibels (with) > kInaudibleDb)
            excess = std::max (excess, decibels (with) - decibels (without));
    }

    return excess;
}

std::vector<Kind> alignedEffects ()
{
    std::vector<Kind> result;
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int index = 0; index < getEffectCount (unit); ++index)
        {
            const EffectInfo& effect = getEffectInfo (unit, index);
            if (effect.engine->align)
                result.push_back ({ unit, effect.key });
        }
    return result;
}

// Loops that are and are not whole numbers of the effects' LFO periods, at the
// host rates the units convert from and the smallest and largest blocks.
const Config kConfigs[] = {
    { 48000.0, 480, 2.0, false },   { 48000.0, 480, 2.37, false }, { 44100.0, 32, 3.3, false },
    { 96000.0, 2048, 2.37, false }, { 44100.0, 480, 2.37, true },
};
} // namespace

int main ()
{
    std::printf ("  %-22s worst jump step over the straight run, dB\n", "effect");

    for (const Kind& kind : alignedEffects())
    {
        double worst = -100.0;
        const Config* where = &kConfigs[0];
        for (const Config& config : kConfigs)
        {
            const double excess = excessDb (kind, config);
            if (excess > worst)
            {
                worst = excess;
                where = &config;
            }
        }

        std::printf ("  %-22s %+6.1f  (%.0f Hz, %d frames, %.2f s%s)\n", kind.key, worst, where->rate,
                     where->block, where->loopSeconds, where->noise ? ", noise" : "");
        check (worst <= kMaxExcessDb, (std::string (kind.key) + " puts no step at a loop restart").c_str());
    }

    if (failures != 0)
    {
        std::printf ("loop_restart_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("loop_restart_test: PASS\n");
    return 0;
}
