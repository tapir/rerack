/* Voice 1, Voice 2, Pan 1, Pan 2, Delay 1, Delay 2, Key, Scale, Level 1, Level
 * 2, Mix and Out Level to the Intelligent Pitch Shifter's words: the Pitch
 * block's updaters for subtype 4 (gm2_pitch_design.h), descriptor table
 * P:0x084A81.
 */
#ifndef GM2_IPITCH_SETUP_H
#define GM2_IPITCH_SETUP_H

#include "gm2_base.h"
#include "gm2_ipitch.h"

#define GM2_IPITCH_SETUP_KNOBS(X)                                                                  \
  X(voice_1, voice_1, "PIT Voice1", -12, 12, 10)                                                   \
  X(voice_2, voice_2, "PIT Voice2", -12, 12, -12)                                                  \
  X(pan_1, pan_1, "PIT Pan1", -50, 50, -50)                                                        \
  X(pan_2, pan_2, "PIT Pan2", -50, 50, 50)                                                         \
  X(delay_1, delay_1, "PIT Dly1", 0, 350, 20)                                                      \
  X(delay_2, delay_2, "PIT Dly2", 0, 350, 10)                                                      \
  X(key, key, "Key", 0, 11, 0)                                                                     \
  X(scale, scale, "Scale", 0, 17, 0)                                                               \
  X(level_1, level_1, "PIT Level1", -100, 0, 0)                                                    \
  X(level_2, level_2, "PIT Level2", -100, 0, 0)                                                    \
  X(mix, mix, "PIT \x01\x02\x03", 0, 100, 25)                                                      \
  X(out_level, out_level, "PIT Outlev", -100, 0, 0)

typedef struct {
  int voice_1;   /* -12..12 scale steps */
  int voice_2;   /* -12..12 scale steps */
  int pan_1;     /* -50..50: left..right */
  int pan_2;     /* -50..50: left..right */
  int delay_1;   /* 0..350 ms */
  int delay_2;   /* 0..350 ms */
  int key;       /* 0..11: C..B */
  int scale;     /* 0..17: Ionian .. Phrygian Major, the rows of gm2_pitch_scale_table */
  int level_1;   /* -100..0 dB */
  int level_2;   /* -100..0 dB */
  int mix;       /* 0..100 % wet */
  int out_level; /* -100..0 dB */
} gm2_ipitch_setup_raw;

int gm2_ipitch_setup_config(const gm2_context *context, const gm2_ipitch_setup_raw *raw,
                            gm2_ipitch_config *config);

#endif /* GM2_IPITCH_SETUP_H */
