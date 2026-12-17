/* Eventide H3500 Ultra-Tap, algorithm 108 (manual pages 66-70): four cascaded
 * input all-pass diffusers, twelve tapped delay lines with stereo pan/level
 * mixing, Quickset generators, and selectable-tap feedback.
 */
#ifndef H35K_ULTRATAP_H
#define H35K_ULTRATAP_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum { H35K_ULTRATAP_TAPS = 12, H35K_ULTRATAP_ALLPASSES = 4, H35K_ULTRATAP_DELAY_WORDS = 0x10000 };

enum {
  H35K_ULTRATAP_LEFT_MIX = 0,
  H35K_ULTRATAP_RIGHT_MIX,
  H35K_ULTRATAP_LENGTH,
  H35K_ULTRATAP_DIFFUSOR,
  H35K_ULTRATAP_WIDTH,
  H35K_ULTRATAP_STEREO,
  H35K_ULTRATAP_SPACING,
  H35K_ULTRATAP_WEIGHTS,
  H35K_ULTRATAP_PANS,
  H35K_ULTRATAP_TAP_DELAY1,
  H35K_ULTRATAP_TAP_DELAY12 = H35K_ULTRATAP_TAP_DELAY1 + 11,
  H35K_ULTRATAP_TAP_LEVEL1 = 21,
  H35K_ULTRATAP_TAP_LEVEL12 = H35K_ULTRATAP_TAP_LEVEL1 + 11,
  H35K_ULTRATAP_PAN1 = 33,
  H35K_ULTRATAP_PAN12 = H35K_ULTRATAP_PAN1 + 11,
  H35K_ULTRATAP_ALLPASS1 = 45,
  H35K_ULTRATAP_ALLPASS4 = H35K_ULTRATAP_ALLPASS1 + 3,
  H35K_ULTRATAP_FEEDBACK = 49,
  H35K_ULTRATAP_FB_TAP = 50,
  H35K_ULTRATAP_KNOBS = 51
};

typedef struct {
  int16_t gain_b[H35K_ULTRATAP_TAPS];
  int16_t gain_a[H35K_ULTRATAP_TAPS];
  uint16_t tap_delay[H35K_ULTRATAP_TAPS];
  uint16_t ap_delay[H35K_ULTRATAP_ALLPASSES];
  int16_t ap_coef;
  int16_t ap_neg;
  int16_t ap_fwd;
  int16_t in_r_gain;
  int16_t in_l_gain;
  int16_t feedback;
  uint8_t fb_tap; /* 0..11 */
  int16_t length_coeff;
  int16_t width_coeff;
  int16_t tap_delay_raw[H35K_ULTRATAP_TAPS];
  int16_t tap_level_raw[H35K_ULTRATAP_TAPS];
  int16_t pan_raw[H35K_ULTRATAP_TAPS];
  int16_t allpass_raw[H35K_ULTRATAP_ALLPASSES];
  int16_t raw[H35K_ULTRATAP_KNOBS];
  uint8_t prng[3];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_ultratap_config;

typedef struct {
  int16_t delay[H35K_ULTRATAP_DELAY_WORDS];
  uint16_t write_pos;
  uint16_t ap_ptr[H35K_ULTRATAP_ALLPASSES];
  uint16_t tap_ptr[H35K_ULTRATAP_TAPS];
  int16_t tap0_prev;
  int16_t gain_b0_prev;
  int16_t ap_tap[H35K_ULTRATAP_ALLPASSES];
  int16_t ap_write[2]; /* diffusers 2 and 3 writes carried into next frame */
  int16_t head_write;
  int16_t head_in;
  int16_t in_l_prev;
  int16_t fb_prev;
  int16_t mix_l_prev;
  int16_t mix_r_prev;
  int16_t mix_r_d1;
  int16_t out_l_prev;
  uint8_t fb_tap_prev;
  h35k_ultratap_config live;
} h35k_ultratap_state;

/* One knob turn as the firmware's edit routine applies it; setup and the frame function share it.
 */
void h35k_ultratap_apply_knob(h35k_ultratap_config *params, unsigned knob, int16_t value);

void h35k_ultratap_state_init(h35k_ultratap_state *state, const h35k_ultratap_config *config);

void h35k_ultratap_process_split(h35k_ultratap_state *state, const h35k_ultratap_config *config,
                                 const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                 int16_t *out_r, size_t frames);

void h35k_ultratap_process_f32(h35k_ultratap_state *state, const h35k_ultratap_config *config,
                               const float *in_l, const float *in_r, float *out_l, float *out_r,
                               size_t frames);

void h35k_ultratap_process_interleaved(h35k_ultratap_state *state,
                                       const h35k_ultratap_config *config, const int16_t *in,
                                       int16_t *out, size_t frames);

void h35k_ultratap_process_frame(h35k_ultratap_state *state, const h35k_ultratap_config *config,
                                 const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_ULTRATAP_H */
