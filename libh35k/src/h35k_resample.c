#include "h35k_resample.h"

#include "h35k_dsp_math.h"

#include <string.h>

#define RESAMPLE_ONE (INT64_C(1) << 30)

void h35k_resample_init(h35k_resample *resample) { memset(resample, 0, sizeof *resample); }

void h35k_resample_write(h35k_resample *resample, unsigned eighth, int16_t word) {
  const int32_t delta = (int32_t)word - resample->level;
  if (delta == 0) {
    return;
  }
  const unsigned phase = eighth % H35K_RESAMPLE_PHASES;
  const unsigned head = resample->head;
  const unsigned tail = H35K_RESAMPLE_TAPS - head;

  resample->level = word;
  if (phase == 0u) {
    /* On-grid edges are a pure delay, not a fractional step. */
    const int64_t correction = (int64_t)delta * RESAMPLE_ONE;
    const unsigned first = tail < H35K_RESAMPLE_DELAY ? tail : H35K_RESAMPLE_DELAY;
    for (unsigned k = 0; k < first; k++) {
      resample->pending[head + k] -= correction;
    }
    for (unsigned k = 0; k < H35K_RESAMPLE_DELAY - first; k++) {
      resample->pending[k] -= correction;
    }
    return;
  }
  const int32_t *step = h35k_resample_step[phase];
  for (unsigned k = 0; k < tail; k++) {
    resample->pending[head + k] += (int64_t)delta * step[k];
  }
  for (unsigned k = 0; k < head; k++) {
    resample->pending[k] += (int64_t)delta * step[tail + k];
  }
}

int16_t h35k_resample_frame(h35k_resample *resample) {
  int64_t value =
      resample->level + h35k_asr64(resample->pending[resample->head] + RESAMPLE_ONE / 2, 30u);

  resample->pending[resample->head] = 0;
  resample->head++;
  if (resample->head == H35K_RESAMPLE_TAPS) {
    resample->head = 0u;
  }
  if (value > INT16_MAX) {
    value = INT16_MAX;
  } else if (value < INT16_MIN) {
    value = INT16_MIN;
  }
  return (int16_t)value;
}
