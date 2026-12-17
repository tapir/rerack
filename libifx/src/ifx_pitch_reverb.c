#include "ifx_pitch_reverb.h"

#include <string.h>

#include "ifx_align.h"
#include "ifx_analog_core.h"
#include "ifx_fade.h"
#include "ifx_mixer_core.h"
#include "ifx_mixer_design.h"

static const ifx_pitch_core_layout k_layout = {
    .voices = 2,
    .phase_bits = 12,
    .rate_shift = 4,
    .filter1_base = 0x1100,
    .filter1_m = 0x7F,
    .filter2_base = 0x2000,
    .filter2_m = 0x0FFF,
    .six_tap = 0,
    .grain_phase = 0x0800,
    .window_base = 0x1000,
    .line_l = 0x4000,
    .line_r = 0x8000,
    .delay_voice = 1,
    .voice_bus = 1,
};

static void pitch_reverb_block(ifx_pitch_reverb_state *state, const ifx_pitch_reverb_config *config,
                               const int32_t in[IFX_BLOCK_FRAMES], int32_t out_l[IFX_BLOCK_FRAMES],
                               int32_t out_r[IFX_BLOCK_FRAMES]) {
  const int32_t flags = config->coef[IFX_PITCH_REVERB_COEF_FLAGS];
  const int32_t *const coef = config->coef;
  int32_t front[IFX_BLOCK_FRAMES];
  int32_t hush[IFX_BLOCK_FRAMES];
  int32_t level = 0;
  ifx_front_core_process(&state->front, in, front, &level);
  ifx_hush_core_process(
      &state->hush, front, hush, level, coef[IFX_PITCH_REVERB_COEF_HUSH_THRESHOLD],
      coef[IFX_PITCH_REVERB_COEF_HUSH_SLOPE], coef[IFX_PITCH_REVERB_COEF_HUSH_RELEASE],
      (flags & IFX_MIXER_DESIGN_FLAG_HUSH) != 0);
  ifx_ducker_core_process(&state->ducker, level, coef[IFX_PITCH_REVERB_COEF_DUCK_THRESHOLD],
                          coef[IFX_PITCH_REVERB_COEF_DUCK_ATTEN],
                          coef[IFX_PITCH_REVERB_COEF_DUCK_RELEASE], 1);

  ifx_pitch_core_process(&state->pitch, &k_layout, state->memory,
                         &coef[IFX_PITCH_REVERB_COEF_VOICES], coef[IFX_PITCH_REVERB_COEF_REG_LEFT],
                         coef[IFX_PITCH_REVERB_COEF_REG_RIGHT], hush);

  const int32_t pan_left = coef[IFX_PITCH_REVERB_COEF_PAN_LEFT];
  const int32_t pan_right = coef[IFX_PITCH_REVERB_COEF_PAN_RIGHT];
  const int32_t mix_left = coef[IFX_PITCH_REVERB_COEF_MIX_LEFT];
  const int32_t mix_right = coef[IFX_PITCH_REVERB_COEF_MIX_RIGHT];
  const int32_t delay_level = coef[IFX_PITCH_REVERB_COEF_DELAY_LEVEL];
  const int32_t reverb_level = coef[IFX_PITCH_REVERB_COEF_REVERB_LEVEL];
  const int32_t ducker_gain = state->ducker.gain;
  const int32_t ducker_mode = coef[IFX_PITCH_REVERB_COEF_DUCKER];
  const int rev_input = (flags & IFX_PITCH_REVERB_FLAG_REV_INPUT) != 0;

  int32_t reverb_l[IFX_BLOCK_FRAMES];
  int32_t reverb_r[IFX_BLOCK_FRAMES];
  ifx_reverb_net_core_process(&state->reverb, state->memory, hush, state->pitch.read_l,
                              state->pitch.read_r, pan_left, pan_right, mix_left, mix_right,
                              ducker_gain, ducker_mode, rev_input, coef[IFX_PITCH_REVERB_COEF_DAMP],
                              coef[IFX_PITCH_REVERB_COEF_FEEDBACK], reverb_l, reverb_r);

  int32_t wet_l[IFX_BLOCK_FRAMES];
  int32_t wet_r[IFX_BLOCK_FRAMES];
  ifx_reverb_net_core_mix(state->memory, state->pitch.voice_bus, &state->pitch.read_l,
                          &state->pitch.read_r, coef[IFX_PITCH_REVERB_COEF_PITCH_LEVEL],
                          delay_level, reverb_level, ducker_gain, ducker_mode, reverb_l, reverb_r,
                          wet_l, wet_r);

  ifx_mixer_core_process(wet_l, wet_r, hush, config->coef[IFX_PITCH_REVERB_COEF_WET],
                         config->coef[IFX_PITCH_REVERB_COEF_DIRECT_LEFT],
                         config->coef[IFX_PITCH_REVERB_COEF_DIRECT_RIGHT],
                         (flags & IFX_MIXER_DESIGN_FLAG_DIRECT) != 0 ? IFX_FADE_ONE : 0, out_l,
                         out_r);
  ifx_analog_core_process(&state->analog, in, config->direct_latch[0], config->direct_latch[1],
                          config->output_gain, out_l, out_r);
}

void ifx_pitch_reverb_state_init(ifx_pitch_reverb_state *state,
                                 const ifx_pitch_reverb_config *config) {
  for (unsigned i = 0; i < 0x10000u; i++) {
    state->memory[i] = 0;
  }
  ifx_front_core_state_init(&state->front);
  ifx_hush_core_state_init(&state->hush);
  ifx_ducker_core_state_init(&state->ducker, config->coef[IFX_PITCH_REVERB_COEF_DUCK_RELEASE], 1);
  ifx_pitch_core_state_init(&state->pitch, &k_layout, state->memory,
                            config->coef[IFX_PITCH_REVERB_COEF_REG_LEFT],
                            config->coef[IFX_PITCH_REVERB_COEF_REG_RIGHT]);
  ifx_reverb_net_core_state_init(&state->reverb);
  ifx_analog_core_state_init(&state->analog, config->direct_latch[0], config->direct_latch[1],
                             config->output_gain);
  ifx_process_block_init(&state->block);
}

IFX_PROCESS_DEFINE(pitch_reverb, pitch_reverb_block)

void ifx_pitch_reverb_align(ifx_pitch_reverb_state *state, const ifx_pitch_reverb_config *config,
                            double seconds) {
  ifx_pitch_core_align(&state->pitch, &k_layout, state->memory,
                       &config->coef[IFX_PITCH_REVERB_COEF_VOICES], ifx_align_blocks(seconds));
}
