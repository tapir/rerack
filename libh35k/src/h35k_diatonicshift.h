/* Eventide H3500 Diatonic Shift, algorithm 100 (manual pages 45-47): dual
 * pitch-tracked diatonic harmonizer on a shared 64 K-word mono delay line,
 * tracking input pitch ($0312), mapping detected notes into the selected key,
 * harmony voices or user scales with optional pitch quantization ($1EB7), and
 * resampling both variable-rate channels through h35k_da.
 */
#ifndef H35K_DIATONICSHIFT_H
#define H35K_DIATONICSHIFT_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_shift_core.h"

enum {
  H35K_DIATONICSHIFT_LEFT_MIX = 0,
  H35K_DIATONICSHIFT_RIGHT_MIX,
  H35K_DIATONICSHIFT_LEFT_FEEDBACK,
  H35K_DIATONICSHIFT_RIGHT_FEEDBACK,
  H35K_DIATONICSHIFT_KEY,
  H35K_DIATONICSHIFT_LEFT_VOICE,
  H35K_DIATONICSHIFT_RIGHT_VOICE,
  H35K_DIATONICSHIFT_DELAY,
  H35K_DIATONICSHIFT_LOW_NOTE,
  H35K_DIATONICSHIFT_HIGH_NOTE,
  H35K_DIATONICSHIFT_SOURCE,
  H35K_DIATONICSHIFT_SCALE_1_C,
  H35K_DIATONICSHIFT_SCALE_1_DB,
  H35K_DIATONICSHIFT_SCALE_1_D,
  H35K_DIATONICSHIFT_SCALE_1_EB,
  H35K_DIATONICSHIFT_SCALE_1_E,
  H35K_DIATONICSHIFT_SCALE_1_F,
  H35K_DIATONICSHIFT_SCALE_1_GB,
  H35K_DIATONICSHIFT_SCALE_1_G,
  H35K_DIATONICSHIFT_SCALE_1_AB,
  H35K_DIATONICSHIFT_SCALE_1_A,
  H35K_DIATONICSHIFT_SCALE_1_BB,
  H35K_DIATONICSHIFT_SCALE_1_B,
  H35K_DIATONICSHIFT_SCALE_2_C,
  H35K_DIATONICSHIFT_SCALE_2_DB,
  H35K_DIATONICSHIFT_SCALE_2_D,
  H35K_DIATONICSHIFT_SCALE_2_EB,
  H35K_DIATONICSHIFT_SCALE_2_E,
  H35K_DIATONICSHIFT_SCALE_2_F,
  H35K_DIATONICSHIFT_SCALE_2_GB,
  H35K_DIATONICSHIFT_SCALE_2_G,
  H35K_DIATONICSHIFT_SCALE_2_AB,
  H35K_DIATONICSHIFT_SCALE_2_A,
  H35K_DIATONICSHIFT_SCALE_2_BB,
  H35K_DIATONICSHIFT_SCALE_2_B,
  H35K_DIATONICSHIFT_QUANTIZE,
  H35K_DIATONICSHIFT_KNOBS
};

typedef struct {
  h35k_shift_core_config core;
  uint8_t key;
  uint8_t voice[H35K_CHANNELS];
  uint8_t quantize_off;
  int16_t scale_1[12];
  int16_t scale_2[12];
} h35k_diatonicshift_config;

typedef struct {
  h35k_shift_core_state core;
  uint8_t last_key;
  uint8_t last_voice[H35K_CHANNELS];
  uint8_t last_quantize_off;
  int16_t last_scale_1[12];
  int16_t last_scale_2[12];
  int16_t last_splice;
  int16_t last_pitch_period;
} h35k_diatonicshift_state;

/* The synthesizers' divide words for a tracked note, its period in tenths of a
 * sample: each voice's interval at the note's place in the key. */
void h35k_diatonicshift_synth_words(const h35k_diatonicshift_config *config, int16_t note,
                                    int16_t synth_word[H35K_CHANNELS]);

void h35k_diatonicshift_state_init(h35k_diatonicshift_state *state,
                                   const h35k_diatonicshift_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_diatonicshift_process_conversions(
    h35k_diatonicshift_state *state, const h35k_diatonicshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_diatonicshift_process_split(h35k_diatonicshift_state *state,
                                      const h35k_diatonicshift_config *config, const int16_t *in_l,
                                      const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                      size_t frames);

void h35k_diatonicshift_process_f32(h35k_diatonicshift_state *state,
                                    const h35k_diatonicshift_config *config, const float *in_l,
                                    const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_diatonicshift_process_interleaved(h35k_diatonicshift_state *state,
                                            const h35k_diatonicshift_config *config,
                                            const int16_t *in, int16_t *out, size_t frames);

void h35k_diatonicshift_process_frame(h35k_diatonicshift_state *state,
                                      const h35k_diatonicshift_config *config,
                                      const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_DIATONICSHIFT_H */
