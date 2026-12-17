/* VSS4's align, kept out of r4k_vss4.c so that unit's inlining stays as it was. */
#include "r4k_vss4.h"

#include <stdbool.h>
#include <stdint.h>

#include "r4k_dsp_math.h"
#include "r4k_vss4_internal.h"

/* Keep in sync with the settle in r4k_vss4_state_init. */
enum { SETTLE_BLOCKS = 512 };

/* The reflection modulation advances one of fourteen phases every 64 tank
 * calls: Y:8 counts the calls, the record at X:0x53 names the phase, its
 * increment and its ring slot, and a phase wraps at 23 bits. */
enum {
  CALL_COUNT = 8,
  UPDATE_RECORD = 0x53,
  PHASE_BASE = 0xd4,
  INCREMENT_BASE = 0xf0,
  PHASES = 14,
  CALLS_PER_UPDATE = 64,
};

void r4k_vss4_align(r4k_vss4_state *state, const r4k_vss4_config *config, double seconds) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate) ||
      config->sample_rate != state->applied.sample_rate) {
    return;
  }
  const bool dual = state->core.image == R4K_VSS4_DOUBLE;
  const uint64_t calls = (SETTLE_BLOCKS + r4k_align_blocks(config->sample_rate, seconds)) *
                         (r4k_rate_is_double(config->sample_rate) ? 4u : 8u);
  const uint64_t updates = calls / CALLS_PER_UPDATE;
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(&state->core);
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(&state->core);
  for (unsigned line = 0; line < PHASES; ++line) {
    const uint64_t hits = (updates - line + PHASES - 1) / PHASES;
    const int64_t phase =
        (int64_t)r4k_s24((uint32_t)config->coef[R4K_VSS4_REFLECT_PHASE + line]) +
        (int64_t)hits * r4k_s24((uint32_t)config->coef[R4K_VSS4_REFLECT_INCREMENT + line]);
    r4k_vss4_store(x, PHASE_BASE + 2 * line, (int32_t)(phase & 0x7fffff));
  }
  const uint32_t line = (uint32_t)(updates % PHASES);
  r4k_vss4_store(y, CALL_COUNT, (int32_t)(calls % CALLS_PER_UPDATE));
  r4k_vss4_store(x, UPDATE_RECORD, (int32_t)(PHASE_BASE + 2 * line));
  r4k_vss4_store(x, UPDATE_RECORD + 1, (int32_t)(0xfe + 2 * line));
  r4k_vss4_store(x, UPDATE_RECORD + 2, (int32_t)(INCREMENT_BASE + line));
  r4k_vss4_store(x, UPDATE_RECORD + 3, (int32_t)((dual ? 0x500 : 0x400) + line));
}
