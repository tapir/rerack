#include "h35k_stutter.h"

#include "h35k_process.h"
#include "h35k_stutter_kernel.h"

#include <string.h>

size_t h35k_stutter_process_conversions(h35k_stutter_state *state,
                                        const h35k_stutter_config *config,
                                        const int16_t in[H35K_CHANNELS],
                                        h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  return h35k_stutter_kernel_conversions(state, config, in, conversions);
}

static void stutter_frame(h35k_stutter_state *state, const h35k_stutter_config *config,
                          const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS];
  const size_t count = h35k_stutter_process_conversions(state, config, in, conversions);
  h35k_da_output_frame(&state->output, conversions, count, in, config->mix_wet, config->mix_dry,
                       out);
}

void h35k_stutter_state_init(h35k_stutter_state *state, const h35k_stutter_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned ch = 0u; ch < H35K_CHANNELS; ch++) {
    h35k_stutter_voice *v = &state->voice[ch];
    v->base = 0x00FFu;
    v->splice_off = 0x00FF;
    v->phase = 0x7FFF;
    v->ramp = -1;
    v->splice = config->initial_splice;
    v->active_splice = config->initial_splice;
    v->synth_w = (uint16_t)config->synth_word[ch];
    v->stage = STAGE_SPLICE;
  }
  state->tracker_clock.wait = H35K_DEGLITCH_BOOT - 8194u;
  state->prng[0] = 0x01u;
  state->seq_timer = config->seq_period;
  state->seq_active = 1u;
  state->random_pitch_bound = config->random_pitch[0];
  memcpy(state->last_trigger, config->trigger, sizeof state->last_trigger);
  state->last_auto_off = config->auto_off;
  state->last_seq_period = config->seq_period;
  state->last_program = config->program;
  memcpy(state->last_pitch_cents, config->pitch_cents, sizeof state->last_pitch_cents);
  memcpy(state->last_random_pitch, config->random_pitch, sizeof state->last_random_pitch);
  state->last_low_note = config->low_note;
  state->last_high_note = config->high_note;
  h35k_da_output_init(&state->output);
}

H35K_PROCESS_DEFINE(stutter, stutter_frame)
