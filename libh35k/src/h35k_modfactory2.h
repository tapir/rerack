/* Eventide H3500 mod factory|two, algorithm 123 (manual pages 113-121): a
 * patch bay of mixers, two AM stages and two modulation scalers feeding two
 * modulated, filtered feedback delays with an envelope and ducker, two
 * splicing detuners, an LFO, a smoothed knob and noise, every module input
 * patched from any source. The modules run in a four-frame cycle, each frame
 * doing a quarter of the control work, as programs $7A13 (patch bay), $7A14
 * (delays, envelope, ducker) and $7A15 (detuners, LFO, knob) do; the analog
 * Mix follows the D/A words.
 */
#ifndef H35K_MODFACTORY2_H
#define H35K_MODFACTORY2_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_modfactory_core.h"

enum {
  H35K_MODFACTORY2_LEFT_OUT = 0,
  H35K_MODFACTORY2_RIGHT_OUT,
  H35K_MODFACTORY2_MIX_1A_IN,
  H35K_MODFACTORY2_MIX_1B_IN,
  H35K_MODFACTORY2_MIX_2A_IN,
  H35K_MODFACTORY2_MIX_2B_IN,
  H35K_MODFACTORY2_MIX_3A_IN,
  H35K_MODFACTORY2_MIX_3B_IN,
  H35K_MODFACTORY2_MIX_4A_IN,
  H35K_MODFACTORY2_MIX_4B_IN,
  H35K_MODFACTORY2_AM_1_IN,
  H35K_MODFACTORY2_AM_1_MOD,
  H35K_MODFACTORY2_AM_2_IN,
  H35K_MODFACTORY2_AM_2_MOD,
  H35K_MODFACTORY2_DELAY_1_IN,
  H35K_MODFACTORY2_DELAY_1_MOD_IN,
  H35K_MODFACTORY2_DELAY_1_CUT_IN,
  H35K_MODFACTORY2_DELAY_2_IN,
  H35K_MODFACTORY2_DELAY_2_MOD_IN,
  H35K_MODFACTORY2_DELAY_2_CUT_IN,
  H35K_MODFACTORY2_DETUNE_1_IN,
  H35K_MODFACTORY2_DETUNE_1_MOD_IN,
  H35K_MODFACTORY2_DETUNE_2_IN,
  H35K_MODFACTORY2_DETUNE_2_MOD_IN,
  H35K_MODFACTORY2_ENV_IN,
  H35K_MODFACTORY2_LFO_IN,
  H35K_MODFACTORY2_MOD_SCALE_1_IN,
  H35K_MODFACTORY2_MOD_SCALE_2_IN,
  H35K_MODFACTORY2_MOD_KNOB,
  H35K_MODFACTORY2_MIX,
  H35K_MODFACTORY2_BPM,
  H35K_MODFACTORY2_DETUNE_1,
  H35K_MODFACTORY2_DETUNE_2,
  H35K_MODFACTORY2_DETUNE_1_DELAY,
  H35K_MODFACTORY2_DETUNE_2_DELAY,
  H35K_MODFACTORY2_DETUNE_1_BPM,
  H35K_MODFACTORY2_DETUNE_2_BPM,
  H35K_MODFACTORY2_MOD_AMOUNT_1,
  H35K_MODFACTORY2_MOD_AMOUNT_2,
  H35K_MODFACTORY2_FADE_LENGTH_1,
  H35K_MODFACTORY2_FADE_LENGTH_2,
  H35K_MODFACTORY2_SPLICE_1,
  H35K_MODFACTORY2_SPLICE_2,
  H35K_MODFACTORY2_DELAY_1,
  H35K_MODFACTORY2_DELAY_2,
  H35K_MODFACTORY2_DELAY_1_BPM,
  H35K_MODFACTORY2_DELAY_2_BPM,
  H35K_MODFACTORY2_FEEDBACK_1,
  H35K_MODFACTORY2_FEEDBACK_2,
  H35K_MODFACTORY2_HIGHCUT_1,
  H35K_MODFACTORY2_HIGHCUT_2,
  H35K_MODFACTORY2_LOOP_1,
  H35K_MODFACTORY2_LOOP_2,
  H35K_MODFACTORY2_DELAY_MOD_1,
  H35K_MODFACTORY2_DELAY_MOD_2,
  H35K_MODFACTORY2_CUT_MOD_1,
  H35K_MODFACTORY2_CUT_MOD_2,
  H35K_MODFACTORY2_LFO_FREQ,
  H35K_MODFACTORY2_LFO_BPM,
  H35K_MODFACTORY2_LFO_WAVE,
  H35K_MODFACTORY2_LFO_THRESHOLD,
  H35K_MODFACTORY2_LFO_MOD,
  H35K_MODFACTORY2_ENV_ATTACK,
  H35K_MODFACTORY2_ENV_DECAY,
  H35K_MODFACTORY2_ENV_THRESHOLD,
  H35K_MODFACTORY2_ENV_RATIO,
  H35K_MODFACTORY2_AM_1_AMOUNT,
  H35K_MODFACTORY2_AM_2_AMOUNT,
  H35K_MODFACTORY2_AM_1_OFFSET,
  H35K_MODFACTORY2_AM_2_OFFSET,
  H35K_MODFACTORY2_MIX_1A,
  H35K_MODFACTORY2_MIX_1B,
  H35K_MODFACTORY2_MIX_2A,
  H35K_MODFACTORY2_MIX_2B,
  H35K_MODFACTORY2_MIX_3A,
  H35K_MODFACTORY2_MIX_3B,
  H35K_MODFACTORY2_MIX_4A,
  H35K_MODFACTORY2_MIX_4B,
  H35K_MODFACTORY2_MOD_SCALE_1,
  H35K_MODFACTORY2_MOD_SCALE_2,
  H35K_MODFACTORY2_KNOBS
};

