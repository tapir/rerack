#include "dp4_base.h"

#include <stddef.h>

int dp4_context_init(dp4_context *context) {
  if (context == NULL) {
    return -1;
  }
  context->rate_mhz = DP4_DEVICE_RATE_MHZ;
  return 0;
}

unsigned dp4_context_rate(const dp4_context *context) {
  return context != NULL ? context->rate_mhz : 0u;
}
