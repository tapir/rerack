// The tempo every block runs at under each BPM Source, the Own BPM a block keeps, and the beats
// the manual tempo counts.
#include "BlockTempo.h"
#include "ManualBeats.h"
#include "ParamLayout.h"

#include <cmath>
#include <cstdio>
#include <limits>

namespace
{
constexpr double kHostRate = 48000.0;

int failures = 0;

void check (bool condition, const char* label)
{
    if (! condition)
    {
        std::printf ("  [FAIL] %s\n", label);
        ++failures;
    }
}

bool near (double a, double b) { return std::abs (a - b) < 1.0e-9; }

// The tempo every block follows, from BPM Source and the host's tempo.
void testSource()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();

    check (blockBpm (true, 90.0, 97.25) == 90.0,
           "Manual BPM drives the blocks while BPM Source says Manual");
    check (blockBpm (false, 90.0, 97.25) == 97.25,
           "the host's tempo drives them, unrounded, while it gives one");
    check (blockBpm (false, 90.0, nan) == 90.0 && blockBpm (false, 90.0, 0.0) == 90.0
               && blockBpm (false, 90.0, -60.0) == 90.0,
           "and Manual BPM drives them while the host gives none");
}

// A block follows the rack's tempo until it keeps one of its own, and an Own BPM is a number in
// the 20 to 300 window, fractions kept.
void testBlockTempo()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();

    BlockTempos tempos;
    check (! tempos.at (0).own, "a block follows by default");

    const double rack = blockBpm (false, 97.4, nan);
    check (tempoOf (tempos.at (0), rack) == rack && rack == 97.4,
           "a following block runs at the tempo the top bar sets");

    tempos.set (0, BlockTempo { true, 53.5 });
    check (tempoOf (tempos.at (0), rack) == 53.5, "an Own BPM wins over the rack's");
    check (beatMsOf (tempoOf (tempos.at (0), rack)) == beatMsOf (53.5),
           "and is the beat its tempo effects run on");

    tempos.set (0, BlockTempo { true, 10.0 });
    check (tempoOf (tempos.at (0), rack) == kBpmMin, "an Own BPM below the window holds at 20");
    tempos.set (0, BlockTempo { true, 500.0 });
    check (tempoOf (tempos.at (0), rack) == kBpmMax, "and one above it holds at 300");

    tempos.set (0, BlockTempo {});
    check (! tempos.at (0).own && tempoOf (tempos.at (0), rack) == rack,
           "Follow takes the rack's tempo again");

    tempos.set (1, BlockTempo { true, 90.0 });
    check (tempoOf (tempos.at (0), rack) == rack && tempoOf (tempos.at (1), rack) == 90.0,
           "one block's Own BPM reaches no other block");
    tempos.set (2, BlockTempo { true, 97.25 });
    check (tempoOf (tempos.at (2), rack) == 97.25, "an Own BPM keeps its fraction");
}

void testManualBeats()
{
    const double nan = std::numeric_limits<double>::quiet_NaN();
    constexpr int kCall = 2048;
    const double step = (double) kCall / kHostRate;

    ManualBeats beats;
    double at = 100.0;
    check (near (beats.at (at, 90.0, kCall, kHostRate), 150.0),
           "the count starts as the project time at the manual tempo");

    at += step;
    check (near (beats.at (at, 90.0, kCall, kHostRate), at * 1.5), "and runs with it");

    at += step;
    const double carried = beats.at (at, 120.0, kCall, kHostRate);
    check (near (carried, at * 1.5), "a tempo change leaves the count where it stood");

    at += step;
    check (near (beats.at (at, 120.0, kCall, kHostRate), carried + step * 2.0),
           "and counts on at the new tempo");

    check (near (beats.at (4.0, 120.0, kCall, kHostRate), 8.0),
           "a jump of the project time counts from the song start again");

    beats.reset();
    check (near (beats.at (4.0 + step, 60.0, kCall, kHostRate), 4.0 + step),
           "and so does the start after a stop");

    check (std::isnan (beats.at (nan, 120.0, kCall, kHostRate))
               && std::isnan (beats.at (1.0, nan, kCall, kHostRate))
               && std::isnan (beats.at (1.0, 0.0, kCall, kHostRate)),
           "a host without a project time, or no tempo, gives no count");
    check (near (beats.at (1.0, 120.0, kCall, kHostRate), 2.0), "and the next count starts over");
}
} // namespace

int main()
{
    std::printf ("Tempo source\n");
    testSource();

    std::printf ("Block tempo\n");
    testBlockTempo();

    std::printf ("Manual beats\n");
    testManualBeats();

    std::printf ("%s\n", failures == 0 ? "tempo_test: PASS" : "tempo_test: FAIL");
    return failures == 0 ? 0 : 1;
}