enum {
  H35K_MODFACTORY2_DESTS = H35K_MODFACTORY_CORE_DESTS,
  H35K_MODFACTORY2_SOURCES = 22,
  H35K_MODFACTORY2_DELAY_WORDS = 0x10000
};

typedef struct {
  h35k_modfactory_core_config core;
  /* delays */
  int16_t delay[2];        /* in 32-sample steps */
  int16_t delay_depth[2];  /* samples per full-scale modulation */
  int16_t feedback[2];
  int16_t cutoff[2];
  int16_t cutoff_mod[2];
  int16_t attack;
  int16_t release;
  int16_t env_threshold;
  int16_t env_ratio;
  /* detuners, LFO and knob */
  int16_t detune_rate[2];
  int16_t detune_low[2]; /* the splice window */
  int16_t detune_high[2];
  int16_t detune_fade[2];
  int16_t detune_splice[2];
  int16_t detune_mod[2];
  int16_t lfo_rate;
  int16_t lfo_wave; /* table offset of the wave */
  int16_t lfo_mod;
  int16_t lfo_mode; /* 0 free running, 1 retrigger, 2 alternate */
  int16_t lfo_rearm;
  int16_t knob;     /* the Mod Knob position, scaled */
  int16_t knob_raw; /* 0..1000 */
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_modfactory2_config;

typedef struct {
  /* patch bay */
  h35k_modfactory_core_state core;
  int16_t to_delay[3];
  int16_t to_detune[3];
  /* delays, envelope and ducker */
  int16_t delay_mem[H35K_MODFACTORY2_DELAY_WORDS];
  uint16_t delay_ptr;
  uint16_t tap_frac;
  int16_t delay_whole;
  int16_t taps[5];
  int16_t delay_in[2][4];
  int16_t delay_mod[2];
  int16_t cutoff_in[2];
  int16_t env_in;
  int16_t delay_out[2][4];
  int16_t coef[2];
  int16_t env;
  uint16_t env_lo;
  int16_t duck_level;
  int16_t duck;
  int16_t delay_block[2][4];
  /* detuners, LFO and knob */
  uint16_t detune_ptr;
  int16_t detune_in[2][4];
  int16_t detune_mod_in[2];
  int16_t pos[2];
  uint16_t frac[2];
  int16_t xfade[2];
  int16_t offset[2];
  int16_t fir[4];
  int16_t detune_taps[10];
  int16_t detune_out[2][4];
  int16_t knob;
  uint16_t knob_lo;
  int16_t knob_target;
  int16_t knob_step;
  int16_t knob_prev;
  int16_t knob_raw;
  int16_t knob_clock;
  int16_t knob_report;
  uint8_t knob_reporting;
  int16_t lfo;
  int16_t lfo_in;
  int16_t phase;
  uint16_t phase_lo;
  int16_t ramp;
  int16_t toggle;
  int16_t peak;
  int16_t armed;
  uint8_t slot;
} h35k_modfactory2_state;

void h35k_modfactory2_state_init(h35k_modfactory2_state *state,
                                 const h35k_modfactory2_config *config);

void h35k_modfactory2_process_split(h35k_modfactory2_state *state,
                                    const h35k_modfactory2_config *config, const int16_t *in_l,
                                    const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                    size_t frames);

void h35k_modfactory2_process_f32(h35k_modfactory2_state *state,
                                  const h35k_modfactory2_config *config, const float *in_l,
                                  const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_modfactory2_process_interleaved(h35k_modfactory2_state *state,
                                          const h35k_modfactory2_config *config, const int16_t *in,
                                          int16_t *out, size_t frames);

void h35k_modfactory2_process_frame(h35k_modfactory2_state *state,
                                    const h35k_modfactory2_config *config,
                                    const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the LFO, the detuners' read positions and the noise source where they stand
 * `seconds` from the rest state (h35k_align.h), and the loop slot with them. A
 * retriggered or alternating LFO ramps once from the rest state and holds: it gets that
 * ramp's progress, and the triggers the signal fires are not replayed. */
void h35k_modfactory2_align(h35k_modfactory2_state *state, const h35k_modfactory2_config *config,
                            double seconds);

#endif /* H35K_MODFACTORY2_H */
