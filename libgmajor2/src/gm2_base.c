#include "gm2_base.h"

#include <stddef.h>

int gm2_context_init(gm2_context *context, unsigned sample_rate) {
  if (context == NULL) {
    return -1;
  }
  context->sample_rate = sample_rate;
  context->sample_rate = gm2_context_rate(context);
  return context->sample_rate != 0u ? 0 : -1;
}
