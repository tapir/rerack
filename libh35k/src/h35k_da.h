/* The output stage of the algorithms whose D/A converters run off the
 * frequency synthesizers: a frame's conversions, and the frame's 44.1 kHz
 * output from them. Each converter goes through its own h35k_resample, and the
 * dry input waits as long as the resampler, so the analog Mix blends the two
 * as the device's converters line them up. */
#ifndef H35K_DA_H
#define H35K_DA_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_resample.h"

/* A frame in the synthesizers' clocks, which time the conversions. */
#define H35K_DA_FRAME_EIGHTHS ((int)H35K_RESAMPLE_PHASES)

/* The most conversions a frame holds: the synthesizers run at most twice the
 * frame rate, so each converter converts at most twice a frame. */
#define H35K_DA_MAX_CONVERSIONS 4u

/* One conversion: a synthesizer edge moves the word a DSP last wrote to the
 * converter. */
typedef struct {
  uint16_t eighth; /* of a DSP cycle into the frame, 0..831 */
  uint8_t channel; /* 0 left, 1 right */
  int16_t word;
} h35k_da_conversion;

typedef struct {
  int16_t next; /* An in-flight interval keeps its deadline on a pitch edit. */
  int16_t queued;
  int16_t held;
  uint8_t needs_word;
} h35k_da_voice;

typedef struct {
  h35k_resample converter[H35K_CHANNELS];
  int16_t dry[H35K_RESAMPLE_DELAY][H35K_CHANNELS];
  unsigned head;
} h35k_da_output;

/* Both converters holding 0 since long ago, and silence on the dry path. */
void h35k_da_output_init(h35k_da_output *output);

/* Puts a frame's conversions in time order, the left converter first on a tie. */
void h35k_da_sort(h35k_da_conversion *conversions, size_t count);

/* One frame: the converters take `conversions` in time order, and `out` is
 * their 44.1 kHz samples mixed with the dry input by the Mix MDAC codes. */
void h35k_da_output_frame(h35k_da_output *output, const h35k_da_conversion *conversions,
                          size_t count, const int16_t in[H35K_CHANNELS],
                          const int16_t wet_code[H35K_CHANNELS],
                          const int16_t dry_code[H35K_CHANNELS], int16_t out[H35K_CHANNELS]);

#endif /* H35K_DA_H */
