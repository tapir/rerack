#include "ifx_chorus_reverb.h"

#include <string.h>

#include "ifx_align.h"
#include "ifx_analog_core.h"
#include "ifx_fade.h"
#include "ifx_mixer_core.h"
#include "ifx_mixer_design.h"

static const ifx_chorus_core_layout k_layout = {
    .voices = 4,
    .phase_step = 0x800,
    .filter_write = 0x2000,
    .filter_read = 0,
    .filter2_write = 0,
    .filter_m = 0x0FFF,
    .filter_stride = 1,
    .six_tap = 0,
    .voice_bus = 1,
    .lfo_base = 0x1000,
    .clamp_filter2 = 0,
    .clamp_window = 0x100,
    .sweep_m = 0x0FFF,
    .extra_asr = 1,
};

static void chorus_reverb_block(ifx_chorus_reverb_state *state,
                                const ifx_chorus_reverb_config *config,
                                const int32_t in[IFX_BLOCK_FRAMES], int32_t out_l[IFX_BLOCK_FRAMES],
                                int32_t out_r[IFX_BLOCK_FRAMES]) {
  const int32_t flags = config->coef[IFX_CHORUS_REVERB_COEF_FLAGS];
  const int32_t *const coef = config->coef;
  int32_t front[IFX_BLOCK_FRAMES];
  int32_t hush[IFX_BLOCK_FRAMES];
  int32_t level = 0;
  ifx_front_core_process(&state->front, in, front, &level);
  ifx_hush_core_process(
      &state->hush, front, hush, level, coef[IFX_CHORUS_REVERB_COEF_HUSH_THRESHOLD],
      coef[IFX_CHORUS_REVERB_COEF_HUSH_SLOPE], coef[IFX_CHORUS_REVERB_COEF_HUSH_RELEASE],
      (flags & IFX_MIXER_DESIGN_FLAG_HUSH) != 0);
  ifx_ducker_core_process(&state->ducker, level, coef[IFX_CHORUS_REVERB_COEF_DUCK_THRESHOLD],
                          coef[IFX_CHORUS_REVERB_COEF_DUCK_ATTEN],
                          coef[IFX_CHORUS_REVERB_COEF_DUCK_RELEASE], 1);

  ifx_chorus_core_process(
      &state->chorus, &k_layout, state->memory, &coef[IFX_CHORUS_REVERB_COEF_VOICES],
      coef[IFX_CHORUS_REVERB_COEF_REG_LEFT], coef[IFX_CHORUS_REVERB_COEF_REG_RIGHT], hush);

  const int32_t pan_left = coef[IFX_CHORUS_REVERB_COEF_PAN_LEFT];
  const int32_t pan_right = coef[IFX_CHORUS_REVERB_COEF_PAN_RIGHT];
  const int32_t mix_left = coef[IFX_CHORUS_REVERB_COEF_MIX_LEFT];
  const int32_t mix_right = coef[IFX_CHORUS_REVERB_COEF_MIX_RIGHT];
  const int32_t delay_level = coef[IFX_CHORUS_REVERB_COEF_DELAY_LEVEL];
  const int32_t reverb_level = coef[IFX_CHORUS_REVERB_COEF_REVERB_LEVEL];
  const int32_t ducker_gain = state->ducker.gain;
  const int32_t ducker_mode = coef[IFX_CHORUS_REVERB_COEF_DUCKER];
  const int rev_input = (flags & IFX_CHORUS_REVERB_FLAG_REV_INPUT) != 0;

  int32_t reverb_l[IFX_BLOCK_FRAMES];
  int32_t reverb_r[IFX_BLOCK_FRAMES];
  ifx_reverb_net_core_process(
      &state->reverb, state->memory, hush, state->chorus.read_l, state->chorus.read_r, pan_left,
      pan_right, mix_left, mix_right, ducker_gain, ducker_mode, rev_input,
      coef[IFX_CHORUS_REVERB_COEF_DAMP], coef[IFX_CHORUS_REVERB_COEF_FEEDBACK], reverb_l, reverb_r);

  int32_t wet_l[IFX_BLOCK_FRAMES];
  int32_t wet_r[IFX_BLOCK_FRAMES];
  ifx_reverb_net_core_mix(state->memory, state->chorus.voice_bus, &state->chorus.read_l,
                          &state->chorus.read_r, coef[IFX_CHORUS_REVERB_COEF_CHORUS_LEVEL],
                          delay_level, reverb_level, ducker_gain, ducker_mode, reverb_l, reverb_r,
                          wet_l, wet_r);

  ifx_mixer_core_process(wet_l, wet_r, hush, config->coef[IFX_CHORUS_REVERB_COEF_WET],
                         config->coef[IFX_CHORUS_REVERB_COEF_DIRECT_LEFT],
                         config->coef[IFX_CHORUS_REVERB_COEF_DIRECT_RIGHT],
                         (flags & IFX_MIXER_DESIGN_FLAG_DIRECT) != 0 ? IFX_FADE_ONE : 0, out_l,
                         out_r);
  ifx_analog_core_process(&state->analog, in, config->direct_latch[0], config->direct_latch[1],
                          config->output_gain, out_l, out_r);
}

void ifx_chorus_reverb_state_init(ifx_chorus_reverb_state *state,
                                  const ifx_chorus_reverb_config *config) {
  for (unsigned i = 0; i < 0x10000u; i++) {
    state->memory[i] = 0;
  }
  ifx_front_core_state_init(&state->front);
  ifx_hush_core_state_init(&state->hush);
  ifx_ducker_core_state_init(&state->ducker, config->coef[IFX_CHORUS_REVERB_COEF_DUCK_RELEASE], 1);
  ifx_chorus_core_state_init(&state->chorus, &k_layout,
                             config->coef[IFX_CHORUS_REVERB_COEF_REG_LEFT],
                             config->coef[IFX_CHORUS_REVERB_COEF_REG_RIGHT]);
  ifx_reverb_net_core_state_init(&state->reverb);
  ifx_analog_core_state_init(&state->analog, config->direct_latch[0], config->direct_latch[1],
                             config->output_gain);
  ifx_process_block_init(&state->block);
}

IFX_PROCESS_DEFINE(chorus_reverb, chorus_reverb_block)

void ifx_chorus_reverb_align(ifx_chorus_reverb_state *state, const ifx_chorus_reverb_config *config,
                             double seconds) {
  ifx_chorus_core_align(&state->chorus, &k_layout, &config->coef[IFX_CHORUS_REVERB_COEF_VOICES],
                        ifx_align_blocks(seconds));
}
