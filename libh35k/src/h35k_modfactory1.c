#include "h35k_modfactory1.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_modfactory_core.h"
#include "h35k_process.h"

#include <string.h>

enum {
  BUS_ZERO,
  BUS_LEFT,
  BUS_RIGHT,
  BUS_MIX,
  BUS_AM = 7,
  BUS_DELAY = 9,
  BUS_FILTER = 11,
  BUS_DUCKER = 13,
  BUS_ENV = 15,
  BUS_LFO = 17,
  BUS_KNOB = 19,
  BUS_NOISE = 21,
  BUS_FULL = 22,
  BUS_NEG_FULL = 23,
  BUS_MODSCALE = 24
};

static inline __attribute__((always_inline)) int16_t src(const h35k_modfactory1_state *s,
                                                         const h35k_modfactory1_config *c,
                                                         unsigned dest) {
  return h35k_modfactory_core_src(&s->core, &c->core, dest);
}

/* $7A10: the patch bay frame. mail holds the delay and filter DSPs' words. */
static inline __attribute__((always_inline)) void
patch_frame(h35k_modfactory1_state *s, const h35k_modfactory1_config *c,
            const int16_t in[H35K_CHANNELS], const int16_t mail[6], int16_t out[H35K_CHANNELS]) {
  static const uint8_t k_delay_word[4] = {BUS_DUCKER, BUS_ENV, BUS_DUCKER + 1, BUS_ENV + 1};
  static const uint8_t k_filter_word[4] = {BUS_KNOB, BUS_KNOB + 1, BUS_LFO, BUS_LFO + 1};
  static const uint8_t k_to_delay[4] = {H35K_MODFACTORY1_DELAY_2_MOD_IN, H35K_MODFACTORY1_ENV_1_IN,
                                        H35K_MODFACTORY1_ENV_2_IN, H35K_MODFACTORY1_DELAY_1_MOD_IN};
  static const uint8_t k_to_filter[4] = {H35K_MODFACTORY1_FILTER_2_MOD_IN,
                                         H35K_MODFACTORY1_LFO_1_IN, H35K_MODFACTORY1_LFO_2_IN,
                                         H35K_MODFACTORY1_FILTER_1_MOD_IN};
  const unsigned slot = s->slot;

  /* the previous slot's control step ends in this frame */
  if (slot == 1u) {
    s->core.am_gain[0] = h35k_q15_from_acc(h35k_sat_add32(s->core.am_acc, s->core.am_product), 0u);
    s->core.bus[BUS_MODSCALE] = h35k_q15_from_acc(
        h35k_mul16(src(s, c, H35K_MODFACTORY1_MOD_SCALE_1_IN), c->core.mod_scale[0]), 1u);
  } else if (slot == 2u) {
    s->core.bus[BUS_MODSCALE + 1] = h35k_q15_from_acc(
        h35k_mul16(src(s, c, H35K_MODFACTORY1_MOD_SCALE_2_IN), c->core.mod_scale[1]), 1u);
  } else if (slot == 3u) {
    s->core.noise_carry = (uint16_t)(s->core.noise_carry + (uint16_t)s->core.bus[BUS_NOISE]);
    s->core.bus[BUS_NOISE] =
        (int16_t)(uint16_t)((uint16_t)s->core.bus[BUS_NOISE] + s->core.noise_carry);
  }
  s->core.bus[BUS_RIGHT] = in[1];
  s->core.mix_product = h35k_mul16(src(s, c, H35K_MODFACTORY1_MIX_1A_IN), c->core.mix_amount[0]);
  h35k_modfactory_core_mixers(&s->core, &c->core);
  const int16_t am2_mod = src(s, c, H35K_MODFACTORY1_AM_2_MOD);
  out[0] = src(s, c, H35K_MODFACTORY1_LEFT_OUT);
  out[1] = src(s, c, H35K_MODFACTORY1_RIGHT_OUT);
  s->core.bus[BUS_LEFT] = in[0];
  s->core.bus[BUS_DELAY] = mail[0];
  s->core.bus[BUS_DELAY + 1] = mail[1];
  s->core.bus[k_delay_word[slot]] = mail[2];
  s->core.bus[BUS_FILTER] = mail[3];
  s->core.bus[BUS_FILTER + 1] = mail[4];
  s->core.bus[k_filter_word[slot]] = mail[5];
  s->to_delay[0] = src(s, c, H35K_MODFACTORY1_DELAY_1_IN);
  s->to_delay[1] = src(s, c, H35K_MODFACTORY1_DELAY_2_IN);
  s->to_delay[2] = src(s, c, k_to_delay[slot]);
  s->to_filter[0] = src(s, c, H35K_MODFACTORY1_FILTER_1_IN);
  s->to_filter[1] = src(s, c, H35K_MODFACTORY1_FILTER_2_IN);
  s->to_filter[2] = src(s, c, k_to_filter[slot]);
  if (slot == 0u) {
    s->core.am_product = h35k_mul16(c->core.am_amount[0], src(s, c, H35K_MODFACTORY1_AM_1_MOD));
    s->core.am_acc = h35k_sat_add32(h35k_acc_from_high(c->core.am_offset[0]), s->core.am_product);
  } else if (slot == 1u) {
    const int32_t p = h35k_mul16(am2_mod, c->core.am_amount[1]);
    const int32_t acc =
        h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(c->core.am_offset[1]), p), p);
    s->core.am_gain[1] = h35k_q15_from_acc(acc, 0u);
  }
}

