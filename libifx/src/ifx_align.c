#include "ifx_align.h"

#include "ifx_base.h"

static const double k_max_seconds = 43200.0;

uint64_t ifx_align_blocks(double seconds) {
  /* The negated test is also true for NaN. */
  if (!(seconds >= 0.0) || seconds > k_max_seconds) {
    return 0;
  }
  const double frames = seconds * IFX_DEVICE_RATE;
  uint64_t whole = (uint64_t)frames;
  if (frames - (double)whole >= 0.5) {
    whole++;
  }
  return whole / IFX_BLOCK_FRAMES;
}
