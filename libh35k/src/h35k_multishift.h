/* Eventide H3500 Multi-Shift, algorithm 116 (manual pages 86-88): dual
 * crossfaded pitch shifters with autocorrelation deglitch splice finder, dual
 * fixed delay taps, dual selectable feedback paths per side, 5-second crossfade
 * step timer, and a 4x2 stereo output mixer.
 */
#ifndef H35K_MULTISHIFT_H
#define H35K_MULTISHIFT_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_MULTISHIFT_DELAY_WORDS = 0x10000,
  H35K_MULTISHIFT_SPLICE_LIMIT = 1920,
  H35K_MULTISHIFT_WORK_WORDS = 0x1000 - 0x0D80
};

enum {
  H35K_MULTISHIFT_LEFT_PITCH = 0,
  H35K_MULTISHIFT_LEFT_PITCH_DELAY,
  H35K_MULTISHIFT_LEFT_DELAY,
  H35K_MULTISHIFT_RIGHT_PITCH,
  H35K_MULTISHIFT_RIGHT_PITCH_DELAY,
  H35K_MULTISHIFT_RIGHT_DELAY,
  H35K_MULTISHIFT_MIX,
  H35K_MULTISHIFT_FEEDBACK,
  H35K_MULTISHIFT_IMAGE,
  H35K_MULTISHIFT_LEFT_PITCH_LEVEL,
  H35K_MULTISHIFT_RIGHT_PITCH_LEVEL,
  H35K_MULTISHIFT_LEFT_DELAY_LEVEL,
  H35K_MULTISHIFT_RIGHT_DELAY_LEVEL,
  H35K_MULTISHIFT_LEFT_PITCH_PAN,
  H35K_MULTISHIFT_RIGHT_PITCH_PAN,
  H35K_MULTISHIFT_LEFT_DELAY_PAN,
  H35K_MULTISHIFT_RIGHT_DELAY_PAN,
  H35K_MULTISHIFT_LEFT_FEEDBACK_1,
  H35K_MULTISHIFT_LEFT_FEEDBACK_2,
  H35K_MULTISHIFT_LEFT_FEEDBACK_1_SOURCE,
  H35K_MULTISHIFT_LEFT_FEEDBACK_2_SOURCE,
  H35K_MULTISHIFT_RIGHT_FEEDBACK_1,
  H35K_MULTISHIFT_RIGHT_FEEDBACK_2,
  H35K_MULTISHIFT_RIGHT_FEEDBACK_1_SOURCE,
  H35K_MULTISHIFT_RIGHT_FEEDBACK_2_SOURCE,
  H35K_MULTISHIFT_LEFT_DIRECTION,
  H35K_MULTISHIFT_LEFT_XFADE,
  H35K_MULTISHIFT_LEFT_DEGLITCH,
  H35K_MULTISHIFT_LEFT_SPLICE,
  H35K_MULTISHIFT_RIGHT_DIRECTION,
  H35K_MULTISHIFT_RIGHT_XFADE,
  H35K_MULTISHIFT_RIGHT_DEGLITCH,
  H35K_MULTISHIFT_RIGHT_SPLICE,
  H35K_MULTISHIFT_KNOBS
};

typedef struct {
  int16_t rate;
  int16_t window_low;
  int16_t window_high;
  int16_t xfade_step;       /* currently active crossfade ramp step */
  int16_t xfade_step_base;  /* settled crossfade step restored when 5s timer expires */
  int16_t splice_step;      /* temporary fast xfade step during pitch-delay change */
  int16_t max_splice_coef;
  int16_t splice_samples;
  int16_t splice_base;
  int16_t shortest;
  uint16_t fixed_delay;
  uint8_t fb_src[2];        /* 0=L pitch, 1=L delay, 2=R pitch, 3=R delay */
  int16_t fb_gain[2];
  int16_t mix_gain[4];      /* L pitch, R pitch, L delay, R delay */
  uint8_t deglitch;
  int16_t timer_count;
  uint8_t timer_pending;
} h35k_multishift_side_params;

typedef struct {
  h35k_multishift_side_params side[H35K_CHANNELS];
  int16_t fb_scale;
  int16_t image_scale;
  int16_t raw[H35K_MULTISHIFT_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_multishift_config;

typedef struct {
  int16_t delay[H35K_MULTISHIFT_DELAY_WORDS];
  int16_t search_work[H35K_MULTISHIFT_WORK_WORDS];
  uint16_t write_pos[H35K_CHANNELS];
  uint16_t delay_ptr[H35K_CHANNELS];
  uint16_t tap_ptr[H35K_CHANNELS];
  uint16_t old_ptr[H35K_CHANNELS];
  int16_t tap_dist[H35K_CHANNELS];
  int16_t tap_frac[H35K_CHANNELS];
  int16_t xfade_pos[H35K_CHANNELS];
  int16_t splice_jump[H35K_CHANNELS];
  int16_t fb_write[H35K_CHANNELS];
  int16_t pitch_out[H35K_CHANNELS];
  int16_t fixed_out[H35K_CHANNELS];
  int16_t wet_out[H35K_CHANNELS];
  int16_t in_l_prev;
  uint8_t steady[H35K_CHANNELS];
  uint8_t tick_phase;
  h35k_multishift_config live;
} h35k_multishift_state;

/* One knob turn as the firmware's edit routine applies it; setup and the frame function share it.
 */
void h35k_multishift_apply_knob(h35k_multishift_config *params, unsigned knob, int16_t value);

void h35k_multishift_state_init(h35k_multishift_state *state, const h35k_multishift_config *config);

void h35k_multishift_process_split(h35k_multishift_state *state,
                                   const h35k_multishift_config *config, const int16_t *in_l,
                                   const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                   size_t frames);

void h35k_multishift_process_f32(h35k_multishift_state *state, const h35k_multishift_config *config,
                                 const float *in_l, const float *in_r, float *out_l, float *out_r,
                                 size_t frames);

void h35k_multishift_process_interleaved(h35k_multishift_state *state,
                                         const h35k_multishift_config *config, const int16_t *in,
                                         int16_t *out, size_t frames);

void h35k_multishift_process_frame(h35k_multishift_state *state,
                                   const h35k_multishift_config *config,
                                   const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_MULTISHIFT_H */
