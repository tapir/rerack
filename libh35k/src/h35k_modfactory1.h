/* Eventide H3500 mod factory|one, algorithm 122 (manual pages 105-112): a
 * patchable modular: two modulated delays with feedback and loop, two
 * state-variable filters, two LFOs (free, one-shot or up/down), two envelope
 * followers with duckers, two amplitude modulators, four two-input mixers, two
 * modulation scalers, two smoothed knobs, noise and constants, every module
 * input patched from one of 26 sources; then the analog Mix stage.
 *
 * Ports the TMS32010 programs $7A10 (patch bay, mixers, AM, mod scalers),
 * $7A11 (delays, envelopes, duckers) and $7A12 (filters, LFOs, knob glides),
 * which run a four-frame loop and trade three words each way per frame.
 */
#ifndef H35K_MODFACTORY1_H
#define H35K_MODFACTORY1_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_modfactory_core.h"

enum {
  H35K_MODFACTORY1_LEFT_OUT = 0, /* the 28 patch destinations, NRPN 0..27 */
  H35K_MODFACTORY1_RIGHT_OUT,
  H35K_MODFACTORY1_MIX_1A_IN,
  H35K_MODFACTORY1_MIX_1B_IN,
  H35K_MODFACTORY1_MIX_2A_IN,
  H35K_MODFACTORY1_MIX_2B_IN,
  H35K_MODFACTORY1_MIX_3A_IN,
  H35K_MODFACTORY1_MIX_3B_IN,
  H35K_MODFACTORY1_MIX_4A_IN,
  H35K_MODFACTORY1_MIX_4B_IN,
  H35K_MODFACTORY1_AM_1_IN,
  H35K_MODFACTORY1_AM_1_MOD,
  H35K_MODFACTORY1_AM_2_IN,
  H35K_MODFACTORY1_AM_2_MOD,
  H35K_MODFACTORY1_DELAY_1_IN,
  H35K_MODFACTORY1_DELAY_1_MOD_IN,
  H35K_MODFACTORY1_DELAY_2_IN,
  H35K_MODFACTORY1_DELAY_2_MOD_IN,
  H35K_MODFACTORY1_FILTER_1_IN,
  H35K_MODFACTORY1_FILTER_1_MOD_IN,
  H35K_MODFACTORY1_FILTER_2_IN,
  H35K_MODFACTORY1_FILTER_2_MOD_IN,
  H35K_MODFACTORY1_ENV_1_IN,
  H35K_MODFACTORY1_ENV_2_IN,
  H35K_MODFACTORY1_LFO_1_IN,
  H35K_MODFACTORY1_LFO_2_IN,
  H35K_MODFACTORY1_MOD_SCALE_1_IN,
  H35K_MODFACTORY1_MOD_SCALE_2_IN,
  H35K_MODFACTORY1_KNOB_1, /* NRPN 30 onwards */
  H35K_MODFACTORY1_KNOB_2,
  H35K_MODFACTORY1_MIX,
  H35K_MODFACTORY1_BPM,
  H35K_MODFACTORY1_CUTOFF_1,
  H35K_MODFACTORY1_CUTOFF_2,
  H35K_MODFACTORY1_Q_1,
  H35K_MODFACTORY1_Q_2,
  H35K_MODFACTORY1_TYPE_1,
  H35K_MODFACTORY1_TYPE_2,
  H35K_MODFACTORY1_MOD_AMOUNT_1,
  H35K_MODFACTORY1_MOD_AMOUNT_2,
  H35K_MODFACTORY1_DELAY_1,
  H35K_MODFACTORY1_DELAY_2,
  H35K_MODFACTORY1_DELAY_1_BPM,
  H35K_MODFACTORY1_DELAY_2_BPM,
  H35K_MODFACTORY1_DELAY_1_FEEDBACK,
  H35K_MODFACTORY1_DELAY_2_FEEDBACK,
  H35K_MODFACTORY1_LOOP_1,
  H35K_MODFACTORY1_LOOP_2,
  H35K_MODFACTORY1_DELAY_1_MOD,
  H35K_MODFACTORY1_DELAY_2_MOD,
  H35K_MODFACTORY1_LFO_1_FREQ,
  H35K_MODFACTORY1_LFO_2_FREQ,
  H35K_MODFACTORY1_LFO_1_BPM,
  H35K_MODFACTORY1_LFO_2_BPM,
  H35K_MODFACTORY1_LFO_1_WAVE,
  H35K_MODFACTORY1_LFO_2_WAVE,
  H35K_MODFACTORY1_LFO_1_THRESHOLD,
  H35K_MODFACTORY1_LFO_2_THRESHOLD,
  H35K_MODFACTORY1_LFO_1_MOD,
  H35K_MODFACTORY1_LFO_2_MOD,
  H35K_MODFACTORY1_ENV_1_ATTACK,
  H35K_MODFACTORY1_ENV_2_ATTACK,
  H35K_MODFACTORY1_ENV_1_DECAY,
  H35K_MODFACTORY1_ENV_2_DECAY,
  H35K_MODFACTORY1_ENV_1_THRESHOLD,
  H35K_MODFACTORY1_ENV_2_THRESHOLD,
  H35K_MODFACTORY1_ENV_1_RATIO,
  H35K_MODFACTORY1_ENV_2_RATIO,
  H35K_MODFACTORY1_AM_1_AMOUNT,
  H35K_MODFACTORY1_AM_2_AMOUNT,
  H35K_MODFACTORY1_AM_1_OFFSET,
  H35K_MODFACTORY1_AM_2_OFFSET,
  H35K_MODFACTORY1_MIX_1A,
  H35K_MODFACTORY1_MIX_1B,
  H35K_MODFACTORY1_MIX_2A,
  H35K_MODFACTORY1_MIX_2B,
  H35K_MODFACTORY1_MIX_3A,
  H35K_MODFACTORY1_MIX_3B,
  H35K_MODFACTORY1_MIX_4A,
  H35K_MODFACTORY1_MIX_4B,
  H35K_MODFACTORY1_MOD_SCALE_1,
  H35K_MODFACTORY1_MOD_SCALE_2,
  H35K_MODFACTORY1_KNOBS
};

