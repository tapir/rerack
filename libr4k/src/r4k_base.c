#include "r4k_base.h"

#include <stddef.h>

int r4k_context_init(r4k_context *context, unsigned sample_rate) {
  if (context == NULL) {
    return -1;
  }
  context->sample_rate = sample_rate;
  context->sample_rate = r4k_context_rate(context);
  return context->sample_rate != 0u ? 0 : -1;
}

uint64_t r4k_align_blocks(unsigned sample_rate, double seconds) {
  const double frames = seconds * (double)sample_rate;
  if (!(frames >= 0.0 && frames < 1099511627776.0)) {
    return 0;
  }
  return (uint64_t)(frames + 0.5) / R4K_CHUNK_FRAMES;
}
