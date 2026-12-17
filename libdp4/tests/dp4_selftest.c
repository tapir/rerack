#include "dp4_selftest.h"

#include "dp4_process.h"

#include <string.h>

static int clamp_int(int value, int low, int high) {
  return value < low ? low : value > high ? high : value;
}

/* A percent of full scale as a Q15 word. */
static int32_t percent_word(int percent) { return (int32_t)((percent * 0x7FFF) / 100); }

static int32_t saturate(int32_t value) {
  if (value > 0x7FFF) {
    return 0x7FFF;
  }
  return value < -0x8000 ? -0x8000 : value;
}

/* value / 2^15 rounded toward positive infinity, the shift written out so no
 * negative value is shifted right. */
static int32_t shift15(int64_t value) {
  const int64_t biased = value + INT64_C(0x4000);
  return biased >= 0 ? (int32_t)(biased >> 15) : (int32_t)(-((INT64_C(0x7FFF) - biased) >> 15));
}

static int32_t scale(int32_t sample, int32_t word) {
  return saturate(shift15((int64_t)sample * (int64_t)word));
}

/* Bits 15..0 of an input word, sign-extended: the rest is ignored. */
static int32_t q15_in(int32_t value) {
  const int32_t word = value & 0x7FFF;
  return (value & 0x8000) != 0 ? word - 0x8000 : word;
}

int dp4_selftest_setup_config(const dp4_context *context, const dp4_selftest_setup_raw *raw,
                              dp4_selftest_config *config) {
  if (context == NULL || raw == NULL || config == NULL || dp4_context_rate(context) == 0u) {
    return -1;
  }
  const int gain = clamp_int(raw->gain, 0, DP4_SELFTEST_GAIN_MAX);
  const int delay = clamp_int(raw->delay, 0, DP4_SELFTEST_DELAY_MAX);
  const int mix = clamp_int(raw->mix, 0, DP4_SELFTEST_PERCENT_MAX);
  const int volume = clamp_int(raw->volume, 0, DP4_SELFTEST_PERCENT_MAX);

  config->coef[DP4_SELFTEST_GAIN_WORD] = gain * 0x10000;
  config->coef[DP4_SELFTEST_WET_WORD] = percent_word(mix);
  config->coef[DP4_SELFTEST_DRY_WORD] = percent_word(DP4_SELFTEST_PERCENT_MAX - mix);
  config->coef[DP4_SELFTEST_VOLUME_WORD] = percent_word(volume);
  config->delay = (unsigned)delay;
  return 0;
}

void dp4_selftest_state_init(dp4_selftest_state *state, const dp4_selftest_config *config) {
  (void)config;
  memset(state, 0, sizeof *state);
}

/* One stereo frame: both channels enter the delay line, the wet path gains the
 * sample from `delay` frames back, the dry path takes the input, and the volume
 * word scales the blend. */
static void selftest_frame(dp4_selftest_state *state, const dp4_selftest_config *config,
                           const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  const int32_t gain = config->coef[DP4_SELFTEST_GAIN_WORD] / 0x100;
  const unsigned mask = DP4_SELFTEST_DELAY_FRAMES - 1u;
  for (unsigned channel = 0; channel < DP4_CHANNELS; channel++) {
    const int32_t sample = q15_in(in[channel]);
    state->history[channel][state->pos] = sample;
    const unsigned back = (state->pos + DP4_SELFTEST_DELAY_FRAMES - config->delay) & mask;
    const int32_t delayed = state->history[channel][back];
    const int32_t wet = scale(scale(delayed, gain), config->coef[DP4_SELFTEST_WET_WORD]);
    const int32_t dry = scale(sample, config->coef[DP4_SELFTEST_DRY_WORD]);
    out[channel] = scale(saturate(wet + dry), config->coef[DP4_SELFTEST_VOLUME_WORD]);
  }
  state->pos = (state->pos + 1u) & mask;
}

DP4_PROCESS_DEFINE(selftest, selftest_frame)
