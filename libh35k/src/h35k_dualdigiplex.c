#include "h35k_dualdigiplex.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static void sync_knobs(h35k_dualdigiplex_state *state, const h35k_dualdigiplex_config *config) {
  if (config->raw[H35K_DUALDIGIPLEX_LEFT_DELAY] != state->raw[H35K_DUALDIGIPLEX_LEFT_DELAY]) {
    const uint16_t ms = (uint16_t)config->raw[H35K_DUALDIGIPLEX_LEFT_DELAY];
    const int16_t word = h35k_digiplex_design_delay_word(ms, 0x0001, 0x7FFF);
    state->delay_ms[0] = ms;
    if (h35k_digiplex_core_send_delay(&state->core, &state->live, 0u, word, state->glide_rate,
                                      state->raw[H35K_DUALDIGIPLEX_GLIDE_ENABLE]) != 0) {
      state->gliding = 1u;
    }
  }
  if (config->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY] != state->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY]) {
    const uint16_t ms = (uint16_t)config->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY];
    const int16_t word = h35k_digiplex_design_delay_word(ms, 0x0002, 0x7FFF);
    state->delay_ms[3] = ms;
    if (h35k_digiplex_core_send_delay(&state->core, &state->live, 3u, word, state->glide_rate,
                                      state->raw[H35K_DUALDIGIPLEX_GLIDE_ENABLE]) != 0) {
      state->gliding = 1u;
    }
  }
  if (config->raw[H35K_DUALDIGIPLEX_LEFT_FEEDBACK] != state->raw[H35K_DUALDIGIPLEX_LEFT_FEEDBACK]) {
    state->live.feedback[0] = config->core.feedback[0];
  }
  if (config->raw[H35K_DUALDIGIPLEX_RIGHT_FEEDBACK] !=
      state->raw[H35K_DUALDIGIPLEX_RIGHT_FEEDBACK]) {
    state->live.feedback[3] = config->core.feedback[3];
  }
  if (config->raw[H35K_DUALDIGIPLEX_REPEAT] != state->raw[H35K_DUALDIGIPLEX_REPEAT]) {
    state->live.repeat_flag = config->core.repeat_flag;
  }
  if (config->raw[H35K_DUALDIGIPLEX_GLIDE_SPEED] != state->raw[H35K_DUALDIGIPLEX_GLIDE_SPEED]) {
    state->glide_rate = h35k_digiplex_design_glide_rate(
        h35k_digiplex_design_glide_internal(config->raw[H35K_DUALDIGIPLEX_GLIDE_SPEED]));
    if (state->gliding != 0u) {
      for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
        const int16_t word = h35k_digiplex_design_delay_word(
            state->delay_ms[i], h35k_digiplex_design_delay_coeff[i], 0x7FFF);
        (void)h35k_digiplex_core_send_delay(&state->core, &state->live, i, word, state->glide_rate,
                                            state->raw[H35K_DUALDIGIPLEX_GLIDE_ENABLE]);
      }
    }
  }
  if (config->raw[H35K_DUALDIGIPLEX_INPUT_MODE] != state->raw[H35K_DUALDIGIPLEX_INPUT_MODE]) {
    state->live.input_mono = config->core.input_mono;
  }
  memcpy(state->raw, config->raw, sizeof state->raw);
}

static void dualdigiplex_frame(h35k_dualdigiplex_state *state,
                               const h35k_dualdigiplex_config *config,
                               const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  int16_t wet[H35K_CHANNELS];

  sync_knobs(state, config);
  h35k_digiplex_core_process_frame(&state->core, &state->live, in, wet);
  out[0] = h35k_mix_sample(wet[0], in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet[1], in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_dualdigiplex_state_init(h35k_dualdigiplex_state *state,
                                  const h35k_dualdigiplex_config *config) {
  static const uint16_t k_default_ms[H35K_DIGIPLEX_CORE_LINES] = {500u, 25u, 0u, 600u, 2u, 2u};

  memset(state, 0, sizeof *state);
  memcpy(state->delay_ms, k_default_ms, sizeof k_default_ms);
  state->glide_rate = 0x1999;
  state->live = config->core;
  memcpy(state->raw, config->raw, sizeof state->raw);
  state->delay_ms[0] = (uint16_t)config->raw[H35K_DUALDIGIPLEX_LEFT_DELAY];
  state->delay_ms[3] = (uint16_t)config->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY];
  state->glide_rate = h35k_digiplex_design_glide_rate(
      h35k_digiplex_design_glide_internal(config->raw[H35K_DUALDIGIPLEX_GLIDE_SPEED]));
  state->gliding = (config->raw[H35K_DUALDIGIPLEX_LEFT_DELAY] != 500 ||
                    config->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY] != 600)
                       ? 1u
                       : 0u;
  h35k_digiplex_core_state_init(&state->core, &state->live);
}

H35K_PROCESS_DEFINE(dualdigiplex, dualdigiplex_frame)
