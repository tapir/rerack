// Verify when the plan tells an engine to follow the song, independent of the
// modulation it uses.
#include "chain_rig.h"

#include "BlockTempo.h"
#include "ManualBeats.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace
{
constexpr double kRate = 48000.0;
constexpr int kBlock = 512;

struct Kind
{
    int unit;
    const char* key;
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

// An engine that only records what it is told, to hold the plan to its own
// part.
class Recorder final : public IEngine
{
public:
    void prepare (const EngineContext&, const int* values, double) override { remember (values); }
    void update (const int* values, double) override { remember (values); }
    bool hasUpdate (const int* values, double) const override
    {
        return !std::equal (values, values + kMaxKnobs, held.begin());
    }

    void reset() noexcept override { positions.clear(); }
    void snapshotTo (IEngine&) const override {}

    void process (const float* inL, const float* inR, float* outL, float* outR, int frames,
                  rr_input_mode) override
    {
        std::copy_n (inL, frames, outL);
        std::copy_n (inR, frames, outR);
    }

    void align (double position) override { positions.push_back (position); }
    bool isValid () const override { return true; }

    std::vector<double> positions;

private:
    void remember (const int* values) { std::copy_n (values, kMaxKnobs, held.begin()); }
    std::array<int, kMaxKnobs> held{};
};

struct RecordedPlan
{
    ChainPlan plan;
    Recorder engine, shadow;

    bool prepare (const Kind& kind, double rate = kRate)
    {
        const ChainGraph graph = single (kind);
        const int cell = cellIndex (1, 1);
        const PlanBlockSpec spec { cell, graph.cells[(std::size_t) cell], &engine, &shadow };
        if (! plan.build (graph, rate, kBlock, { spec }))
            return false;

        for (ChainPlan::Block& block : plan.blocks())
            block.strip = StripSettings{};

        return true;
    }

    ChainPlan::Block& block () { return plan.blocks().front(); }

    // One host call of `kBlock` frames at `seconds`: silent, or a steady `level`
    // the effect rings on.
    void call (double seconds, bool playing = true, float level = 0.0f)
    {
        ChainPlan::SongPosition song;
        song.playing = playing;
        song.seconds = seconds;
        song.beats = seconds * 2.0;
        song.bpm = 120.0;
        song.hostRate = kRate;
        plan.alignToSong (song, kBlock);

        Signal input (kBlock);
        std::fill (input.left.begin(), input.left.end(), level);
        std::fill (input.right.begin(), input.right.end(), level);
        plan.process (input.left.data(), input.right.data(), kBlock);
    }

    // Calls until the block's crossfade and glide are over, or `limit` calls have
    // passed.
    int settle (double& at, int limit, float level)
    {
        int calls = 0;
        while (calls < limit && (block().fade.active() || block().gliding()))
        {
            call (at += (double) kBlock / kRate, true, level);
            ++calls;
        }

        return calls;
    }
};

bool is (double a, double b)
{
    return std::fabs (a - b) < 1e-9;
}

template <class Predicate> Kind matching (Predicate accept)
{
    for (int unit = 0; unit < kUnitCount; ++unit)
        for (int effect = 0; effect < getEffectCount (unit); ++effect)
        {
            const auto& info = getEffectInfo (unit, effect);
            if (accept (*info.engine))
                return { unit, info.key };
        }
    std::fputs ("No engine with the required transport policy\n", stderr);
    std::exit (1);
}

void testPlan ()
{
    const Kind beatClock = matching ([] (const rr_engine& e) { return e.align && e.alignInBeats; });
    const Kind wallClock =
        matching ([] (const rr_engine& e) { return e.align && !e.alignInBeats && e.glideSeconds == 0.0; });
    const Kind gliding =
        matching ([] (const rr_engine& e) { return e.align && !e.alignInBeats && e.glideSeconds > 0.0; });
    const Kind fading =
        matching ([] (const rr_engine& e)
                  { return e.align && !e.alignInBeats && e.glideSeconds == 0.0 && e.fadeSeconds >= 1.5; });
    const double block = (double) kBlock / kRate;

    {
        RecordedPlan rig;
        check (rig.prepare (wallClock), "the recorded plan builds");
        const double offset = rig.block().alignOffset / kRate;

        rig.call (10.0);
        check (rig.engine.positions.size() == 1 && is (rig.engine.positions.back(), 10.0 - offset),
               "a start aligns at the position of the block's input, its latency "
               "taken off");

        rig.call (10.0 + block);
        rig.call (10.0 + 2.0 * block);
        check (rig.engine.positions.size() == 1, "a running song needs no further alignment");

        rig.call (4.0);
        check (rig.engine.positions.size() == 2 && is (rig.engine.positions.back(), 4.0 - offset),
               "a jump back, as a loop makes, aligns again");

        rig.call (4.0 + block, false);
        rig.call (4.0 + 2.0 * block);
        check (rig.engine.positions.size() == 3,
               "a stop and a start align again, even at the position it had");

        rig.call (std::numeric_limits<double>::quiet_NaN());
        rig.call (7.0);
        check (rig.engine.positions.size() == 4, "a host without a position aligns when it has one");

        rig.call (7.0 + block);
        check (rig.engine.positions.size() == 4 && rig.engine.positions.back() == 7.0 - offset,
               "and then follows it");
    }

    {
        RecordedPlan rig;
        check (rig.prepare (beatClock), "the beat-clocked engine plan builds");
        rig.call (3.0);
        check (
            rig.engine.positions.size() == 1
                && is (rig.engine.positions.back(), 6.0 - rig.block().alignOffset * 120.0 / (60.0 * kRate)),
            "the beat-clocked engine is told beats");
    }

    {
        // BPM Source on Manual: the blocks keep 90 BPM while the host plays at its
        // own tempo, so the beat-clocked engine counts the project time at 90. The
        // calls are long enough that the host's beat count, at another tempo, would
        // read as a jump on every one of them.
        constexpr int kFrames = 2048;
        const double step = (double) kFrames / kRate;
        RecordedPlan rig;
        check (rig.prepare (beatClock), "the manual tempo plan builds");

        ManualBeats beats;
        double bpm = 90.0;
        const auto call = [&] (double seconds)
        {
            ChainPlan::SongPosition song;
            song.playing = true;
            song.seconds = seconds;
            song.bpm = bpm;
            song.beats = beats.at (seconds, bpm, kFrames, kRate);
            song.hostRate = kRate;
            rig.plan.alignToSong (song, kFrames);

            Signal input (kFrames);
            rig.plan.process (input.left.data(), input.right.data(), kFrames);
        };
        const auto offset = [&] { return rig.block().alignOffset * bpm / (60.0 * kRate); };

        double at = 100.0;
        call (at);
        check (rig.engine.positions.size() == 1 && is (rig.engine.positions.back(), 150.0 - offset()),
               "a manual tempo counts the project time in its own beats");

        for (int calls = 0; calls < 40; ++calls)
            call (at += step);
        check (rig.engine.positions.size() == 1, "and a running song needs no further alignment");

        bpm = 97.0;
        for (int calls = 0; calls < 40; ++calls)
            call (at += step);
        check (rig.engine.positions.size() == 1,
               "a tempo change carries the count on, so the LFOs keep their phase");

        call (at = 4.0);
        check (rig.engine.positions.size() == 2
                   && is (rig.engine.positions.back(), 4.0 * 97.0 / 60.0 - offset()),
               "a loop restart counts from the song start again, at the tempo of "
               "the moment");
    }

    {
        // A block with its own tempo counts its own beats: the project time at its
        // BPM, whatever the rack's count says, carried across an Own BPM change the
        // way the manual count carries one.
        constexpr int kFrames = 2048;
        const double step = (double) kFrames / kRate;
        RecordedPlan rig;
        check (rig.prepare (beatClock), "the own tempo plan builds");

        const int slot = rig.block().slot;
        BlockTempos tempos;
        tempos.set (slot, BlockTempo{ true, 60.0 });

        ManualBeats beats;
        const auto call = [&] (double seconds, double rackBpm)
        {
            rig.block().bpm = tempoOf (tempos.at (slot), rackBpm);
            rig.block().songBeats = beats.at (seconds, rig.block().bpm, kFrames, kRate);

            ChainPlan::SongPosition song;
            song.playing = true;
            song.seconds = seconds;
            song.bpm = rackBpm;
            song.beats = seconds * rackBpm / 60.0; // the rack's count, at another tempo
            song.hostRate = kRate;
            rig.plan.alignToSong (song, kFrames);

            Signal input (kFrames);
            rig.plan.process (input.left.data(), input.right.data(), kFrames);
        };
        const auto offset = [&rig] (double bpm) { return rig.block().alignOffset * bpm / (60.0 * kRate); };

        double at = 100.0;
        call (at, 120.0);
        check (rig.engine.positions.size() == 1 && is (rig.engine.positions.back(), 100.0 - offset (60.0)),
               "an Own block counts the project time in its own beats, not the "
               "rack's");

        for (int calls = 0; calls < 40; ++calls)
            call (at += step, 120.0);

        check (rig.engine.positions.size() == 1, "and a running song needs no further alignment");

        tempos.set (slot, BlockTempo{ true, 97.0 });
        for (int calls = 0; calls < 40; ++calls)
            call (at += step, 120.0);

        check (rig.engine.positions.size() == 1, "an Own BPM change carries the count on");

        call (at = 4.0, 120.0);
        check (rig.engine.positions.size() == 2
                   && is (rig.engine.positions.back(), 4.0 * 97.0 / 60.0 - offset (97.0)),
               "a loop restart counts from the song start at the Own BPM of the "
               "moment");
    }

    {
        // The plugin reports the transport as stopped while Song Lock is Off:
        // nothing is aligned.
        RecordedPlan rig;
        check (rig.prepare (wallClock), "the plan builds");
        double at = 2.0;
        for (int calls = 0; calls < 40; ++calls)
            rig.call (at += (calls == 20 ? 30.0 : block), false, 0.25f);

        check (rig.engine.positions.empty() && !rig.block().gliding() && !rig.block().fade.active(),
               "a stopped transport leaves the LFOs free-running, jumps included");
    }

    {
        // A jump while the effect rings glides the LFOs to the song, picking up
        // from where they are.
        RecordedPlan rig;
        check (rig.prepare (gliding), "the plan builds");
        double at = 2.0;
        for (int calls = 0; calls < 12; ++calls)
            rig.call (at += block, true, 0.25f);

        const std::size_t before = rig.engine.positions.size();
        const double expected = rig.block().nextPosition;
        rig.call (at = 0.4, true, 0.25f);
        check (rig.block().gliding() && rig.engine.positions.size() > before && !rig.block().fade.active(),
               "a jump while the block rings starts a glide, not a crossfade");
        check (std::fabs (rig.engine.positions[before] - expected) < 1e-3,
               "the glide starts where the LFOs were");

        int calls = 1 + rig.settle (at, 600, 0.25f);
        check (!rig.block().gliding() && calls * block >= 1.5 && calls * block < 2.5,
               "the glide takes about its policy's time");

        bool smooth = rig.engine.positions.size() > before + 20;
        const double step = 1.0 / rig.block().deviceRate;
        for (std::size_t i = before + 1; i < rig.engine.positions.size(); ++i)
            smooth = smooth
                     && std::fabs (rig.engine.positions[i] - rig.engine.positions[i - 1] - 32.0 * step)
                            <= 4.0 * 32.0 * step;
        check (smooth, "no piece of the glide moves the LFOs more than a few times "
                       "the song's own pace");
        check (std::fabs (rig.engine.positions.back() - rig.block().nextPosition) < 2.0 * block,
               "the glide ends on the song position");

        const std::size_t done = rig.engine.positions.size();
        rig.call (at += block, true, 0.25f);
        check (rig.engine.positions.size() == done, "a locked block is not aligned again");
    }

    {
        // A start from silence aligns at once; a seek too long to glide crossfades
        // and jumps.
        RecordedPlan rig;
        check (rig.prepare (gliding), "the plan builds");
        double at = 2.0;
        for (int calls = 0; calls < 12; ++calls)
            rig.call (at += block, false);

        rig.call (at = 500.0);
        check (rig.engine.positions.size() == 1 && !rig.block().gliding() && !rig.block().fade.active(),
               "a start from silence aligns at once, with nothing to fade");

        for (int calls = 0; calls < 12; ++calls)
            rig.call (at += block, true, 0.25f);

        const std::size_t before = rig.engine.positions.size();
        rig.call (at = 9000.0, true, 0.25f);
        check (rig.engine.positions.size() == before + 1 && !rig.block().gliding()
                   && rig.block().fade.active(),
               "a seek too long to glide crossfades and jumps");

        rig.settle (at, 200, 0.25f);
        const std::size_t seeked = rig.engine.positions.size();
        for (int calls = 0; calls < 20; ++calls)
            rig.call (at += block);

        rig.call (at -= 1.0);
        check (rig.engine.positions.size() > seeked && rig.block().gliding(),
               "a jump while locked glides even when nothing rings");
    }

    {
        // An effect that crossfades its jump keeps the old phase for its policy's
        // length.
        RecordedPlan rig;
        check (rig.prepare (fading), "the plan builds");
        double at = 2.0;
        for (int calls = 0; calls < 12; ++calls)
            rig.call (at += block, true, 0.25f);

        const std::size_t before = rig.engine.positions.size();
        rig.call (at = 9.0, true, 0.25f);
        check (rig.engine.positions.size() == before + 1 && rig.block().fade.active(),
               "a jump while the block rings starts a crossfade");

        int calls = 1 + rig.settle (at, 2000, 0.25f);
        const double seconds = calls * block * rig.block().deviceRate / kRate;
        check (seconds > 1.5 && seconds < 2.5 && rig.engine.positions.size() == before + 1,
               "the crossfade lasts its policy's time");

        rig.block().updateKnobs (false);
        rig.call (at = 40.0, true, 0.25f);
        check (rig.engine.positions.size() == before + 2 && !rig.block().fade.active(),
               "with De-pop off a jump does not crossfade");
    }

    {
        // A crossfade still runs the old state, which turns with the new one: a
        // glide moves it with the live one piece by piece, a jump all at once.
        for (const Kind& kind : { gliding, fading })
        {
            RecordedPlan rig;
            check (rig.prepare (kind), "the plan builds");
            double at = 2.0;
            for (int calls = 0; calls < 12; ++calls)
                rig.call (at += block, true, 0.25f);

            rig.block().values[0] += 1;
            rig.block().updateKnobs (true);
            check (rig.block().fade.active(), "a knob change starts a crossfade");

            rig.call (at = 9.0, true, 0.25f);
            check (
                !rig.shadow.positions.empty()
                    && is (rig.shadow.positions.front(),
                           rig.engine.positions[rig.engine.positions.size() - rig.shadow.positions.size()]),
                "an alignment during a crossfade moves the old state with the new");
        }
    }

    {
        const auto wake = [&] (double rate, int chunk) {
            RecordedPlan rig;
            check (rig.prepare (wallClock, rate), "wake clock plan builds");
            rig.block().sleepAfter = 1;
            Signal audio (kBlock * 4);
            rig.plan.process (audio.left.data(), audio.right.data(), kBlock);
            check (rig.block().sleeping(), "a silent block rests before the test");
            audio.left[17] = 0.5f;
            ChainPlan::SongPosition song;
            song.playing = true;
            song.hostRate = rate;
            for (int i = 0; i < kBlock * 4 && rig.engine.positions.empty(); i += chunk)
            {
                const int n = std::min (chunk, kBlock * 4 - i);
                song.seconds = 5.0 + i / rate;
                rig.plan.alignToSong (song, n);
                rig.plan.process (audio.left.data() + i, audio.right.data() + i, n);
            }
            check (! rig.engine.positions.empty(), "the first loud device sample wakes the engine");
            return rig.engine.positions.empty() ? 0.0 : rig.engine.positions.front();
        };
        for (const double rate : { 96000.0, 192000.0, 176400.0 })
            check (is (wake (rate, 1), wake (rate, kBlock)),
                   "a converted wake position is independent of host buffer boundaries");
    }

    {
        // A resting block holds the position and takes it as it wakes.
        RecordedPlan rig;
        check (rig.prepare (wallClock), "the plan builds");
        rig.block().sleepAfter = 2 * kBlock;
        for (int calls = 0; calls < 40 && !rig.block().sleeping(); ++calls)
            rig.call (1.0 + calls * block);

        check (rig.block().sleeping(), "the block rests");

        const std::size_t before = rig.engine.positions.size();
        rig.call (30.0);
        check (rig.engine.positions.size() == before && rig.block().sleeping(),
               "a resting block is not aligned");

        ChainPlan::SongPosition song;
        song.playing = true;
        song.seconds = 40.0;
        song.hostRate = kRate;
        rig.plan.alignToSong (song, kBlock);

        Signal loud = noiseBurst (kBlock, 3, 0.5f);
        for (int i = 0; i < 100; ++i)
            loud.left[(std::size_t) i] = loud.right[(std::size_t) i] = 0.0f;

        rig.plan.process (loud.left.data(), loud.right.data(), kBlock);
        const double expected = 40.0 - rig.block().alignOffset / kRate;
        check (rig.engine.positions.size() == before + 1 && !rig.block().sleeping()
                   && std::fabs (rig.engine.positions.back() - expected) < 3.0 * 100.0 / kRate,
               "a waking block aligns where its first loud frame belongs");
    }

    {
        RecordedPlan rig;
        check (rig.prepare (wallClock), "sleeping automation plan builds");
        rig.block().sleepAfter = kBlock;
        for (int i = 0; i < 10 && ! rig.block().sleeping(); ++i)
            rig.call (1.0 + i * block);
        rig.block().updateKnobs (true);
        check (rig.block().sleeping(), "no change leaves the engine at rest");
        ++rig.block().values[0];
        rig.block().updateKnobs (true);
        check (! rig.block().sleeping() && ! rig.block().fade.active(),
               "an update can start a generator without external audio");
        rig.block().sleepAfter = 0;
        rig.call (3.0, false, 0.4f);
        rig.call (4.0, true, 0.4f);
        check (! rig.block().sleeping() && rig.block().fade.active(),
               "an audible restart fades even when sleep is disabled");
    }

    {
        // Bypassed blocks do not follow the song.
        RecordedPlan rig;
        check (rig.prepare (wallClock), "the plan builds");
        rig.block().bypass = true;
        rig.call (5.0);
        check (rig.engine.positions.empty(), "a bypassed block is not aligned");
    }
}

} // namespace

int main ()
{
    testPlan();

    if (failures != 0)
    {
        std::printf ("song_lock_test: %d failure(s)\n", failures);
        return 1;
    }

    std::printf ("song_lock_test: PASS\n");
    return 0;
}
