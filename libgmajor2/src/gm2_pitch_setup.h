/* Voice 1, Voice 2, Pan 1, Pan 2, Delay 1, Delay 2, Feedback 1, Feedback 2,
 * Level 1, Level 2, Mix and Out Level to the Pitch Shifter's words: the Pitch
 * block's updaters for subtype 3 (gm2_pitch_design.h), descriptor table
 * P:0x084991.
 */
#ifndef GM2_PITCH_SETUP_H
#define GM2_PITCH_SETUP_H

#include "gm2_base.h"
#include "gm2_pitch.h"

#define GM2_PITCH_SETUP_KNOBS(X)                                                                   \
  X(voice_1, voice_1, "PIT Voice1", -2400, 2400, 10)                                               \
  X(voice_2, voice_2, "PIT Voice2", -2400, 2400, -15)                                              \
  X(pan_1, pan_1, "PIT Pan1", -50, 50, -50)                                                        \
  X(pan_2, pan_2, "PIT Pan2", -50, 50, 50)                                                         \
  X(delay_1, delay_1, "PIT Dly1", 0, 350, 20)                                                      \
  X(delay_2, delay_2, "PIT Dly2", 0, 350, 10)                                                      \
  X(feedback_1, feedback_1, "PIT FB1", 0, 100, 0)                                                  \
  X(feedback_2, feedback_2, "PIT FB2", 0, 100, 0)                                                  \
  X(level_1, level_1, "PIT Level1", -100, 0, 0)                                                    \
  X(level_2, level_2, "PIT Level2", -100, 0, 0)                                                    \
  X(mix, mix, "PIT \x01\x02\x03", 0, 100, 25)                                                      \
  X(out_level, out_level, "PIT Outlev", -100, 0, 0)

typedef struct {
  int voice_1;    /* -2400..2400 cents */
  int voice_2;    /* -2400..2400 cents */
  int pan_1;      /* -50..50: left..right */
  int pan_2;      /* -50..50: left..right */
  int delay_1;    /* 0..350 ms */
  int delay_2;    /* 0..350 ms */
  int feedback_1; /* 0..100 %, 100 % together with the other at most */
  int feedback_2; /* 0..100 % */
  int level_1;    /* -100..0 dB */
  int level_2;    /* -100..0 dB */
  int mix;        /* 0..100 % wet */
  int out_level;  /* -100..0 dB */
} gm2_pitch_setup_raw;

int gm2_pitch_setup_config(const gm2_context *context, const gm2_pitch_setup_raw *raw,
                           gm2_pitch_config *config);

#endif /* GM2_PITCH_SETUP_H */
