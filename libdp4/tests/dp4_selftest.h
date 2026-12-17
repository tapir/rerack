/* The framework's own effect: Gain, Delay, Mix and Volume over one stereo pair,
 * with a sixteen-frame delay line in the state.
 *
 * It exists only so tests/effect_selftest.c, its independent stand-in
 * tests/firmware_selftest.c and the fixture framework can be checked end to end
 * before the first real DP/4 algorithm lands. No firmware implements it, no
 * fixture of it describes the device, and it is not part of the library. It
 * exercises what the framework needs: a 24-bit GPR setup word, config words the
 * kernel multiplies by, delay memory in the state, descriptor clamps, in-place
 * buffers and the float entry points.
 */
#ifndef DP4_SELFTEST_H
#define DP4_SELFTEST_H

#include <stddef.h>
#include <stdint.h>

#include "dp4_base.h"

#define DP4_SELFTEST_GAIN_MAX 127
#define DP4_SELFTEST_DELAY_MAX 15
#define DP4_SELFTEST_PERCENT_MAX 100
/* The delay line: one frame more than the Delay knob's longest setting. */
#define DP4_SELFTEST_DELAY_FRAMES 16u

enum {
  /* The 24-bit gain word: its bits 23..8 are the Q15 coefficient the kernel
   * multiplies by, so the whole word is read, not just a Q15 part of it. */
  DP4_SELFTEST_GAIN_WORD,
  DP4_SELFTEST_WET_WORD,
  DP4_SELFTEST_DRY_WORD,
  DP4_SELFTEST_VOLUME_WORD,
  DP4_SELFTEST_WORDS
};

typedef struct {
  int gain;   /* 0..127 */
  int delay;  /* 0..15 frames */
  int mix;    /* 0..100 %: the wet share, the rest is dry */
  int volume; /* 0..100 %: the level of the blended pair */
} dp4_selftest_setup_raw;

typedef struct {
  int32_t coef[DP4_SELFTEST_WORDS]; /* the words the setup stages */
  unsigned delay;                   /* frames back the wet path reads */
} dp4_selftest_config;

typedef struct {
  int32_t history[DP4_CHANNELS][DP4_SELFTEST_DELAY_FRAMES];
  unsigned pos;
} dp4_selftest_state;

int dp4_selftest_setup_config(const dp4_context *context, const dp4_selftest_setup_raw *raw,
                              dp4_selftest_config *config);
void dp4_selftest_state_init(dp4_selftest_state *state, const dp4_selftest_config *config);
void dp4_selftest_process_split(dp4_selftest_state *state, const dp4_selftest_config *config,
                                const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                                int32_t *out_r, size_t frames);
void dp4_selftest_process_f32(dp4_selftest_state *state, const dp4_selftest_config *config,
                              const float *in_l, const float *in_r, float *out_l, float *out_r,
                              size_t frames);
void dp4_selftest_process_interleaved(dp4_selftest_state *state, const dp4_selftest_config *config,
                                      const int32_t *in, int32_t *out, size_t frames);
void dp4_selftest_process_frame(dp4_selftest_state *state, const dp4_selftest_config *config,
                                const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]);

#endif /* DP4_SELFTEST_H */
