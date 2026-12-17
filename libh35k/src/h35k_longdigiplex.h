/* Eventide H3500 Long Digiplex, algorithm 109 (manual pages 71-72): one long
 * delay line with feedback, Repeat hold, and glided delay time on
 * h35k_digiplex_core.
 */
#ifndef H35K_LONGDIGIPLEX_H
#define H35K_LONGDIGIPLEX_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_digiplex_core.h"

enum {
  H35K_LONGDIGIPLEX_DELAY = 0,
  H35K_LONGDIGIPLEX_FEEDBACK,
  H35K_LONGDIGIPLEX_REPEAT,
  H35K_LONGDIGIPLEX_MIX,
  H35K_LONGDIGIPLEX_GLIDE_SPEED,
  H35K_LONGDIGIPLEX_GLIDE_ENABLE,
  H35K_LONGDIGIPLEX_KNOBS
};

typedef struct {
  h35k_digiplex_core_params core;
  int16_t raw[H35K_LONGDIGIPLEX_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_longdigiplex_config;

typedef struct {
  h35k_digiplex_core_state core;
  h35k_digiplex_core_params live;
  int16_t raw[H35K_LONGDIGIPLEX_KNOBS];
  uint16_t delay_ms[H35K_DIGIPLEX_CORE_LINES];
  int16_t glide_rate;
  uint8_t gliding;
} h35k_longdigiplex_state;

void h35k_longdigiplex_state_init(h35k_longdigiplex_state *state,
                                  const h35k_longdigiplex_config *config);

void h35k_longdigiplex_process_split(h35k_longdigiplex_state *state,
                                     const h35k_longdigiplex_config *config, const int16_t *in_l,
                                     const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                     size_t frames);

void h35k_longdigiplex_process_f32(h35k_longdigiplex_state *state,
                                   const h35k_longdigiplex_config *config, const float *in_l,
                                   const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_longdigiplex_process_interleaved(h35k_longdigiplex_state *state,
                                           const h35k_longdigiplex_config *config,
                                           const int16_t *in, int16_t *out, size_t frames);

void h35k_longdigiplex_process_frame(h35k_longdigiplex_state *state,
                                     const h35k_longdigiplex_config *config,
                                     const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_LONGDIGIPLEX_H */
