/* Eventide H3500 Patch Factory, algorithm 111 (manual pages 75-77): two
 * state-variable filters, two delays, two scalers, two summers, a Fibonacci
 * noise source and a pitch-tracked pitch shifter, each module patched from a
 * 16-bus signal graph, followed by the analog Mix stage.
 */
#ifndef H35K_PATCHFACTORY_H
#define H35K_PATCHFACTORY_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_deglitch.h"

enum {
  H35K_PATCHFACTORY_CUTOFF_1 = 0,
  H35K_PATCHFACTORY_CUTOFF_2,
  H35K_PATCHFACTORY_Q_FACTOR_1,
  H35K_PATCHFACTORY_Q_FACTOR_2,
  H35K_PATCHFACTORY_DELAY_1,
  H35K_PATCHFACTORY_DELAY_2,
  H35K_PATCHFACTORY_SCALE_1,
  H35K_PATCHFACTORY_SCALE_2,
  H35K_PATCHFACTORY_COARSE_FINE,
  H35K_PATCHFACTORY_P_DELAY,
  H35K_PATCHFACTORY_LEFT_MIX,
  H35K_PATCHFACTORY_RIGHT_MIX,
  H35K_PATCHFACTORY_LOW_NOTE,
  H35K_PATCHFACTORY_HIGH_NOTE,
  H35K_PATCHFACTORY_SOURCE,
  H35K_PATCHFACTORY_FILT_1_IN,
  H35K_PATCHFACTORY_FILT_2_IN,
  H35K_PATCHFACTORY_DELAY_1_IN,
  H35K_PATCHFACTORY_DELAY_2_IN,
  H35K_PATCHFACTORY_SCALE_1_IN,
  H35K_PATCHFACTORY_SCALE_2_IN,
  H35K_PATCHFACTORY_SUM_1A_IN,
  H35K_PATCHFACTORY_SUM_1B_IN,
  H35K_PATCHFACTORY_SUM_2A_IN,
  H35K_PATCHFACTORY_SUM_2B_IN,
  H35K_PATCHFACTORY_SHIFT_IN,
  H35K_PATCHFACTORY_LEFT_OUT,
  H35K_PATCHFACTORY_RIGHT_OUT,
  H35K_PATCHFACTORY_KNOBS
};

enum { H35K_PATCHFACTORY_DELAY_WORDS = 0x10000 };

typedef struct {
  int16_t cutoff[2];
  int16_t q[2];
  int16_t delay[2];
  int16_t scale[2];
  int16_t pitch_step;
  int16_t pdelay;
  int16_t crossfade_step;
  int16_t initial_splice;
  uint8_t filt_in[2];
  uint8_t delay_in[2];
  uint8_t scale_in[2];
  uint8_t sum1_in[2];
  uint8_t sum2_in[2];
  uint8_t shift_in;
  uint8_t left_out;
  uint8_t right_out;
  uint8_t low_note;
  uint8_t high_note;
  uint16_t deglitch_offset;
  h35k_deglitch_params deglitch;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_patchfactory_config;

typedef struct {
  int16_t bus[16];
  int16_t delay[H35K_PATCHFACTORY_DELAY_WORDS];
  uint16_t delay_ptr;
  uint16_t shift_write;
  uint16_t shift_read1;
  uint16_t shift_read2;
  int16_t delay_accum;
  uint16_t phase;
  int16_t crossfade;
  int16_t splice;
  int16_t active_splice;
  int16_t tracker_splice;
  h35k_deglitch_history tracker_history;
  h35k_deglitch_clock tracker_clock;
  int16_t pitch_out;
  int16_t noise_a;
  int16_t noise_b;
  uint8_t window_idx;
  uint8_t splice_mode;
  uint8_t ov; /* DSP2's sticky overflow flag, which its BV $08A0 tests and clears */
  uint8_t prev_left_out;
  uint8_t last_low_note;
  uint8_t last_high_note;
} h35k_patchfactory_state;

void h35k_patchfactory_state_init(h35k_patchfactory_state *state,
                                  const h35k_patchfactory_config *config);

void h35k_patchfactory_process_split(h35k_patchfactory_state *state,
                                     const h35k_patchfactory_config *config, const int16_t *in_l,
                                     const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                     size_t frames);

void h35k_patchfactory_process_f32(h35k_patchfactory_state *state,
                                   const h35k_patchfactory_config *config, const float *in_l,
                                   const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_patchfactory_process_interleaved(h35k_patchfactory_state *state,
                                           const h35k_patchfactory_config *config,
                                           const int16_t *in, int16_t *out, size_t frames);

void h35k_patchfactory_process_frame(h35k_patchfactory_state *state,
                                     const h35k_patchfactory_config *config,
                                     const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the noise source where it stands `seconds` from the rest state (h35k_align.h).
 * The config does not move it. The pitch shifter's ramp follows the signal's splices
 * and stays as it is. */
void h35k_patchfactory_align(h35k_patchfactory_state *state, const h35k_patchfactory_config *config,
                             double seconds);

#endif /* H35K_PATCHFACTORY_H */