/* A delay's block: four input words written from the write pointer up, then
 * five words read from the modulated tap up. */
static inline __attribute__((always_inline)) void delay_block(h35k_modfactory1_state *s,
                                                              const h35k_modfactory1_config *c,
                                                              unsigned k, uint16_t write) {
  const int32_t p = h35k_mul16(s->delay_mod[k], c->delay_depth[k]);
  const int16_t whole = h35k_q15_from_acc(p, 1u);
  s->tap_frac = (uint16_t)(p & 0x7FFF);
  for (unsigned i = 0; i < 4u; i++) {
    s->delay_mem[(uint16_t)(write + i)] = s->delay_block[k][i];
  }
  const uint16_t read = (uint16_t)(write + (uint16_t)(c->delay[k] << 5) + (uint16_t)whole);
  for (unsigned i = 0; i < 5u; i++) {
    s->taps[i] = s->delay_mem[(uint16_t)(read + i)];
  }
}

static inline __attribute__((always_inline)) int16_t tap_value(const h35k_modfactory1_state *s,
                                                               unsigned i) {
  return h35k_modfactory_core_interp(s->tap_frac, s->taps[3u - i], s->taps[4u - i]);
}

/* A one-pole follower of |input|, its level in dB through the $0AD4 curve, and
 * the ducker's depth above the threshold. */
static inline void envelope(h35k_modfactory1_state *s, const h35k_modfactory1_config *c,
                            unsigned k) {
  int32_t acc = h35k_sat_abs32(h35k_acc_from_high(s->env_in[k]));
  acc = h35k_sat_sub_high(acc, s->env[k]);
  const int16_t diff = h35k_q15_from_acc(acc, 0u);
  const int16_t rate = acc >= 0 ? c->attack[k] : c->release[k];
  acc = h35k_sat_add_u16(h35k_acc_from_high(s->env[k]), s->env_lo[k]);
  acc = h35k_sat_add32(acc, h35k_mul16(rate, diff));
  s->env[k] = h35k_q15_from_acc(acc, 0u);
  s->env_lo[k] = (uint16_t)(acc & 0xFFFF);
  const int16_t level =
      h35k_modfactory_core_curve(h35k_modfactory_core_env_curve, h35k_acc_from_q15(s->env[k], 8u));
  acc = h35k_sat_sub_high(h35k_acc_from_high(level), c->env_threshold[k]);
  s->duck_level =
      acc > 0 ? h35k_q15_from_acc(h35k_mul16(h35k_q15_from_acc(acc, 0u), c->env_ratio[k]), 1u) : 0;
}

static inline int16_t ducker(int16_t level) {
  const int32_t acc = h35k_sat_add_shift(h35k_acc_from_q15(level, 8u), 0x7FFF, 8u);
  return h35k_modfactory_core_curve(h35k_modfactory_core_duck_curve, h35k_sat_abs32(acc));
}

