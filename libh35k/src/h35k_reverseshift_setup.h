/* Reverse Shift's knobs to its config: the page conversions and the DSP words,
 * synthesizer words and MDAC codes they set, in the firmware's knob order.
 */
#ifndef H35K_REVERSESHIFT_SETUP_H
#define H35K_REVERSESHIFT_SETUP_H

#include "h35k_reverseshift.h"

#define H35K_REVERSESHIFT_SETUP_KNOBS(X)                                                           \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "rightmix", 0, 100, 100)                                                 \
  X(left_feedback, left_feedback, "l fdback", 0, 100, 0)                                           \
  X(right_feedback, right_feedback, "r fdback", 0, 100, 0)                                         \
  X(left_pitch, left_pitch, "l pitch", -2400, 1200, 0)                                             \
  X(left_length, left_length, "l length", 1, 1400, 1399)                                           \
  X(right_pitch, right_pitch, "r pitch", -2400, 1200, 0)                                           \
  X(right_length, right_length, "r length", 1, 1400, 1400)                                         \
  X(sustain, sustain, "sustain", 0, 1, 1)

typedef struct {
  int left_mix;       /* 0..100 %: dry to wet */
  int right_mix;      /* 0..100 %: dry to wet */
  int left_feedback;  /* 0..100 % */
  int right_feedback; /* 0..100 % */
  int left_pitch;     /* -2400..1200 cents */
  int left_length;    /* 1..1400 ms: reverse splice length */
  int right_pitch;    /* -2400..1200 cents */
  int right_length;   /* 1..1400 ms */
  int sustain;        /* 0..1: 0 sustain on (freeze), 1 normal */
} h35k_reverseshift_setup_raw;

int h35k_reverseshift_setup_config(const h35k_reverseshift_setup_raw *raw,
                                   h35k_reverseshift_config *config);

#endif /* H35K_REVERSESHIFT_SETUP_H */
