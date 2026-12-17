/* What the align calls of the effects with a free-running modulation source share:
 * the frame count of a time of device time, and the jump ahead of the word pair the
 * firmware's Fibonacci noise sources and the Digiplex glide generator step.
 *
 * An effect's h35k_X_align(state, config, seconds) sets every free-running modulation
 * phase of effect X to the value it holds h35k_align_frames(seconds) frames after the
 * rest state of config, with the config unchanged and silence in, and the sub-block
 * position (loop slot, three- or six-frame phase, timekeeper phase) with it. Song time
 * 0 is the rest state. Everything else in the state keeps its contents.
 *
 * A call takes bounded time, microseconds, whatever the time. Closed forms and jumps over
 * the stretches between turns make it exact for every source but one: the random glide
 * sweeps of Swept Combs and Swept Reverb, whose retarget times follow from each other,
 * are exact up to a position and follow a rule beyond it (h35k_digiplex_core.h).
 *
 * What the signal adds to a phase is not replayed: mod factory's LFO and detuner
 * modulation inputs move their phases at the set rate alone, and a one-shot or
 * up-and-down LFO holds the end of a ramp nothing retriggered. The words derived from a
 * phase (an LFO's output, a filter coefficient, a delay address) catch up within a few
 * frames of the next process call.
 */
#ifndef H35K_ALIGN_H
#define H35K_ALIGN_H

#include <stdint.h>

/* The largest frame count an align call works with, 2^32 (27 hours): a longer time is
 * held at it. */
#define H35K_ALIGN_FRAMES_MAX (UINT64_C(1) << 32)

/* round(seconds * H35K_DEVICE_RATE) frames; 0 for a time that is negative or not
 * finite, H35K_ALIGN_FRAMES_MAX for one beyond it. */
uint64_t h35k_align_frames(double seconds);

/* `steps` steps of the recurrence first += second, second += first on 16-bit words,
 * in O(log steps). */
void h35k_align_fibonacci(uint16_t *first, uint16_t *second, uint64_t steps);

#endif /* H35K_ALIGN_H */
