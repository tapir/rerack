#include "sleep_checks.h"

namespace
{
void testRestsAndWakes()
{
    // The ping pong delay at Mix 50 %, so the dry has to keep running too.
    const Kind kind{ kUnitGMajor2, "pingpong" };
    Rig resting, awake;
    check (resting.prepare (single (kind), kRate, kBlock)
               && awake.prepare (single (kind), kRate, kBlock),
           "the plans prepare");
    resting.setStrips (50.0);
    awake.setStrips (50.0);
    neverRest (awake);

    const int effect = findEffect (kind.unit, kind.key);
    const double deviceRate = getUnitDeviceRate (kind.unit, kRate);
    const int window = only (resting).sleepAfter;
    check (window == getEffectInfo (kind.unit, effect).engine->sleepFrames (deviceRate)
               && window >= (int) std::ceil (20.0 * deviceRate),
           "the delay waits for at least the library's 20 s window");

    const int speech = 24000;
    Signal first = noiseBurst (speech, 1, 0.4f);
    Signal firstAwake = first;
    resting.run (first, kBlock);
    awake.run (firstAwake, kBlock);
    check (! only (resting).sleeping(), "a block with signal does not rest");

    // The delay's repeats die away in a few seconds, then the window starts.
    int fed = 0;
    while (! only (resting).sleeping() && fed < window + (int) (30.0 * kRate))
    {
        feed (resting, kBlock);
        feed (awake, kBlock);
        fed += kBlock;
    }

    std::printf ("  rests %d frames after the burst, window %d\n", fed, window);
    check (only (resting).sleeping(), "it rests once input and output stay silent for the window");
    check (fed >= window && fed < window + (int) (10.0 * kRate),
           "and not before the window has passed on top of the repeats");

    // The first sample that is not silent wakes it, in the same call and on that very frame.
    Signal burst = noiseBurst (4 * kBlock, 2, 0.4f);
    Signal woken = silenceThen (100, burst);
    Signal reference = woken;
    woken.left.resize (5 * kBlock);
    woken.right.resize (5 * kBlock);
    reference.left.resize (5 * kBlock);
    reference.right.resize (5 * kBlock);
    resting.run (woken, kBlock);
    awake.run (reference, kBlock);

    check (! only (resting).sleeping(), "a loud sample wakes it");
    const double lost = worstDifference (woken, reference, 0, 100);
    std::printf ("  wake: silent frames differ by %.3g, the rest by %.3g\n", lost,
                 worstDifference (woken, reference, 100, 5 * kBlock));
    check (lost < 1.0e-6, "what comes before the wake is as silent as ever");
    check (std::abs (woken.left[100] - reference.left[100]) < 1.0e-3f
               && worstDifference (woken, reference, 100, 5 * kBlock) < 0.01,
           "it wakes without losing the frame and without a click");

    // A block that rested at Mix 50 % still passed its dry.
    check (std::abs (woken.left[100]) > 0.0f
               && std::abs (woken.left[100] - 0.7071f * burst.left[0]) < 0.4f,
           "the dry keeps running while it rests");
}

void testAsleepOutput()
{
    // The strip around a resting engine: its effect output is zero, the dry is not.
    const Kind kind{ kUnitGMajor2, "eq" };
    Rig rig;
    check (rig.prepare (single (kind), kRate, kBlock), "the EQ plan prepares");
    rig.setStrips (50.0);
    restAfter (rig, 4 * kBlock);

    feed (rig, 8 * kBlock);
    check (only (rig).sleeping(), "the EQ rests");

    Signal ramp (kBlock);
    for (int i = 0; i < kBlock; ++i)
        ramp.left[(std::size_t) i] = ramp.right[(std::size_t) i] = 1.0e-10f * (float) i;

    rig.run (ramp, kBlock);
    check (only (rig).sleeping(), "an input under the unit's silence does not wake it");

    float loudest = 0.0f;
    for (const float sample : ramp.left)
        loudest = std::max (loudest, std::abs (sample));
    check (loudest < 1.0e-6f, "a resting block's output is its dry's, silent here");
}

void testRealWindow()
{
    if (kSanitized)
        return;

    // The window is long enough that resting changes nothing a listener could hear: the same input
    // gives the same output to the bit, with a slow compressor release in the way.
    const Kind kind{ kUnitGMajor2, "comp" };
    const int comp = findEffect (kind.unit, kind.key);
    const EffectInfo& info = getEffectInfo (kind.unit, comp);
    int release = -1;
    int threshold = -1;
    for (int knob = 0; knob < info.knobCount; ++knob)
    {
        if (std::strcmp (info.knobs[knob].field, "release") == 0)
            release = knob;

        if (std::strcmp (info.knobs[knob].field, "threshold") == 0)
            threshold = knob;
    }

    check (release >= 0 && threshold >= 0, "the compressor has a release and a threshold");

    const auto setup = [&] (Rig& rig)
    {
        rig.setStrips (100.0);
        for (ChainPlan::Block& block : rig.plan.blocks())
        {
            block.values[(std::size_t) release] = info.knobs[release].max;
            block.values[(std::size_t) threshold] = info.knobs[threshold].min;
            block.engine->update (block.values.data(), kNoBeat);
        }
    };

    const int first = 24000;
    const int second = 24000;

    // A window of 2000 frames, one of 3 s, then the one the block is given.
    for (const int shorter : { 2000, (int) (3.0 * kRate), 0 })
    {
        Rig resting, awake;
        check (resting.prepare (single (kind), kRate, kBlock)
                   && awake.prepare (single (kind), kRate, kBlock),
               "the compressor plans prepare");
        setup (resting);
        setup (awake);
        neverRest (awake);

        if (shorter > 0)
            restAfter (resting, shorter);

        const int gap = only (resting).sleepAfter + 24000;
        Signal x (first + gap + second);
        const Signal one = noiseBurst (first, 3, 0.5f);
        const Signal two = noiseBurst (second, 4, 0.5f);
        std::copy (one.left.begin(), one.left.end(), x.left.begin());
        std::copy (two.left.begin(), two.left.end(), x.left.begin() + first + gap);
        std::copy (one.right.begin(), one.right.end(), x.right.begin());
        std::copy (two.right.begin(), two.right.end(), x.right.begin() + first + gap);

        Signal a = x, b = x;
        resting.run (a, kBlock);
        awake.run (b, kBlock);

        const double early = worstDifference (a, b, first + gap, first + gap + 4800);
        std::printf ("  compressor with a %d frame window: first 100 ms of the second burst differ "
                     "by %.3g\n",
                     only (resting).sleepAfter, early);

        if (shorter == 0)
            check (early == 0.0
                       && std::abs (rms (a, first + gap, first + gap + second)
                                    - rms (b, first + gap, first + gap + second))
                              == 0.0,
                   "a block that rested through its window plays what one that never rests does");
        else
            check (early > 1.0e-3, "a window shorter than the release would change the sound");
    }
}

void testKnobs()
{
    // A knob turned while a block rests applies at once, with no crossfade to start; the same turn
    // on a block that runs fades.
    const Kind kind{ kUnitGMajor2, "eq" };
    const int eq = findEffect (kind.unit, kind.key);
    const EffectInfo& info = getEffectInfo (kind.unit, eq);

    for (const bool resting : { true, false })
    {
        Rig rig;
        check (rig.prepare (single (kind), kRate, kBlock), "the plan prepares");
        rig.setStrips (100.0);
        restAfter (rig, resting ? 4 * kBlock : 0);
        feed (rig, 8 * kBlock);
        check (only (rig).sleeping() == resting, "the block rests or runs as set");

        ChainPlan::Block& block = only (rig);
        block.values[0] =
            block.values[0] == info.knobs[0].max ? info.knobs[0].min : info.knobs[0].max;
        block.updateKnobs (true);

        check (! block.engine->hasUpdate (block.values.data(), kNoBeat),
               "the new knob value is applied");
        check (block.fade.active() == ! resting,
               resting ? "a resting block starts no crossfade" : "a running block crossfades");
    }
}

void testWakeAlignment()
{
    // The song position an engine's LFOs belong at, set while it rested, is applied as it wakes:
    // the same input from a fresh engine aligned there gives the same output.
    const Kind kind{ kUnitGMajor2, "cchorus" };
    const int effect = findEffect (kind.unit, kind.key);

    Rig rig;
    check (rig.prepare (single (kind), kRate, kBlock), "the chorus plan prepares");
    rig.setStrips (100.0);
    restAfter (rig, 4 * kBlock);
    feed (rig, 8 * kBlock);
    check (only (rig).sleeping(), "the chorus rests");

    constexpr int kWake = 100;
    constexpr double kBeats = 37.25;
    constexpr double kStep = 0.0001;
    only (rig).wakePosition = kBeats;
    only (rig).wakeStep = kStep;

    Signal woken = silenceThen (kWake, noiseBurst (kBlock - kWake, 9, 0.4f));
    Signal input = woken;
    rig.run (woken, kBlock);
    check (! only (rig).sleeping() && std::isnan (only (rig).wakePosition),
           "the wake used the position once");

    const EffectInfo& info = getEffectInfo (kind.unit, effect);
    std::array<int, kMaxKnobs> values {};
    for (int knob = 0; knob < info.knobCount; ++knob)
        values[(std::size_t) knob] = engineRaw (info.knobs[knob], info.knobs[knob].def);

    EngineContext context {};
    context.sample_rate = (unsigned) std::llround (getUnitDeviceRate (kind.unit, kRate));
    auto engine = createEffectEngine (kind.unit, effect);
    engine->prepare (context, values.data(), kNoBeat);
    engine->align (kBeats + (double) kWake * kStep);

    Signal expected (kBlock);
    engine->process (input.left.data() + kWake, input.right.data() + kWake,
                     expected.left.data() + kWake, expected.right.data() + kWake, kBlock - kWake);

    const double error = worstDifference (woken, expected, kWake, kBlock);
    std::printf ("  wake alignment: worst %.3g\n", error);
    check (error == 0.0, "a woken engine's LFOs sit where the song position puts them");
}
} // namespace

int main()
{
    for (const ConverterMode mode : { ConverterMode::studio, ConverterMode::live })
    {
        rigConverters = mode;
        testRestsAndWakes();
        testAsleepOutput();
        testRealWindow();
        testKnobs();
        testWakeAlignment();
        testEffects ({ { kUnitGMajor2, "pingpong" } });
    }
    return failures == 0 ? 0 : 1;
}
