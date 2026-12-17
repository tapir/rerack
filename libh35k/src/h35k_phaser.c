#include "h35k_phaser.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static int16_t allpass_step(int16_t x, int16_t c, int16_t *z_x, int16_t *z_y) {
  int32_t acc = h35k_sat_sub_high(0, *z_x);
  const int32_t cx = h35k_mul16(c, x);
  const int32_t cy = h35k_mul16(c, *z_y);

  acc = h35k_sat_add32(acc, cx);
  acc = h35k_sat_add32(acc, cx);
  acc = h35k_sat_add32(acc, cy);
  acc = h35k_sat_add32(acc, cy);
  *z_x = x;
  *z_y = h35k_q15_from_acc(acc, 0u);
  return *z_y;
}

static inline __attribute__((always_inline)) void
sync_adsr_rates(h35k_phaser_state *state, const h35k_phaser_config *config) {
  const int rate_changed = config->raw_adsr_rate != state->last_adsr_rate;

  if (rate_changed || config->raw_adsr_attack != state->last_adsr_attack) {
    state->adsr_attack = rate_changed && config->raw_adsr_attack == state->last_adsr_attack
                             ? config->adsr_attack_scaled
                             : config->adsr_attack;
  }
  if (rate_changed || config->raw_adsr_decay != state->last_adsr_decay) {
    state->adsr_decay = rate_changed && config->raw_adsr_decay == state->last_adsr_decay
                            ? config->adsr_decay_scaled
                            : config->adsr_decay;
  }
  if (rate_changed || config->raw_adsr_release != state->last_adsr_release) {
    state->adsr_release = rate_changed && config->raw_adsr_release == state->last_adsr_release
                              ? config->adsr_release_scaled
                              : config->adsr_release;
  }
  state->last_adsr_rate = config->raw_adsr_rate;
  state->last_adsr_attack = config->raw_adsr_attack;
  state->last_adsr_decay = config->raw_adsr_decay;
  state->last_adsr_release = config->raw_adsr_release;
}

static int16_t mode_source(const h35k_phaser_state *state, uint8_t mode, int16_t lfo_tri) {
  if (mode == 0u) {
    return h35k_q15_from_acc(h35k_sat_add_shift(h35k_acc_from_high(lfo_tri), 0x7FFF, 8u), 0u);
  }
  if (mode == 1u) {
    return h35k_q15_from_acc(state->env, 0u);
  }
  return h35k_q15_from_acc(state->adsr, 0u);
}

static int16_t sweep_position(int16_t src, uint8_t inverted) {
  const int16_t curve_ref = inverted != 0u ? src : 0x3FFF;
  return h35k_q15_from_acc(h35k_msub(h35k_acc_from_high(curve_ref), src, src), 1u);
}

static inline __attribute__((always_inline)) void step_modulation(h35k_phaser_state *state,
                                                                  const h35k_phaser_config *config,
                                                                  int16_t in_left,
                                                                  int16_t next_coeff[3]) {
  state->lfo_phase = h35k_wrap_add_shift(state->lfo_phase, config->sweep_rate, 8u);
  const int16_t lfo_tri = h35k_q15_from_acc(h35k_wrap_abs32(state->lfo_phase), 0u);

  const int32_t rect = h35k_sat_abs32(h35k_acc_from_high(state->env_in_prev));
  const int16_t env_hi = h35k_q15_from_acc(state->env, 0u);
  if (h35k_sat_sub_high(rect, env_hi) < 0) {
    if (config->env_exponential == 0u) {
      state->env = h35k_sat_sub_shift(state->env, config->env_decay, 3u);
    } else {
      const int16_t decay_step = h35k_q15_from_acc(h35k_mul16(env_hi, config->env_decay), 0u);
      state->env = h35k_sat_sub_shift(state->env, decay_step, 4u);
    }
  } else {
    state->env = h35k_acc_from_high(h35k_q15_from_acc(rect, 0u));
  }

  switch (state->adsr_stage) {
  case 0u:
    state->adsr = h35k_sat_sub_shift(state->adsr, state->adsr_release, 6u);
    if (state->adsr < 0) {
      state->adsr = 0;
    }
    if (h35k_sat_sub_high(state->env, config->attack_threshold) >= 0) {
      state->adsr_stage = 1u;
    }
    break;
  case 1u:
    state->adsr = h35k_sat_add_shift(state->adsr, state->adsr_attack, 6u);
    if (h35k_sat_sub_high(state->adsr, 0x7FFF) >= 0) {
      state->adsr_stage = 2u;
    }
    break;
  case 2u:
    state->adsr = h35k_sat_sub_shift(state->adsr, state->adsr_decay, 6u);
    if (h35k_sat_sub_high(state->adsr, config->adsr_sustain) <= 0) {
      state->adsr_stage = 3u;
    }
    break;
  default:
    state->adsr = h35k_acc_from_high(config->adsr_sustain);
    if (h35k_sat_sub_high(state->env, config->release_threshold) <= 0) {
      state->adsr_stage = 0u;
    }
    break;
  }

  const int16_t src = mode_source(state, config->mode, lfo_tri);
  const int16_t pos = sweep_position(src, config->sweep_inverted);
  for (unsigned i = 0u; i < 3u; i++) {
    const int32_t span = h35k_mul16(pos, config->sweep_span[i]);
    int32_t acc = h35k_acc_from_high(config->sweep_base[i]);
    acc = h35k_sat_add32(acc, span);
    acc = h35k_sat_add32(acc, span);
    next_coeff[i] = h35k_q15_from_acc(acc, 0u);
  }

  state->env_in_prev = in_left;
}

