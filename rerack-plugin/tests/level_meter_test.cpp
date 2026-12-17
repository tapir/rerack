#include "LevelMeter.h"

#include <cmath>
#include <cstdio>
#include <limits>

namespace
{
int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

bool near (float a, float b, float tolerance = 0.01f)
{
    return std::abs (a - b) <= tolerance;
}

void testScale()
{
    struct Format
    {
        int bits;
        float lsbDb;
    };
    const Format formats[] = { { 16, -90.31f }, { 24, -138.47f } };

    for (int unit = 0; unit < kUnitCount; ++unit)
    {
        const int bits = unitResolutionBits (unit);
        float expected = -20.0f * std::log10 (std::ldexp (1.0f, bits - 1));
        for (const Format& format : formats)
            if (format.bits == bits)
                expected = format.lsbDb;

        check (near (unitLsbDb (unit), expected),
               "the least significant bit sits at the unit's resolution in dBFS");

        check (meterFraction (unitLsbDb (unit) - 6.0f, unit) == 0.0f, "the scale's floor is below the bit");
        check (meterFraction (kMeterTopDb, unit) == 1.0f, "the scale's top is above full scale");
        check (meterFraction (unitLsbDb (unit), unit) > 0.0f && meterFraction (0.0f, unit) < 1.0f,
               "the bit and full scale are both on the scale");
        check (meterFraction (-500.0f, unit) == 0.0f && meterFraction (500.0f, unit) == 1.0f,
               "levels outside the scale clamp");
    }

    check (peakToDb (0.0f) == kMeterSilenceDb && near (peakToDb (0.5f), -6.02f) && near (peakToDb (1.0f), 0.0f),
           "linear peaks convert to dB");
}

void testSide()
{
    MeterSide side;
    side.note (0.25f, 0.5f);
    side.note (0.125f, 0.75f);
    check (side.take (0) == 0.25f && side.take (1) == 0.75f, "a take returns the largest peak of each channel");
    check (side.take (0) == 0.0f && side.take (1) == 0.0f, "and starts the next interval from silence");
    check (! side.clipped(), "a signal under full scale does not clip");

    side.note (0.99999994f, 0.0f);
    check (! side.clipped(), "the largest float below 1.0 does not clip");

    side.note (0.0f, 1.0f);
    check (side.clipped(), "a sample at full scale clips");
    side.take (0);
    side.take (1);
    check (side.clipped(), "the latch stays through a take");
    side.clearClip();
    check (! side.clipped(), "and clears on request");

    side.note (-1.5f, 0.0f);
    check (! side.clipped() && side.take (0) == 0.0f, "a negative value is the caller's magnitude: not a peak");

    side.note (std::numeric_limits<float>::quiet_NaN(), 0.0f);
    check (side.clipped(), "a NaN latches");
    side.reset();
    check (! side.clipped() && side.take (0) == 0.0f, "a reset clears the latch and the peaks");
}

void testTrace()
{
    PeakTrace trace;
    check (! trace.update (0.0f, 0.02f), "silence moves nothing");

    check (trace.update (0.5f, 0.02f), "a peak moves the trace");
    check (near (trace.levelDb, -6.02f) && near (trace.holdDb, -6.02f), "level and hold take the peak");

    // The level falls at 30 dB per second; the hold waits.
    for (int i = 0; i < 5; ++i)
        trace.update (0.0f, 0.02f);

    check (near (trace.levelDb, -6.02f - 3.0f), "the level falls 30 dB a second");
    check (near (trace.holdDb, -6.02f), "the hold stays");

    for (int i = 0; i < 70; ++i)
        trace.update (0.0f, 0.02f);

    check (near (trace.holdDb, -6.02f), "the hold lasts 1.5 seconds");

    for (int i = 0; i < 10; ++i)
        trace.update (0.0f, 0.02f);

    check (trace.holdDb < -6.02f && trace.holdDb >= trace.levelDb, "then it falls, never below the level");

    trace.update (0.4f, 0.02f);
    check (near (trace.holdDb, -7.96f) && trace.holdAge == 0.0f, "a new peak takes the hold again");

    trace.update (1.0f, 0.02f);
    trace.update (0.5f, 0.02f);
    check (near (trace.holdDb, 0.0f), "a lower peak leaves a higher hold alone");

    for (int i = 0; i < 20000; ++i)
        trace.update (0.0f, 0.02f);

    check (trace.levelDb == kMeterSilenceDb && trace.holdDb == kMeterSilenceDb, "both reach silence");
    check (! trace.update (0.0f, 0.02f), "and stay there");
}

void testBank()
{
    MeterBank bank;
    check (! bank.poll (0.02f), "an idle bank changes nothing");

    bank.meter (3)->in.note (0.5f, 0.25f);
    bank.meter (3)->out.note (2.0f, 0.0f);
    check (bank.poll (0.02f), "a peak changes the bank");

    const BlockView& view = bank.view (3);
    check (near (view.in.traces[0].levelDb, -6.02f) && near (view.in.traces[1].levelDb, -12.04f),
           "the view holds each channel's level");
    check (! view.in.clipped && view.out.clipped && view.out.clips[0] && ! view.out.clips[1],
           "only the left output clipped");
    bank.meter (3)->out.note (0.0f, 1.0f);
    check (bank.poll (0.02f) && view.out.clips[0] && view.out.clips[1],
           "the right lamp can latch while the left one stays lit");
    check (bank.view (2).out.traces[0].levelDb == kMeterSilenceDb, "other slots are untouched");

    bank.meter (MeterBank::kMaster)->out.note (1.5f, 0.0f);
    bank.poll (0.02f);
    check (bank.view (MeterBank::kMaster).out.clipped && ! bank.view (MeterBank::kMaster).in.clipped
               && ! bank.view (kBlockSlots - 1).out.clipped,
           "the master section has a slot of its own");

    check (meterFraction (kMeterHostFloorDb, kMeterHost) == 0.0f && meterFraction (0.0f, kMeterHost) < 1.0f
               && meterFraction (kMeterTopDb, kMeterHost) == 1.0f,
           "the host's scale runs from -96 dBFS to the top");

    bank.clear (3, MeterBank::kOut);
    check (! bank.view (3).out.clipped && ! bank.meter (3)->out.clipped(), "clearing a side clears its latch");
    check (bank.view (3).in.traces[0].levelDb > kMeterSilenceDb, "and keeps its level");

    bank.meter (3)->in.note (1.0f, 0.0f);
    bank.poll (0.02f);
    bank.reset (3);
    check (! bank.view (3).in.clipped && bank.view (3).in.traces[0].levelDb == kMeterSilenceDb
               && ! bank.meter (3)->in.clipped(),
           "a reset clears the slot's latches and traces");
}
} // namespace

int main()
{
    std::printf ("Level meters\n");
    testScale();
    testSide();
    testTrace();
    testBank();

    std::printf ("%s\n", failures == 0 ? "level_meter_test: PASS" : "level_meter_test: FAIL");
    return failures == 0 ? 0 : 1;
}
