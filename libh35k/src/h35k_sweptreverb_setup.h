/* Swept Reverb's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_SWEPTREVERB_SETUP_H
#define H35K_SWEPTREVERB_SETUP_H

#include "h35k_sweptreverb.h"

#define H35K_SWEPTREVERB_SETUP_KNOBS(X)                                                            \
  X(m_delay, m_delay, "m delay", 0, 100, 100)                                                      \
  X(m_rate, m_rate, "m rate", 0, 100, 10)                                                          \
  X(m_depth, m_depth, "m depth", 0, 100, 2)                                                        \
  X(m_fdback, m_fdback, "m fdback", -100, 100, 70)                                                 \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(repeat, repeat, "repeat", 0, 1, 1)                                                             \
  X(glide_speed, glide_speed, "glide sp", 0, 100, 20)                                              \
  X(glide_enable, glide_enable, "glide en", 0, 1, 0)                                               \
  X(rate_0, rate[0], "rate 1", 0, 100, 9)                                                          \
  X(rate_1, rate[1], "rate 2", 0, 100, 8)                                                          \
  X(rate_2, rate[2], "rate 3", 0, 100, 7)                                                          \
  X(rate_3, rate[3], "rate 4", 0, 100, 10)                                                         \
  X(rate_4, rate[4], "rate 5", 0, 100, 6)                                                          \
  X(rate_5, rate[5], "rate 6", 0, 100, 5)                                                          \
  X(depth_0, depth[0], "depth 1", 0, 100, 40)                                                      \
  X(depth_1, depth[1], "depth 2", 0, 100, 40)                                                      \
  X(depth_2, depth[2], "depth 3", 0, 100, 40)                                                      \
  X(depth_3, depth[3], "depth 4", 0, 100, 40)                                                      \
  X(depth_4, depth[4], "depth 5", 0, 100, 40)                                                      \
  X(depth_5, depth[5], "depth 6", 0, 100, 40)                                                      \
  X(delay_0, delay[0], "delay 1", 0, 225, 45)                                                      \
  X(delay_1, delay[1], "delay 2", 0, 225, 51)                                                      \
  X(delay_2, delay[2], "delay 3", 0, 225, 57)                                                      \
  X(delay_3, delay[3], "delay 4", 0, 225, 63)                                                      \
  X(delay_4, delay[4], "delay 5", 0, 225, 79)                                                      \
  X(delay_5, delay[5], "delay 6", 0, 225, 91)

typedef struct {
  int m_delay;      /* 0..100 % */
  int m_rate;       /* 0..100 % */
  int m_depth;      /* 0..100 % */
  int m_fdback;     /* -100..100 % */
  int mix;          /* 0..100 %: dry to wet */
  int repeat;       /* 0..1: off, on */
  int glide_speed;  /* 0..100: 100 fastest, 0 very slow */
  int glide_enable; /* 0..1: on, off (delay changes jump) */
  int rate[6];      /* 0..100 sweep rate per line */
  int depth[6];     /* 0..100 sweep depth per line */
  int delay[6];     /* 0..225 ms per line */
} h35k_sweptreverb_setup_raw;

int h35k_sweptreverb_setup_config(const h35k_sweptreverb_setup_raw *raw,
                                  h35k_sweptreverb_config *config);

#endif /* H35K_SWEPTREVERB_SETUP_H */
