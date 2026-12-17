#include "h35k_longdigiplex.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static void sync_knobs(h35k_longdigiplex_state *state, const h35k_longdigiplex_config *config) {
  if (config->raw[H35K_LONGDIGIPLEX_DELAY] != state->raw[H35K_LONGDIGIPLEX_DELAY]) {
    const uint16_t ms = (uint16_t)config->raw[H35K_LONGDIGIPLEX_DELAY];
    const int16_t word =
        h35k_digiplex_design_delay_word(ms, h35k_digiplex_design_delay_coeff[0], 0x7FFF);
    state->delay_ms[0] = ms;
    if (h35k_digiplex_core_send_delay(&state->core, &state->live, 0u, word, state->glide_rate,
                                      state->raw[H35K_LONGDIGIPLEX_GLIDE_ENABLE]) != 0) {
      state->gliding = 1u;
    }
  }
  if (config->raw[H35K_LONGDIGIPLEX_FEEDBACK] != state->raw[H35K_LONGDIGIPLEX_FEEDBACK]) {
    state->live.feedback[0] = config->core.feedback[0];
  }
  if (config->raw[H35K_LONGDIGIPLEX_REPEAT] != state->raw[H35K_LONGDIGIPLEX_REPEAT]) {
    state->live.repeat_flag = config->core.repeat_flag;
  }
  if (config->raw[H35K_LONGDIGIPLEX_GLIDE_SPEED] != state->raw[H35K_LONGDIGIPLEX_GLIDE_SPEED]) {
    state->glide_rate = h35k_digiplex_design_glide_rate(
        h35k_digiplex_design_glide_internal(config->raw[H35K_LONGDIGIPLEX_GLIDE_SPEED]));
    if (state->gliding != 0u) {
      for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
        const int16_t word = h35k_digiplex_design_delay_word(
            state->delay_ms[i], h35k_digiplex_design_delay_coeff[i], 0x7FFF);
        (void)h35k_digiplex_core_send_delay(&state->core, &state->live, i, word, state->glide_rate,
                                            state->raw[H35K_LONGDIGIPLEX_GLIDE_ENABLE]);
      }
    }
  }
  memcpy(state->raw, config->raw, sizeof state->raw);
}

static void longdigiplex_frame(h35k_longdigiplex_state *state,
                               const h35k_longdigiplex_config *config,
                               const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  int16_t wet[H35K_CHANNELS];

  sync_knobs(state, config);
  h35k_digiplex_core_process_frame(&state->core, &state->live, in, wet);
  out[0] = h35k_mix_sample(wet[0], in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet[1], in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_longdigiplex_state_init(h35k_longdigiplex_state *state,
                                  const h35k_longdigiplex_config *config) {
  static const uint16_t k_default_ms[H35K_DIGIPLEX_CORE_LINES] = {1000u, 32u, 50u, 32u, 32u, 75u};

  memset(state, 0, sizeof *state);
  memcpy(state->delay_ms, k_default_ms, sizeof k_default_ms);
  state->glide_rate = 0x1999;
  state->live = config->core;
  memcpy(state->raw, config->raw, sizeof state->raw);
  state->delay_ms[0] = (uint16_t)config->raw[H35K_LONGDIGIPLEX_DELAY];
  state->glide_rate = h35k_digiplex_design_glide_rate(
      h35k_digiplex_design_glide_internal(config->raw[H35K_LONGDIGIPLEX_GLIDE_SPEED]));
  state->gliding = config->raw[H35K_LONGDIGIPLEX_DELAY] != 1000 ? 1u : 0u;
  h35k_digiplex_core_state_init(&state->core, &state->live);
}

H35K_PROCESS_DEFINE(longdigiplex, longdigiplex_frame)
