/* Speed, Depth, Tempo, Hi-Cut, Delay, Golden Ratio, Phase Reverse, Mix and Out
 * Level to the Advanced Chorus's words: the Modulation block's updaters for
 * subtype 1 (gm2_moddelay_design.h), descriptor table P:0x08590D.
 */
#ifndef GM2_ACHORUS_SETUP_H
#define GM2_ACHORUS_SETUP_H

#include "gm2_achorus.h"
#include "gm2_base.h"
#include "gm2_tempo.h"

#define GM2_ACHORUS_SETUP_KNOBS(X)                                                                 \
  X(speed, speed, "CHO Speed", 0, 208, 31)                                                         \
  X(depth, depth, "CHO Depth", 0, 100, 50)                                                         \
  X(tempo, tempo, "CHO Tempo", 0, 16, 0)                                                           \
  X(hi_cut, hi_cut, "CHO HiCut", 0, 60, 58)                                                        \
  X(delay, delay, "CHO Delay", 1, 500, 140)                                                        \
  X(golden_ratio, golden_ratio, "CHO Gold", 0, 1, 1)                                               \
  X(phase_reverse, phase_reverse, "CHO PhaRev", 0, 1, 1)                                           \
  X(mix, mix, "CHO \x01\x02\x03", 0, 100, 50)                                                      \
  X(out_level, out_level, "CHO OutLev", -100, 0, 0)

typedef struct {
  int speed;         /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int depth;         /* 0..100 % */
  int tempo;         /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int hi_cut;        /* 0..60: 20 Hz..20 kHz, 20 steps a decade */
  int delay;         /* 1..500: 0.1..50.0 ms */
  int golden_ratio;  /* 0 Off, 1 On */
  int phase_reverse; /* 0 Off, 1 On */
  int mix;           /* 0..100 % wet */
  int out_level;     /* -100..0 dB */
  double beat_ms;    /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_achorus_setup_raw;

int gm2_achorus_setup_config(const gm2_context *context, const gm2_achorus_setup_raw *raw,
                             gm2_achorus_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_ACHORUS_TEMPO_ENTRIES 1u
unsigned gm2_achorus_tempo(const gm2_context *context, const gm2_achorus_setup_raw *raw,
                           gm2_tempo_result out[GM2_ACHORUS_TEMPO_ENTRIES]);

#endif /* GM2_ACHORUS_SETUP_H */
