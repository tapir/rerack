#include "format_checks.h"

int main()
{
    const char* const glideEffects[] = {
        "h35k_sweptcombs", "h35k_sweptreverb", "h35k_longdigiplex", "h35k_dualdigiplex"
    };
    for (const char* effect : glideEffects)
        check (shows (effect, "glide_enable", 0, "On") && reads (effect, "glide_enable", "Off", 1),
               effect);

    // The texts the H3500 shows on its "range=" line, with one more digit below C0.
    check (shows ("h35k_diatonicshift", "low_note", 12, "D2", 2)
               && shows ("h35k_diatonicshift", "low_note", 0, "D1", 2)
               && shows ("h35k_diatonicshift", "low_note", 46, "C5", 2),
           "Low Note spans D1 to C5 at High Note C6");
    check (shows ("h35k_stutter", "low_note", 0, "9.2 Hz", 0)
               && shows ("h35k_stutter", "low_note", 9, "15.4 Hz", 0)
               && shows ("h35k_stutter", "low_note", 10, "C0", 0)
               && shows ("h35k_stutter", "low_note", 11, "C0#", 0)
               && shows ("h35k_stutter", "low_note", 46, "C3", 0),
           "Low Note starts at 9.2 Hz at High Note C4, with names from C0");
    check (shows ("h35k_layeredshift", "low_note", 0, "D3", 4)
               && shows ("h35k_layeredshift", "low_note", 46, "C7", 4)
               && shows ("h35k_patchfactory", "low_note", 57, "B7", 4),
           "each High Note step moves Low Note up an octave");
    check (reads ("h35k_dualshift", "low_note", "d#2", 13, 2)
               && reads ("h35k_dualshift", "low_note", "D2#", 1, 3)
               && reads ("h35k_dualshift", "low_note", "C0", 0, 2)
               && reads ("h35k_dualshift", "low_note", "110 Hz", 31, 1),
           "Low Note reads note names either way round, clamps them and takes a frequency");
    check (shows ("h35k_patchfactory", "delay_1", 20870, "208.70 ms")
               && reads ("h35k_patchfactory", "delay_1", "208.7 ms", 20870),
           "Patch Factory's delays are hundredths of a millisecond");

    return failures == 0 ? 0 : 1;
}
