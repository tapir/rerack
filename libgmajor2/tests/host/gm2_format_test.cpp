#include "format_checks.h"

int main()
{
    check (shows ("autowah", "speed", 0, "0.050 Hz"), "slow speeds show three decimals");
    check (shows ("autowah", "speed", 160, "5.00 Hz"), "speeds from 1 Hz show two decimals");
    check (shows ("vintunivibe", "speed_1", 37, "Stop"), "the univibe's lowest speed is Stop");
    check (shows ("tremolo", "hi_cut", 0, "20.0 Hz"), "cuts below 100 Hz show one decimal");
    check (shows ("tremolo", "hi_cut", 58, "15.89 kHz"), "cuts from 1 kHz show kHz");
    check (shows ("eq", "freq_1", 241, "Off"), "the EQ's top frequency is Off");
    check (shows ("gate", "threshold", -61, "Off"), "the gate's lowest threshold is Off");
    check (shows ("achorus", "delay", 140, "14.0 ms"), "advanced delays are tenths of a ms");
    check (shows ("reverb_hall", "decay", 25, "2.5 s"), "reverb decays are tenths of a second");
    check (shows ("wahwah", "out_level", -12, "-12 dB"), "levels are whole dB");

    check (reads ("tremolo", "hi_cut", "1.6 kHz", 38), "kHz is read as thousands of Hz");
    check (reads ("eq", "freq_1", "off", 241), "Off is read case-insensitively");
    check (reads ("vintunivibe", "speed_1", "STOP", 37), "Stop is read case-insensitively");
    check (reads ("wahwah", "mix", "200", 100), "values beyond the range clamp to it");

    return failures == 0 ? 0 : 1;
}
