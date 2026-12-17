/* Speed, Depth, Tempo, Feedback, Feedback Hi-Cut and Out Level to the
 * Through-Zero Flanger Positive's words: the Modulation block's updaters for
 * subtype 7 (gm2_moddelay_design.h), descriptor table P:0x085CCD.
 */
#ifndef GM2_TZFLANGER_POS_SETUP_H
#define GM2_TZFLANGER_POS_SETUP_H

#include "gm2_base.h"
#include "gm2_tempo.h"
#include "gm2_tzflanger_pos.h"

#define GM2_TZFLANGER_POS_SETUP_KNOBS(X)                                                           \
  X(speed, speed, "FLA Speed", 0, 208, 17)                                                         \
  X(depth, depth, "FLA Depth", 0, 100, 20)                                                         \
  X(tempo, tempo, "FLA Tempo", 0, 16, 0)                                                           \
  X(feedback, feedback, "FLA FB", -100, 100, -80)                                                  \
  X(fb_cut, fb_cut, "FLA FB Cut", 0, 60, 45)                                                       \
  X(out_level, out_level, "FLA OutLev", -100, 0, 0)

typedef struct {
  int speed;      /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int depth;      /* 0..100 % */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int feedback;   /* -100..100 % */
  int fb_cut;     /* 0..60: 20 Hz..20 kHz, 20 steps a decade */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_tzflanger_pos_setup_raw;

int gm2_tzflanger_pos_setup_config(const gm2_context *context,
                                   const gm2_tzflanger_pos_setup_raw *raw,
                                   gm2_tzflanger_pos_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_TZFLANGER_POS_TEMPO_ENTRIES 1u
unsigned gm2_tzflanger_pos_tempo(const gm2_context *context, const gm2_tzflanger_pos_setup_raw *raw,
                                 gm2_tempo_result out[GM2_TZFLANGER_POS_TEMPO_ENTRIES]);

#endif /* GM2_TZFLANGER_POS_SETUP_H */
