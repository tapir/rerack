/* Shared variable-rate pitch-shifter core for the H3500 shift family:
 * Diatonic Shift (100), Layered Shift (101), Dual Shift (102), Stereo Shift
 * (103) and Reverse Shift (104), porting TMS32010 programs $0410 (left) and
 * $0411 (right) with h35k_deglitch pitch tracking and h35k_da resampling.
 */
#ifndef H35K_SHIFT_CORE_H
#define H35K_SHIFT_CORE_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_deglitch.h"

enum { H35K_SHIFT_CORE_DELAY_WORDS = 0x10000 };

typedef enum {
  H35K_SHIFT_CORE_MODE_DIATONIC = 0,
  H35K_SHIFT_CORE_MODE_LAYERED,
  H35K_SHIFT_CORE_MODE_DUAL,
  H35K_SHIFT_CORE_MODE_STEREO,
  H35K_SHIFT_CORE_MODE_REVERSE
} h35k_shift_core_mode;

typedef struct {
  uint8_t mode;
  int16_t delay_target[H35K_CHANNELS];
  int16_t splice_step[H35K_CHANNELS];
  int16_t initial_splice[H35K_CHANNELS];
  int16_t synth_word[H35K_CHANNELS];
  uint8_t feedback_code[H35K_CHANNELS];
  uint8_t glide;
  uint8_t low_note;
  uint8_t high_note;
  uint8_t stereo_deglitch_both;
  uint16_t deglitch_offset[H35K_CHANNELS];
  h35k_deglitch_params deglitch;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_shift_core_config;

typedef struct {
  uint16_t base;
  int16_t phase;
  int16_t splice;
  int16_t splice_off;
  int16_t active_splice;
  int16_t out[2];
  uint16_t written;
  uint16_t synth_w;
  h35k_da_voice converter;
  uint8_t stage;
  uint8_t ov;
} h35k_shift_core_voice;

typedef struct {
  int16_t delay[H35K_SHIFT_CORE_DELAY_WORDS];
  h35k_shift_core_voice voice[H35K_CHANNELS];
  h35k_deglitch_history tracker_history;
  uint16_t write_ptr;
  uint16_t left_write_prev;
  uint16_t right_write_ptr;
  int16_t prev_left_fb_in;
  int16_t last_init_splice[H35K_CHANNELS];
  int16_t stereo_period;
  int16_t stereo_fraction;
  int16_t pitch_period;
  uint8_t last_low_note;
  uint8_t last_high_note;
  int16_t tracker_splice;
  h35k_da_output output;
} h35k_shift_core_state;

void h35k_shift_core_state_init(h35k_shift_core_state *state, const h35k_shift_core_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_shift_core_process_conversions(h35k_shift_core_state *state,
                                           const h35k_shift_core_config *config,
                                           const int16_t in[H35K_CHANNELS],
                                           h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_shift_core_process_frame(h35k_shift_core_state *state,
                                   const h35k_shift_core_config *config,
                                   const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_SHIFT_CORE_H */
