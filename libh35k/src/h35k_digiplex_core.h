/* Shared six-line modulated-delay core for Long Digiplex (109), Dual Digiplex
 * (110) and Swept Combs (105); Swept Reverb (106) takes its glide generator.
 */
#ifndef H35K_DIGIPLEX_CORE_H
#define H35K_DIGIPLEX_CORE_H

#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_DIGIPLEX_CORE_LINES = 6,
  H35K_DIGIPLEX_CORE_DELAY_WORDS = 0x10000,
  H35K_DIGIPLEX_CORE_RNG_A_REST = 0x11,
  H35K_DIGIPLEX_CORE_RNG_B_REST = 0x0D,
  H35K_DIGIPLEX_CORE_SWEEP_STEPS = 100,
  H35K_DIGIPLEX_CORE_SWEEP_WINDOW = 1 << 21
};

typedef struct {
  int16_t gain_r[H35K_DIGIPLEX_CORE_LINES];
  int16_t gain_l[H35K_DIGIPLEX_CORE_LINES];
  int16_t feedback[H35K_DIGIPLEX_CORE_LINES];
  uint16_t line_offset[H35K_DIGIPLEX_CORE_LINES]; /* [0] is always 0 */
  int16_t rate[H35K_DIGIPLEX_CORE_LINES];
  int16_t base_delay[H35K_DIGIPLEX_CORE_LINES];
  int16_t depth[H35K_DIGIPLEX_CORE_LINES];
  int16_t target[H35K_DIGIPLEX_CORE_LINES];
  int16_t init_current[H35K_DIGIPLEX_CORE_LINES];
  int16_t input_mono;
  int16_t repeat_flag; /* 0 = hold/repeat, -1 = normal mixed input */
} h35k_digiplex_core_params;

typedef struct {
  int16_t delay[H35K_DIGIPLEX_CORE_DELAY_WORDS];
  uint16_t write_pos;
  uint16_t write_addr[H35K_DIGIPLEX_CORE_LINES];
  uint16_t read_addr[H35K_DIGIPLEX_CORE_LINES];
  int16_t line_cur[H35K_DIGIPLEX_CORE_LINES];
  int16_t line_target[H35K_DIGIPLEX_CORE_LINES];
  int16_t line_frac[H35K_DIGIPLEX_CORE_LINES];
  int16_t bank1_frac[3];
  int16_t bank2_frac[3];
  int16_t bank1_tap_cur[3];
  int16_t bank1_tap_prev[3];
  int16_t bank1_write[3];
  int16_t bank2_write[3];
  int16_t bank2_mix[2];
  int16_t in_l_prev;
  int16_t bank2_in_prev;
  int16_t rng_a;
  int16_t rng_b;
  uint8_t phase;
  uint8_t repeat_hold;
} h35k_digiplex_core_state;

/* One step of the two-word additive generator that scatters the glides, and `steps`
 * of them at once. */
void h35k_digiplex_core_step_rng(int16_t *rng_a, int16_t *rng_b);
void h35k_digiplex_core_jump_rng(int16_t *rng_a, int16_t *rng_b, uint64_t steps);

/* Moves the six glide lines on by whole three-frame cycles in one jump, as many as
 * `cycles` allows without a line meeting its target: every line either moves toward
 * a target above or below it, or rests on a target a retarget leaves as it is (depth
 * 0). Returns the cycles taken, 0 when a line needs its retarget first, and in
 * `rng_ups` how many of the lines in `rng_lines` (a bit per line) move up in a cycle.
 * `retarget_clears_frac` is set where a retarget clears a line's fraction. Positions,
 * targets and rates are non-negative, as the setup windows keep them. */
uint64_t h35k_digiplex_core_glide_skip(int16_t cur[6], int16_t frac[6], const int16_t target[6],
                                       const int16_t rate[6], const int16_t depth[6],
                                       const int16_t base[6], int retarget_clears_frac,
                                       unsigned rng_lines, uint64_t cycles, unsigned *rng_ups);

void h35k_digiplex_core_state_init(h35k_digiplex_core_state *state,
                                   const h35k_digiplex_core_params *params);

void h35k_digiplex_core_process_frame(h35k_digiplex_core_state *state,
                                      const h35k_digiplex_core_params *params,
                                      const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* One line's delay send ($1B80): a glide to `word` at `glide_rate`, or with
 * `glide_off` a jump there. Returns 1 for a glide. */
int h35k_digiplex_core_send_delay(h35k_digiplex_core_state *state,
                                  h35k_digiplex_core_params *params, unsigned line, int16_t word,
                                  int16_t glide_rate, int glide_off);

/* The steps of a jump to a song position in a sweep generator, which the effect that
 * owns the generator supplies (a three-frame cycle moves each line once):
 *   rest    the lines and random words at the rest state
 *   anchor  a canonical state `cycles` cycles in: every line at rest on its base delay,
 *           the random words as the rest state's after `cycles` cycles
 *   frame   one frame of a cycle
 *   skip    jumps up to `cycles` cycles in which no line retargets, returns how many,
 *           0 when a line retargets first
 *   idle    the random words past `cycles` cycles and `frames` frames the lines skip */
typedef struct {
  void (*rest)(const void *context);
  void (*anchor)(const void *context, uint64_t cycles);
  void (*frame)(const void *context, unsigned phase);
  uint64_t (*skip)(const void *context, uint64_t cycles);
  void (*idle)(const void *context, uint64_t cycles, unsigned frames);
} h35k_digiplex_core_sweeper;

/* Puts a sweep generator where it stands `frames` from its rest state, in at most
 * 2 * H35K_DIGIPLEX_CORE_SWEEP_STEPS steps whatever `frames` is.
 *
 * A line draws its next target when it reaches its last, so the times of the draws
 * depend on all the draws before and no closed form or period reaches a late position.
 * The call steps the generator from the rest state, jumping the stretches between
 * retargets, for H35K_DIGIPLEX_CORE_SWEEP_STEPS steps: a position reached that way is
 * exact (every position up to 3 * H35K_DIGIPLEX_CORE_SWEEP_STEPS frames, and any for
 * lines that retarget rarely). For a later one it steps the same way from a canonical
 * state min(H35K_DIGIPLEX_CORE_SWEEP_WINDOW, cycles / 2) cycles before the position
 * and a run that still falls short stops where it is. The lines are then on a target and
 * a position they can reach and the random words are the generator's at the position.
 * The result depends on the position and the config alone. */
void h35k_digiplex_core_sweep(const h35k_digiplex_core_sweeper *sweeper, const void *context,
                              uint64_t frames);

/* The glide generator of Swept Combs: the sweep above on the rest state of `params`, and
 * the three-frame phase with it. The random words follow the lines, so they are exact
 * only as far as the lines are; the phase always is. */
void h35k_digiplex_core_align(h35k_digiplex_core_state *state,
                              const h35k_digiplex_core_params *params, uint64_t frames);

#endif /* H35K_DIGIPLEX_CORE_H */
