/* The gain jobs that settle the live words on the setup's targets. */
#ifndef R4K_JOB_H
#define R4K_JOB_H

#include <stdint.h>

#include "r4k_dsp_math.h"

enum { R4K_JOB_GAIN_WORDS = 16, R4K_JOB_GAIN_STEP = 4 };

typedef struct {
  int32_t live[R4K_JOB_GAIN_WORDS];
  uint8_t next;
} r4k_job_gains;

static inline int32_t r4k_job_smooth(int32_t live, int32_t target, int32_t speed,
                                     int32_t threshold) {
  const int64_t current = r4k_s24((uint32_t)live);
  const int64_t delta = (r4k_s24((uint32_t)target) - current) * (R4K_ACC_STEP / 2);
  const int64_t magnitude = delta < 0 ? -delta : delta;
  const int64_t limit = r4k_s24((uint32_t)threshold);
  if (magnitude <= (limit < 0 ? -limit : limit) * R4K_ACC_STEP) {
    return r4k_s24((uint32_t)target);
  }
  const int64_t step = 2 * r4k_s24((uint32_t)speed) * r4k_floor_step24(delta);
  return (int32_t)r4k_floor_step24(r4k_limit48(current * R4K_ACC_STEP + 2 * step));
}

void r4k_job_gains_advance(r4k_job_gains *state, const int32_t target[R4K_JOB_GAIN_WORDS],
                           int32_t speed, int32_t threshold);

#endif /* R4K_JOB_H */
