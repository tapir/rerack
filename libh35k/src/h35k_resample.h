/* One D/A converter that runs off a frequency synthesizer, resampled to the
 * device's rate: the converter holds each word from the synthesizer edge that
 * converts it, and this module turns that staircase into 44.1 kHz
 * samples, H35K_RESAMPLE_DELAY frames late, through a band-limited step: the
 * discrete unit step interpolated by a Kaiser-windowed sinc, which also undoes
 * the hold of the host's own 44.1 kHz converter. A converter clocked at the
 * start of every frame comes out word for word, and a held word settles
 * exactly. One instance per converter; tools/h35k_resample_table.py makes the
 * table. */
#ifndef H35K_RESAMPLE_H
#define H35K_RESAMPLE_H

#include <stdint.h>

#define H35K_RESAMPLE_PHASES 832u /* synthesizer clocks (eighths of a DSP cycle) per frame */
#define H35K_RESAMPLE_DELAY 16u
#define H35K_RESAMPLE_TAPS (2u * H35K_RESAMPLE_DELAY + 1u)

/* The step minus one, Q30, for a word converted at eighth e of the frame, at
 * the output frames 0..H35K_RESAMPLE_TAPS - 1 from the current one. */
extern const int32_t h35k_resample_step[H35K_RESAMPLE_PHASES][H35K_RESAMPLE_TAPS];

typedef struct {
  int64_t pending[H35K_RESAMPLE_TAPS]; /* the steps' corrections, Q30, by output frame */
  unsigned head;                       /* the current frame's slot */
  int32_t level;                       /* the converter's word, settled */
} h35k_resample;

/* A converter holding 0 since long ago. */
void h35k_resample_init(h35k_resample *resample);

/* The converter takes `word` at eighth `eighth` (0..831) of the current frame. */
void h35k_resample_write(h35k_resample *resample, unsigned eighth, int16_t word);

/* Ends the current frame and returns its output sample. */
int16_t h35k_resample_frame(h35k_resample *resample);

#endif /* H35K_RESAMPLE_H */
