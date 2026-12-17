/* Speed 1, Speed 2, Depth, Tempo 1, Tempo 2, Attack, Release, Select, Phase
 * Reverse, Mix and Out Level to the Vintage Univibe's words: the Modulation
 * block's updaters for subtype 11 (gm2_univibe_design.h), descriptor table
 * P:0x085635.
 */
#ifndef GM2_VINTUNIVIBE_SETUP_H
#define GM2_VINTUNIVIBE_SETUP_H

#include "gm2_base.h"
#include "gm2_tempo.h"
#include "gm2_vintunivibe.h"

#define GM2_VINTUNIVIBE_SETUP_KNOBS(X)                                                             \
  X(speed_1, speed_1, "UNI Speed1", 37, 184, 128)                                                  \
  X(speed_2, speed_2, "UNI Speed2", 37, 184, 37)                                                   \
  X(depth, depth, "UNI Depth", 0, 100, 90)                                                         \
  X(tempo_1, tempo_1, "UNI Tempo1", 0, 16, 0)                                                      \
  X(tempo_2, tempo_2, "UNI Tempo2", 0, 16, 0)                                                      \
  X(attack, attack, "UNI Att", 1, 100, 1)                                                          \
  X(release, release, "UNI Rel", 1, 100, 1)                                                        \
  X(select, select, "UNI Select", 0, 1, 0)                                                         \
  X(phase_reverse, phase_reverse, "UNI PhaRev", 0, 1, 0)                                           \
  X(mix, mix, "UNI \x01\x02\x03", 0, 100, 50)                                                      \
  X(out_level, out_level, "UNI OutLev", -100, 0, 0)

typedef struct {
  int speed_1;       /* 37..184: 0.150..10.0 Hz, 80 steps a decade; 37 stops the LFO */
  int speed_2;       /* the same */
  int depth;         /* 0..100 % */
  int tempo_1;       /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int tempo_2;       /* the same */
  int attack;        /* 1..100: 0.05..5.0 s */
  int release;       /* 1..100: 0.05..5.0 s */
  int select;        /* 0 Speed 1 with Tempo 1, 1 Speed 2 with Tempo 2 */
  int phase_reverse; /* 0 Off, 1 On */
  int mix;           /* 0..100 % wet */
  int out_level;     /* -100..0 dB */
  double beat_ms;    /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_vintunivibe_setup_raw;

int gm2_vintunivibe_setup_config(const gm2_context *context, const gm2_vintunivibe_setup_raw *raw,
                                 gm2_vintunivibe_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_VINTUNIVIBE_TEMPO_ENTRIES 1u
unsigned gm2_vintunivibe_tempo(const gm2_context *context, const gm2_vintunivibe_setup_raw *raw,
                               gm2_tempo_result out[GM2_VINTUNIVIBE_TEMPO_ENTRIES]);

#endif /* GM2_VINTUNIVIBE_SETUP_H */
