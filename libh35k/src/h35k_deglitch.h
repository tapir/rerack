/* Shared autocorrelation pitch tracker ($0012): decimates a window of delay
 * audio through a 2nd-order IIR filter, normalizes it, finds the first strong
 * autocorrelation peak past the shortest lag, refines the period by
 * zero-crossing interpolation and scales it into a splice length.
 */
#ifndef H35K_DEGLITCH_H
#define H35K_DEGLITCH_H

#include <stdint.h>

typedef struct {
  int16_t filter[5];   /* 2nd-order decimation IIR coefficients */
  int16_t table_words; /* half the analysis table length */
  int16_t shortest;    /* shortest lag */
  int16_t multiplier;  /* decimation factor: 1, 2, 4, 8 or 16 */
  int16_t scale;       /* normalized table scale (3000) */
  int16_t threshold;   /* peak acceptance share (source * 327) */
  int16_t floor_level; /* minimum half-range (100) */
} h35k_deglitch_params;

enum { H35K_DEGLITCH_WORK_WORDS = 0x1000 - 0x0C08 };

typedef struct {
  int16_t input[2];
  int16_t output[2];
  int16_t work[H35K_DEGLITCH_WORK_WORDS];
} h35k_deglitch_history;

typedef struct {
  h35k_deglitch_params params;
  int16_t block[64];
  uint16_t address;
  uint16_t wait;
  int16_t position;
  uint8_t collected;
  uint8_t channel;
  uint8_t paired;
  uint8_t next;
  int16_t reciprocal;
  int16_t period;
  int16_t fraction;
  uint16_t right_offset;
} h35k_deglitch_clock;

typedef enum {
  H35K_DEGLITCH_ALTERNATE,
  H35K_DEGLITCH_PAIRED,
  H35K_DEGLITCH_MONO,
  H35K_DEGLITCH_STEREO,
  H35K_DEGLITCH_STEREO_BOTH,
  H35K_DEGLITCH_DIATONIC
} h35k_deglitch_route;

enum { H35K_DEGLITCH_BOOT = 65536 * 28 / 104 + 3 };

/* Each DSP3 burst straddles the right write: nine words before tick 17,
 * seven after it, all before the left write at tick 72. */
static inline void h35k_deglitch_read(h35k_deglitch_clock *clock, const int16_t *delay) {
  if (clock->wait == 0u && clock->collected != 0u) {
    const unsigned offset = (unsigned)clock->collected - 1u;
    for (unsigned i = 0u; i < 9u; ++i) {
      clock->block[offset + i] = delay[(uint16_t)(clock->address + offset + i)];
    }
  }
}

/* Advance the pitch overlay by one frame, returning the mailbox written or -1. */
int h35k_deglitch_step(h35k_deglitch_clock *clock, h35k_deglitch_history *history,
                       const h35k_deglitch_params *params, const int16_t *delay, uint16_t write_ptr,
                       const uint16_t offsets[2], h35k_deglitch_route route, int16_t *result,
                       int16_t *published);

/* Populate tracker parameters from Low Note (0..59), High Note (0..4) and
 * Source (0..100). Returns the initial splice length (half of shortest *
 * multiplier). */
int16_t h35k_deglitch_setup(int low_note, int high_note, int source, h35k_deglitch_params *params);

/* Delay-memory offset from the write pointer ($712A / $719A / $713A) that
 * anchors the analysis window near delay_ms for the given Low and High Notes. */
uint16_t h35k_deglitch_offset(int low_note, int high_note, int delay_ms);

/* Analyze delay audio anchored at base_addr (= write_ptr + offset). Reads
 * contiguous samples oldest-to-newest starting at base_addr + 63 and walking
 * downward, matching $09DC. Writes *splice_out and returns 1 when a period is
 * found; returns 0 (leaving *splice_out untouched) when quiet or no peak
 * crosses the threshold. Zero history only at initialization. */
int h35k_deglitch_analyze(const h35k_deglitch_params *params, const int16_t *delay,
                          uint16_t base_addr, h35k_deglitch_history *history, int16_t *splice_out);

/* Stereo Shift ($0212) variant: correlates left, and when both_channels is
 * nonzero (or left is below floor) also correlates right, adding into the
 * shared row even for a quiet right input. Finds the highest peak above
 * threshold, computes the splice from (period, fraction), then refines
 * (*period_io, *fraction_io) for the following pass. */
int h35k_deglitch_analyze_stereo(const h35k_deglitch_params *params, const int16_t *delay,
                                 uint16_t left_base, uint16_t right_base, int both_channels,
                                 h35k_deglitch_history *history, int16_t *period_io,
                                 int16_t *fraction_io, int16_t *splice_out);

/* Diatonic Shift ($0312) variant: correlates from lag 3 upward, searches from
 * params->shortest for a splice period (*splice_out) and then from lag 3 for
 * the fundamental pitch period (*pitch_out, updated only when zero-crossing
 * refinement succeeds). */
int h35k_deglitch_analyze_diatonic(const h35k_deglitch_params *params, const int16_t *delay,
                                   uint16_t base_addr, h35k_deglitch_history *history,
                                   int16_t *splice_out, int16_t *pitch_out);

#endif /* H35K_DEGLITCH_H */
