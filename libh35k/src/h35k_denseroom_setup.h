/* Dense Room's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_DENSEROOM_SETUP_H
#define H35K_DENSEROOM_SETUP_H

#include "h35k_denseroom.h"

#define H35K_DENSEROOM_SETUP_KNOBS(X)                                                              \
  X(predelay, predelay, "predelay", 0, 500, 25)                                                    \
  X(rev_time, rev_time, "rev time", 0, 69, 25)                                                     \
  X(high_cut, high_cut, "high cut", 0, 100, 50)                                                    \
  X(size, size, "size", 1, 1000, 1000)                                                             \
  X(position, position, "position", 0, 23, 12)                                                     \
  X(pan, pan, "pan", 0, 20, 10)                                                                    \
  X(early_mix, early_mix, "early mix", 0, 100, 50)                                                 \
  X(diffusion, diffusion, "diffusion", 0, 100, 100)                                                \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(delay_0, delay[0], "delay 1", 0, 5000, 1409)                                                   \
  X(delay_1, delay[1], "delay 2", 0, 5000, 1637)                                                   \
  X(delay_2, delay[2], "delay 3", 0, 5000, 1831)                                                   \
  X(delay_3, delay[3], "delay 4", 0, 5000, 2017)                                                   \
  X(delay_4, delay[4], "delay 5", 0, 5000, 2309)                                                   \
  X(delay_5, delay[5], "delay 6", 0, 5000, 2543)                                                   \
  X(ap_delay_0, ap_delay[0], "allpass delay 1", 0, 5000, 457)                                      \
  X(ap_delay_1, ap_delay[1], "allpass delay 2", 0, 5000, 613)                                      \
  X(ap_delay_2, ap_delay[2], "allpass delay 3", 0, 5000, 777)                                      \
  X(ap_gain_0, ap_gain[0], "allpass gain 1", -1000, 1000, 500)                                     \
  X(ap_gain_1, ap_gain[1], "allpass gain 2", -1000, 1000, 550)                                     \
  X(ap_gain_2, ap_gain[2], "allpass gain 3", -1000, 1000, 600)                                     \
  X(pan_line_0, pan_line[0], "tap pan 1", 0, 20, 10)                                               \
  X(pan_line_1, pan_line[1], "tap pan 2", 0, 20, 10)                                               \
  X(pan_line_2, pan_line[2], "tap pan 3", 0, 20, 0)                                                \
  X(pan_line_3, pan_line[3], "tap pan 4", 0, 20, 20)                                               \
  X(pan_line_4, pan_line[4], "tap pan 5", 0, 20, 0)                                                \
  X(pan_line_5, pan_line[5], "tap pan 6", 0, 20, 20)                                               \
  X(level_0, level[0], "tap level 1", -100, 100, 25)                                               \
  X(level_1, level[1], "tap level 2", -100, 100, 25)                                               \
  X(level_2, level[2], "tap level 3", -100, 100, 50)                                               \
  X(level_3, level[3], "tap level 4", -100, 100, 50)                                               \
  X(level_4, level[4], "tap level 5", -100, 100, 100)                                              \
  X(level_5, level[5], "tap level 6", -100, 100, 100)

typedef struct {
  int predelay;    /* 0..500 ms */
  int rev_time;    /* 0..69: the decay table's index */
  int high_cut;    /* 0..100 % */
  int size;        /* 1..1000: room size, scales every delay */
  int position;    /* 0..23: source position */
  int pan;         /* 0..20: left, centre 10, right */
  int early_mix;   /* 0..100 % */
  int diffusion;   /* 0..100 % */
  int mix;         /* 0..100 %: dry to wet */
  int delay[6];    /* 0..5000 samples per line */
  int ap_delay[3]; /* 0..5000 samples per all-pass stage */
  int ap_gain[3];  /* -1000..1000: tenths of a percent */
  int pan_line[6]; /* 0..20: left, centre 10, right per line */
  int level[6];    /* -100..100 % per line */
} h35k_denseroom_setup_raw;

int h35k_denseroom_setup_config(const h35k_denseroom_setup_raw *raw, h35k_denseroom_config *config);

#endif /* H35K_DENSEROOM_SETUP_H */
