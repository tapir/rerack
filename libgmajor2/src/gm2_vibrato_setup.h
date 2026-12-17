/* Speed, Depth, Tempo, Hi-Cut and Out Level to the Vibrato's words: the
 * Modulation block's updaters for subtype 8 (gm2_moddelay_design.h), descriptor
 * table P:0x085DBD.
 */
#ifndef GM2_VIBRATO_SETUP_H
#define GM2_VIBRATO_SETUP_H

#include "gm2_base.h"
#include "gm2_tempo.h"
#include "gm2_vibrato.h"

#define GM2_VIBRATO_SETUP_KNOBS(X)                                                                 \
  X(speed, speed, "VIB Speed", 0, 208, 152)                                                        \
  X(depth, depth, "VIB Depth", 0, 100, 7)                                                          \
  X(tempo, tempo, "VIB Tempo", 0, 16, 0)                                                           \
  X(hi_cut, hi_cut, "VIB HiCut", 0, 60, 58)                                                        \
  X(out_level, out_level, "VIB OutLev", -100, 0, 0)

typedef struct {
  int speed;      /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int depth;      /* 0..100 % */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int hi_cut;     /* 0..60: 20 Hz..20 kHz, 20 steps a decade */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_vibrato_setup_raw;

int gm2_vibrato_setup_config(const gm2_context *context, const gm2_vibrato_setup_raw *raw,
                             gm2_vibrato_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_VIBRATO_TEMPO_ENTRIES 1u
unsigned gm2_vibrato_tempo(const gm2_context *context, const gm2_vibrato_setup_raw *raw,
                           gm2_tempo_result out[GM2_VIBRATO_TEMPO_ENTRIES]);

#endif /* GM2_VIBRATO_SETUP_H */
