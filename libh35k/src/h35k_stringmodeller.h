/* Eventide H3500 String Modeller, algorithm 118 (manual pages 92-95): six
 * Karplus-Strong plucked string resonators with 5-tap fractional-delay damping
 * filters, excited by filtered noise and the left input, followed by a stereo
 * chorus. Knobs only (MIDI voice allocation is not ported).
 */
#ifndef H35K_STRINGMODELLER_H
#define H35K_STRINGMODELLER_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"

enum { H35K_STRINGMODELLER_VOICES = 6, H35K_STRINGMODELLER_DELAY_WORDS = 0x10000 };

enum {
  H35K_STRINGMODELLER_PITCH = 0,
  H35K_STRINGMODELLER_DECAY,
  H35K_STRINGMODELLER_RELEASE,
  H35K_STRINGMODELLER_SUSTAIN,
  H35K_STRINGMODELLER_GATE,
  H35K_STRINGMODELLER_GATE_MODE,
  H35K_STRINGMODELLER_HOLD,
  H35K_STRINGMODELLER_OFFSET,
  H35K_STRINGMODELLER_NOISE_FREQUENCY,
  H35K_STRINGMODELLER_NOISE_Q,
  H35K_STRINGMODELLER_BRIGHT,
  H35K_STRINGMODELLER_HIGH_AMOUNT,
  H35K_STRINGMODELLER_BAND_AMOUNT,
  H35K_STRINGMODELLER_LOW_AMOUNT,
  H35K_STRINGMODELLER_IN_AMOUNT,
  H35K_STRINGMODELLER_CHORUS,
  H35K_STRINGMODELLER_SPEED,
  H35K_STRINGMODELLER_DEPTH,
  H35K_STRINGMODELLER_MIX,
  H35K_STRINGMODELLER_K_DECAY,
  H35K_STRINGMODELLER_K_GATE,
  H35K_STRINGMODELLER_K_LEVEL,
  H35K_STRINGMODELLER_K_BRIGHT,
  H35K_STRINGMODELLER_V_DECAY,
  H35K_STRINGMODELLER_V_GATE,
  H35K_STRINGMODELLER_V_LEVEL,
  H35K_STRINGMODELLER_V_BRIGHT,
  H35K_STRINGMODELLER_K_RELEASE,
  H35K_STRINGMODELLER_NOTE1,
  H35K_STRINGMODELLER_START1 = H35K_STRINGMODELLER_NOTE1 + H35K_STRINGMODELLER_VOICES,
  H35K_STRINGMODELLER_KNOBS = H35K_STRINGMODELLER_START1 + H35K_STRINGMODELLER_VOICES
};

typedef struct {
  int16_t gate_level;
  uint16_t delay;
  int16_t fir[5];
  int16_t gate_step;
  int16_t pitch_frac;
  uint16_t note_256;
  uint8_t note;
  uint8_t velocity;
  uint8_t gate_attack;
} h35k_stringmodeller_voice_params;

typedef struct {
  int16_t noise_q;
  int16_t noise_freq;
  int16_t high_amt;
  int16_t band_amt;
  int16_t low_amt;
  int16_t in_amt;
  int16_t chorus_speed;
  int16_t chorus_max_delay;
  int16_t chorus_mix;
  int16_t pitch_256;
  uint8_t k_decay;
  uint8_t v_decay;
  uint8_t k_release;
  uint8_t k_bright;
  uint8_t v_bright;
  uint8_t k_gate;
  uint8_t v_gate;
  uint8_t k_level;
  uint8_t v_level;
  h35k_stringmodeller_voice_params voice[H35K_STRINGMODELLER_VOICES];
  int16_t raw[H35K_STRINGMODELLER_KNOBS];
  int16_t mix_dry[H35K_CHANNELS];
  int16_t mix_wet[H35K_CHANNELS];
} h35k_stringmodeller_config;

typedef struct {
  int16_t delay[H35K_STRINGMODELLER_DELAY_WORDS];
  uint16_t write_pos;
  uint16_t write_pos_b1;
  uint16_t write_pos_b2;
  uint16_t voice_wpos[H35K_STRINGMODELLER_VOICES];
  uint16_t voice_rpos[H35K_STRINGMODELLER_VOICES];
  int16_t voice_tap[H35K_STRINGMODELLER_VOICES];
  int16_t voice_write[H35K_STRINGMODELLER_VOICES];
  int16_t voice_z[H35K_STRINGMODELLER_VOICES][4];
  int16_t voice_gate[H35K_STRINGMODELLER_VOICES];
  int16_t noise_a;
  int16_t noise_b;
  int16_t svf_low;
  int16_t svf_band;
  int16_t svf_freq_prev;
  int32_t dc_offset;
  int16_t in_prev;
  int16_t excite_prev;
  int16_t excite_b1;
  int16_t noise_b1;
  int16_t excite_b2;
  int16_t noise_b2;
  int16_t bank1_sum;
  int16_t bank1_sum_d1;
  int16_t bank2_sum;
  int16_t sum_prev;
  int32_t chorus_phase;
  int16_t chorus_step;
  int16_t chorus_w0;
  int16_t chorus_w1;
  int16_t chorus_out;
  uint16_t chorus_pos;
  uint8_t phase;
  h35k_stringmodeller_config live;
} h35k_stringmodeller_state;

/* One knob turn as the firmware's edit routine applies it; setup and the frame function share it.
 * `live_gates` are the running voices' gate levels, NULL in setup. */
void h35k_stringmodeller_apply_knob(h35k_stringmodeller_config *params, unsigned knob,
                                    int16_t value, int16_t *live_gates);

void h35k_stringmodeller_state_init(h35k_stringmodeller_state *state,
                                    const h35k_stringmodeller_config *config);

void h35k_stringmodeller_process_split(h35k_stringmodeller_state *state,
                                       const h35k_stringmodeller_config *config,
                                       const int16_t *in_l, const int16_t *in_r, int16_t *out_l,
                                       int16_t *out_r, size_t frames);

void h35k_stringmodeller_process_f32(h35k_stringmodeller_state *state,
                                     const h35k_stringmodeller_config *config, const float *in_l,
                                     const float *in_r, float *out_l, float *out_r, size_t frames);

void h35k_stringmodeller_process_interleaved(h35k_stringmodeller_state *state,
                                             const h35k_stringmodeller_config *config,
                                             const int16_t *in, int16_t *out, size_t frames);

void h35k_stringmodeller_process_frame(h35k_stringmodeller_state *state,
                                       const h35k_stringmodeller_config *config,
                                       const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

/* Puts the chorus sweep and the noise source where they stand `seconds` from the rest
 * state (h35k_align.h), and the six-frame phase with them. */
void h35k_stringmodeller_align(h35k_stringmodeller_state *state,
                               const h35k_stringmodeller_config *config, double seconds);

#endif /* H35K_STRINGMODELLER_H */
