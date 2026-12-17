/* Delay, Tempo, Width, Feedback, Feedback Hi-Cut, Feedback Lo-Cut, Mix and Out
 * Level to the Ping Pong Delay's words: the Delay block's updaters for subtype
 * 0 (gm2_delay_design.h).
 */
#ifndef GM2_PINGPONG_SETUP_H
#define GM2_PINGPONG_SETUP_H

#include "gm2_base.h"
#include "gm2_pingpong.h"
#include "gm2_tempo.h"

#define GM2_PINGPONG_SETUP_KNOBS(X)                                                                \
  X(delay, delay, "DLY Dly", 0, 1800, 375)                                                         \
  X(tempo, tempo, "DLY Tempo", 0, 16, 8)                                                           \
  X(width, width, "DLY Width", 0, 100, 75)                                                         \
  X(feedback, feedback, "DLY FB", 0, 100, 45)                                                      \
  X(fb_hi_cut, fb_hi_cut, "DLY FBHcut", 40, 60, 54)                                                \
  X(fb_lo_cut, fb_lo_cut, "DLY FBLcut", 0, 40, 10)                                                 \
  X(mix, mix, "DLY \x01\x02\x03", 0, 100, 15)                                                      \
  X(out_level, out_level, "DLY OutLev", -100, 0, 0)

typedef struct {
  int delay;      /* 0..1800 ms */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int width;      /* 0..100 % */
  int feedback;   /* 0..100 % */
  int fb_hi_cut;  /* 40..60: 2 kHz..20 kHz, 20 steps a decade */
  int fb_lo_cut;  /* 0..40: 20 Hz..2 kHz, 20 steps a decade */
  int mix;        /* 0..100 % wet */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_pingpong_setup_raw;

int gm2_pingpong_setup_config(const gm2_context *context, const gm2_pingpong_setup_raw *raw,
                              gm2_pingpong_config *config);

/* The tempo report: one entry, the delay both lines run in ms. */
#define GM2_PINGPONG_TEMPO_ENTRIES 1u
unsigned gm2_pingpong_tempo(const gm2_context *context, const gm2_pingpong_setup_raw *raw,
                            gm2_tempo_result out[GM2_PINGPONG_TEMPO_ENTRIES]);

#endif /* GM2_PINGPONG_SETUP_H */
