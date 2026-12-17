/* The free-running modulation sources behind the effects' align calls
 * (dp4_<effect>_align), which put an effect's LFOs where `seconds` of device time from
 * the rest state leave them. For effect sources, not for hosts.
 *
 * Every call runs in bounded time whatever the position (under 15 microseconds on a 3 GHz
 * core; tests/test_align.c asserts 50) and is a pure function of the config and the
 * position: no state, no allocation, no libm, only IEEE + - * and /, so the same position
 * always gives the same words.
 *
 * Exact words, from closed forms: the wrapping accumulators (the PitchShift-DDL's ramps and
 * the hold clocks), the frame a hold clock last fired on, and the rotor's DIFF word.
 *
 * Words that follow a rule, which is not the stepped run but stays near it:
 * - An LFO pair (x += k*y, y -= k*x on saturating 24-bit adds and truncating products) has
 *   no closed form. It is placed on the circle the real-valued map turns through, at the
 *   exact angle the rotation turns by per frame (kept in 64-bit turns, so n frames is n
 *   times a step) from the pair's start angle, about the centre (0.5/a, 0.5/a), a = k / 2^23,
 *   where the truncation of the program's words holds the stepped pair. The leapfrog pair
 *   (y takes the new x) keeps its radius in its invariant coordinates; the euler pair (y
 *   takes the old x) grows by sqrt(1 + a^2) a frame until the rails hold it. The stepped
 *   pair drifts from the rule only through that truncation: at 10 s by 0.02 rad at the
 *   slowest rate (0.003 Hz) and 1e-3 rad from 0.3 Hz up; at 1 hour by about 3 rad at
 *   0.003 Hz, 0.3 rad at 0.3 Hz and 0.02 rad at 8 Hz. An euler pair that starts on the
 *   rail and turns faster than 0.02 rad a frame saturates chaotically and keeps no angle.
 * - A hold clock's held words are the pair's rule values at the frame it last fired on. Its
 *   smoothed words come from running the clock, the pair's rule values and the program's own
 *   smoother over the last DP4_LFO_WINDOW frames from the smoother's fixed point.
 * - The rotor's motor speed is the one-pole glide in closed form less the mean truncation
 *   loss, with its stall points as limits, and the pair's angle is the sum of the rates it
 *   passes through.
 *
 * Positions past DP4_LFO_SECONDS_MAX align as that position.
 */
#ifndef DP4_LFO_H
#define DP4_LFO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The longest song position an align call places the LFOs at. */
#define DP4_LFO_SECONDS_MAX 14400.0

/* Frames of smoothing history an align call replays for a one-pole smoother. */
#define DP4_LFO_WINDOW 1024u

/* round(seconds * device rate) frames; 0 for a NaN, an infinity or a time below zero. */
uint64_t dp4_lfo_frames(double seconds);

/* The multiplier's MACH for one product: bits 47..24 of c * d << 1, which every DP/4
 * program runs at (SIGREG $ffffff). */
int32_t dp4_lfo_product(int32_t c, int32_t d);

/* ASL8 of a word, saturating, and DIFF: $7fffff less the word. */
int32_t dp4_lfo_asl8(int32_t word);
int32_t dp4_lfo_diff(int32_t word);

/* The CMR a skippable instruction sees after `MOV word > CMR`. */
uint8_t dp4_lfo_skip_mask(int32_t word);

/* Whether a skippable instruction runs after a CMP whose flags are those of
 * minuend - subtrahend, with the CMR `MOV cmr_word > CMR` wrote. */
bool dp4_lfo_runs_after_cmp(int32_t minuend, int32_t subtrahend, int32_t cmr_word);

/* start + step * frames on 24 bits, the sum of an ADDU accumulator; start itself for no
 * frames. */
int32_t dp4_lfo_ramp(int32_t start, int32_t step, uint64_t frames);

/* The last frame in 1..frames on which a hold clock fires, 0 for none. The clock adds `step`
 * to `phase` each frame and fires when the skip test passes on the flags of that add under
 * the CMR it sees, `cmr_first` on frame 1 and `cmr` after. Closed form for the V-and-NOT
 * CMR $24, which every program loads; any other CMR after frame 1 never fires. */
uint64_t dp4_lfo_last_fire(int32_t phase, int32_t step, uint8_t cmr_first, uint8_t cmr,
                           uint64_t frames);

/* A pair at its rest words and its rate word. */
typedef struct {
  int32_t x, y, k;
} dp4_lfo_circle;

/* The pairs' words after `frames` frames; nothing changes for none. y takes the new x in
 * dp4_lfo_leapfrog and the old x in dp4_lfo_euler. */
void dp4_lfo_leapfrog(dp4_lfo_circle *circle, size_t count, uint64_t frames);
void dp4_lfo_euler(dp4_lfo_circle *circle, size_t count, uint64_t frames);

/* The rotating speaker's rotor: a euler pair whose rate is the product of `scale` and a
 * motor speed that glides one-pole toward `target` (speed = target_in * target + inertia *
 * speed), the rate in `circle.k` being the one the first frame runs. */
typedef struct {
  dp4_lfo_circle circle;
  int32_t speed;
  int32_t target_in, target, inertia;
  int32_t scale;
} dp4_lfo_rotor;

void dp4_lfo_rotor_align(dp4_lfo_rotor *rotor, uint64_t frames);

/* A pair with a sample-and-hold clock: `phase` adds `step` each frame and the skip test on
 * the flags of that add decides whether `held` takes x; `smooth` is a one-pole filter of
 * `held` (smooth_in * held + smooth_fb * smooth), or follows x when `follow`. The clock sees
 * `cmr_first` on the first frame and `cmr` afterwards. `leapfrog` selects the pair's kind.
 * `both` is the vibrato's variant: y is held too (as it was before the frame's step) and
 * both smoothers read the held words of their own frame. */
typedef struct {
  dp4_lfo_circle circle;
  bool leapfrog, both, follow;
  int32_t phase, step;
  int32_t held, smooth, held_y, smooth_y;
  int32_t smooth_in, smooth_fb;
  uint8_t cmr_first, cmr;
} dp4_lfo_hold;

void dp4_lfo_hold_align(dp4_lfo_hold *hold, uint64_t frames);

#ifdef __cplusplus
}
#endif

#endif /* DP4_LFO_H */
