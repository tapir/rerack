/* Swept Combs's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_SWEPTCOMBS_SETUP_H
#define H35K_SWEPTCOMBS_SETUP_H

#include "h35k_sweptcombs.h"

#define H35K_SWEPTCOMBS_SETUP_KNOBS(X)                                                             \
  X(m_delay, m_delay, "m delay", 0, 100, 0)                                                        \
  X(m_rate, m_rate, "m rate", 0, 100, 10)                                                          \
  X(m_depth, m_depth, "m depth", 0, 100, 50)                                                       \
  X(m_fdback, m_fdback, "m fdback", -100, 100, 80)                                                 \
  X(image, image, "image", -100, 100, 100)                                                         \
  X(repeat, repeat, "repeat", 0, 1, 1)                                                             \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(glide_speed, glide_speed, "glide sp", 0, 100, 20)                                              \
  X(glide_enable, glide_enable, "glide en", 0, 1, 0)                                               \
  X(stereo, stereo, "stereo", 0, 1, 0)                                                             \
  X(rate_0, rate[0], "rate 1", 0, 100, 9)                                                          \
  X(rate_1, rate[1], "rate 2", 0, 100, 8)                                                          \
  X(rate_2, rate[2], "rate 3", 0, 100, 8)                                                          \
  X(rate_3, rate[3], "rate 4", 0, 100, 7)                                                          \
  X(rate_4, rate[4], "rate 5", 0, 100, 9)                                                          \
  X(rate_5, rate[5], "rate 6", 0, 100, 8)                                                          \
  X(depth_0, depth[0], "depth 1", 0, 40, 40)                                                       \
  X(depth_1, depth[1], "depth 2", 0, 40, 40)                                                       \
  X(depth_2, depth[2], "depth 3", 0, 40, 40)                                                       \
  X(depth_3, depth[3], "depth 4", 0, 40, 40)                                                       \
  X(depth_4, depth[4], "depth 5", 0, 40, 40)                                                       \
  X(depth_5, depth[5], "depth 6", 0, 40, 40)                                                       \
  X(delay_0, delay[0], "delay 1", 0, 200, 179)                                                     \
  X(delay_1, delay[1], "delay 2", 0, 200, 183)                                                     \
  X(delay_2, delay[2], "delay 3", 0, 200, 191)                                                     \
  X(delay_3, delay[3], "delay 4", 0, 200, 188)                                                     \
  X(delay_4, delay[4], "delay 5", 0, 200, 185)                                                     \
  X(delay_5, delay[5], "delay 6", 0, 200, 184)                                                     \
  X(fdback_0, fdback[0], "fdback 1", -100, 100, 100)                                               \
  X(fdback_1, fdback[1], "fdback 2", -100, 100, 100)                                               \
  X(fdback_2, fdback[2], "fdback 3", -100, 100, 100)                                               \
  X(fdback_3, fdback[3], "fdback 4", -100, 100, 100)                                               \
  X(fdback_4, fdback[4], "fdback 5", -100, 100, 100)                                               \
  X(fdback_5, fdback[5], "fdback 6", -100, 100, 100)                                               \
  X(pan_0, pan[0], "pan 1", -11, 11, -11)                                                          \
  X(pan_1, pan[1], "pan 2", -11, 11, 11)                                                           \
  X(pan_2, pan[2], "pan 3", -11, 11, -11)                                                          \
  X(pan_3, pan[3], "pan 4", -11, 11, 11)                                                           \
  X(pan_4, pan[4], "pan 5", -11, 11, -11)                                                          \
  X(pan_5, pan[5], "pan 6", -11, 11, 11)                                                           \
  X(level_0, level[0], "level 1", 0, 100, 40)                                                      \
  X(level_1, level[1], "level 2", 0, 100, 40)                                                      \
  X(level_2, level[2], "level 3", 0, 100, 40)                                                      \
  X(level_3, level[3], "level 4", 0, 100, 40)                                                      \
  X(level_4, level[4], "level 5", 0, 100, 40)                                                      \
  X(level_5, level[5], "level 6", 0, 100, 40)

typedef struct {
  int m_delay;      /* 0..100 % */
  int m_rate;       /* 0..100 % */
  int m_depth;      /* 0..100 % */
  int m_fdback;     /* -100..100 % */
  int image;        /* -100..100 % width */
  int repeat;       /* 0..1: off, on */
  int mix;          /* 0..100 %: dry to wet */
  int glide_speed;  /* 0..100: 100 fastest, 0 very slow */
  int glide_enable; /* 0..1: on, off (delay changes jump) */
  int stereo;       /* 0..1: stereo, mono */
  int rate[6];      /* 0..100 sweep rate per line */
  int depth[6];     /* 0..40 sweep depth per line */
  int delay[6];     /* 0..200 ms per line */
  int fdback[6];    /* -100..100 % per line */
  int pan[6];       /* -11..11: hard left, centre, hard right */
  int level[6];     /* 0..100 % per line */
} h35k_sweptcombs_setup_raw;

int h35k_sweptcombs_setup_config(const h35k_sweptcombs_setup_raw *raw,
                                 h35k_sweptcombs_config *config);

#endif /* H35K_SWEPTCOMBS_SETUP_H */
