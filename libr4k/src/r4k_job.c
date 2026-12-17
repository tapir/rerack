#include "r4k_job.h"

void r4k_job_gains_advance(r4k_job_gains *state, const int32_t target[R4K_JOB_GAIN_WORDS],
                           int32_t speed, int32_t threshold) {
  unsigned index = state->next % R4K_JOB_GAIN_WORDS;
  for (unsigned i = 0; i < R4K_JOB_GAIN_STEP; ++i) {
    state->live[index] = r4k_job_smooth(state->live[index], target[index], speed, threshold);
    index = (index + 1) % R4K_JOB_GAIN_WORDS;
  }
  state->next = (uint8_t)index;
}
