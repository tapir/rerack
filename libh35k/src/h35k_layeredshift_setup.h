/* Layered Shift's knobs to its config: the page conversions and the DSP words,
 * synthesizer words and MDAC codes they set, in the firmware's knob order.
 */
#ifndef H35K_LAYEREDSHIFT_SETUP_H
#define H35K_LAYEREDSHIFT_SETUP_H

#include "h35k_layeredshift.h"

#define H35K_LAYEREDSHIFT_SETUP_KNOBS(X)                                                           \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "rightmix", 0, 100, 100)                                                 \
  X(left_feedback, left_feedback, "l fdback", 0, 100, 0)                                           \
  X(right_feedback, right_feedback, "r fdback", 0, 100, 0)                                         \
  X(left_pitch, left_pitch, "l pitch", -2400, 1200, 12)                                            \
  X(left_delay, left_delay, "l delay", 0, 1000, 25)                                                \
  X(right_pitch, right_pitch, "r pitch", -2400, 1200, -12)                                         \
  X(right_delay, right_delay, "r delay", 0, 1000, 25)                                              \
  X(low_note, low_note, "low note", 0, 46, 12)                                                     \
  X(high_note, high_note, "highnote", 0, 4, 2)                                                     \
  X(source, source, "source", 5, 95, 94)                                                           \
  X(sustain, sustain, "sustain", 0, 1, 1)

typedef struct {
  int left_mix;       /* 0..100 %: dry to wet */
  int right_mix;      /* 0..100 %: dry to wet */
  int left_feedback;  /* 0..100 % */
  int right_feedback; /* 0..100 % */
  int left_pitch;     /* -2400..1200 cents */
  int left_delay;     /* 0..1000 ms */
  int right_pitch;    /* -2400..1200 cents */
  int right_delay;    /* 0..1000 ms */
  int low_note;       /* 0..46: deglitch low note (9 Hz..C7) */
  int high_note;      /* 0..4: deglitch high note (C4..C8) */
  int source;         /* 5..95: polyphonic to solo */
  int sustain;        /* 0..1: 0 sustain on (freeze), 1 normal */
} h35k_layeredshift_setup_raw;

int h35k_layeredshift_setup_config(const h35k_layeredshift_setup_raw *raw,
                                   h35k_layeredshift_config *config);

#endif /* H35K_LAYEREDSHIFT_SETUP_H */
