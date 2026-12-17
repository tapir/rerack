#include "h35k_layeredshift.h"

#include "h35k_process.h"

size_t h35k_layeredshift_process_conversions(
    h35k_layeredshift_state *state, const h35k_layeredshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  return h35k_shift_core_process_conversions(&state->core, &config->core, in, conversions);
}

static void layeredshift_frame(h35k_layeredshift_state *state,
                               const h35k_layeredshift_config *config,
                               const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  h35k_shift_core_process_frame(&state->core, &config->core, in, out);
}

void h35k_layeredshift_state_init(h35k_layeredshift_state *state,
                                  const h35k_layeredshift_config *config) {
  h35k_shift_core_state_init(&state->core, &config->core);
}

H35K_PROCESS_DEFINE(layeredshift, layeredshift_frame)
