/* Speed, Tempo, Shape, Range, Mix and Out Level to the Auto Wah's words: the
 * Filter block's updaters for subtype 2.
 *
 *   P:0x092477  Shape         Y:0x414 = Shape
 *   P:0x0924C1  Speed, Tempo  the LFO's staged phase step per chunk
 *   P:0x092527  Range         Y:0x40A = 2 for Low, 1 for High
 *   P:0x09277A  Mix           UI+67 = to_q23(Mix * 0.01), then P:0x08F763's pair
 *   P:0x08F763  Out Level     its gain on both words of that pair
 *
 * The Tempo branch stages the tempo rate's step and writes the nearest Speed step
 * back into the Speed parameter; the staged step the smoothing job follows is the
 * tempo rate's.
 */
#ifndef GM2_AUTOWAH_SETUP_H
#define GM2_AUTOWAH_SETUP_H

#include "gm2_autowah.h"
#include "gm2_base.h"
#include "gm2_tempo.h"

#define GM2_AUTOWAH_SETUP_KNOBS(X)                                                                 \
  X(speed, speed, "FIL Speed", 0, 208, 167)                                                        \
  X(tempo, tempo, "FIL Tempo", 0, 16, 9)                                                           \
  X(shape, shape, "FIL Shape", 0, 1, 1)                                                            \
  X(range, range, "FIL Range", 0, 1, 0)                                                            \
  X(mix, mix, "FIL \x01\x02\x03", 0, 100, 100)                                                     \
  X(out_level, out_level, "FIL OutLev", -100, 0, 0)

typedef struct {
  int speed;      /* 0..208: 0.050..19.95 Hz, 80 steps a decade */
  int tempo;      /* 0..16: Ignore, then the note values 1 .. 1/32 triplet */
  int shape;      /* 0 Triangle, 1 Sine */
  int range;      /* 0 Low, 1 High */
  int mix;        /* 0..100 % wet */
  int out_level;  /* -100..0 dB */
  double beat_ms; /* the host's beat in ms, as gm2_lfo_beat() takes it */
} gm2_autowah_setup_raw;

int gm2_autowah_setup_config(const gm2_context *context, const gm2_autowah_setup_raw *raw,
                             gm2_autowah_config *config);

/* The tempo report: one entry, the LFO's rate in Hz. */
#define GM2_AUTOWAH_TEMPO_ENTRIES 1u
unsigned gm2_autowah_tempo(const gm2_context *context, const gm2_autowah_setup_raw *raw,
                           gm2_tempo_result out[GM2_AUTOWAH_TEMPO_ENTRIES]);

#endif /* GM2_AUTOWAH_SETUP_H */
