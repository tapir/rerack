#include "h35k_align.h"

#include "h35k_base.h"

#include <math.h>

/* 2x2 matrices on 16-bit words as row-major uint32_t[4]: the products wrap in 32
 * bits, which keeps their low 16. */
static void multiply(const uint32_t a[4], const uint32_t b[4], uint32_t out[4]) {
  out[0] = (a[0] * b[0] + a[1] * b[2]) & 0xFFFFu;
  out[1] = (a[0] * b[1] + a[1] * b[3]) & 0xFFFFu;
  out[2] = (a[2] * b[0] + a[3] * b[2]) & 0xFFFFu;
  out[3] = (a[2] * b[1] + a[3] * b[3]) & 0xFFFFu;
}

uint64_t h35k_align_frames(double seconds) {
  if (!isfinite(seconds) || seconds <= 0.0) {
    return 0;
  }
  const double frames = seconds * (double)H35K_DEVICE_RATE;
  if (frames >= (double)H35K_ALIGN_FRAMES_MAX) {
    return H35K_ALIGN_FRAMES_MAX;
  }
  const uint64_t whole = (uint64_t)frames;
  return whole + (frames - (double)whole >= 0.5 ? 1u : 0u);
}

void h35k_align_fibonacci(uint16_t *first, uint16_t *second, uint64_t steps) {
  uint32_t power[4] = {1u, 1u, 1u, 2u};
  uint32_t scratch[4];
  uint32_t f = *first;
  uint32_t s = *second;

  for (; steps != 0u; steps >>= 1) {
    if ((steps & 1u) != 0u) {
      const uint32_t next_f = (power[0] * f + power[1] * s) & 0xFFFFu;
      s = (power[2] * f + power[3] * s) & 0xFFFFu;
      f = next_f;
    }
    multiply(power, power, scratch);
    for (unsigned i = 0u; i < 4u; i++) {
      power[i] = scratch[i];
    }
  }
  *first = (uint16_t)f;
  *second = (uint16_t)s;
}
