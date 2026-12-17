/* Patch Factory's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_PATCHFACTORY_SETUP_H
#define H35K_PATCHFACTORY_SETUP_H

#include "h35k_patchfactory.h"

/* Patch sources, for the *_in and *_out knobs: 0 left input, 1 Sum 1, 2 Sum 2,
 * 3 Delay 1, 4 Delay 2, 5 Scale 1, 6 Scale 2, 7 Lowpass 1, 8 Lowpass 2,
 * 9 Bandpass 1, 10 Bandpass 2, 11 Highpass 1, 12 Highpass 2, 13 noise,
 * 14 pitch shift, 15 silence. */
#define H35K_PATCHFACTORY_SETUP_KNOBS(X)                                                           \
  X(cutoff_1, cutoff_1, "cutoff 1", 0, 7000, 500)                                                  \
  X(cutoff_2, cutoff_2, "cutoff 2", 0, 7000, 2000)                                                 \
  X(q_factor_1, q_factor_1, "q fact 1", 0, 1000, 0)                                                \
  X(q_factor_2, q_factor_2, "q fact 2", 0, 1000, 0)                                                \
  X(delay_1, delay_1, "delay 1", 0, 32000, 20870)                                                  \
  X(delay_2, delay_2, "delay 2", 0, 32000, 31390)                                                  \
  X(scale_1, scale_1, "scale 1", -1000, 1000, 440)                                                 \
  X(scale_2, scale_2, "scale 2", -1000, 1000, 440)                                                 \
  X(coarse_fine, coarse_fine, "coarse", -4800, 1200, -100)                                         \
  X(p_delay, p_delay, "p delay", 0, 500, 25)                                                       \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "rightmix", 0, 100, 100)                                                 \
  X(low_note, low_note, "low note", 0, 59, 12)                                                     \
  X(high_note, high_note, "highnote", 0, 4, 2)                                                     \
  X(source, source, "source", 0, 100, 90)                                                          \
  X(filt_1_in, filt_1_in, "filt1 in", 0, 15, 3)                                                    \
  X(filt_2_in, filt_2_in, "filt2 in", 0, 15, 4)                                                    \
  X(delay_1_in, delay_1_in, "delay1in", 0, 15, 14)                                                 \
  X(delay_2_in, delay_2_in, "delay2in", 0, 15, 14)                                                 \
  X(scale_1_in, scale_1_in, "scale1in", 0, 15, 3)                                                  \
  X(scale_2_in, scale_2_in, "scale2in", 0, 15, 4)                                                  \
  X(sum_1a_in, sum_1a_in, "sum1a in", 0, 15, 5)                                                    \
  X(sum_1b_in, sum_1b_in, "sum1b in", 0, 15, 6)                                                    \
  X(sum_2a_in, sum_2a_in, "sum2a in", 0, 15, 0)                                                    \
  X(sum_2b_in, sum_2b_in, "sum2b in", 0, 15, 1)                                                    \
  X(shift_in, shift_in, "shift in", 0, 15, 2)                                                      \
  X(left_out, left_out, "l output", 0, 15, 9)                                                      \
  X(right_out, right_out, "r output", 0, 15, 10)

typedef struct {
  int cutoff_1;    /* 0..7000 Hz, filter 1's corner or centre */
  int cutoff_2;    /* 0..7000 Hz */
  /* The 6809's timed excitation pulse at Q=1000 is outside the atomic config. */
  int q_factor_1;  /* 0..1000: thousandths, 1000 is undamped */
  int q_factor_2;  /* 0..1000 */
  int delay_1;     /* 0..32000: hundredths of a millisecond */
  int delay_2;     /* 0..32000 */
  int scale_1;     /* -1000..1000: tenths of a percent, negative inverts */
  int scale_2;     /* -1000..1000 */
  int coarse_fine; /* -4800..1200 cents, the pitch shift */
  int p_delay;     /* 0..500 ms before the pitch shifter */
  int left_mix;    /* 0..100 %: dry to wet */
  int right_mix;   /* 0..100 %: dry to wet */
  /* The firmware has no window on the three deglitch knobs: their page routines store the
   * word unchecked, so these are the library's own bounds, the tracker's. */
  int low_note;    /* 0..59: the tracker's table has 60 rows */
  int high_note;   /* 0..4: its decimation shift is 16 >> high_note */
  int source;      /* 0..100: its peak threshold is source * 327 in Q15 */
  int filt_1_in;   /* 0..15: a patch source */
  int filt_2_in;   /* 0..15 */
  int delay_1_in;  /* 0..15 */
  int delay_2_in;  /* 0..15 */
  int scale_1_in;  /* 0..15 */
  int scale_2_in;  /* 0..15 */
  int sum_1a_in;   /* 0..15 */
  int sum_1b_in;   /* 0..15 */
  int sum_2a_in;   /* 0..15 */
  int sum_2b_in;   /* 0..15 */
  int shift_in;    /* 0..15 */
  int left_out;    /* 0..15 */
  int right_out;   /* 0..15 */
} h35k_patchfactory_setup_raw;

int h35k_patchfactory_setup_config(const h35k_patchfactory_setup_raw *raw,
                                   h35k_patchfactory_config *config);

#endif /* H35K_PATCHFACTORY_SETUP_H */
