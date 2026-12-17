/* Vocoder's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_VOCODER_SETUP_H
#define H35K_VOCODER_SETUP_H

#include "h35k_vocoder.h"

#define H35K_VOCODER_SETUP_KNOBS(X)                                                                \
  X(formant_speed, formant_speed, "f speed", 0, 100, 10)                                           \
  X(envelope_speed, envelope_speed, "envspeed", 0, 100, 20)                                        \
  X(formant_shift, formant_shift, "f shift", 0, 1000, 0)                                           \
  X(depth, depth, "depth", 0, 100, 100)                                                            \
  X(width, width, "width", 0, 100, 50)                                                             \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(max_resonance, max_resonance, "max res", 0, 1000, 999)                                         \
  X(min_error, min_error, "min err", 0, 1000, 20)                                                  \
  X(gate_threshold, gate_threshold, "gate", 0, 100, 5)

typedef struct {
  int formant_speed;  /* 0..100 %: how fast the filter follows the voice's spectrum */
  int envelope_speed; /* 0..100 %: how fast it follows the voice's level */
  int formant_shift;  /* 0..1000: 0..100.0 % */
  int depth;          /* 0..100 % pseudo-stereo; 0 is mono */
  int width;          /* 0..100: 0..10.0 ms of pseudo-stereo delay */
  int mix;            /* 0..100 %: dry to wet */
  int max_resonance;  /* 0..1000: 0..100.0 %, the largest reflection coefficient */
  int min_error;      /* 0..1000: 0..100.0 %, the residual that ends the analysis */
  int gate_threshold; /* 0..100 %: the voice's peak below which the filter mutes */
} h35k_vocoder_setup_raw;

int h35k_vocoder_setup_config(const h35k_vocoder_setup_raw *raw, h35k_vocoder_config *config);

#endif /* H35K_VOCODER_SETUP_H */
