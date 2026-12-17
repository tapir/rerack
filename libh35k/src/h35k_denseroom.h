/* Eventide H3500 Dense Room, algorithm 114 (manual pages 82-83): predelay,
 * three-stage all-pass input diffuser, six-line Hadamard feedback tank with
 * one-pole high-cut damping, and stereo tap mixing.
 */
#ifndef H35K_DENSEROOM_H
#define H35K_DENSEROOM_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_DENSEROOM_LINES = 6,
  H35K_DENSEROOM_ALLPASSES = 3,
  H35K_DENSEROOM_DELAY_WORDS = 0x10000
};

enum {
  H35K_DENSEROOM_PREDELAY = 0,
  H35K_DENSEROOM_REV_TIME = 1,
  H35K_DENSEROOM_HIGH_CUT = 2,
  H35K_DENSEROOM_SIZE = 3,
  H35K_DENSEROOM_POSITION = 4,
  H35K_DENSEROOM_PAN = 5,
  H35K_DENSEROOM_EARLY_MIX = 6,
  H35K_DENSEROOM_DIFFUSION = 7,
  H35K_DENSEROOM_MIX = 8,
  H35K_DENSEROOM_DELAY1 = 9,
  H35K_DENSEROOM_AP_DELAY1 = 15,
  H35K_DENSEROOM_AP_GAIN1 = 18,
  H35K_DENSEROOM_PAN_LINE1 = 21,
  H35K_DENSEROOM_LEVEL1 = 27,
  H35K_DENSEROOM_KNOBS = 33
};

typedef struct {
  int16_t high_cut;
  int16_t decay;
  int16_t front_gain[H35K_CHANNELS]; /* [0] left, [1] right */
  int16_t back_gain[H35K_CHANNELS];  /* [0] left, [1] right */
  int16_t tap_gain_l[H35K_DENSEROOM_LINES];
  int16_t tap_gain_r[H35K_DENSEROOM_LINES];
  uint16_t line_delay[H35K_DENSEROOM_LINES];
  uint16_t predelay;
  uint16_t ap_delay[H35K_DENSEROOM_ALLPASSES];
  int16_t ap_gain[H35K_DENSEROOM_ALLPASSES];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_denseroom_config;

typedef struct {
  int16_t delay[H35K_DENSEROOM_DELAY_WORDS];
  uint16_t write_pos;
  uint16_t line_pos[H35K_DENSEROOM_LINES];
  uint16_t pre_pos;
  uint16_t ap_pos[H35K_DENSEROOM_ALLPASSES];
  int16_t damp[H35K_DENSEROOM_LINES];
  int16_t tank_in[H35K_DENSEROOM_LINES];
  int16_t tap_late_prev[2];
  int16_t ap_tap[H35K_DENSEROOM_ALLPASSES];
  int16_t pre_tap_prev;
  int16_t diff_out;
  int16_t in_prev;
} h35k_denseroom_state;

void h35k_denseroom_state_init(h35k_denseroom_state *state, const h35k_denseroom_config *config);

void h35k_denseroom_process_split(h35k_denseroom_state *state, const h35k_denseroom_config *config,
                                  const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                  int16_t *out_r, size_t frames);

void h35k_denseroom_process_f32(h35k_denseroom_state *state, const h35k_denseroom_config *config,
                                const float *in_l, const float *in_r, float *out_l, float *out_r,
                                size_t frames);

void h35k_denseroom_process_interleaved(h35k_denseroom_state *state,
                                        const h35k_denseroom_config *config, const int16_t *in,
                                        int16_t *out, size_t frames);

void h35k_denseroom_process_frame(h35k_denseroom_state *state, const h35k_denseroom_config *config,
                                  const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_DENSEROOM_H */
