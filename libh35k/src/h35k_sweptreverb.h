/* Eventide H3500 Swept Reverb, algorithm 106 (manual pages 60-62): six
 * modulated delay lines inside a 6x6 Hadamard feedback reverb tank with
 * glide-pause sweep control.
 */
#ifndef H35K_SWEPTREVERB_H
#define H35K_SWEPTREVERB_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_digiplex_design.h"

enum { H35K_SWEPTREVERB_LINES = 6, H35K_SWEPTREVERB_DELAY_WORDS = 0x10000 };

enum {
  H35K_SWEPTREVERB_M_DELAY = 0,
  H35K_SWEPTREVERB_M_RATE,
  H35K_SWEPTREVERB_M_DEPTH,
  H35K_SWEPTREVERB_M_FDBACK,
  H35K_SWEPTREVERB_MIX,
  H35K_SWEPTREVERB_REPEAT,
  H35K_SWEPTREVERB_GLIDE_SPEED,
  H35K_SWEPTREVERB_GLIDE_ENABLE,
  H35K_SWEPTREVERB_RATE1,
  H35K_SWEPTREVERB_DEPTH1 = 14,
  H35K_SWEPTREVERB_DELAY1 = 20,
  H35K_SWEPTREVERB_KNOBS = 26
};

typedef struct {
  int16_t feedback_gain;
  int16_t input_gain;
  uint16_t line_offset[H35K_SWEPTREVERB_LINES]; /* [0] is always 0 */
  int16_t rate[H35K_SWEPTREVERB_LINES];
  int16_t base_delay[H35K_SWEPTREVERB_LINES];
  int16_t depth[H35K_SWEPTREVERB_LINES];
  int16_t target[H35K_SWEPTREVERB_LINES];
  int16_t init_current[H35K_SWEPTREVERB_LINES];
  h35k_digiplex_design_sweep sweep;
  int16_t raw[H35K_SWEPTREVERB_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_sweptreverb_config;

typedef struct {
  int16_t delay[H35K_SWEPTREVERB_DELAY_WORDS];
  uint16_t write_pos;
  uint16_t write_addr[H35K_SWEPTREVERB_LINES];
  uint16_t read_addr[H35K_SWEPTREVERB_LINES];
  int16_t line_cur[H35K_SWEPTREVERB_LINES];
  int16_t line_target[H35K_SWEPTREVERB_LINES];
  int16_t line_frac[H35K_SWEPTREVERB_LINES];
  int16_t pending_frac[2];
  int16_t filter_coef[H35K_SWEPTREVERB_LINES];
  int16_t filter_out[H35K_SWEPTREVERB_LINES];
  int16_t tank_in[H35K_SWEPTREVERB_LINES];
  int16_t tank_fb[H35K_SWEPTREVERB_LINES];
  int16_t out_prev[2];
  int16_t in_prev;
  int16_t fb_gain_active;
  int16_t rng_a;
  int16_t rng_b;
  int16_t rng_prev;
  uint8_t phase;
  uint8_t tick_phase;
  h35k_sweptreverb_config live;
} h35k_sweptreverb_state;

/* One knob turn as the firmware's edit routine applies it; setup and the frame function share it.
 * `target` are the lines' glide targets, `current` their positions, which a jump sets. */
void h35k_sweptreverb_apply_knob(h35k_sweptreverb_config *params, unsigned knob, int16_t value,
                                 int16_t target[6], int16_t current[6]);

void h35k_sweptreverb_state_init(h35k_sweptreverb_state *state,
                                 const h35k_sweptreverb_config *config);

void h35k_sweptreverb_process_split(h35k_sweptreverb_state *state,
                                    const h35k_sweptreverb_config *config, const int16_t *in_l,
                                    const int16_t *in_r, int16_t *out_l, int16_t *out_r,
                                    size_t frames);

void h35k_sweptreverb_process_f32(h35k_sweptreverb_state *state,
                                  const h35k_sweptreverb_config *config, const float *in_l,
                                  const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_sweptreverb_process_interleaved(h35k_sweptreverb_state *state,
                                          const h35k_sweptreverb_config *config, const int16_t *in,
                                          int16_t *out, size_t frames);

void h35k_sweptreverb_process_frame(h35k_sweptreverb_state *state,
                                    const h35k_sweptreverb_config *config,
                                    const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the six random glide sweeps where they stand `seconds` from the rest state
 * (h35k_align.h) in bounded time, and the three-frame and timekeeper phases with them. The
 * lines are exact up to 3 * H35K_DIGIPLEX_CORE_SWEEP_STEPS frames and for as long as they
 * retarget rarely; beyond that they follow the rule of h35k_digiplex_core_sweep. The random
 * words are always exact. */
void h35k_sweptreverb_align(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *config,
                            double seconds);

#endif /* H35K_SWEPTREVERB_H */