static void phaser_frame(h35k_phaser_state *state, const h35k_phaser_config *config,
                         const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  sync_adsr_rates(state, config);

  int16_t next_coeff[3];
  step_modulation(state, config, in[0], next_coeff);

  const int32_t in_scaled = h35k_mul16(state->in_prev, config->input_gain);
  const int32_t fb_scaled = h35k_mul16(config->feedback, state->bank2_out);
  int32_t acc = h35k_sat_add32(in_scaled, in_scaled);
  acc = h35k_sat_add32(acc, fb_scaled);
  acc = h35k_sat_add32(acc, fb_scaled);
  int16_t x1 = h35k_q15_from_acc(acc, 0u);

  const int16_t c0 = state->coeff[0];
  const int16_t c1 = state->coeff[1];
  const int16_t c2 = state->coeff[2];

  x1 = allpass_step(x1, c0, &state->ap_x[0], &state->ap_y[0]);
  x1 = allpass_step(x1, c0, &state->ap_x[1], &state->ap_y[1]);
  x1 = allpass_step(x1, c0, &state->ap_x[2], &state->ap_y[2]);
  x1 = allpass_step(x1, c0, &state->ap_x[3], &state->ap_y[3]);
  x1 = allpass_step(x1, c1, &state->ap_x[4], &state->ap_y[4]);
  x1 = allpass_step(x1, c1, &state->ap_x[5], &state->ap_y[5]);

  int16_t x2 = state->bank1_out;
  x2 = allpass_step(x2, c2, &state->ap_x[6], &state->ap_y[6]);
  x2 = allpass_step(x2, c2, &state->ap_x[7], &state->ap_y[7]);
  const int16_t tap8 = x2;
  x2 = allpass_step(x2, c1, &state->ap_x[8], &state->ap_y[8]);
  x2 = allpass_step(x2, c1, &state->ap_x[9], &state->ap_y[9]);
  x2 = allpass_step(x2, c2, &state->ap_x[10], &state->ap_y[10]);
  x2 = allpass_step(x2, c2, &state->ap_x[11], &state->ap_y[11]);

  const int16_t wet_right =
      h35k_q15_from_acc(h35k_mac(h35k_acc_from_high(state->dry_prev), config->mix_gain, tap8), 0u);
  const int16_t wet_left =
      h35k_q15_from_acc(h35k_mac(h35k_acc_from_high(state->dry_prev), config->mix_gain, x2), 0u);

  const int16_t dry_gain = h35k_low16(h35k_sat_sub_shift(0x7FFF, config->mix_gain, 0u));
  state->dry_prev = h35k_q15_from_acc(h35k_mul16(state->in_prev, dry_gain), 0u);
  state->in_prev = in[0];
  state->bank1_out = x1;
  state->bank2_out = x2;
  state->coeff[0] = next_coeff[0];
  state->coeff[1] = next_coeff[1];
  state->coeff[2] = next_coeff[2];

  out[0] = h35k_mix_sample(wet_left, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_right, in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_phaser_state_init(h35k_phaser_state *state, const h35k_phaser_config *config) {
  memset(state, 0, sizeof *state);
  state->last_adsr_rate = config->raw_adsr_rate;
  state->last_adsr_attack = config->raw_adsr_attack;
  state->last_adsr_decay = config->raw_adsr_decay;
  state->last_adsr_release = config->raw_adsr_release;
  state->adsr_attack = config->adsr_attack;
  state->adsr_decay = config->adsr_decay;
  state->adsr_release = config->adsr_release;
}

H35K_PROCESS_DEFINE(phaser, phaser_frame)

void h35k_phaser_align(h35k_phaser_state *state, const h35k_phaser_config *config, double seconds) {
  const uint32_t step = (uint32_t)(int32_t)config->sweep_rate << 8;
  state->lfo_phase = h35k_s32((uint32_t)h35k_align_frames(seconds) * step);
}
