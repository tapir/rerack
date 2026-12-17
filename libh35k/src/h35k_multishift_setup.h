/* Multi-Shift's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_MULTISHIFT_SETUP_H
#define H35K_MULTISHIFT_SETUP_H

#include "h35k_multishift.h"

#define H35K_MULTISHIFT_SETUP_KNOBS(X)                                                             \
  X(left_pitch, left_pitch, "l pitch", -3600, 3600, 12)                                            \
  X(left_pitch_delay, left_pitch_delay, "l pitch delay", 0, 675, 25)                               \
  X(left_delay, left_delay, "l delay", 0, 700, 175)                                                \
  X(right_pitch, right_pitch, "r pitch", -3600, 3600, -12)                                         \
  X(right_pitch_delay, right_pitch_delay, "r pitch delay", 0, 675, 25)                             \
  X(right_delay, right_delay, "r delay", 0, 700, 350)                                              \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(feedback, feedback, "feedback", -1000, 1000, 0)                                                \
  X(image, image, "image", -100, 100, 100)                                                         \
  X(left_pitch_level, left_pitch_level, "l pitch level", -100, 100, 50)                            \
  X(right_pitch_level, right_pitch_level, "r pitch level", -100, 100, 50)                          \
  X(left_delay_level, left_delay_level, "l delay level", -100, 100, 50)                            \
  X(right_delay_level, right_delay_level, "r delay level", -100, 100, 50)                          \
  X(left_pitch_pan, left_pitch_pan, "l pitch pan", 0, 20, 0)                                       \
  X(right_pitch_pan, right_pitch_pan, "r pitch pan", 0, 20, 20)                                    \
  X(left_delay_pan, left_delay_pan, "l delay pan", 0, 20, 7)                                       \
  X(right_delay_pan, right_delay_pan, "r delay pan", 0, 20, 14)                                    \
  X(left_feedback_1, left_feedback_1, "l feedback1", -100, 100, 70)                                \
  X(left_feedback_2, left_feedback_2, "l feedback2", -100, 100, 70)                                \
  X(left_feedback_1_source, left_feedback_1_source, "l fb1 source", 0, 3, 0)                       \
  X(left_feedback_2_source, left_feedback_2_source, "l fb2 source", 0, 3, 2)                       \
  X(right_feedback_1, right_feedback_1, "r feedback1", -100, 100, -70)                             \
  X(right_feedback_2, right_feedback_2, "r feedback2", -100, 100, 70)                              \
  X(right_feedback_1_source, right_feedback_1_source, "r fb1 source", 0, 3, 0)                     \
  X(right_feedback_2_source, right_feedback_2_source, "r fb2 source", 0, 3, 2)                     \
  X(left_direction, left_direction, "l direction", 0, 1, 0)                                        \
  X(left_xfade, left_xfade, "l xfade", 0, 1, 1)                                                    \
  X(left_deglitch, left_deglitch, "l deglitch", 0, 1, 1)                                           \
  X(left_splice, left_splice, "l splice", 1, 675, 16)                                              \
  X(right_direction, right_direction, "r direction", 0, 1, 0)                                      \
  X(right_xfade, right_xfade, "r xfade", 0, 1, 1)                                                  \
  X(right_deglitch, right_deglitch, "r deglitch", 0, 1, 1)                                         \
  X(right_splice, right_splice, "r splice", 1, 675, 16)

typedef struct {
  int left_pitch;              /* -3600..3600 cents */
  int left_pitch_delay;        /* 0..675 ms before the left shifter */
  int left_delay;              /* 0..700 ms, the left plain delay tap */
  int right_pitch;             /* -3600..3600 cents */
  int right_pitch_delay;       /* 0..675 ms before the right shifter */
  int right_delay;             /* 0..700 ms, the right plain delay tap */
  int mix;                     /* 0..100 %: dry to wet */
  int feedback;                /* -1000..1000: tenths of a percent, scales the four feedbacks */
  int image;                   /* -100..100 %: output width, 100 as panned, -100 swapped */
  int left_pitch_level;        /* -100..100 %, negative inverts */
  int right_pitch_level;       /* -100..100 %, negative inverts */
  int left_delay_level;        /* -100..100 %, negative inverts */
  int right_delay_level;       /* -100..100 %, negative inverts */
  int left_pitch_pan;          /* 0..20: left to right */
  int right_pitch_pan;         /* 0..20: left to right */
  int left_delay_pan;          /* 0..20: left to right */
  int right_delay_pan;         /* 0..20: left to right */
  int left_feedback_1;         /* -100..100 % of the first source into the left sum */
  int left_feedback_2;         /* -100..100 % of the second source into the left sum */
  int left_feedback_1_source;  /* 0..3: left pitch, left delay, right pitch, right delay */
  int left_feedback_2_source;  /* 0..3: as left_feedback_1_source */
  int right_feedback_1;        /* -100..100 % of the first source into the right sum */
  int right_feedback_2;        /* -100..100 % of the second source into the right sum */
  int right_feedback_1_source; /* 0..3: as left_feedback_1_source */
  int right_feedback_2_source; /* 0..3: as left_feedback_1_source */
  int left_direction;          /* 0..1: forward, reverse */
  int left_xfade;              /* 0..1: fast, slow */
  int left_deglitch;           /* 0..1: splice at a fixed length, at the best-matching lag */
  int left_splice;             /* 1..675 ms: the left pitch window */
  int right_direction;         /* 0..1: forward, reverse */
  int right_xfade;             /* 0..1: fast, slow */
  int right_deglitch;          /* 0..1: splice at a fixed length, at the best-matching lag */
  int right_splice;            /* 1..675 ms: the right pitch window */
} h35k_multishift_setup_raw;

int h35k_multishift_setup_config(const h35k_multishift_setup_raw *raw,
                                 h35k_multishift_config *config);

#endif /* H35K_MULTISHIFT_SETUP_H */
