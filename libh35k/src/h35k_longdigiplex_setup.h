/* Long Digiplex's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_LONGDIGIPLEX_SETUP_H
#define H35K_LONGDIGIPLEX_SETUP_H

#include "h35k_longdigiplex.h"

#define H35K_LONGDIGIPLEX_SETUP_KNOBS(X)                                                           \
  X(delay, delay, "delay", 0, 1400, 1000)                                                          \
  X(feedback, feedback, "feedback", -100, 99, 25)                                                  \
  X(repeat, repeat, "repeat", 0, 1, 1)                                                             \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(glide_speed, glide_speed, "glide sp", 0, 100, 20)                                              \
  X(glide_enable, glide_enable, "glide en", 0, 1, 0)

typedef struct {
  int delay;        /* 0..1400 ms */
  int feedback;     /* -100..99 %, 0 = one repeat, -100 = infinite */
  int repeat;       /* 0..1: off, on */
  int mix;          /* 0..100 %: dry to wet */
  int glide_speed;  /* 0..100: 100 fastest, 0 very slow */
  int glide_enable; /* 0..1: on, off (delay changes jump) */
} h35k_longdigiplex_setup_raw;

int h35k_longdigiplex_setup_config(const h35k_longdigiplex_setup_raw *raw,
                                   h35k_longdigiplex_config *config);

#endif /* H35K_LONGDIGIPLEX_SETUP_H */