enum {
  H35K_MODFACTORY1_DESTS = H35K_MODFACTORY_CORE_DESTS,
  H35K_MODFACTORY1_SOURCES = H35K_MODFACTORY_CORE_SOURCES,
  H35K_MODFACTORY1_DELAY_WORDS = 0x10000
};

typedef struct {
  h35k_modfactory_core_config core;
  int16_t feedback[2];
  int16_t delay[2];       /* in 32-sample steps */
  int16_t delay_depth[2]; /* samples per full-scale modulation */
  int16_t attack[2];
  int16_t release[2];
  int16_t env_threshold[2];
  int16_t env_ratio[2];
  int16_t cutoff[2];
  int16_t q[2];
  int16_t cutoff_mod[2];
  uint8_t filter_type[2]; /* 0 lowpass, 1 bandpass, 2 highpass */
  int16_t lfo_rate[2];
  int16_t lfo_wave[2]; /* offset into the waveform table */
  int16_t lfo_mode[2]; /* 0 free, 1 one-shot, 2 up and down */
  int16_t lfo_mod[2];
  int16_t lfo_rearm[2];
  int16_t knob[2]; /* the knob positions, scaled */
  int16_t knob_raw[2];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_modfactory1_config;

typedef struct {
  /* patch bay and DSP1 modules */
  h35k_modfactory_core_state core;
  int16_t to_delay[3];
  int16_t to_filter[3];
  /* delays and envelopes */
  int16_t delay_mem[H35K_MODFACTORY1_DELAY_WORDS];
  uint16_t delay_ptr;
  int16_t delay_in[2][4];
  int16_t delay_mod[2];
  int16_t delay_out[2][4];
  int16_t delay_block[2][4];
  int16_t taps[5];
  uint16_t tap_frac;
  int16_t env_in[2];
  int16_t env[2];
  uint16_t env_lo[2];
  int16_t duck[2];
  int16_t duck_level;
  /* filters, LFOs and knobs */
  int16_t lp[2];
  int16_t bp[2];
  int16_t hp[2];
  int16_t coef[2];
  int16_t filter_in[2];
  int16_t cutoff_in[2];
  int16_t lfo_in[2];
  int16_t phase[2];
  uint16_t phase_lo[2];
  int16_t lfo[2];
  int16_t ramp[2];
  int16_t toggle[2];
  int16_t armed[2];
  int16_t peak[2];
  int16_t knob[2];
  uint16_t knob_lo[2];
  int16_t knob_target[2];
  int16_t knob_step[2];
  int16_t knob_prev[2];
  int16_t knob_clock[2];
  int16_t knob_raw[2];
  uint8_t slot;
} h35k_modfactory1_state;

void h35k_modfactory1_state_init(h35k_modfactory1_state *state,
                                 const h35k_modfactory1_config *config);

void h35k_modfactory1_process_split(h35k_modfactory1_state *state,
                                    const h35k_modfactory1_config *config, const int16_t *in_l,
                                    const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                    size_t frames);

void h35k_modfactory1_process_f32(h35k_modfactory1_state *state,
                                  const h35k_modfactory1_config *config, const float *in_l,
                                  const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_modfactory1_process_interleaved(h35k_modfactory1_state *state,
                                          const h35k_modfactory1_config *config, const int16_t *in,
                                          int16_t *out, size_t frames);

void h35k_modfactory1_process_frame(h35k_modfactory1_state *state,
                                    const h35k_modfactory1_config *config,
                                    const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the LFOs and the noise source where they stand `seconds` from the rest state
 * (h35k_align.h), and the loop slot with them. A one-shot or up-and-down LFO ramps
 * once from the rest state and holds: it gets that ramp's progress, and the triggers
 * the signal fires are not replayed. */
void h35k_modfactory1_align(h35k_modfactory1_state *state, const h35k_modfactory1_config *config,
                            double seconds);

#endif /* H35K_MODFACTORY1_H */
