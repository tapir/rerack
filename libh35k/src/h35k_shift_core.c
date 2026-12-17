#include "h35k_shift_core.h"

#include "h35k_shift_kernel.h"

#include <string.h>

size_t h35k_shift_core_process_conversions(
    h35k_shift_core_state *state, const h35k_shift_core_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  return h35k_shift_kernel_conversions(state, config, in, conversions);
}

void h35k_shift_core_process_frame(h35k_shift_core_state *state,
                                   const h35k_shift_core_config *config,
                                   const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS];
  const size_t count = h35k_shift_core_process_conversions(state, config, in, conversions);
  h35k_da_output_frame(&state->output, conversions, count, in, config->mix_wet, config->mix_dry,
                       out);
}

void h35k_shift_core_state_init(h35k_shift_core_state *state,
                                const h35k_shift_core_config *config) {
  memset(state, 0, sizeof *state);
  state->voice[0].base = 0x00FFu;
  state->voice[1].base = 0x0100u;
  for (unsigned ch = 0u; ch < H35K_CHANNELS; ch++) {
    h35k_shift_core_voice *v = &state->voice[ch];
    v->splice_off = 0x00FF;
    v->phase = 0x7FFF;
    v->active_splice = config->initial_splice[ch];
    v->synth_w = (uint16_t)config->synth_word[ch];
    v->stage =
        h35k_shift_kernel_steady_prefix(v, v->base, config->delay_target[ch], v->active_splice);
    state->last_init_splice[ch] = config->initial_splice[ch];
  }
  /* DSP3's 16-bit startup loop runs 28 ticks per iteration. The voice
   * DSPs start audio after 8196 frames; the first mailbox follows three BIOs. */
  state->tracker_clock.wait = H35K_DEGLITCH_BOOT - 8196u;
  state->pitch_period = config->initial_splice[0];
  state->last_low_note = config->low_note;
  state->last_high_note = config->high_note;
  h35k_da_output_init(&state->output);
}
