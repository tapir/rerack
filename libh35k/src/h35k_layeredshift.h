/* Eventide H3500 Layered Shift, algorithm 101 (manual pages 48-49): two
 * variable-rate pitch shifters reading one shared 64 K-word mono delay line,
 * with independent delays up to 1,000 ms, pitch-tracked splicing, sustain
 * freeze and variable-rate D/A resampling through h35k_da.
 */
#ifndef H35K_LAYEREDSHIFT_H
#define H35K_LAYEREDSHIFT_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_shift_core.h"

enum {
  H35K_LAYEREDSHIFT_LEFT_MIX = 0,
  H35K_LAYEREDSHIFT_RIGHT_MIX,
  H35K_LAYEREDSHIFT_LEFT_FEEDBACK,
  H35K_LAYEREDSHIFT_RIGHT_FEEDBACK,
  H35K_LAYEREDSHIFT_LEFT_PITCH,
  H35K_LAYEREDSHIFT_LEFT_DELAY,
  H35K_LAYEREDSHIFT_RIGHT_PITCH,
  H35K_LAYEREDSHIFT_RIGHT_DELAY,
  H35K_LAYEREDSHIFT_LOW_NOTE,
  H35K_LAYEREDSHIFT_HIGH_NOTE,
  H35K_LAYEREDSHIFT_SOURCE,
  H35K_LAYEREDSHIFT_SUSTAIN,
  H35K_LAYEREDSHIFT_KNOBS
};

typedef struct {
  h35k_shift_core_config core;
} h35k_layeredshift_config;

typedef struct {
  h35k_shift_core_state core;
} h35k_layeredshift_state;

void h35k_layeredshift_state_init(h35k_layeredshift_state *state,
                                  const h35k_layeredshift_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_layeredshift_process_conversions(
    h35k_layeredshift_state *state, const h35k_layeredshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_layeredshift_process_split(h35k_layeredshift_state *state,
                                     const h35k_layeredshift_config *config, const int16_t *in_l,
                                     const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                     size_t frames);

void h35k_layeredshift_process_f32(h35k_layeredshift_state *state,
                                   const h35k_layeredshift_config *config, const float *in_l,
                                   const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_layeredshift_process_interleaved(h35k_layeredshift_state *state,
                                           const h35k_layeredshift_config *config,
                                           const int16_t *in, int16_t *out, size_t frames);

void h35k_layeredshift_process_frame(h35k_layeredshift_state *state,
                                     const h35k_layeredshift_config *config,
                                     const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_LAYEREDSHIFT_H */
