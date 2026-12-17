/* Delay, Tempo, Feedback, Feedback Hi-Cut, Feedback Lo-Cut, Offset, Sense,
 * Damp, Release, Mix and Out Level to the Dynamic Delay's words: the Delay
 * block's updaters for subtype 1 (gm2_delay_design.h).
 */
#ifndef GM2_DYNDELAY_SETUP_H
#define GM2_DYNDELAY_SETUP_H

#include "gm2_base.h"
#include "gm2_dyndelay.h"
#include "gm2_tempo.h"

#define GM2_DYNDELAY_SETUP_KNOBS(X)                                                                \
  X(delay, delay, "DLY Dly", 0, 1800, 300)                                                         \
  X(tempo, tempo, "DLY Tempo", 0, 16, 0)                                                           \
  X(feedback, feedback, "DLY FB", 0, 100, 35)                                                      \
  X(fb_hi_cut, fb_hi_cut, "DLY FBHcut", 40, 60, 55)                                                \
  X(fb_lo_cut, fb_lo_cut, "DLY FBLcut", 0, 40, 8)                                                  \
  X(offset, offset, "DLY Offset", 0, 200, 25)                                                      \
  X(sense, sense, "DLY Sense", -50, 0, -25)                                                        \
  X(damp, damp, "DLY Damp", 0, 100, 18)                                                            \
  X(release, release, "DLY Rel", 11, 21, 14)                                                       \
  X(mix, mix, "DLY \x01\x02\x03", 0, 100, 15)                                                      \
  X(out_level, out_level, "DLY OutLev", -100, 0, 0)

typedef struct {
  int delay;      /* 0..1800 ms */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int feedback;   /* 0..100 % */
  int fb_hi_cut;  /* 40..60: 2 kHz..20 kHz, 20 steps a decade */
  int fb_lo_cut;  /* 0..40: 20 Hz..2 kHz, 20 steps a decade */
  int offset;     /* 0..200 ms: how much later the second line plays */
  int sense;      /* -50..0 dB */
  int damp;       /* 0..100 dB */
  int release;    /* 11..21: 20..1000 ms */
  int mix;        /* 0..100 % wet */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_dyndelay_setup_raw;

int gm2_dyndelay_setup_config(const gm2_context *context, const gm2_dyndelay_setup_raw *raw,
                              gm2_dyndelay_config *config);

/* The tempo report: one entry, the tempo line's delay in ms. */
#define GM2_DYNDELAY_TEMPO_ENTRIES 1u
unsigned gm2_dyndelay_tempo(const gm2_context *context, const gm2_dyndelay_setup_raw *raw,
                            gm2_tempo_result out[GM2_DYNDELAY_TEMPO_ENTRIES]);

#endif /* GM2_DYNDELAY_SETUP_H */