/* $7A11 before the word exchange: its three words to the patch bay. */
static inline __attribute__((always_inline)) void
delay_send(h35k_modfactory1_state *s, const h35k_modfactory1_config *c, int16_t out[3]) {
  switch (s->slot) {
  case 0:
    s->delay_ptr = (uint16_t)(s->delay_ptr - 4u);
    delay_block(s, c, 0u, s->delay_ptr);
    s->delay_out[0][0] = tap_value(s, 0u);
    out[0] = s->delay_out[0][0];
    out[1] = s->delay_out[1][3];
    out[2] = s->duck[0];
    break;
  case 1:
    /* the second delay owns the upper half of the memory */
    delay_block(s, c, 1u, (uint16_t)(s->delay_ptr + 0x8000u));
    s->delay_out[1][0] = tap_value(s, 0u);
    out[0] = s->delay_out[0][1];
    out[1] = s->delay_out[1][0];
    out[2] = s->env[0];
    break;
  case 2: {
    const int16_t in[4] = {s->delay_in[0][1], s->delay_in[0][0], s->delay_in[0][3],
                           s->delay_in[0][2]};
    const int16_t fb[4] = {s->delay_out[0][3], s->delay_out[0][2], s->delay_out[0][1],
                           s->delay_out[0][0]};
    h35k_modfactory_core_delay_fill(s->delay_block[0], c->feedback[0], in, fb);
    envelope(s, c, 0u);
    out[0] = s->delay_out[0][2];
    out[1] = s->delay_out[1][1];
    out[2] = s->duck[1];
    break;
  }
  default: {
    const int16_t in[4] = {s->delay_in[1][2], s->delay_in[1][1], s->delay_in[1][0],
                           s->delay_in[1][3]};
    const int16_t fb[4] = {s->delay_out[1][3], s->delay_out[1][2], s->delay_out[1][1],
                           s->delay_out[1][0]};
    h35k_modfactory_core_delay_fill(s->delay_block[1], c->feedback[1], in, fb);
    envelope(s, c, 1u);
    out[0] = s->delay_out[0][3];
    out[1] = s->delay_out[1][2];
    out[2] = s->env[1];
    break;
  }
  }
}

/* $7A11 after the exchange: the patch bay's three words and the rest. */
static inline __attribute__((always_inline)) void delay_receive(h35k_modfactory1_state *s,
                                                                const int16_t in[3]) {
  const unsigned slot = s->slot;
  s->delay_in[0][slot] = in[0];
  s->delay_in[1][slot] = in[1];
  switch (slot) {
  case 0:
    s->delay_mod[1] = in[2];
    break;
  case 1:
    s->env_in[0] = in[2];
    break;
  case 2:
    s->env_in[1] = in[2];
    break;
  default:
    s->delay_mod[0] = in[2];
    break;
  }
  if (slot < 2u) {
    for (unsigned i = 1; i < 4u; i++) {
      s->delay_out[slot][i] = tap_value(s, i);
    }
  } else {
    s->duck[slot - 2u] = ducker(s->duck_level);
  }
}

static inline void filters(h35k_modfactory1_state *s, const h35k_modfactory1_config *c) {
  for (unsigned k = 0; k < 2u; k++) {
    const int16_t f = s->coef[k];
    int32_t p = h35k_mul16(f, s->bp[k]);
    int32_t acc = h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(s->lp[k]), p), p);
    s->lp[k] = h35k_q15_from_acc(acc, 0u);
    p = h35k_mul16(s->bp[k], c->q[k]);
    acc = h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(s->filter_in[k]), p), p);
    acc = h35k_sat_sub_high(acc, s->lp[k]);
    s->hp[k] = h35k_q15_from_acc(acc, 0u);
    p = h35k_mul16(f, s->hp[k]);
    acc = h35k_sat_add_high(h35k_sat_add32(p, p), s->bp[k]);
    s->bp[k] = h35k_q15_from_acc(acc, 0u);
  }
}

static inline void filter_coef(h35k_modfactory1_state *s, const h35k_modfactory1_config *c,
                               unsigned k) {
  const int32_t p = h35k_mul16(s->cutoff_in[k], c->cutoff_mod[k]);
  const int32_t acc = h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(c->cutoff[k]), p), p);
  s->coef[k] = h35k_q15_from_acc(h35k_sat_abs32(acc), 0u);
}

static inline __attribute__((always_inline)) int16_t
filter_type_out(const h35k_modfactory1_state *s, unsigned k, uint8_t type) {
  return type == 0u ? s->lp[k] : type == 1u ? s->bp[k] : s->hp[k];
}

