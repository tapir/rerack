/* Delay 1, Delay 2, Tempo 1, Tempo 2, Feedback 1, Feedback 2, Feedback Hi-Cut,
 * Feedback Lo-Cut, Pan 1, Pan 2, Mix and Out Level to the Dual Delay's words:
 * the Delay block's updaters for subtype 2 (gm2_delay_design.h).
 */
#ifndef GM2_DUALDELAY_SETUP_H
#define GM2_DUALDELAY_SETUP_H

#include "gm2_base.h"
#include "gm2_dualdelay.h"
#include "gm2_tempo.h"

#define GM2_DUALDELAY_SETUP_KNOBS(X)                                                               \
  X(delay_1, delay_1, "DLY Dly1", 0, 1800, 280)                                                    \
  X(delay_2, delay_2, "DLY Dly2", 0, 1800, 420)                                                    \
  X(tempo_1, tempo_1, "DLY Tempo1", 0, 16, 0)                                                      \
  X(tempo_2, tempo_2, "DLY Tempo2", 0, 16, 9)                                                      \
  X(feedback_1, feedback_1, "DLY FB1", 0, 100, 35)                                                 \
  X(feedback_2, feedback_2, "DLY FB2", 0, 100, 45)                                                 \
  X(fb_hi_cut, fb_hi_cut, "DLY FBHcut", 40, 60, 53)                                                \
  X(fb_lo_cut, fb_lo_cut, "DLY FBLcut", 0, 40, 12)                                                 \
  X(pan_1, pan_1, "DLY Pan1", -50, 50, -30)                                                        \
  X(pan_2, pan_2, "DLY Pan2", -50, 50, 35)                                                         \
  X(mix, mix, "DLY \x01\x02\x03", 0, 100, 15)                                                      \
  X(out_level, out_level, "DLY OutLev", -100, 0, 0)

typedef struct {
  int delay_1;    /* 0..1800 ms */
  int delay_2;    /* 0..1800 ms */
  int tempo_1;    /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int tempo_2;    /* the same */
  int feedback_1; /* 0..100 % */
  int feedback_2; /* 0..100 % */
  int fb_hi_cut;  /* 40..60: 2 kHz..20 kHz, 20 steps a decade */
  int fb_lo_cut;  /* 0..40: 20 Hz..2 kHz, 20 steps a decade */
  int pan_1;      /* -50..50: left..right */
  int pan_2;      /* -50..50: left..right */
  int mix;        /* 0..100 % wet */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_dualdelay_setup_raw;

int gm2_dualdelay_setup_config(const gm2_context *context, const gm2_dualdelay_setup_raw *raw,
                               gm2_dualdelay_config *config);

/* The tempo report: line 1's delay in ms, then line 2's. */
#define GM2_DUALDELAY_TEMPO_ENTRIES 2u
unsigned gm2_dualdelay_tempo(const gm2_context *context, const gm2_dualdelay_setup_raw *raw,
                             gm2_tempo_result out[GM2_DUALDELAY_TEMPO_ENTRIES]);

#endif /* GM2_DUALDELAY_SETUP_H */
