/* Speed, Width, Tempo and Out Level to the Panner's words: the Filter block's
 * updaters for subtype 6.
 *
 *   P:0x0918CE  Speed, Tempo  the step
 *   P:0x091999  Width         the depth word
 *   P:0x0919C4  (subtype)     the sine waveform, the right channel half a cycle
 *                             behind
 *   P:0x091876  (subtype)     the Hi-Cut open
 *   P:0x0918AF  (none)        the waveform smoother
 *   P:0x08F763  Out Level     the wet word, a full mix's scaled by its gain
 */
#ifndef GM2_PANNER_SETUP_H
#define GM2_PANNER_SETUP_H

#include "gm2_base.h"
#include "gm2_panner.h"
#include "gm2_tempo.h"

#define GM2_PANNER_SETUP_KNOBS(X)                                                                  \
  X(speed, speed, "PAN Speed", 0, 208, 116)                                                        \
  X(width, width, "PAN Width", 0, 100, 100)                                                        \
  X(tempo, tempo, "PAN Tempo", 0, 16, 0)                                                           \
  X(out_level, out_level, "PAN OutLev", -100, 0, 0)

typedef struct {
  int speed;      /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int width;      /* 0..100 % */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_panner_setup_raw;

int gm2_panner_setup_config(const gm2_context *context, const gm2_panner_setup_raw *raw,
                            gm2_panner_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_PANNER_TEMPO_ENTRIES 1u
unsigned gm2_panner_tempo(const gm2_context *context, const gm2_panner_setup_raw *raw,
                          gm2_tempo_result out[GM2_PANNER_TEMPO_ENTRIES]);

#endif /* GM2_PANNER_SETUP_H */
