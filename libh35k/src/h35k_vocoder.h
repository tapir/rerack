/* Eventide H3500 Vocoder, algorithm 115 (manual pages 84-85): 19-stage Schur
 * LPC spectral analysis of the right modulator input applied to the left
 * carrier input through a 19-stage all-pole lattice synthesizer, formant-shift
 * resampler, coefficient/envelope gliding, and pseudo-stereo delay line.
 */
#ifndef H35K_VOCODER_H
#define H35K_VOCODER_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum {
  H35K_VOCODER_POLES = 19,
  H35K_VOCODER_ANALYSIS_SAMPLES = 512,
  H35K_VOCODER_RING_WORDS = 1024,
  H35K_VOCODER_LINE_WORDS = 1024,
  H35K_VOCODER_HOP_FRAMES = 900
};

enum {
  H35K_VOCODER_FORMANT_SPEED = 0,
  H35K_VOCODER_ENVELOPE_SPEED,
  H35K_VOCODER_FORMANT_SHIFT,
  H35K_VOCODER_DEPTH,
  H35K_VOCODER_WIDTH,
  H35K_VOCODER_MIX,
  H35K_VOCODER_MAX_RESONANCE,
  H35K_VOCODER_MIN_ERROR,
  H35K_VOCODER_GATE_THRESHOLD,
  H35K_VOCODER_KNOBS
};

typedef struct {
  int16_t formant_speed;
  int16_t formant_keep;
  int16_t envelope_speed;
  int16_t envelope_keep;
  int16_t formant_shift;
  int16_t depth;
  int16_t width;
  int16_t gate_threshold;
  int16_t max_resonance;
  int16_t min_error;
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_vocoder_config;

typedef struct {
  int16_t analysis_buf[H35K_VOCODER_RING_WORDS];
  uint16_t analysis_pos;
  int16_t line[H35K_VOCODER_LINE_WORDS];
  uint16_t line_pos;

  /* 3-sample anti-aliasing/reconstruction biquad histories (carrier, modulator, synth). */
  int16_t car_z[2];
  int16_t mod_z[2];
  int16_t syn_z[2];
  int16_t in_l_prev;
  int16_t carrier_dec;
  int16_t mod_dec_prev;
  int16_t mod_pre;
  int16_t mod_pre_prev;
  int16_t shift_sample;
  int16_t shift_frac;
  int16_t shift_skip;
  uint8_t shift_advance;

  /* Active 3-sample parameters latched at sub-frame 0. */
  int16_t active_shift;
  int16_t active_width;
  int16_t active_depth;

  /* 19-stage all-pole lattice synthesizer & coefficient smoother. */
  int16_t lattice_b[H35K_VOCODER_POLES];
  int16_t k_cur[H35K_VOCODER_POLES];
  int16_t k_target[H35K_VOCODER_POLES];
  int16_t gain_cur;
  int16_t gain_target;
  int16_t synth_out;
  int16_t synth_in;
  int16_t interp_out;
  int16_t wet_out[H35K_CHANNELS];

  uint16_t hop_count;
  uint8_t sub_frame;  /* 0..2 */
  uint8_t glide_half; /* 0..1 */
} h35k_vocoder_state;

/* 19-pole Schur LPC analysis on 512 decimated samples. Writes 19 reflection
 * coefficients (when peak >= gate_threshold) and excitation gain; returns 1
 * when active or 0 when gated (gain = 0, coeff untouched). */
int h35k_vocoder_analyze(const int16_t samples[H35K_VOCODER_ANALYSIS_SAMPLES],
                         int16_t gate_threshold, int16_t max_resonance, int16_t min_error,
                         int16_t coeff[H35K_VOCODER_POLES], int16_t *gain_out);

void h35k_vocoder_state_init(h35k_vocoder_state *state, const h35k_vocoder_config *config);

void h35k_vocoder_process_split(h35k_vocoder_state *state, const h35k_vocoder_config *config,
                                const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                int16_t *out_r, size_t frames);

void h35k_vocoder_process_f32(h35k_vocoder_state *state, const h35k_vocoder_config *config,
                              const float *in_l, const float *in_r, float *out_l, float *out_r,
                              size_t frames);

void h35k_vocoder_process_interleaved(h35k_vocoder_state *state, const h35k_vocoder_config *config,
                                      const int16_t *in, int16_t *out, size_t frames);

void h35k_vocoder_process_frame(h35k_vocoder_state *state, const h35k_vocoder_config *config,
                                const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_VOCODER_H */
