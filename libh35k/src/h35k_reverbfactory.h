/* Eventide H3500 Reverb Factory, algorithm 107 (manual pages 63-65): six-line
 * Hadamard feedback reverb tank with two-band shelving EQ per line and an
 * input-level gate switching between On and Off decay/EQ sets.
 */
#ifndef H35K_REVERBFACTORY_H
#define H35K_REVERBFACTORY_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum { H35K_REVERBFACTORY_LINES = 6, H35K_REVERBFACTORY_DELAY_WORDS = 0x10000 };

enum {
  H35K_REVERBFACTORY_PREDELAY = 0,
  H35K_REVERBFACTORY_ON_DECAY,
  H35K_REVERBFACTORY_OFF_DECAY,
  H35K_REVERBFACTORY_GATE_TIME,
  H35K_REVERBFACTORY_MIX,
  H35K_REVERBFACTORY_ON_LOW_FREQ,
  H35K_REVERBFACTORY_ON_LOW_DB,
  H35K_REVERBFACTORY_ON_HIGH_FREQ,
  H35K_REVERBFACTORY_ON_HIGH_DB,
  H35K_REVERBFACTORY_OFF_LOW_FREQ,
  H35K_REVERBFACTORY_OFF_LOW_DB,
  H35K_REVERBFACTORY_OFF_HIGH_FREQ,
  H35K_REVERBFACTORY_OFF_HIGH_DB,
  H35K_REVERBFACTORY_SPEED,
  H35K_REVERBFACTORY_THRESHOLD,
  H35K_REVERBFACTORY_ENABLE,
  H35K_REVERBFACTORY_DELAY1,
  H35K_REVERBFACTORY_KNOBS = H35K_REVERBFACTORY_DELAY1 + 6
};

typedef struct {
  int16_t on_eq[5];
  int16_t off_eq[5];
  int16_t threshold;
  int16_t speed_decay;
  int16_t gate_ticks;
  uint16_t line_delay[H35K_REVERBFACTORY_LINES]; /* tank order: d1, d4, d5, d6, d2, d3 */
  uint16_t predelay;
  uint8_t gate_enable;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_reverbfactory_config;

typedef struct {
  int16_t delay[H35K_REVERBFACTORY_DELAY_WORDS];
  uint16_t ptr[8]; /* write base, 6 line boundaries, predelay boundary */
  int16_t tank_in[H35K_REVERBFACTORY_LINES];
  int16_t eq_lo_z[H35K_REVERBFACTORY_LINES];
  int16_t eq_hi_z[H35K_REVERBFACTORY_LINES];
  int16_t eq_out[H35K_REVERBFACTORY_LINES];
  int16_t line3_lo_out;
  int16_t line5_lo_out;
  int16_t tap0_prev;
  int16_t tap4_prev;
  int16_t tap5_prev;
  int16_t pre_tap;
  int16_t in_prev;
  int16_t det_in;
  int16_t det_env;
  int16_t det_diff;
  int16_t det_diff_prev;
  int16_t cross_prod;
  int16_t gate_timer;
  uint8_t gate_timer_active;
  uint8_t gate_off;
  uint8_t tank_gate_off;
  uint8_t last_gate_enable;
  uint8_t phase;
  uint8_t tick_phase;
} h35k_reverbfactory_state;

void h35k_reverbfactory_state_init(h35k_reverbfactory_state *state,
                                   const h35k_reverbfactory_config *config);

void h35k_reverbfactory_process_split(h35k_reverbfactory_state *state,
                                      const h35k_reverbfactory_config *config, const int16_t *in_l,
                                      const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                      size_t frames);

void h35k_reverbfactory_process_f32(h35k_reverbfactory_state *state,
                                    const h35k_reverbfactory_config *config, const float *in_l,
                                    const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_reverbfactory_process_interleaved(h35k_reverbfactory_state *state,
                                            const h35k_reverbfactory_config *config,
                                            const int16_t *in, int16_t *out, size_t frames);

void h35k_reverbfactory_process_frame(h35k_reverbfactory_state *state,
                                      const h35k_reverbfactory_config *config,
                                      const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_REVERBFACTORY_H */