/* The knob moves toward its target by its step every loop, landing on it. */
static inline void knob_glide(h35k_modfactory1_state *s, unsigned k) {
  const int16_t target = s->knob_target[k];
  int32_t acc = h35k_sat_sub_high(h35k_acc_from_high(target), s->knob[k]);
  if (acc != 0) {
    const int up = acc > 0;
    acc = h35k_sat_add_u16(h35k_acc_from_high(s->knob[k]), s->knob_lo[k]);
    acc = up ? h35k_sat_add_shift(acc, s->knob_step[k], 8u)
             : h35k_sat_sub_shift(acc, s->knob_step[k], 8u);
    s->knob[k] = h35k_q15_from_acc(acc, 0u);
    s->knob_lo[k] = (uint16_t)(acc & 0xFFFF);
    acc = h35k_sat_sub_high(acc, target);
    if (up ? acc > 0 : acc < 0) {
      s->knob[k] = target;
    }
  }
  s->knob_clock[k] =
      h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(s->knob_clock[k]), 1), 0u);
}

static inline int16_t lfo_wave(const h35k_modfactory1_config *c, unsigned k, unsigned index,
                               uint16_t frac) {
  const unsigned at = (unsigned)(uint16_t)c->lfo_wave[k] + index;
  return h35k_modfactory_core_interp(frac, h35k_modfactory_core_lfo_wave[at],
                                     h35k_modfactory_core_lfo_wave[at + 1u]);
}

/* Free mode wraps through the waveform at the rate plus the modulation. The
 * triggered modes ramp through it once, restarted or reversed when the input's
 * peak crosses the armed threshold, and hold at either end. */
static inline void lfo(h35k_modfactory1_state *s, const h35k_modfactory1_config *c, unsigned k) {
  int32_t acc = h35k_sat_add_u16(h35k_acc_from_q15(s->phase[k], 15u), s->phase_lo[k]);
  if (c->lfo_mode[k] == 0) {
    const int16_t mod = h35k_q15_from_acc(h35k_mul16(s->lfo_in[k], c->lfo_mod[k]), 1u);
    acc = h35k_sat_add_shift(acc, c->lfo_rate[k], 4u);
    h35k_modfactory_core_lfo_set_phase(&s->phase[k], &s->phase_lo[k],
                                       h35k_sat_add_shift(acc, mod, 4u));
    s->lfo[k] =
        lfo_wave(c, k, (uint16_t)s->phase[k] & H35K_MODFACTORY_CORE_LFO_MASK, s->phase_lo[k]);
    return;
  }
  if (h35k_sat_sub_high(h35k_acc_from_high(s->peak[k]), s->armed[k]) > 0) {
    if (c->lfo_mode[k] == 1) {
      s->ramp[k] = 0;
      s->phase[k] = 0;
      s->phase_lo[k] = 0;
    } else {
      s->toggle[k] = s->toggle[k] == 0 ? 1 : 0;
      s->ramp[k] = s->toggle[k];
    }
    s->armed[k] = 0x7FFF;
    return;
  }
  if (s->ramp[k] == 2) {
    return;
  }
  const unsigned wave = (uint16_t)c->lfo_wave[k];
  if (s->ramp[k] == 1) {
    h35k_modfactory_core_lfo_set_phase(&s->phase[k], &s->phase_lo[k],
                                       h35k_sat_sub_shift(acc, c->lfo_rate[k], 4u));
    if (s->phase[k] <= 0) {
      s->phase[k] = 0;
      s->lfo[k] = h35k_modfactory_core_lfo_wave[wave];
      s->ramp[k] = 2;
      return;
    }
    /* a fall that starts beyond the waveform's end starts from its end */
    if (s->phase[k] > H35K_MODFACTORY_CORE_LFO_MASK) {
      s->phase[k] = H35K_MODFACTORY_CORE_LFO_MASK;
    }
  } else {
    h35k_modfactory_core_lfo_set_phase(&s->phase[k], &s->phase_lo[k],
                                       h35k_sat_add_shift(acc, c->lfo_rate[k], 4u));
    if ((uint16_t)s->phase[k] >= H35K_MODFACTORY_CORE_LFO_MASK) {
      s->phase[k] = H35K_MODFACTORY_CORE_LFO_MASK;
      s->lfo[k] = h35k_modfactory_core_lfo_wave[wave + H35K_MODFACTORY_CORE_LFO_MASK];
      s->ramp[k] = 2;
      return;
    }
  }
  s->lfo[k] = lfo_wave(c, k, (uint16_t)s->phase[k], s->phase_lo[k]);
}

