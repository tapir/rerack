/* Stutter's knobs to its config: the page conversions and the DSP words,
 * synthesizer words and MDAC codes they set, in the firmware's knob order.
 */
#ifndef H35K_STUTTER_SETUP_H
#define H35K_STUTTER_SETUP_H

#include "h35k_stutter.h"

/* Stutter actions, for the trigger knobs: 0..34, the page's action list. */
#define H35K_STUTTER_SETUP_KNOBS(X)                                                                \
  X(trigger_1, trigger_1, "trigger1", 0, 1, 0)                                                     \
  X(trigger_2, trigger_2, "trigger2", 0, 1, 0)                                                     \
  X(trigger_3, trigger_3, "trigger3", 0, 1, 0)                                                     \
  X(trigger_4, trigger_4, "trigger4", 0, 1, 0)                                                     \
  X(auto_off, auto_off, "auto", 0, 1, 0)                                                           \
  X(speed, speed, "speed", 0, 100, 85)                                                             \
  X(program, program, "program", 0, 3, 0)                                                          \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "rightmix", 0, 100, 100)                                                 \
  X(length_1, length_1, "length 1", 0, 500, 81)                                                    \
  X(length_2, length_2, "length 2", 0, 500, 178)                                                   \
  X(count_1, count_1, "count 1", 0, 16, 8)                                                         \
  X(count_2, count_2, "count 2", 0, 16, 4)                                                         \
  X(trigger_1a, trigger_1a, "trig 1a", 0, 34, 3)                                                   \
  X(trigger_1b, trigger_1b, "trig 1b", 0, 34, 12)                                                  \
  X(trigger_2a, trigger_2a, "trig 2a", 0, 34, 32)                                                  \
  X(trigger_2b, trigger_2b, "trig 2b", 0, 34, 34)                                                  \
  X(trigger_3a, trigger_3a, "trig 3a", 0, 34, 9)                                                   \
  X(trigger_3b, trigger_3b, "trig 3b", 0, 34, 22)                                                  \
  X(trigger_4a, trigger_4a, "trig 4a", 0, 34, 1)                                                   \
  X(trigger_4b, trigger_4b, "trig 4b", 0, 34, 5)                                                   \
  X(left_pitch, left_pitch, "l pitch", -2400, 1200, -7)                                            \
  X(left_delay, left_delay, "l delay", 0, 1000, 25)                                                \
  X(right_pitch, right_pitch, "r pitch", -2400, 1200, 7)                                           \
  X(right_delay, right_delay, "r delay", 0, 1000, 25)                                              \
  X(left_feedback, left_feedback, "l fdback", 0, 100, 0)                                           \
  X(right_feedback, right_feedback, "r fdback", 0, 100, 0)                                         \
  X(up_1_rate, up_1_rate, "up1 rate", 0, 100, 20)                                                  \
  X(up_1_max, up_1_max, "up1 max", -1200, 1200, 700)                                               \
  X(down_1_rate, down_1_rate, "dn1 rate", 0, 100, 20)                                              \
  X(down_1_min, down_1_min, "dn1 min", -1200, 1200, 700)                                           \
  X(up_2_rate, up_2_rate, "up2 rate", 0, 100, 40)                                                  \
  X(up_2_max, up_2_max, "up2 max", -1200, 1200, 900)                                               \
  X(down_2_rate, down_2_rate, "dn2 rate", 0, 100, 40)                                              \
  X(down_2_min, down_2_min, "dn2 min", -1200, 1200, 900)                                           \
  X(random_pitch_1, random_pitch_1, "rand1max", -1200, 1200, 700)                                  \
  X(random_pitch_2, random_pitch_2, "rand2max", -1200, 1200, 700)                                  \
  X(low_note, low_note, "low note", 0, 46, 12)                                                     \
  X(high_note, high_note, "highnote", 0, 4, 2)                                                     \
  X(source, source, "source", 5, 95, 90)

typedef struct {
  int trigger_1;      /* 0..1: each change fires trigger 1's two actions */
  int trigger_2;      /* 0..1 */
  int trigger_3;      /* 0..1 */
  int trigger_4;      /* 0..1 */
  int auto_off;       /* 0..1: 0 the sequencer runs the program, 1 it stops */
  int speed;          /* 0..100: the sequencer's rate */
  int program;        /* 0..3: the sequencer's action list */
  int left_mix;       /* 0..100 %: dry to wet */
  int right_mix;      /* 0..100 %: dry to wet */
  int length_1;       /* 0..500 ms: stutter 1's stretch */
  int length_2;       /* 0..500 ms */
  int count_1;        /* 0..16: stutter 1's repeats */
  int count_2;        /* 0..16 */
  int trigger_1a;     /* 0..34: an action */
  int trigger_1b;     /* 0..34 */
  int trigger_2a;     /* 0..34 */
  int trigger_2b;     /* 0..34 */
  int trigger_3a;     /* 0..34 */
  int trigger_3b;     /* 0..34 */
  int trigger_4a;     /* 0..34 */
  int trigger_4b;     /* 0..34 */
  int left_pitch;     /* -2400..1200 cents */
  int left_delay;     /* 0..1000 ms */
  int right_pitch;    /* -2400..1200 cents */
  int right_delay;    /* 0..1000 ms */
  int left_feedback;  /* 0..100 % */
  int right_feedback; /* 0..100 %: no effect, no DSP reads the right A/D input */
  int up_1_rate;      /* 0..100: sweep 1's rise */
  int up_1_max;       /* -1200..1200 cents */
  int down_1_rate;    /* 0..100: sweep 1's fall */
  int down_1_min;     /* -1200..1200 cents */
  int up_2_rate;      /* 0..100 */
  int up_2_max;       /* -1200..1200 cents */
  int down_2_rate;    /* 0..100 */
  int down_2_min;     /* -1200..1200 cents */
  int random_pitch_1; /* -1200..1200 cents: the random pitch's range */
  int random_pitch_2; /* -1200..1200 cents */
  int low_note;       /* 0..46: the deglitch's low note */
  int high_note;      /* 0..4: its high note */
  int source;         /* 5..95: polyphonic to solo */
} h35k_stutter_setup_raw;

int h35k_stutter_setup_config(const h35k_stutter_setup_raw *raw, h35k_stutter_config *config);

#endif /* H35K_STUTTER_SETUP_H */
