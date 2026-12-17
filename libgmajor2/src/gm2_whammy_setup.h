/* Pitch, Direction, Range and Out Level to the Whammy's words: the Pitch
 * block's updaters for subtype 1 (gm2_pitch_design.h), descriptor table
 * P:0x0847B1.
 */
#ifndef GM2_WHAMMY_SETUP_H
#define GM2_WHAMMY_SETUP_H

#include "gm2_base.h"
#include "gm2_whammy.h"

#define GM2_WHAMMY_SETUP_KNOBS(X)                                                                  \
  X(pitch, pitch, "PIT Pitch", 0, 100, 0)                                                          \
  X(direction, direction, "PIT Dir", 0, 1, 1)                                                      \
  X(range, range, "PIT Range", 1, 2, 2)                                                            \
  X(out_level, out_level, "PIT Outlev", -100, 0, 0)

typedef struct {
  int pitch;     /* 0..100 % of the range */
  int direction; /* 0 Down, 1 Up */
  int range;     /* 1..2 octaves */
  int out_level; /* -100..0 dB */
} gm2_whammy_setup_raw;

int gm2_whammy_setup_config(const gm2_context *context, const gm2_whammy_setup_raw *raw,
                            gm2_whammy_config *config);

#endif /* GM2_WHAMMY_SETUP_H */
