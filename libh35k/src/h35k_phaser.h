/* Eventide H3500 Phaser, algorithm 119 (manual pages 96-98): twelve 1st-order
 * all-pass stages in two banks with feedback, swept by a triangle LFO, an
 * envelope follower or an ADSR.
 */
#ifndef H35K_PHASER_H
#define H35K_PHASER_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_PHASER_MIX = 0,
  H35K_PHASER_FEEDBACK,
  H35K_PHASER_SWEEP_RATE,
  H35K_PHASER_ENV_DECAY,
  H35K_PHASER_ADSR_RATE,
  H35K_PHASER_MODE,
  H35K_PHASER_SWEEP_BOTTOM,
  H35K_PHASER_SWEEP_TOP,
  H35K_PHASER_ADSR_ATTACK,
  H35K_PHASER_ADSR_DECAY,
  H35K_PHASER_ADSR_SUSTAIN,
  H35K_PHASER_ADSR_RELEASE,
  H35K_PHASER_ATTACK_THRESHOLD,
  H35K_PHASER_RELEASE_THRESHOLD,
  H35K_PHASER_ENV_CHANNEL,
  H35K_PHASER_ENV_EXPONENTIAL,
  H35K_PHASER_KNOBS
};

typedef struct {
  int16_t mix_gain;
  int16_t feedback;
  int16_t input_gain;
  int16_t sweep_rate;
  int16_t env_decay;
  int16_t adsr_attack;
  int16_t adsr_decay;
  int16_t adsr_sustain;
  int16_t adsr_release;
  int16_t adsr_attack_scaled;
  int16_t adsr_decay_scaled;
  int16_t adsr_release_scaled;
  int16_t attack_threshold;
  int16_t release_threshold;
  int16_t sweep_base[3];
  int16_t sweep_span[3];
  int16_t raw_adsr_rate;
  int16_t raw_adsr_attack;
  int16_t raw_adsr_decay;
  int16_t raw_adsr_release;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
  uint8_t mode;
  uint8_t sweep_inverted;
  uint8_t env_channel;
  uint8_t env_exponential;
} h35k_phaser_config;

typedef struct {
  int32_t lfo_phase;
  int32_t env;
  int32_t adsr;
  int16_t env_in_prev;
  int16_t coeff[3];
  int16_t in_prev;
  int16_t dry_prev;
  int16_t bank1_out;
  int16_t bank2_out;
  int16_t ap_x[12];
  int16_t ap_y[12];
  int16_t last_adsr_rate;
  int16_t last_adsr_attack;
  int16_t last_adsr_decay;
  int16_t last_adsr_release;
  int16_t adsr_attack;
  int16_t adsr_decay;
  int16_t adsr_release;
  uint8_t adsr_stage;
} h35k_phaser_state;

void h35k_phaser_state_init(h35k_phaser_state *state, const h35k_phaser_config *config);

void h35k_phaser_process_split(h35k_phaser_state *state, const h35k_phaser_config *config,
                               const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                               int16_t *out_r, size_t frames);

void h35k_phaser_process_f32(h35k_phaser_state *state, const h35k_phaser_config *config,
                             const float *in_l, const float *in_r, float *out_l, float *out_r,
                             size_t frames);

void h35k_phaser_process_interleaved(h35k_phaser_state *state, const h35k_phaser_config *config,
                                     const int16_t *in, int16_t *out, size_t frames);

void h35k_phaser_process_frame(h35k_phaser_state *state, const h35k_phaser_config *config,
                               const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the sweep LFO where it stands `seconds` from the rest state (h35k_align.h). */
void h35k_phaser_align(h35k_phaser_state *state, const h35k_phaser_config *config, double seconds);

#endif /* H35K_PHASER_H */
