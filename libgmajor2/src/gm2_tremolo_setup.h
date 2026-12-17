/* Speed, Depth, Tempo, Type, Pulse Width, Hi-Cut and Out Level to the Tremolo's
 * words: the Filter block's updaters for subtype 5.
 *
 *   P:0x0918CE  Speed, Tempo, Pulse Width  the step, the pulse word and Soft's
 *                                          two slopes
 *   P:0x091999  Depth                      the depth word
 *   P:0x0919C4  Type                       the waveform, with no lag
 *   P:0x091876  Hi-Cut                     the Hi-Cut's pole pair, both channels
 *   P:0x0918AF  (none)                     the waveform smoother
 *   P:0x08F763  Out Level                  the wet word, a full mix's scaled by
 *                                          its gain
 */
#ifndef GM2_TREMOLO_SETUP_H
#define GM2_TREMOLO_SETUP_H

#include "gm2_base.h"
#include "gm2_tempo.h"
#include "gm2_tremolo.h"

#define GM2_TREMOLO_SETUP_KNOBS(X)                                                                 \
  X(speed, speed, "TRM Speed", 0, 208, 167)                                                        \
  X(depth, depth, "TRM Depth", 0, 100, 100)                                                        \
  X(tempo, tempo, "TRM Tempo", 0, 16, 9)                                                           \
  X(type, type, "TRM Type", 0, 1, 0)                                                               \
  X(pulse_width, pulse_width, "TRM Pwidth", 0, 100, 50)                                            \
  X(hi_cut, hi_cut, "TRM HiCut", 0, 60, 58)                                                        \
  X(out_level, out_level, "TRM OutLev", -100, 0, 0)

typedef struct {
  int speed;       /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int depth;       /* 0..100 % */
  int tempo;       /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int type;        /* 0 Soft, 1 Hard */
  int pulse_width; /* 0..100 % */
  int hi_cut;      /* 0..60: 20 Hz..20 kHz, 20 steps a decade */
  int out_level;   /* -100..0 dB */
  double beat_ms;  /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_tremolo_setup_raw;

int gm2_tremolo_setup_config(const gm2_context *context, const gm2_tremolo_setup_raw *raw,
                             gm2_tremolo_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_TREMOLO_TEMPO_ENTRIES 1u
unsigned gm2_tremolo_tempo(const gm2_context *context, const gm2_tremolo_setup_raw *raw,
                           gm2_tempo_result out[GM2_TREMOLO_TEMPO_ENTRIES]);

#endif /* GM2_TREMOLO_SETUP_H */
