/* Reverb 4's align, kept out of r4k_reverb4.c: GCC re-inlines the tank when
 * that unit grows, and the tank ran 2.5% slower. */
#include "r4k_reverb4.h"

/* The two modulation phases: X:0x2ce and X:0x2d7 add the steps at Y:0x12b and
 * Y:0x157 once per tank call under the masks at Y:0x12c and Y:0x158. */
enum {
  PHASE_A = 0x2ce - 0x2c8,
  PHASE_B = 0x2d7 - 0x2c8,
  MASK_A = 0x12c - 0x100,
  MASK_B = 0x158 - 0x100,
  DAMPING_STEP_A = 3,
  DAMPING_STEP_B = 0,
};

static int32_t reverb4_phase_at(uint64_t calls, int32_t step, int32_t mask) {
  return (int32_t)(((uint64_t)(int64_t)step * calls) & (uint32_t)mask & 0xffffffu);
}

void r4k_reverb4_align(r4k_reverb4_state *state, const r4k_reverb4_config *config, double seconds) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate) ||
      config->sample_rate != state->applied.sample_rate) {
    return;
  }
  const unsigned calls_per_block = r4k_rate_is_double(config->sample_rate) ? 4u : 8u;
  const uint64_t calls = r4k_align_blocks(config->sample_rate, seconds) * calls_per_block;
  state->tank.work[PHASE_A] =
      reverb4_phase_at(calls, config->damping[DAMPING_STEP_A], state->tank.plan[MASK_A]);
  state->tank.work[PHASE_B] =
      reverb4_phase_at(calls, config->damping[DAMPING_STEP_B], state->tank.plan[MASK_B]);
}
