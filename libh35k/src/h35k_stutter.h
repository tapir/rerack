/* Eventide H3500 Stutter, algorithm 112 (manual pages 78-81): two variable-rate
 * pitch shifters on one 64 K-word delay line, stutter repeat actions fired by
 * four triggers or an automatic sequencer, two timekeeper-rate pitch sweeps,
 * random pitch and stutter draws, pitch-tracked splicing, analog left feedback
 * and variable-rate D/A resampling through h35k_da.
 */
#ifndef H35K_STUTTER_H
#define H35K_STUTTER_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_da.h"
#include "h35k_deglitch.h"

enum {
  H35K_STUTTER_TRIGGER_1 = 0,
  H35K_STUTTER_TRIGGER_2,
  H35K_STUTTER_TRIGGER_3,
  H35K_STUTTER_TRIGGER_4,
  H35K_STUTTER_AUTO_OFF,
  H35K_STUTTER_SPEED,
  H35K_STUTTER_PROGRAM,
  H35K_STUTTER_LEFT_MIX,
  H35K_STUTTER_RIGHT_MIX,
  H35K_STUTTER_LENGTH_1,
  H35K_STUTTER_LENGTH_2,
  H35K_STUTTER_COUNT_1,
  H35K_STUTTER_COUNT_2,
  H35K_STUTTER_TRIGGER_1A,
  H35K_STUTTER_TRIGGER_1B,
  H35K_STUTTER_TRIGGER_2A,
  H35K_STUTTER_TRIGGER_2B,
  H35K_STUTTER_TRIGGER_3A,
  H35K_STUTTER_TRIGGER_3B,
  H35K_STUTTER_TRIGGER_4A,
  H35K_STUTTER_TRIGGER_4B,
  H35K_STUTTER_LEFT_PITCH,
  H35K_STUTTER_LEFT_DELAY,
  H35K_STUTTER_RIGHT_PITCH,
  H35K_STUTTER_RIGHT_DELAY,
  H35K_STUTTER_LEFT_FEEDBACK,
  H35K_STUTTER_RIGHT_FEEDBACK,
  H35K_STUTTER_UP_1_RATE,
  H35K_STUTTER_UP_1_MAX,
  H35K_STUTTER_DOWN_1_RATE,
  H35K_STUTTER_DOWN_1_MIN,
  H35K_STUTTER_UP_2_RATE,
  H35K_STUTTER_UP_2_MAX,
  H35K_STUTTER_DOWN_2_RATE,
  H35K_STUTTER_DOWN_2_MIN,
  H35K_STUTTER_RANDOM_PITCH_1,
  H35K_STUTTER_RANDOM_PITCH_2,
  H35K_STUTTER_LOW_NOTE,
  H35K_STUTTER_HIGH_NOTE,
  H35K_STUTTER_SOURCE,
  H35K_STUTTER_KNOBS
};

enum { H35K_STUTTER_DELAY_WORDS = 0x10000 };

typedef struct {
  int16_t delay_target[H35K_CHANNELS];
  int16_t splice_step;
  int16_t glide_step;
  int16_t initial_splice;
  int16_t pitch_cents[H35K_CHANNELS];
  int16_t synth_word[H35K_CHANNELS];
  int16_t seq_period;
  int16_t stutter_len[2];
  int16_t stutter_cnt[2];
  int16_t sweep_up_rate[2];
  int16_t sweep_up_max[2];
  int16_t sweep_dn_rate[2];
  int16_t sweep_dn_min[2];
  int16_t random_pitch[2];
  uint8_t trigger[4];
  uint8_t trigger_action[4][2];
  uint8_t auto_off;
  uint8_t program;
  uint8_t low_note;
  uint8_t high_note;
  uint8_t feedback_code;
  uint16_t deglitch_offset[H35K_CHANNELS];
  h35k_deglitch_params deglitch;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_stutter_config;

typedef struct {
  uint16_t base;
  uint16_t delay_cur;
  uint16_t ramp_mark;
  int16_t phase;
  int16_t splice;
  int16_t splice_off;
  int16_t active_splice;
  int16_t ramp;
  int16_t stutter_length;
  int16_t stutter_count;
  int16_t out[2];
  uint16_t written;
  uint16_t synth_w;
  h35k_da_voice converter;
  uint8_t stage;
  uint8_t ov;
} h35k_stutter_voice;

typedef struct {
  int16_t delay[H35K_STUTTER_DELAY_WORDS];
  h35k_stutter_voice voice[H35K_CHANNELS];
  h35k_deglitch_history tracker_history;
  h35k_deglitch_clock tracker_clock;
  int16_t tracker_splice;
  uint16_t write_ptr;
  int16_t prev_fb_in;
  int16_t seq_timer;
  int16_t sweep_acc[2];
  int16_t sweep_timer[2];
  int16_t random_pitch_bound;
  int16_t last_pitch_cents[H35K_CHANNELS];
  int16_t last_seq_period;
  int16_t last_random_pitch[2];
  uint8_t prng[3];
  uint8_t tick_phase;
  uint8_t seq_index;
  uint8_t seq_active;
  uint8_t sweep_dir[2];
  uint8_t sweep_active[2];
  int8_t sweep_sel[2][2]; /* [gen][dir: 0=up, 1=down] */
  uint8_t last_trigger[4];
  uint8_t last_auto_off;
  uint8_t last_program;
  uint8_t last_low_note;
  uint8_t last_high_note;
  h35k_da_output output;
} h35k_stutter_state;

void h35k_stutter_state_init(h35k_stutter_state *state, const h35k_stutter_config *config);

/* One frame up to the D/A words: the frame's conversions in time order, left
 * first on a tie; returns their count. */
size_t h35k_stutter_process_conversions(h35k_stutter_state *state,
                                        const h35k_stutter_config *config,
                                        const int16_t in[H35K_CHANNELS],
                                        h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]);

void h35k_stutter_process_split(h35k_stutter_state *state, const h35k_stutter_config *config,
                                const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                int16_t *out_r, size_t frames);

void h35k_stutter_process_f32(h35k_stutter_state *state, const h35k_stutter_config *config,
                              const float *in_l, const float *in_r, float *out_l, float *out_r,
                              size_t frames);

void h35k_stutter_process_interleaved(h35k_stutter_state *state, const h35k_stutter_config *config,
                                      const int16_t *in, int16_t *out, size_t frames);

void h35k_stutter_process_frame(h35k_stutter_state *state, const h35k_stutter_config *config,
                                const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_STUTTER_H */
