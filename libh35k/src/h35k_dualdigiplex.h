/* Eventide H3500 Dual Digiplex, algorithm 110 (manual pages 73-74): two
 * independent delay lines with feedback, Mix, Repeat hold and glided delay
 * times on h35k_digiplex_core.
 */
#ifndef H35K_DUALDIGIPLEX_H
#define H35K_DUALDIGIPLEX_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_digiplex_core.h"

enum {
  H35K_DUALDIGIPLEX_LEFT_DELAY = 0,
  H35K_DUALDIGIPLEX_RIGHT_DELAY,
  H35K_DUALDIGIPLEX_LEFT_FEEDBACK,
  H35K_DUALDIGIPLEX_RIGHT_FEEDBACK,
  H35K_DUALDIGIPLEX_LEFT_MIX,
  H35K_DUALDIGIPLEX_RIGHT_MIX,
  H35K_DUALDIGIPLEX_REPEAT,
  H35K_DUALDIGIPLEX_GLIDE_SPEED,
  H35K_DUALDIGIPLEX_GLIDE_ENABLE,
  H35K_DUALDIGIPLEX_INPUT_MODE,
  H35K_DUALDIGIPLEX_KNOBS
};

typedef struct {
  h35k_digiplex_core_params core;
  int16_t raw[H35K_DUALDIGIPLEX_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_dualdigiplex_config;

typedef struct {
  h35k_digiplex_core_state core;
  h35k_digiplex_core_params live;
  int16_t raw[H35K_DUALDIGIPLEX_KNOBS];
  uint16_t delay_ms[H35K_DIGIPLEX_CORE_LINES];
  int16_t glide_rate;
  uint8_t gliding;
} h35k_dualdigiplex_state;

void h35k_dualdigiplex_state_init(h35k_dualdigiplex_state *state,
                                  const h35k_dualdigiplex_config *config);

void h35k_dualdigiplex_process_split(h35k_dualdigiplex_state *state,
                                     const h35k_dualdigiplex_config *config, const int16_t *in_l,
                                     const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                     size_t frames);

void h35k_dualdigiplex_process_f32(h35k_dualdigiplex_state *state,
                                   const h35k_dualdigiplex_config *config, const float *in_l,
                                   const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_dualdigiplex_process_interleaved(h35k_dualdigiplex_state *state,
                                           const h35k_dualdigiplex_config *config,
                                           const int16_t *in, int16_t *out, size_t frames);

void h35k_dualdigiplex_process_frame(h35k_dualdigiplex_state *state,
                                     const h35k_dualdigiplex_config *config,
                                     const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_DUALDIGIPLEX_H */
