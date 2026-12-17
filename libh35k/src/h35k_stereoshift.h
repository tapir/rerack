/* Eventide H3500 Stereo Shift, algorithm 103 (manual pages 52-53): phase-locked
 * stereo pitch shifter on two 32 K-word delay halves clocked by one shared
 * variable-rate synthesizer (rate mode 1), with stereo pitch-tracked splicing
 * ($0212) and resampling through h35k_da.
 */
#ifndef H35K_STEREOSHIFT_H
#define H35K_STEREOSHIFT_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_shift_core.h"

enum {
  H35K_STEREOSHIFT_MIX = 0,
  H35K_STEREOSHIFT_FEEDBACK,
  H35K_STEREOSHIFT_PITCH,
  H35K_STEREOSHIFT_DELAY,
  H35K_STEREOSHIFT_LOW_NOTE,
  H35K_STEREOSHIFT_HIGH_NOTE,
  H35K_STEREOSHIFT_SOURCE,
  H35K_STEREOSHIFT_DEGLITCH_MODE,
  H35K_STEREOSHIFT_KNOBS
};

typedef struct {
  h35k_shift_core_config core;
} h35k_stereoshift_config;

typedef struct {
  h35k_shift_core_state core;
} h35k_stereoshift_state;

void h35k_stereoshift_state_init(h35k_stereoshift_state *state,
                                 const h35k_stereoshift_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_stereoshift_process_conversions(
    h35k_stereoshift_state *state, const h35k_stereoshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_stereoshift_process_split(h35k_stereoshift_state *state,
                                    const h35k_stereoshift_config *config, const int16_t *in_l,
                                    const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                    size_t frames);

void h35k_stereoshift_process_f32(h35k_stereoshift_state *state,
                                  const h35k_stereoshift_config *config, const float *in_l,
                                  const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_stereoshift_process_interleaved(h35k_stereoshift_state *state,
                                          const h35k_stereoshift_config *config, const int16_t *in,
                                          int16_t *out, size_t frames);

void h35k_stereoshift_process_frame(h35k_stereoshift_state *state,
                                    const h35k_stereoshift_config *config,
                                    const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_STEREOSHIFT_H */
