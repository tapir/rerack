#include "TapTempo.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
void check (bool ok, const char* what)
{
    if (! ok)
    {
        std::fprintf (stderr, "FAIL: %s\n", what);
        std::exit (1);
    }
}

bool near (double a, double b)
{
    return std::fabs (a - b) < 1e-9;
}
} // namespace

int main()
{
    {
        TapTempo tempo;
        check (tempo.tap (10.0) == 0.0, "the first tap has no tempo");
        check (near (tempo.tap (10.5), 120.0), "one interval of 0.5 s is 120 BPM");
        check (near (tempo.tap (11.0), 120.0), "two equal intervals");
    }

    {
        TapTempo tempo;
        tempo.tap (0.0);
        tempo.tap (1.0);
        tempo.tap (1.5);
        tempo.tap (2.0);
        check (near (tempo.tap (2.5), 60.0 * 4.0 / 2.5), "four intervals 1, 0.5, 0.5, 0.5 average");
        check (near (tempo.tap (3.0), 120.0), "the fifth interval pushes the first out");
        check (near (tempo.tap (3.5), 120.0), "the window keeps sliding");
    }

    {
        TapTempo tempo;
        tempo.tap (0.0);
        check (near (tempo.tap (2.0), 30.0), "a gap of exactly 2 s still counts");
        check (tempo.tap (4.5) == 0.0, "a gap over 2 s starts over");
        check (near (tempo.tap (5.0), 120.0), "the count restarts from the tap after the gap");
    }

    {
        TapTempo tempo;
        tempo.tap (1.0);
        check (tempo.tap (1.0) == 0.0, "a tap at the same time restarts");
        check (tempo.tap (0.5) == 0.0, "a tap before the last restarts");
        check (near (tempo.tap (1.0), 120.0), "and counting goes on from it");
    }

    std::printf ("tap_tempo_test: PASS\n");
    return 0;
}
