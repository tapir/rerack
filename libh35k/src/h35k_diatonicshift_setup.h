/* Diatonic Shift's knobs to its config: the page conversions and the DSP words,
 * synthesizer words and MDAC codes they set, in the firmware's knob order.
 */
#ifndef H35K_DIATONICSHIFT_SETUP_H
#define H35K_DIATONICSHIFT_SETUP_H

#include "h35k_diatonicshift.h"

#define H35K_DIATONICSHIFT_SETUP_KNOBS(X)                                                          \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "rightmix", 0, 100, 100)                                                 \
  X(left_feedback, left_feedback, "l fdback", 0, 100, 0)                                           \
  X(right_feedback, right_feedback, "r fdback", 0, 100, 0)                                         \
  X(key, key, "key", 0, 11, 0)                                                                     \
  X(left_voice, left_voice, "l voice", 0, 20, 9)                                                   \
  X(right_voice, right_voice, "r voice", 0, 20, 11)                                                \
  X(delay, delay, "delay", 0, 1000, 25)                                                            \
  X(low_note, low_note, "low note", 0, 46, 12)                                                     \
  X(high_note, high_note, "highnote", 0, 4, 2)                                                     \
  X(source, source, "source", 5, 95, 70)                                                           \
  X(scale_1_0, scale_1[0], "sc1 c", -2400, 1200, 0)                                                \
  X(scale_1_1, scale_1[1], "sc1 db", -2400, 1200, 0)                                               \
  X(scale_1_2, scale_1[2], "sc1 d", -2400, 1200, 0)                                                \
  X(scale_1_3, scale_1[3], "sc1 eb", -2400, 1200, 0)                                               \
  X(scale_1_4, scale_1[4], "sc1 e", -2400, 1200, 0)                                                \
  X(scale_1_5, scale_1[5], "sc1 f", -2400, 1200, 0)                                                \
  X(scale_1_6, scale_1[6], "sc1 gb", -2400, 1200, 0)                                               \
  X(scale_1_7, scale_1[7], "sc1 g", -2400, 1200, 0)                                                \
  X(scale_1_8, scale_1[8], "sc1 ab", -2400, 1200, 0)                                               \
  X(scale_1_9, scale_1[9], "sc1 a", -2400, 1200, 0)                                                \
  X(scale_1_10, scale_1[10], "sc1 bb", -2400, 1200, 0)                                             \
  X(scale_1_11, scale_1[11], "sc1 b", -2400, 1200, 0)                                              \
  X(scale_2_0, scale_2[0], "sc2 c", -2400, 1200, 0)                                                \
  X(scale_2_1, scale_2[1], "sc2 db", -2400, 1200, 0)                                               \
  X(scale_2_2, scale_2[2], "sc2 d", -2400, 1200, 0)                                                \
  X(scale_2_3, scale_2[3], "sc2 eb", -2400, 1200, 0)                                               \
  X(scale_2_4, scale_2[4], "sc2 e", -2400, 1200, 0)                                                \
  X(scale_2_5, scale_2[5], "sc2 f", -2400, 1200, 0)                                                \
  X(scale_2_6, scale_2[6], "sc2 gb", -2400, 1200, 0)                                               \
  X(scale_2_7, scale_2[7], "sc2 g", -2400, 1200, 0)                                                \
  X(scale_2_8, scale_2[8], "sc2 ab", -2400, 1200, 0)                                               \
  X(scale_2_9, scale_2[9], "sc2 a", -2400, 1200, 0)                                                \
  X(scale_2_10, scale_2[10], "sc2 bb", -2400, 1200, 0)                                             \
  X(scale_2_11, scale_2[11], "sc2 b", -2400, 1200, 0)                                              \
  X(quantize, quantize, "quantize", 0, 1, 1)

typedef struct {
  int left_mix;       /* 0..100 %: dry to wet */
  int right_mix;      /* 0..100 %: dry to wet */
  int left_feedback;  /* 0..100 % */
  int right_feedback; /* 0..100 % */
  int key;            /* 0..11: C..B */
  int left_voice;     /* 0..20: 19 built-in intervals + Scale 1 (19) + Scale 2 (20) */
  int right_voice;    /* 0..20 */
  int delay;          /* 0..1000 ms */
  int low_note;       /* 0..46: deglitch low note (9 Hz..C7) */
  int high_note;      /* 0..4: deglitch high note (C4..C8) */
  int source;         /* 5..95: polyphonic to solo */
  int scale_1[12];    /* -2400..1200 cents per chromatic note C..B */
  int scale_2[12];    /* -2400..1200 cents per chromatic note C..B */
  int quantize;       /* 0..1: 0 quantize on, 1 quantize off */
} h35k_diatonicshift_setup_raw;

int h35k_diatonicshift_setup_config(const h35k_diatonicshift_setup_raw *raw,
                                    h35k_diatonicshift_config *config);

#endif /* H35K_DIATONICSHIFT_SETUP_H */
