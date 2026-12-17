/* Speed, Depth, Tempo, Feedback, Range, Phase Reverse, Mix and Out Level to the
 * Smooth Phaser's words: the Modulation block's updaters for subtype 10
 * (gm2_phaser_design.h), descriptor table P:0x08553D.
 */
#ifndef GM2_SMOOTHPHASER_SETUP_H
#define GM2_SMOOTHPHASER_SETUP_H

#include "gm2_base.h"
#include "gm2_smoothphaser.h"
#include "gm2_tempo.h"

#define GM2_SMOOTHPHASER_SETUP_KNOBS(X)                                                            \
  X(speed, speed, "PHA Speed", 0, 208, 38)                                                         \
  X(depth, depth, "PHA Depth", 0, 100, 80)                                                         \
  X(tempo, tempo, "PHA Tempo", 0, 16, 0)                                                           \
  X(feedback, feedback, "PHA FB", -100, 100, -90)                                                  \
  X(range, range, "PHA Range", 0, 1, 0)                                                            \
  X(phase_reverse, phase_reverse, "PHA PhaRev", 0, 1, 1)                                           \
  X(mix, mix, "PHA \x01\x02\x03", 0, 100, 50)                                                      \
  X(out_level, out_level, "PHA OutLev", -100, 0, 0)

typedef struct {
  int speed;         /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int depth;         /* 0..100 % */
  int tempo;         /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int feedback;      /* -100..100 % */
  int range;         /* 0 Low, 1 High */
  int phase_reverse; /* 0 Off, 1 On */
  int mix;           /* 0..100 % wet */
  int out_level;     /* -100..0 dB */
  double beat_ms;    /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_smoothphaser_setup_raw;

int gm2_smoothphaser_setup_config(const gm2_context *context, const gm2_smoothphaser_setup_raw *raw,
                                  gm2_smoothphaser_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_SMOOTHPHASER_TEMPO_ENTRIES 1u
unsigned gm2_smoothphaser_tempo(const gm2_context *context, const gm2_smoothphaser_setup_raw *raw,
                                gm2_tempo_result out[GM2_SMOOTHPHASER_TEMPO_ENTRIES]);

#endif /* GM2_SMOOTHPHASER_SETUP_H */
