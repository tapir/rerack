/* Band Delay's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_BANDDELAY_SETUP_H
#define H35K_BANDDELAY_SETUP_H

#include "h35k_banddelay.h"

#define H35K_BANDDELAY_SETUP_KNOBS(X)                                                              \
  X(delay, delay, "delay", 0, 10000, 10000)                                                        \
  X(frequency, frequency, "frequency", -12800, 12800, 0)                                           \
  X(q_factor, q_factor, "q factor", 0, 10000, 5000)                                                \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(global_pan, global_pan, "global pan", -100, 100, 100)                                          \
  X(band_0_frequency, band[0].frequency, "f1 freq", 0, 12800, 0)                                   \
  X(band_0_q, band[0].q, "f1 q", 0, 999, 999)                                                      \
  X(band_0_delay, band[0].delay, "f1 delay", 0, 14860, 0)                                          \
  X(band_0_output, band[0].output, "f1 out", -100, 100, 100)                                       \
  X(band_0_pan, band[0].pan, "f1 pan", 0, 22, 0)                                                   \
  X(band_0_note, band[0].note, "f1 note", 0, 128, 30)                                              \
  X(band_1_frequency, band[1].frequency, "f2 freq", 0, 12800, 0)                                   \
  X(band_1_q, band[1].q, "f2 q", 0, 999, 999)                                                      \
  X(band_1_delay, band[1].delay, "f2 delay", 0, 14860, 2000)                                       \
  X(band_1_output, band[1].output, "f2 out", -100, 100, -100)                                      \
  X(band_1_pan, band[1].pan, "f2 pan", 0, 22, 3)                                                   \
  X(band_1_note, band[1].note, "f2 note", 0, 128, 37)                                              \
  X(band_2_frequency, band[2].frequency, "f3 freq", 0, 12800, 0)                                   \
  X(band_2_q, band[2].q, "f3 q", 0, 999, 999)                                                      \
  X(band_2_delay, band[2].delay, "f3 delay", 0, 14860, 4000)                                       \
  X(band_2_output, band[2].output, "f3 out", -100, 100, 100)                                       \
  X(band_2_pan, band[2].pan, "f3 pan", 0, 22, 6)                                                   \
  X(band_2_note, band[2].note, "f3 note", 0, 128, 42)                                              \
  X(band_3_frequency, band[3].frequency, "f4 freq", 0, 12800, 0)                                   \
  X(band_3_q, band[3].q, "f4 q", 0, 999, 999)                                                      \
  X(band_3_delay, band[3].delay, "f4 delay", 0, 14860, 6000)                                       \
  X(band_3_output, band[3].output, "f4 out", -100, 100, -100)                                      \
  X(band_3_pan, band[3].pan, "f4 pan", 0, 22, 9)                                                   \
  X(band_3_note, band[3].note, "f4 note", 0, 128, 49)                                              \
  X(band_4_frequency, band[4].frequency, "f5 freq", 0, 12800, 0)                                   \
  X(band_4_q, band[4].q, "f5 q", 0, 999, 999)                                                      \
  X(band_4_delay, band[4].delay, "f5 delay", 0, 14860, 8000)                                       \
  X(band_4_output, band[4].output, "f5 out", -100, 100, 100)                                       \
  X(band_4_pan, band[4].pan, "f5 pan", 0, 22, 13)                                                  \
  X(band_4_note, band[4].note, "f5 note", 0, 128, 54)                                              \
  X(band_5_frequency, band[5].frequency, "f6 freq", 0, 12800, 0)                                   \
  X(band_5_q, band[5].q, "f6 q", 0, 999, 999)                                                      \
  X(band_5_delay, band[5].delay, "f6 delay", 0, 14860, 10000)                                      \
  X(band_5_output, band[5].output, "f6 out", -100, 100, -100)                                      \
  X(band_5_pan, band[5].pan, "f6 pan", 0, 22, 16)                                                  \
  X(band_5_note, band[5].note, "f6 note", 0, 128, 61)                                              \
  X(band_6_frequency, band[6].frequency, "f7 freq", 0, 12800, 0)                                   \
  X(band_6_q, band[6].q, "f7 q", 0, 999, 999)                                                      \
  X(band_6_delay, band[6].delay, "f7 delay", 0, 14860, 12000)                                      \
  X(band_6_output, band[6].output, "f7 out", -100, 100, 100)                                       \
  X(band_6_pan, band[6].pan, "f7 pan", 0, 22, 19)                                                  \
  X(band_6_note, band[6].note, "f7 note", 0, 128, 66)                                              \
  X(band_7_frequency, band[7].frequency, "f8 freq", 0, 12800, 0)                                   \
  X(band_7_q, band[7].q, "f8 q", 0, 999, 999)                                                      \
  X(band_7_delay, band[7].delay, "f8 delay", 0, 14860, 14000)                                      \
  X(band_7_output, band[7].output, "f8 out", -100, 100, -100)                                      \
  X(band_7_pan, band[7].pan, "f8 pan", 0, 22, 22)                                                  \
  X(band_7_note, band[7].note, "f8 note", 0, 128, 73)                                              \
  X(note_mode, note_mode, "note mode", 0, 3, 0)                                                    \
  X(feedback_delay, feedback_delay, "fbk delay", 0, 14860, 0)                                      \
  X(feedback, feedback, "feedback", -10000, 10000, 0)

typedef struct {
  int frequency; /* 0..12800 cents */
  int q;         /* 0..999 */
  int delay;     /* 0..14860: tenths of a ms at Delay 100 % */
  int output;    /* -100..100 % */
  int pan;       /* 0..22: left to right */
  int note;      /* 0..128: semitones added to the filter's frequency */
} h35k_banddelay_setup_band;

typedef struct {
  int delay;          /* 0..10000: hundredths of a percent, scales the eight delays */
  int frequency;      /* -12800..12800 cents, added to every filter */
  int q_factor;       /* 0..10000: hundredths of a percent, scales every Q */
  int mix;            /* 0..100 %: dry to wet */
  int global_pan;     /* -100..100: the pans' width, negative swaps the sides */
  h35k_banddelay_setup_band band[8];
  int note_mode;      /* 0..3: no effect, it only routes MIDI notes */
  int feedback_delay; /* 0..14860: tenths of a ms */
  int feedback;       /* -10000..10000: hundredths of a percent */
} h35k_banddelay_setup_raw;

int h35k_banddelay_setup_config(const h35k_banddelay_setup_raw *raw, h35k_banddelay_config *config);

#endif /* H35K_BANDDELAY_SETUP_H */
