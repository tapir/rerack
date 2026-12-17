/* Eventide H3500 Reverse Shift, algorithm 104 (manual pages 54-55): dual
 * reverse-playback variable-rate pitch shifters on a shared 64 K-word mono
 * delay line, with independent reverse grain lengths up to 1,400 ms, sustain
 * freeze and variable-rate D/A resampling through h35k_da.
 */
#ifndef H35K_REVERSESHIFT_H
#define H35K_REVERSESHIFT_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_shift_core.h"

enum {
  H35K_REVERSESHIFT_LEFT_MIX = 0,
  H35K_REVERSESHIFT_RIGHT_MIX,
  H35K_REVERSESHIFT_LEFT_FEEDBACK,
  H35K_REVERSESHIFT_RIGHT_FEEDBACK,
  H35K_REVERSESHIFT_LEFT_PITCH,
  H35K_REVERSESHIFT_LEFT_LENGTH,
  H35K_REVERSESHIFT_RIGHT_PITCH,
  H35K_REVERSESHIFT_RIGHT_LENGTH,
  H35K_REVERSESHIFT_SUSTAIN,
  H35K_REVERSESHIFT_KNOBS
};

typedef struct {
  h35k_shift_core_config core;
} h35k_reverseshift_config;

typedef struct {
  h35k_shift_core_state core;
} h35k_reverseshift_state;

void h35k_reverseshift_state_init(h35k_reverseshift_state *state,
                                  const h35k_reverseshift_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_reverseshift_process_conversions(
    h35k_reverseshift_state *state, const h35k_reverseshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_reverseshift_process_split(h35k_reverseshift_state *state,
                                     const h35k_reverseshift_config *config, const int16_t *in_l,
                                     const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                     size_t frames);

void h35k_reverseshift_process_f32(h35k_reverseshift_state *state,
                                   const h35k_reverseshift_config *config, const float *in_l,
                                   const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_reverseshift_process_interleaved(h35k_reverseshift_state *state,
                                           const h35k_reverseshift_config *config,
                                           const int16_t *in, int16_t *out, size_t frames);

void h35k_reverseshift_process_frame(h35k_reverseshift_state *state,
                                     const h35k_reverseshift_config *config,
                                     const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_REVERSESHIFT_H */
