#include "format_checks.h"

int main()
{
    check (shows ("ifx_reverb", "reverb_level", 46, "0.0 dB")
               && shows ("ifx_reverb", "reverb_level", 58, "+6.0 dB")
               && shows ("ifx_reverb", "reverb_level", 18, "-14 dB")
               && shows ("ifx_reverb", "reverb_level", 19, "-13.5 dB"),
           "Intellifex +6 dB levels read as the device shows them");
    check (shows ("ifx_delay", "level1", 0, "-inf dB") && shows ("ifx_delay", "level1", 1, "-48 dB")
               && shows ("ifx_delay", "level1", 58, "0.0 dB"),
           "Intellifex 0 dB levels read as the device shows them");
    check (shows ("ifx_reverb", "hush_threshold", 8, "-68 dB"), "thresholds fall in 3 dB steps from -92 dB");
    check (shows ("ifx_reverb", "hush_release", 9, "800 ms"), "Hush release is the device's table");
    check (shows ("ifx_delay", "ducker_release", 19, "9.0 s"), "the ducker release is the device's table");
    check (shows ("ifx_delay", "pan1", 25, "<25") && shows ("ifx_delay", "pan1", 50, "<50>")
               && shows ("ifx_delay", "pan1", 75, "75>"),
           "pans point to the louder side");
    check (shows ("ifx_pitch", "pitch1", 85, "-700 cents") && shows ("ifx_pitch", "pitch1", 180, "+1200 cents")
               && shows ("ifx_pitch", "pitch1", 120, "0 cents"),
           "pitch is in 20-cent steps around 120");
    check (shows ("ifx_pitch", "fine4", 36, "+16 cents"), "fine pitch is in cents around 20");
    check (shows ("ifx_chorus8", "delay1", 5, "10 ms"), "voice delays are 2 ms steps");
    check (shows ("ifx_delay", "time1", 75, "375 ms", 0) && shows ("ifx_delay", "time1", 75, "750 ms", 2),
           "delay times double in 2-Tap");

    check (reads ("ifx_delay", "pan1", "<25", 25) && reads ("ifx_delay", "pan2", "75>", 75), "pans read with arrows");
    check (reads ("ifx_delay", "level1", "-INF", 0), "-inf reads case-insensitively");
    check (reads ("ifx_delay", "time1", "750 ms", 75, 2), "a 2-Tap delay time reads in 10 ms steps");

    return failures == 0 ? 0 : 1;
}
