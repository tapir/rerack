/* Stereo Shift's knobs to its config: the page conversions and the DSP words,
 * synthesizer words and MDAC codes they set, in the firmware's knob order.
 */
#ifndef H35K_STEREOSHIFT_SETUP_H
#define H35K_STEREOSHIFT_SETUP_H

#include "h35k_stereoshift.h"

#define H35K_STEREOSHIFT_SETUP_KNOBS(X)                                                            \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(feedback, feedback, "feedback", 0, 100, 0)                                                     \
  X(pitch, pitch, "pitch", -2400, 1200, 700)                                                       \
  X(delay, delay, "delay", 0, 500, 25)                                                             \
  X(low_note, low_note, "low note", 0, 46, 12)                                                     \
  X(high_note, high_note, "highnote", 0, 4, 2)                                                     \
  X(source, source, "source", 5, 95, 90)                                                           \
  X(deglitch_mode, deglitch_mode, "deg mode", 0, 1, 0)

typedef struct {
  int mix;           /* 0..100 %: dry to wet, both channels */
  int feedback;      /* 0..100 %: both channels */
  int pitch;         /* -2400..1200 cents */
  int delay;         /* 0..500 ms */
  int low_note;      /* 0..46: deglitch low note (9 Hz..C7) */
  int high_note;     /* 0..4: deglitch high note (C4..C8) */
  int source;        /* 5..95: polyphonic to solo */
  int deglitch_mode; /* 0..1: 0 lock to ch 1, 1 ch 1 and ch 2 */
} h35k_stereoshift_setup_raw;

int h35k_stereoshift_setup_config(const h35k_stereoshift_setup_raw *raw,
                                  h35k_stereoshift_config *config);

#endif /* H35K_STEREOSHIFT_SETUP_H */