/* The input's peak: instant attack, a 1/128 fall per loop. */
static inline int32_t lfo_peak(h35k_modfactory1_state *s, unsigned k) {
  int32_t acc = h35k_sat_sub_high(h35k_sat_abs32(h35k_acc_from_high(s->lfo_in[k])), s->peak[k]);
  if (acc < 0) {
    const int16_t fall = h35k_q15_from_acc(acc, 0u);
    acc = h35k_sat_add32(h35k_acc_from_high(s->peak[k]),
                         h35k_mul16(H35K_MODFACTORY_CORE_PEAK_DECAY, fall));
  } else {
    acc = h35k_sat_abs32(h35k_acc_from_high(s->lfo_in[k]));
  }
  s->peak[k] = h35k_q15_from_acc(acc, 0u);
  return acc;
}

/* $7A12 before the exchange: its three words to the patch bay. */
static inline __attribute__((always_inline)) void
filter_send(h35k_modfactory1_state *s, const h35k_modfactory1_config *c, int16_t out[3]) {
  const unsigned slot = s->slot;
  if (slot < 2u) {
    filter_coef(s, c, slot);
  }
  filters(s, c);
  switch (slot) {
  case 0:
  case 1:
    knob_glide(s, slot);
    out[2] = s->knob[slot];
    break;
  default:
    lfo(s, c, slot - 2u);
    out[2] = s->lfo[slot - 2u];
    break;
  }
  out[0] = filter_type_out(s, 0u, c->filter_type[0]);
  out[1] = filter_type_out(s, 1u, c->filter_type[1]);
  if (slot == 0u) {
    /* LFO 2 re-arms once its peak falls below half its threshold */
    if (h35k_sat_sub_shift(h35k_acc_from_high(s->peak[1]), c->lfo_rearm[1], 15u) < 0) {
      s->armed[1] = c->lfo_rearm[1];
    }
  } else if (slot == 2u) {
    if (h35k_sat_sub_shift(lfo_peak(s, 0u), c->lfo_rearm[0], 15u) < 0) {
      s->armed[0] = c->lfo_rearm[0];
    }
  } else if (slot == 3u) {
    (void)lfo_peak(s, 1u);
  }
}

static inline void filter_receive(h35k_modfactory1_state *s, const int16_t in[3]) {
  s->filter_in[0] = in[0];
  s->filter_in[1] = in[1];
  switch (s->slot) {
  case 0:
    s->cutoff_in[1] = in[2];
    break;
  case 1:
    s->lfo_in[0] = in[2];
    break;
  case 2:
    s->lfo_in[1] = in[2];
    break;
  default:
    s->cutoff_in[0] = in[2];
    break;
  }
}

/* A knob turn takes the knob's glide time from the clock of the knob turned
 * last, as the page reads it; a turn while that clock's low byte is zero is
 * lost. */
static inline void knob_turns(h35k_modfactory1_state *s, const h35k_modfactory1_config *c) {
  for (unsigned k = 0; k < 2u; k++) {
    if (c->knob_raw[k] == s->knob_raw[k]) {
      continue;
    }
    s->knob_raw[k] = c->knob_raw[k];
    /* $131E divides by the high byte of the knob's loop count: a turn within
     * 256 loops of the knob's last one is ignored, and a glide lasts about as
     * long as the pause before it. */
    const uint16_t loops = (uint16_t)s->knob_clock[k] >> 8;
    if (loops == 0u) {
      continue;
    }
    s->knob_clock[k] = 0;
    if (c->knob[k] != s->knob_prev[k]) {
      const int diff = c->knob[k] - s->knob_prev[k];
      const int step = (diff < 0 ? -diff : diff) / (int)loops;
      s->knob_target[k] = c->knob[k];
      s->knob_step[k] = (int16_t)(step == 0 ? 1 : step);
      s->knob_prev[k] = c->knob[k];
    }
  }
}

