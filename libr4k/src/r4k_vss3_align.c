/* VSS3's align, kept out of r4k_vss3.c: factoring the tank's wave lookup out
 * for it re-inlined the tank and cost 1%. The wave arithmetic below repeats
 * vss3_tank_modulation_sine and vss3_tank_modulation there; the align diagnostic
 * pins the two together. */
#include "r4k_vss3.h"

#include <stdbool.h>
#include <stdint.h>

#include "r4k_dsp_math.h"
#include "r4k_vss3_internal.h"

/* Keep in sync with the settle in r4k_vss3_state_init. */
enum { STARTUP_BLOCKS = 512 };

#define VSS3_WORD(state, y, address)                                                               \
  (*_Generic((state), const r4k_vss3_state *: r4k_vss3_low, r4k_vss3_state *: r4k_vss3_low_mut)(   \
      (state), (y), (address)))

static int64_t vss3_extend56(int32_t word) { return r4k_word_acc(r4k_s24((uint32_t)word)); }

/* The tap gain the modulation sine steers towards at a 23-bit phase: half the
 * interpolated sine around a half-scale bias. */
static int64_t vss3_wave_target(const r4k_vss3_state *state, int32_t phase) {
  const int64_t position = vss3_extend56(0x500) + r4k_mpy(0x100, phase);
  const uint32_t slot = (uint32_t)(position >> 24) & 0xffffff;
  const int32_t fraction = (int32_t)(((uint32_t)position & 0xffffff) >> 1);
  const int32_t low = r4k_s24((uint32_t)VSS3_WORD(state, true, slot));
  const int32_t high = r4k_s24((uint32_t)VSS3_WORD(state, true, slot + 1));
  const int64_t wave = r4k_mac(vss3_extend56(low), fraction, high - low);
  return r4k_acc56(vss3_extend56(0x400000) + (wave >> 1));
}

/* A gain's step per visit towards a target, over the 32 visits between updates. */
static int32_t vss3_wave_step(int64_t target, int64_t gain) {
  return r4k_store24(r4k_acc56(target - vss3_extend56((int32_t)gain)) >> 5);
}

static int64_t vss3_floor_div32(int64_t value) { return (value - (((value % 32) + 32) % 32)) / 32; }

/* One modulation slot's words at the state_init rest state plus `calls` tank
 * calls. The slot's record sits at 0x680 + 4 slot in X (gain, step per visit)
 * and Y (counter), its ramp and step at 0x198001 and 0x198201 + 32 slot. The
 * delay cursor's low five bits pick the slot each call, so a slot is visited
 * once in 32 calls; every 32nd visit wraps the counter, moves the ramp and
 * points the gain at a new target. The settle alone gives a slot 64 visits. */
static void vss3_align_slot(r4k_vss3_state *state, const r4k_vss3_config *config, unsigned slot,
                            uint64_t calls) {
  const unsigned record = 4 * slot;
  const uint64_t first = ((uint32_t)config->coef[R4K_VSS3_DELAY_LAYOUT + 1] - 1u - 2u * slot) & 31u;
  const uint64_t visits = (calls - first + 31) / 32;
  /* The first visit can start from the counter's bit 5 or carry out of it; after
   * it only the low five bits count. */
  const int32_t counted =
      r4k_s24((uint32_t)config->coef[R4K_VSS3_MODULATION_SCHEDULE + record]) + 1;
  const bool first_update = (counted & 32) != 0;
  const int32_t counter = counted & ~32;
  const uint64_t wrap = 2 + (uint32_t)((31 - (counter & 31)) & 31);
  const uint64_t wraps = 1 + (visits - wrap) / 32;
  const uint64_t updates = (first_update ? 1u : 0u) + wraps;
  const int64_t start_gain = r4k_s24((uint32_t)config->coef[R4K_VSS3_MODULATION_GAIN + record]);
  const int64_t start_step = r4k_s24((uint32_t)config->coef[R4K_VSS3_MODULATION_GAIN + record + 1]);
  const bool tap = slot < R4K_VSS3_TAPS;
  const int64_t start_ramp = tap ? config->ramp[slot] : 0;
  const int64_t speed = tap ? config->speed[slot] : config->stride[slot - R4K_VSS3_TAPS];
  const int64_t ramp = (start_ramp + (int64_t)updates * speed) & 0x7fffff;
  int64_t gain = 0x400000;
  int32_t step = 0;
  if ((counter & 0x400) == 0) {
    /* Past its second update a gain keeps the residue mod 32 it had then, so
     * only the first two updates need their own step. */
    gain = start_gain + (int64_t)(first_update ? 1u : wrap) * start_step;
    if (updates > 1) {
      const int32_t early_step =
          vss3_wave_step(vss3_wave_target(state, (int32_t)((start_ramp + speed) & 0x7fffff)), gain);
      gain += (int64_t)(first_update ? wrap - 1 : 32) * early_step;
    }
    if (updates > 2) {
      const int64_t before = vss3_wave_target(
          state, (int32_t)((start_ramp + (int64_t)(updates - 1) * speed) & 0x7fffff));
      const int64_t residue = ((gain % 32) + 32) % 32;
      gain = residue + 32 * vss3_floor_div32(r4k_floor_step24(before) - residue);
    }
    step = vss3_wave_step(vss3_wave_target(state, (int32_t)ramp), gain);
  }
  const uint64_t last_visit = wrap + 32 * (wraps - 1);
  VSS3_WORD(state, true, 0x680 + record) =
      (counter & ~31) | (int32_t)(((uint32_t)counter + visits - 1u) & 31u);
  VSS3_WORD(state, false, 0x680 + record) =
      r4k_store24((gain + (int64_t)(visits - last_visit) * step) * R4K_ACC_STEP);
  VSS3_WORD(state, false, 0x681 + record) = step;
  state->delay[1][0x198001u + 32u * slot - 0x180000u] = (int32_t)ramp;
}

void r4k_vss3_align(r4k_vss3_state *state, const r4k_vss3_config *config, double seconds) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate) ||
      config->sample_rate != state->sample_rate) {
    return;
  }
  const unsigned calls_per_block = r4k_rate_is_double(config->sample_rate) ? 4u : 8u;
  const uint64_t calls =
      (STARTUP_BLOCKS + r4k_align_blocks(config->sample_rate, seconds)) * calls_per_block;
  for (unsigned slot = 0; slot < R4K_VSS3_TAPS + 2; ++slot) {
    vss3_align_slot(state, config, slot, calls);
  }
}
