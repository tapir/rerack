/* Voice L, Voice R, Delay L, Delay R, Mix and Out Level to the Detune's words:
 * the Pitch block's updaters for subtype 0 (gm2_pitch_design.h), descriptor
 * table P:0x0846C1.
 */
#ifndef GM2_DETUNE_SETUP_H
#define GM2_DETUNE_SETUP_H

#include "gm2_base.h"
#include "gm2_detune.h"

#define GM2_DETUNE_SETUP_KNOBS(X)                                                                  \
  X(voice_l, voice_l, "PIT VoiceL", -100, 100, 9)                                                  \
  X(voice_r, voice_r, "PIT VoiceR", -100, 100, -9)                                                 \
  X(delay_l, delay_l, "PIT DlyL", 0, 50, 10)                                                       \
  X(delay_r, delay_r, "PIT DlyR", 0, 50, 12)                                                       \
  X(mix, mix, "PIT \x01\x02\x03", 0, 100, 25)                                                      \
  X(out_level, out_level, "PIT Outlev", -100, 0, 0)

typedef struct {
  int voice_l;   /* -100..100 cents */
  int voice_r;   /* -100..100 cents */
  int delay_l;   /* 0..50 ms */
  int delay_r;   /* 0..50 ms */
  int mix;       /* 0..100 % wet */
  int out_level; /* -100..0 dB */
} gm2_detune_setup_raw;

int gm2_detune_setup_config(const gm2_context *context, const gm2_detune_setup_raw *raw,
                            gm2_detune_config *config);

#endif /* GM2_DETUNE_SETUP_H */
