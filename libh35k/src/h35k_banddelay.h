/* Eventide H3500 Band Delay, algorithm 117 (manual pages 89-91): a circular
 * delay line feeding eight state-variable bandpass filters with stereo output
 * panning and a dedicated feedback tap.
 */
#ifndef H35K_BANDDELAY_H
#define H35K_BANDDELAY_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_BANDDELAY_BANDS = 8,
  H35K_BANDDELAY_BAND_KNOBS = 6,
  H35K_BANDDELAY_DELAY_WORDS = 0x10000
};

enum {
  H35K_BANDDELAY_DELAY = 0,
  H35K_BANDDELAY_FREQUENCY,
  H35K_BANDDELAY_Q_FACTOR,
  H35K_BANDDELAY_MIX,
  H35K_BANDDELAY_GLOBAL_PAN,
  H35K_BANDDELAY_F1_FREQUENCY,
  H35K_BANDDELAY_F1_Q,
  H35K_BANDDELAY_F1_DELAY,
  H35K_BANDDELAY_F1_OUTPUT,
  H35K_BANDDELAY_F1_PAN,
  H35K_BANDDELAY_F1_NOTE,
  H35K_BANDDELAY_NOTE_MODE = H35K_BANDDELAY_F1_FREQUENCY +
      H35K_BANDDELAY_BANDS * H35K_BANDDELAY_BAND_KNOBS,
  H35K_BANDDELAY_FEEDBACK_DELAY,
  H35K_BANDDELAY_FEEDBACK,
  H35K_BANDDELAY_KNOBS
};

typedef struct {
  int16_t freq;
  int16_t q;
  int16_t gain_l;
  int16_t gain_r;
  uint16_t delay;
} h35k_banddelay_band;

typedef struct {
  h35k_banddelay_band band[H35K_BANDDELAY_BANDS];
  uint16_t feedback_delay;
  int16_t feedback;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_banddelay_config;

typedef struct {
  int16_t delay[H35K_BANDDELAY_DELAY_WORDS];
  uint16_t write_pos;
  int16_t svf_band[H35K_BANDDELAY_BANDS];
  int16_t svf_low[H35K_BANDDELAY_BANDS];
  int16_t tap_prev[4];    /* 1-frame delayed taps for bands 0, 4, 5, 6 */
  int32_t head_q_prod[2]; /* pre-stepped q * band for bands 0 and 4 */
  int16_t bank1_out[H35K_CHANNELS];
  int16_t bank2_out[H35K_CHANNELS];
  int16_t wet_out[H35K_CHANNELS];
  int16_t in_prev;
  int16_t fb_tap_prev;
} h35k_banddelay_state;

void h35k_banddelay_state_init(h35k_banddelay_state *state, const h35k_banddelay_config *config);

void h35k_banddelay_process_split(h35k_banddelay_state *state, const h35k_banddelay_config *config,
                                  const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                  int16_t *out_r, size_t frames);

void h35k_banddelay_process_f32(h35k_banddelay_state *state, const h35k_banddelay_config *config,
                                const float *in_l, const float *in_r, float *out_l, float *out_r,
                                size_t frames);

void h35k_banddelay_process_interleaved(h35k_banddelay_state *state,
                                        const h35k_banddelay_config *config, const int16_t *in,
                                        int16_t *out, size_t frames);

void h35k_banddelay_process_frame(h35k_banddelay_state *state, const h35k_banddelay_config *config,
                                  const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_BANDDELAY_H */
