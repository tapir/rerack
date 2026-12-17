#include "format_checks.h"

int main()
{
    check (reads ("dp4_parametric_eq", "mid1_fc", "9876.5 Hz", 9876)
               && reads ("dp4_parametric_eq", "mid1_fc", "9876.6 Hz", 9877)
               && reads ("dp4_parametric_eq", "mid1_fc", "10000 Hz", 9999)
               && reads ("dp4_parametric_eq", "mid1_fc", "0 Hz", 100),
           "wide DP/4 knob ranges round to the nearest step, with ties rounded down");

    return failures == 0 ? 0 : 1;
}
