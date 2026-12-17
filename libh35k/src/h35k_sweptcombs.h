/* Eventide H3500 Swept Combs, algorithm 105 (manual pages 56-59): six parallel
 * swept comb delay lines with per-line rate, depth, delay, feedback, pan and
 * level plus glide-pause sweep control on h35k_digiplex_core.
 */
#ifndef H35K_SWEPTCOMBS_H
#define H35K_SWEPTCOMBS_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_digiplex_core.h"
#include "h35k_digiplex_design.h"

enum {
  H35K_SWEPTCOMBS_M_DELAY = 0,
  H35K_SWEPTCOMBS_M_RATE,
  H35K_SWEPTCOMBS_M_DEPTH,
  H35K_SWEPTCOMBS_M_FDBACK,
  H35K_SWEPTCOMBS_IMAGE,
  H35K_SWEPTCOMBS_REPEAT,
  H35K_SWEPTCOMBS_MIX,
  H35K_SWEPTCOMBS_GLIDE_SPEED,
  H35K_SWEPTCOMBS_GLIDE_ENABLE,
  H35K_SWEPTCOMBS_STEREO,
  H35K_SWEPTCOMBS_RATE1,
  H35K_SWEPTCOMBS_RATE2,
  H35K_SWEPTCOMBS_RATE3,
  H35K_SWEPTCOMBS_RATE4,
  H35K_SWEPTCOMBS_RATE5,
  H35K_SWEPTCOMBS_RATE6,
  H35K_SWEPTCOMBS_DEPTH1,
  H35K_SWEPTCOMBS_DEPTH2,
  H35K_SWEPTCOMBS_DEPTH3,
  H35K_SWEPTCOMBS_DEPTH4,
  H35K_SWEPTCOMBS_DEPTH5,
  H35K_SWEPTCOMBS_DEPTH6,
  H35K_SWEPTCOMBS_DELAY1,
  H35K_SWEPTCOMBS_DELAY2,
  H35K_SWEPTCOMBS_DELAY3,
  H35K_SWEPTCOMBS_DELAY4,
  H35K_SWEPTCOMBS_DELAY5,
  H35K_SWEPTCOMBS_DELAY6,
  H35K_SWEPTCOMBS_FDBACK1,
  H35K_SWEPTCOMBS_FDBACK2,
  H35K_SWEPTCOMBS_FDBACK3,
  H35K_SWEPTCOMBS_FDBACK4,
  H35K_SWEPTCOMBS_FDBACK5,
  H35K_SWEPTCOMBS_FDBACK6,
  H35K_SWEPTCOMBS_PAN1,
  H35K_SWEPTCOMBS_PAN2,
  H35K_SWEPTCOMBS_PAN3,
  H35K_SWEPTCOMBS_PAN4,
  H35K_SWEPTCOMBS_PAN5,
  H35K_SWEPTCOMBS_PAN6,
  H35K_SWEPTCOMBS_LEVEL1,
  H35K_SWEPTCOMBS_LEVEL2,
  H35K_SWEPTCOMBS_LEVEL3,
  H35K_SWEPTCOMBS_LEVEL4,
  H35K_SWEPTCOMBS_LEVEL5,
  H35K_SWEPTCOMBS_LEVEL6,
  H35K_SWEPTCOMBS_KNOBS
};

typedef struct {
  h35k_digiplex_core_params core;
  h35k_digiplex_design_sweep sweep;
  int16_t raw[H35K_SWEPTCOMBS_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_sweptcombs_config;

typedef struct {
  h35k_digiplex_core_state core;
  h35k_digiplex_core_params live;
  h35k_digiplex_design_sweep sweep;
  int16_t raw[H35K_SWEPTCOMBS_KNOBS];
  uint8_t tick_phase;
} h35k_sweptcombs_state;

/* One knob turn as the firmware's edit routine applies it; setup and the frame function share it.
 * `target` are the lines' glide targets, `current` their positions, which a jump sets. */
void h35k_sweptcombs_apply_knob(h35k_digiplex_core_params *params,
                                h35k_digiplex_design_sweep *sweep,
                                int16_t raw[H35K_SWEPTCOMBS_KNOBS], unsigned knob, int16_t value,
                                int16_t target[6], int16_t current[6]);

void h35k_sweptcombs_state_init(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config);

void h35k_sweptcombs_process_split(h35k_sweptcombs_state *state,
                                   const h35k_sweptcombs_config *config, const int16_t *in_l,
                                   const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                   size_t frames);

void h35k_sweptcombs_process_f32(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config,
                                 const float *in_l, const float *in_r, float *out_l, float *out_r,
                                 size_t frames);

void h35k_sweptcombs_process_interleaved(h35k_sweptcombs_state *state,
                                         const h35k_sweptcombs_config *config, const int16_t *in,
                                         int16_t *out, size_t frames);

void h35k_sweptcombs_process_frame(h35k_sweptcombs_state *state,
                                   const h35k_sweptcombs_config *config,
                                   const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the six random glide sweeps where they stand `seconds` from the rest state
 * (h35k_align.h) in bounded time, and the three-frame and timekeeper phases with them. The
 * lines and the random words are exact up to 3 * H35K_DIGIPLEX_CORE_SWEEP_STEPS frames and
 * for as long as the lines retarget rarely; beyond that they follow the rule of
 * h35k_digiplex_core_sweep. */
void h35k_sweptcombs_align(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config,
                           double seconds);

#endif /* H35K_SWEPTCOMBS_H */
