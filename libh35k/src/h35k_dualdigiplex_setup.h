/* Dual Digiplex's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_DUALDIGIPLEX_SETUP_H
#define H35K_DUALDIGIPLEX_SETUP_H

#include "h35k_dualdigiplex.h"

#define H35K_DUALDIGIPLEX_SETUP_KNOBS(X)                                                           \
  X(left_delay, left_delay, "l delay", 0, 700, 500)                                                \
  X(right_delay, right_delay, "r delay", 0, 700, 600)                                              \
  X(left_feedback, left_feedback, "l fdback", -100, 99, 25)                                        \
  X(right_feedback, right_feedback, "r fdback", -100, 99, 25)                                      \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "right mix", 0, 100, 100)                                                \
  X(repeat, repeat, "repeat", 0, 1, 1)                                                             \
  X(glide_speed, glide_speed, "glide sp", 0, 100, 20)                                              \
  X(glide_enable, glide_enable, "glide en", 0, 1, 0)                                               \
  X(input_mode, input_mode, "stereo/mono", 0, 1, 0)

typedef struct {
  int left_delay;     /* 0..700 ms */
  int right_delay;    /* 0..700 ms */
  int left_feedback;  /* -100..99 %, 0 = one repeat, -100 = infinite */
  int right_feedback; /* -100..99 %, 0 = one repeat, -100 = infinite */
  int left_mix;       /* 0..100 %: dry to wet */
  int right_mix;      /* 0..100 %: dry to wet */
  int repeat;         /* 0..1: off, on */
  int glide_speed;    /* 0..100: 100 fastest, 0 very slow */
  int glide_enable;   /* 0..1: on, off (delay changes jump) */
  int input_mode;     /* 0..1: stereo, mono */
} h35k_dualdigiplex_setup_raw;

int h35k_dualdigiplex_setup_config(const h35k_dualdigiplex_setup_raw *raw,
                                   h35k_dualdigiplex_config *config);

#endif /* H35K_DUALDIGIPLEX_SETUP_H */