static void modfactory1_frame(h35k_modfactory1_state *s, const h35k_modfactory1_config *c,
                              const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  knob_turns(s, c);
  int16_t mail[6];
  int16_t wet[H35K_CHANNELS];
  delay_send(s, c, &mail[0]);
  filter_send(s, c, &mail[3]);
  patch_frame(s, c, in, mail, wet);
  delay_receive(s, s->to_delay);
  filter_receive(s, s->to_filter);
  s->slot = (uint8_t)((s->slot + 1u) & 3u);
  out[0] = h35k_mix_sample(wet[0], in[0], c->mix_wet[0], c->mix_dry[0]);
  out[1] = h35k_mix_sample(wet[1], in[1], c->mix_wet[1], c->mix_dry[1]);
}

void h35k_modfactory1_state_init(h35k_modfactory1_state *state,
                                 const h35k_modfactory1_config *config) {
  memset(state, 0, sizeof *state);
  state->core.bus[BUS_FULL] = 0x7FFF;
  state->core.bus[BUS_NEG_FULL] = (int16_t)-0x8000;
  state->core.bus[BUS_NOISE] = H35K_MODFACTORY_CORE_NOISE_REST;
  state->core.noise_carry = H35K_MODFACTORY_CORE_NOISE_CARRY_REST;
  for (unsigned k = 0; k < 2u; k++) {
    state->coef[k] = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(config->cutoff[k])), 0u);
    state->armed[k] = config->lfo_rearm[k];
    state->knob[k] = config->knob[k];
    state->knob_target[k] = config->knob[k];
    state->knob_prev[k] = config->knob[k];
    state->knob_raw[k] = config->knob_raw[k];
    /* An idle unit starts the next glide from the saturated loop count. */
    state->knob_clock[k] = H35K_MODFACTORY_CORE_KNOB_CLOCK_REST;
    state->core.bus[BUS_KNOB + k] = config->knob[k];
    state->duck[k] = ducker(0);
    state->core.bus[BUS_DUCKER + k] = state->duck[k];
  }
  /* the control words a silent patch bay settles on */
  state->core.am_product =
      h35k_mul16(config->core.am_amount[0], src(state, config, H35K_MODFACTORY1_AM_1_MOD));
  state->core.am_acc =
      h35k_sat_add32(h35k_acc_from_high(config->core.am_offset[0]), state->core.am_product);
  state->core.am_gain[0] =
      h35k_q15_from_acc(h35k_sat_add32(state->core.am_acc, state->core.am_product), 0u);
  const int32_t p =
      h35k_mul16(src(state, config, H35K_MODFACTORY1_AM_2_MOD), config->core.am_amount[1]);
  state->core.am_gain[1] = h35k_q15_from_acc(
      h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(config->core.am_offset[1]), p), p), 0u);
  for (unsigned k = 0; k < 2u; k++) {
    state->core.bus[BUS_MODSCALE + k] =
        h35k_q15_from_acc(h35k_mul16(src(state, config, H35K_MODFACTORY1_MOD_SCALE_1_IN + k),
                                     config->core.mod_scale[k]),
                          1u);
  }
}

H35K_PROCESS_DEFINE(modfactory1, modfactory1_frame)

void h35k_modfactory1_align(h35k_modfactory1_state *state, const h35k_modfactory1_config *config,
                            double seconds) {
  const uint64_t frames = h35k_align_frames(seconds);
  for (unsigned k = 0; k < 2u; k++) {
    /* LFO k steps on loop slot 2 + k */
    const uint64_t loops = (frames + 1u - k) / 4u;
    if (config->lfo_mode[k] == 0) {
      h35k_modfactory_core_lfo_align(&state->phase[k], &state->phase_lo[k], config->lfo_rate[k],
                                     loops);
      continue;
    }
    const int held = h35k_modfactory_core_ramp_align(&state->phase[k], &state->phase_lo[k],
                                                     config->lfo_rate[k], loops);
    state->ramp[k] = held ? 2 : 0;
    state->toggle[k] = 0;
    if (held) {
      state->lfo[k] =
          h35k_modfactory_core_lfo_wave[config->lfo_wave[k] + H35K_MODFACTORY_CORE_LFO_MASK];
    }
  }
  h35k_modfactory_core_noise_align(&state->core.bus[BUS_NOISE], &state->core.noise_carry,
                                   frames / 4u);
  state->slot = (uint8_t)(frames & 3u);
}
