#include "h35k_sweptcombs.h"

#include "h35k_align.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static void sync_knobs(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config) {
  if (memcmp(config->raw, state->raw, sizeof config->raw) == 0) {
    return;
  }
  for (unsigned k = 0u; k < H35K_SWEPTCOMBS_KNOBS; k++) {
    if (config->raw[k] != state->raw[k]) {
      h35k_sweptcombs_apply_knob(&state->live, &state->sweep, state->raw, k, config->raw[k],
                                 state->core.line_target, state->core.line_cur);
    }
  }
}

static void sweptcombs_frame(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config,
                             const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  int16_t wet[H35K_CHANNELS];

  sync_knobs(state, config);
  if (state->tick_phase == 0u) {
    h35k_digiplex_design_sweep_tick(&state->sweep, 1, state->live.rate, state->live.base_delay,
                                    state->live.depth, state->core.line_target,
                                    state->core.line_cur);
  }
  state->tick_phase = (uint8_t)((state->tick_phase + 1u) % H35K_TICK_FRAMES);

  h35k_digiplex_core_process_frame(&state->core, &state->live, in, wet);
  out[0] = h35k_mix_sample(wet[0], in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet[1], in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_sweptcombs_state_init(h35k_sweptcombs_state *state,
                                const h35k_sweptcombs_config *config) {
  memset(state, 0, sizeof *state);
  state->live = config->core;
  state->sweep = config->sweep;
  memcpy(state->raw, config->raw, sizeof state->raw);
  h35k_digiplex_core_state_init(&state->core, &state->live);
}

H35K_PROCESS_DEFINE(sweptcombs, sweptcombs_frame)

void h35k_sweptcombs_align(h35k_sweptcombs_state *state, const h35k_sweptcombs_config *config,
                           double seconds) {
  const uint64_t frames = h35k_align_frames(seconds);
  h35k_digiplex_core_align(&state->core, &config->core, frames);
  state->tick_phase = (uint8_t)(frames % H35K_TICK_FRAMES);
}
