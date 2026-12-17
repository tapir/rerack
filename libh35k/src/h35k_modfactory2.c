#include "h35k_modfactory2.h"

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
  BUS_DETUNE = 11,
  BUS_DUCKER = 13,
  BUS_ENV = 14,
  BUS_LFO = 15,
  BUS_KNOB = 16,
  BUS_NOISE = 17,
  BUS_FULL = 18,
  BUS_NEG_FULL = 19,
  BUS_MODSCALE = 20
};

/* $7A14 places the delays by memory size; on the base board delay 1 writes
 * from $2000 and delay 2 from $A000. */
static const uint16_t k_delay_base[2] = {0x2000u, 0xA000u};

static inline __attribute__((always_inline)) int16_t src(const h35k_modfactory2_state *s,
                                                         const h35k_modfactory2_config *c,
                                                         unsigned d) {
  return h35k_modfactory_core_src(&s->core, &c->core, d);
}

static inline __attribute__((always_inline)) void
patch_frame(h35k_modfactory2_state *s, const h35k_modfactory2_config *c, const int16_t in[2],
            const int16_t mail[6], int16_t out[2]) {
  static const uint8_t k_to_delay[4] = {H35K_MODFACTORY2_DELAY_2_MOD_IN, H35K_MODFACTORY2_ENV_IN,
                                        H35K_MODFACTORY2_DELAY_1_CUT_IN,
                                        H35K_MODFACTORY2_DELAY_1_MOD_IN};
  /* The detuners' second mod word repeats Detune 1 Mod: Detune 2 Mod is never sent. */
  static const uint8_t k_to_detune[4] = {H35K_MODFACTORY2_DETUNE_1_MOD_IN,
                                         H35K_MODFACTORY2_DETUNE_1_MOD_IN, H35K_MODFACTORY2_LFO_IN,
                                         H35K_MODFACTORY2_DELAY_2_CUT_IN};
  const unsigned slot = s->slot;
  if (slot == 1u) {
    s->core.am_gain[0] = h35k_q15_from_acc(h35k_sat_add32(s->core.am_acc, s->core.am_product), 0u);
    s->core.bus[BUS_MODSCALE] = h35k_q15_from_acc(
        h35k_mul16(src(s, c, H35K_MODFACTORY2_MOD_SCALE_1_IN), c->core.mod_scale[0]), 1u);
  } else if (slot == 2u) {
    s->core.bus[BUS_MODSCALE + 1] = h35k_q15_from_acc(
        h35k_mul16(src(s, c, H35K_MODFACTORY2_MOD_SCALE_2_IN), c->core.mod_scale[1]), 1u);
  } else if (slot == 3u) {
    s->core.noise_carry = (uint16_t)(s->core.noise_carry + (uint16_t)s->core.bus[BUS_NOISE]);
    s->core.bus[BUS_NOISE] =
        (int16_t)(uint16_t)((uint16_t)s->core.bus[BUS_NOISE] + s->core.noise_carry);
  }
  s->core.bus[BUS_RIGHT] = in[1];
  s->core.mix_product = h35k_mul16(src(s, c, H35K_MODFACTORY2_MIX_1A_IN), c->core.mix_amount[0]);
  h35k_modfactory_core_mixers(&s->core, &c->core);
  const int16_t am2_mod = src(s, c, H35K_MODFACTORY2_AM_2_MOD);
  out[0] = src(s, c, H35K_MODFACTORY2_LEFT_OUT);
  out[1] = src(s, c, H35K_MODFACTORY2_RIGHT_OUT);
  s->core.bus[BUS_LEFT] = in[0];
  s->core.bus[BUS_DELAY] = mail[0];
  s->core.bus[BUS_DELAY + 1] = mail[1];
  if (slot == 0u) {
    s->core.bus[BUS_DUCKER] = mail[2];
    s->core.bus[BUS_KNOB] = mail[5];
  }
  if (slot == 1u) {
    s->core.bus[BUS_ENV] = mail[2];
    s->core.bus[BUS_LFO] = mail[5];
  }
  s->core.bus[BUS_DETUNE] = mail[3];
  s->core.bus[BUS_DETUNE + 1] = mail[4];
  s->to_delay[0] = src(s, c, H35K_MODFACTORY2_DELAY_1_IN);
  s->to_delay[1] = src(s, c, H35K_MODFACTORY2_DELAY_2_IN);
  s->to_delay[2] = src(s, c, k_to_delay[slot]);
  s->to_detune[0] = src(s, c, H35K_MODFACTORY2_DETUNE_1_IN);
  s->to_detune[1] = src(s, c, H35K_MODFACTORY2_DETUNE_2_IN);
  s->to_detune[2] = src(s, c, k_to_detune[slot]);
  if (slot == 0u) {
    s->core.am_product = h35k_mul16(c->core.am_amount[0], src(s, c, H35K_MODFACTORY2_AM_1_MOD));
    s->core.am_acc = h35k_sat_add32(h35k_acc_from_high(c->core.am_offset[0]), s->core.am_product);
  } else if (slot == 1u) {
    const int32_t p = h35k_mul16(am2_mod, c->core.am_amount[1]);
    const int32_t acc =
        h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(c->core.am_offset[1]), p), p);
    s->core.am_gain[1] = h35k_q15_from_acc(acc, 0u);
  }
}

/* The interpolated tap through the highcut, from its interpolation accumulator. */
static inline int16_t filtered_acc(int32_t acc, int16_t coef, int16_t prev) {
  const int16_t x = h35k_q15_from_acc(acc, 1u);
  acc = h35k_sat_sub32(acc, h35k_mul16(coef, x));
  acc = h35k_sat_add32(acc, h35k_mul16(coef, prev));
  return h35k_q15_from_acc(acc, 1u);
}

/* Out of line: inlined at its eight calls the frame doubles in size and runs
 * slower. */
static __attribute__((noinline)) int16_t filtered(uint16_t frac, int16_t a, int16_t b, int16_t coef,
                                                  int16_t prev) {
  int32_t acc;
  (void)h35k_modfactory_core_interp_acc(frac, a, b, &acc);
  return filtered_acc(acc, coef, prev);
}

/* Tap i's pair through the highcut. */
static inline __attribute__((always_inline)) int16_t filtered_at(const h35k_modfactory2_state *s,
                                                                 unsigned i, int16_t coef,
                                                                 int16_t prev) {
  return filtered(s->tap_frac, s->taps[3u - i], s->taps[4u - i], coef, prev);
}

static inline __attribute__((always_inline)) void
delay_block(h35k_modfactory2_state *s, unsigned k, uint16_t base, int16_t time, int16_t whole) {
  const uint16_t write = (uint16_t)(s->delay_ptr + base);
  const int32_t offset = h35k_sat_abs32(h35k_sat_add32(h35k_acc_from_q15(time, 5u), whole));
  const uint16_t read = (uint16_t)(write + (uint16_t)offset);
  for (unsigned i = 0; i < 4u; i++)
    s->delay_mem[(uint16_t)(write + i)] = s->delay_block[k][i];
  for (unsigned i = 0; i < 5u; i++)
    s->taps[i] = s->delay_mem[(uint16_t)(read + i)];
}
static inline int16_t cut_coef(int16_t cutoff, int16_t amount, int16_t in) {
  const int32_t p = h35k_mul16(amount, in);
  return h35k_q15_from_acc(
      h35k_sat_abs32(h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(cutoff), p), p)), 0u);
}
static inline __attribute__((always_inline)) void
delay_send(h35k_modfactory2_state *s, const h35k_modfactory2_config *c, int16_t out[3]) {
  int16_t *o1 = s->delay_out[0];
  int16_t *o2 = s->delay_out[1];
  switch (s->slot) {
  case 0:
    s->delay_ptr = (uint16_t)(s->delay_ptr - 4u);
    delay_block(s, 0u, k_delay_base[0], c->delay[0], s->delay_whole);
    out[0] = o1[3];
    out[1] = o2[1];
    out[2] = s->duck;
    o1[0] = filtered_at(s, 0u, s->coef[0], o1[3]);
    break;
  case 1: {
    o1[2] = filtered_at(s, 2u, s->coef[0], o1[1]);
    o1[3] = filtered_at(s, 3u, s->coef[0], o1[2]);
    int32_t acc = h35k_sat_sub_high(h35k_sat_abs32(h35k_acc_from_high(s->env_in)), s->env);
    const int16_t diff = h35k_q15_from_acc(acc, 0u);
    const int16_t rate = acc >= 0 ? c->attack : c->release;
    acc = h35k_sat_add32(h35k_sat_add_u16(h35k_acc_from_high(s->env), s->env_lo),
                         h35k_mul16(rate, diff));
    s->env = h35k_q15_from_acc(acc, 0u);
    s->env_lo = (uint16_t)(acc & 0xFFFF);
    const int16_t db =
        h35k_modfactory_core_curve(h35k_modfactory_core_env_curve, h35k_acc_from_q15(s->env, 8u));
    acc = h35k_sat_sub_high(h35k_acc_from_high(db), c->env_threshold);
    s->duck_level =
        acc > 0 ? h35k_q15_from_acc(h35k_mul16(h35k_q15_from_acc(acc, 0u), c->env_ratio), 1u) : 0;
    out[0] = o1[0];
    out[1] = o2[2];
    out[2] = s->env;
    break;
  }
  case 2: {
    const int32_t p = h35k_mul16(s->delay_mod[1], c->delay_depth[1]);
    const int16_t whole = h35k_q15_from_acc(p, 1u);
    s->tap_frac = (uint16_t)(p & 0x7FFF);
    delay_block(s, 1u, k_delay_base[1], c->delay[1], whole);
    out[0] = o1[1];
    out[1] = o2[3];
    o2[0] = filtered_at(s, 0u, s->coef[1], o2[3]);
    break;
  }
  default:
    o2[2] = filtered_at(s, 2u, s->coef[1], o2[1]);
    o2[3] = filtered_at(s, 3u, s->coef[1], o2[2]);
    h35k_modfactory_core_delay_fill(s->delay_block[1], c->feedback[1],
                                    (const int16_t[4]){s->delay_in[1][2], s->delay_in[1][1],
                                                       s->delay_in[1][0], s->delay_in[1][3]},
                                    (const int16_t[4]){o2[3], o2[2], o2[1], o2[0]});
    h35k_modfactory_core_delay_fill(s->delay_block[0], c->feedback[0],
                                    (const int16_t[4]){s->delay_in[0][2], s->delay_in[0][1],
                                                       s->delay_in[0][0], s->delay_in[0][3]},
                                    (const int16_t[4]){o1[3], o1[2], o1[1], o1[0]});
    out[0] = o1[2];
    out[1] = o2[0];
    break;
  }
}
static inline __attribute__((always_inline)) void
delay_receive(h35k_modfactory2_state *s, const h35k_modfactory2_config *c, const int16_t in[4]) {
  int16_t *o1 = s->delay_out[0];
  int16_t *o2 = s->delay_out[1];
  switch (s->slot) {
  case 0:
    s->delay_in[0][0] = in[0];
    s->delay_in[1][0] = in[1];
    s->delay_mod[1] = in[2];
    o1[1] = filtered_at(s, 1u, s->coef[0], o1[0]);
    break;
  case 1: {
    s->delay_in[0][1] = in[0];
    s->delay_in[1][1] = in[1];
    s->env_in = in[2];
    int32_t acc = h35k_sat_add_shift(h35k_acc_from_q15(s->duck_level, 8u), 0x7FFF, 8u);
    s->duck = h35k_modfactory_core_curve(h35k_modfactory_core_duck_curve, h35k_sat_abs32(acc));
    break;
  }
  case 2:
    s->delay_in[0][2] = in[0];
    s->delay_in[1][2] = in[1];
    s->cutoff_in[0] = in[2];
    o2[1] = filtered_at(s, 1u, s->coef[1], o2[0]);
    s->coef[0] = cut_coef(c->cutoff[0], c->cutoff_mod[0], s->cutoff_in[0]);
    break;
  default: {
    s->coef[1] = cut_coef(c->cutoff[1], c->cutoff_mod[1], s->cutoff_in[1]);
    s->delay_in[0][3] = in[0];
    s->delay_in[1][3] = in[1];
    s->delay_mod[0] = in[2];
    const int32_t p = h35k_mul16(s->delay_mod[0], c->delay_depth[0]);
    s->delay_whole = h35k_q15_from_acc(p, 1u);
    s->tap_frac = (uint16_t)(p & 0x7FFF);
    s->cutoff_in[1] = in[3];
    break;
  }
  }
}

static inline int16_t lfo_lookup(const h35k_modfactory2_state *s, const h35k_modfactory2_config *c,
                                 uint16_t index) {
  const uint16_t at = (uint16_t)(index + (uint16_t)c->lfo_wave);
  return h35k_modfactory_core_interp(s->phase_lo, h35k_modfactory_core_lfo_wave[at],
                                     h35k_modfactory_core_lfo_wave[at + 1u]);
}
static inline void lfo_step(h35k_modfactory2_state *s, const h35k_modfactory2_config *c) {
  int32_t acc = h35k_sat_add_u16(h35k_acc_from_q15(s->phase, 15u), s->phase_lo);
  if (c->lfo_mode == 0) {
    const int16_t mod = h35k_q15_from_acc(h35k_mul16(s->lfo_in, c->lfo_mod), 1u);
    acc = h35k_sat_add_shift(acc, c->lfo_rate, 4u);
    h35k_modfactory_core_lfo_set_phase(&s->phase, &s->phase_lo, h35k_sat_add_shift(acc, mod, 4u));
    s->lfo = lfo_lookup(s, c, (uint16_t)s->phase & H35K_MODFACTORY_CORE_LFO_MASK);
    return;
  }
  if (h35k_sat_sub_high(h35k_acc_from_high(s->peak), s->armed) > 0) {
    if ((uint16_t)c->lfo_mode == 1u) {
      s->ramp = 0;
      s->phase = 0;
      s->phase_lo = 0;
    } else if (s->toggle != 0) {
      s->ramp = 0;
      s->toggle = 0;
    } else {
      s->ramp = 1;
      s->toggle = 1;
    }
    s->armed = 0x7FFF;
    return;
  }
  if (s->ramp == 2)
    return;
  if (s->ramp == 1) {
    h35k_modfactory_core_lfo_set_phase(&s->phase, &s->phase_lo,
                                       h35k_sat_sub_shift(acc, c->lfo_rate, 4u));
    if (s->phase <= 0) {
      s->phase = 0;
      s->lfo = h35k_modfactory_core_lfo_wave[c->lfo_wave];
      s->ramp = 2;
      return;
    }
    if (s->phase > H35K_MODFACTORY_CORE_LFO_MASK) {
      s->phase = H35K_MODFACTORY_CORE_LFO_MASK;
    }
  } else {
    h35k_modfactory_core_lfo_set_phase(&s->phase, &s->phase_lo,
                                       h35k_sat_add_shift(acc, c->lfo_rate, 4u));
    if ((uint16_t)s->phase >= H35K_MODFACTORY_CORE_LFO_MASK) {
      s->phase = H35K_MODFACTORY_CORE_LFO_MASK;
      s->lfo = h35k_modfactory_core_lfo_wave[H35K_MODFACTORY_CORE_LFO_MASK + c->lfo_wave];
      s->ramp = 2;
      return;
    }
  }
  s->lfo = lfo_lookup(s, c, (uint16_t)s->phase);
}
static inline void lfo_peak(h35k_modfactory2_state *s, const h35k_modfactory2_config *c) {
  int32_t acc = h35k_sat_sub_high(h35k_sat_abs32(h35k_acc_from_high(s->lfo_in)), s->peak);
  if (acc < 0) {
    const int16_t fall = h35k_q15_from_acc(acc, 0u);
    acc = h35k_sat_add32(h35k_acc_from_high(s->peak),
                         h35k_mul16(H35K_MODFACTORY_CORE_PEAK_DECAY, fall));
  } else {
    acc = h35k_sat_abs32(h35k_acc_from_high(s->lfo_in));
  }
  s->peak = h35k_q15_from_acc(acc, 0u);
  if (h35k_sat_sub_shift(acc, c->lfo_rearm, 15u) < 0)
    s->armed = c->lfo_rearm;
}
static inline void detune_coefs(h35k_modfactory2_state *s, unsigned k) {
  const int16_t f = (int16_t)s->frac[k];
  const int16_t a = h35k_q15_from_acc(h35k_mul16(f, s->xfade[k]), 1u);
  const int16_t b = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(s->xfade[k]), a), 0u);
  s->fir[0] = a;
  s->fir[1] = b;
  s->fir[2] = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(f), a), 0u);
  s->fir[3] =
      h35k_q15_from_acc(h35k_sat_sub_high(h35k_sat_sub_high(h35k_acc_from_high(0x7FFF), f), b), 0u);
}
/* taps i, i-1 of the first head and i+5, i+4 of the second */
static inline int16_t detune_fir(const h35k_modfactory2_state *s, unsigned i) {
  int32_t acc = h35k_mul16(s->detune_taps[i], s->fir[0]);
  acc = h35k_sat_add32(acc, h35k_mul16(s->detune_taps[i - 1u], s->fir[1]));
  acc = h35k_sat_add32(acc, h35k_mul16(s->detune_taps[i + 5u], s->fir[2]));
  acc = h35k_sat_add32(acc, h35k_mul16(s->detune_taps[i + 4u], s->fir[3]));
  return h35k_q15_from_acc(acc, 1u);
}
static inline void detune_block(h35k_modfactory2_state *s, unsigned k, uint16_t write,
                                const int16_t w[4]) {
  const uint16_t a = (uint16_t)(write + (uint16_t)s->pos[k]);
  const uint16_t b = (uint16_t)(a + (uint16_t)s->offset[k]);
  for (unsigned i = 0; i < 4u; i++)
    s->delay_mem[(uint16_t)(write + i)] = w[i];
  for (unsigned i = 0; i < 5u; i++) {
    s->detune_taps[i] = s->delay_mem[(uint16_t)(a + i)];
    s->detune_taps[5u + i] = s->delay_mem[(uint16_t)(b + i)];
  }
  detune_coefs(s, k);
}
static inline void splice_step(int16_t *pos, int16_t *xfade, int16_t *offset,
                               const h35k_modfactory2_config *c, unsigned k) {
  if (h35k_sat_sub_high(h35k_acc_from_high(*pos), c->detune_low[k]) <= 0) {
    *pos = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(*pos), c->detune_splice[k]), 0u);
    *xfade = 0;
    *offset = h35k_q15_from_acc(h35k_sat_sub_high(0, c->detune_splice[k]), 0u);
  } else if (h35k_sat_sub_high(h35k_acc_from_high(*pos), c->detune_high[k]) <= 0) {
    *xfade =
        h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(*xfade), c->detune_fade[k]), 0u);
  } else {
    *pos = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(*pos), c->detune_splice[k]), 0u);
    *xfade = 0;
    *offset = c->detune_splice[k];
  }
}
static inline void position_step(int16_t *pos, uint16_t *frac, int16_t rate) {
  int32_t acc = h35k_sat_add_shift((int32_t)*frac, rate, 5u);
  acc = h35k_sat_add_shift(acc, *pos, 15u);
  *pos = h35k_q15_from_acc(acc, 1u);
  *frac = (uint16_t)(acc & 0x7FFF);
}
static inline void detune_advance(h35k_modfactory2_state *s, const h35k_modfactory2_config *c,
                                  unsigned k) {
  const int16_t rate =
      h35k_q15_from_acc(h35k_sat_add32(h35k_acc_from_q15(c->detune_rate[k], 15u),
                                       h35k_mul16(s->detune_mod_in[k], c->detune_mod[k])),
                        1u);
  position_step(&s->pos[k], &s->frac[k], rate);
}
static inline __attribute__((always_inline)) void
detune_send(h35k_modfactory2_state *s, const h35k_modfactory2_config *c, int16_t out[3]) {
  switch (s->slot) {
  case 0:
    s->detune_out[1][2] = detune_fir(s, 2u);
    s->detune_out[1][3] = detune_fir(s, 1u);
    lfo_step(s, c);
    out[0] = s->detune_out[0][2];
    out[1] = s->detune_out[1][0];
    out[2] = s->knob;
    if (s->knob_reporting != 0u) {
      s->knob_report = s->knob_clock;
    }
    lfo_peak(s, c);
    break;
  case 1:
    s->detune_ptr = (uint16_t)(s->detune_ptr - 4u);
    detune_block(s, 0u, s->detune_ptr,
                 (const int16_t[4]){s->detune_in[0][0], s->detune_in[0][3], s->detune_in[0][2],
                                    s->detune_in[0][1]});
    s->detune_out[0][0] = detune_fir(s, 4u);
    out[0] = s->detune_out[0][3];
    out[1] = s->detune_out[1][1];
    out[2] = s->lfo;
    break;
  case 2: {
    int32_t acc = h35k_sat_sub_high(h35k_acc_from_high(s->knob_target), s->knob);
    if (acc != 0) {
      const int up = acc > 0;
      acc = h35k_sat_add_u16(h35k_acc_from_high(s->knob), s->knob_lo);
      acc = up ? h35k_sat_add_shift(acc, s->knob_step, 8u)
               : h35k_sat_sub_shift(acc, s->knob_step, 8u);
      s->knob = h35k_q15_from_acc(acc, 0u);
      s->knob_lo = (uint16_t)(acc & 0xFFFF);
      acc = h35k_sat_sub_high(acc, s->knob_target);
      if (up ? acc > 0 : acc < 0)
        s->knob = s->knob_target;
    }
    s->knob_clock = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(s->knob_clock), 1), 0u);
    s->detune_out[0][2] = detune_fir(s, 2u);
    s->detune_out[0][3] = detune_fir(s, 1u);
    splice_step(&s->pos[1], &s->xfade[1], &s->offset[1], c, 1u);
    splice_step(&s->pos[0], &s->xfade[0], &s->offset[0], c, 0u);
    out[0] = s->detune_out[0][0];
    out[1] = s->detune_out[1][2];
    out[2] = s->xfade[1];
    detune_advance(s, c, 0u);
    break;
  }
  default:
    detune_block(s, 1u, (uint16_t)(s->detune_ptr + 0x8000u),
                 (const int16_t[4]){s->detune_in[1][2], s->detune_in[1][1], s->detune_in[1][0],
                                    s->detune_in[1][3]});
    s->detune_out[1][0] = detune_fir(s, 4u);
    out[0] = s->detune_out[0][1];
    out[1] = s->detune_out[1][3];
    out[2] = s->pos[1];
    break;
  }
}
static inline __attribute__((always_inline)) void
detune_receive(h35k_modfactory2_state *s, const h35k_modfactory2_config *c, const int16_t in[3]) {
  switch (s->slot) {
  case 0:
    s->detune_in[0][0] = in[0];
    s->detune_in[1][0] = in[1];
    s->detune_mod_in[0] = in[2];
    break;
  case 1:
    s->detune_out[0][1] = detune_fir(s, 3u);
    s->detune_in[0][1] = in[0];
    s->detune_in[1][1] = in[1];
    s->detune_mod_in[1] = in[2];
    break;
  case 2:
    detune_advance(s, c, 1u);
    s->detune_in[0][2] = in[0];
    s->detune_in[1][2] = in[1];
    s->lfo_in = in[2];
    break;
  default:
    s->detune_out[1][1] = detune_fir(s, 3u);
    s->detune_in[0][3] = in[0];
    s->detune_in[1][3] = in[1];
    break;
  }
}

/* A knob turn arms the clock report and takes its glide time from the clock
 * reported last; a turn before any report, or within 256 loops of the last
 * turn, is lost. */
static inline void knob_turn(h35k_modfactory2_state *s, const h35k_modfactory2_config *c) {
  if (c->knob_raw == s->knob_raw) {
    return;
  }
  s->knob_raw = c->knob_raw;
  s->knob_reporting = 1u;
  const uint16_t loops = (uint16_t)s->knob_report >> 8;
  if (loops == 0u) {
    return;
  }
  s->knob_clock = 0;
  if (c->knob != s->knob_prev) {
    const int diff = c->knob - s->knob_prev;
    const int step = (diff < 0 ? -diff : diff) / (int)loops;
    s->knob_target = c->knob;
    s->knob_step = (int16_t)(step == 0 ? 1 : step);
    s->knob_prev = c->knob;
  }
}

/* A setup's window is a few hundred words at least and the splice moves the position by
 * its length, so the position is inside it within a few hundred loops. */
enum { DETUNE_SETTLE_LOOPS = 1024 };

static int64_t floor_div(int64_t a, int64_t b) {
  const int64_t q = a / b;
  return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

static int in_splice_window(const h35k_modfactory2_config *c, unsigned k, int16_t pos) {
  return h35k_sat_sub_high(h35k_acc_from_high(pos), c->detune_low[k]) > 0 &&
         h35k_sat_sub_high(h35k_acc_from_high(pos), c->detune_high[k]) <= 0;
}

/* A detuner's read position from the rest state with no modulation, in bounded time. The
 * position starts below the window and splices up into it a few loops at a time. Inside
 * the window it advances by `step` a loop and splices back by the window's length when
 * it leaves, so it turns around the window at a fixed rate: the splices up to a later
 * loop, the last of them and the crossfade since it follow from one division. */
static void detune_align(const h35k_modfactory2_config *c, unsigned k, uint64_t loops, int16_t *pos,
                         uint16_t *frac, int16_t *xfade, int16_t *offset) {
  const int16_t rate = h35k_q15_from_acc(h35k_acc_from_q15(c->detune_rate[k], 15u), 1u);
  const int16_t fade = c->detune_fade[k];
  *pos = 0;
  *frac = 0;
  *xfade = 0;
  *offset = 0;
  for (unsigned settle = 0u; settle < DETUNE_SETTLE_LOOPS && loops != 0u; settle++) {
    if (in_splice_window(c, k, *pos)) {
      break;
    }
    splice_step(pos, xfade, offset, c, k);
    position_step(pos, frac, rate);
    loops--;
  }
  if (loops == 0u || !in_splice_window(c, k, *pos) || c->detune_splice[k] <= 0) {
    return;
  }
  splice_step(pos, xfade, offset, c, k);
  position_step(pos, frac, rate);
  loops--;

  const int64_t step = (int64_t)rate * 32;
  const int64_t length = (int64_t)c->detune_splice[k] * 32768;
  const int64_t at = (int64_t)*pos * 32768 + *frac - ((int64_t)c->detune_low[k] + 1) * 32768;
  const int64_t turns = floor_div(at + (int64_t)(loops - 1u) * step, length);
  int64_t last = 0;
  if (turns > 0) {
    last = floor_div(turns * length - at + step - 1, step);
  } else if (turns < 0) {
    last = floor_div(at - (turns + 1) * length, -step) + 1;
  }
  const int64_t since = turns == 0 ? (int64_t)loops : (int64_t)loops - 1 - (last > 0 ? last : 0);
  const int64_t faded = (turns == 0 ? *xfade : 0) + since * fade;
  const int64_t moved =
      at + (int64_t)loops * step - turns * length + ((int64_t)c->detune_low[k] + 1) * 32768;
  *xfade = (int16_t)(faded > INT16_MAX ? INT16_MAX : faded);
  if (turns != 0) {
    *offset = turns > 0 ? c->detune_splice[k]
                        : h35k_q15_from_acc(h35k_sat_sub_high(0, c->detune_splice[k]), 0u);
  }
  *pos = (int16_t)h35k_asr64(moved, 15u);
  *frac = (uint16_t)((uint64_t)moved & 0x7FFFu);
}

static void modfactory2_frame(h35k_modfactory2_state *s, const h35k_modfactory2_config *c,
                              const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  knob_turn(s, c);
  int16_t from_delay[3] = {0, 0, 0};
  int16_t from_detune[3] = {0, 0, 0};
  int16_t wet[H35K_CHANNELS];
  delay_send(s, c, from_delay);
  detune_send(s, c, from_detune);
  const int16_t mail[6] = {from_delay[0],  from_delay[1],  from_delay[2],
                           from_detune[0], from_detune[1], from_detune[2]};
  patch_frame(s, c, in, mail, wet);
  const int16_t to_delay[4] = {s->to_delay[0], s->to_delay[1], s->to_delay[2], s->to_detune[2]};
  delay_receive(s, c, to_delay);
  detune_receive(s, c, s->to_detune);
  s->slot = (uint8_t)((s->slot + 1u) & 3u);
  out[0] = h35k_mix_sample(wet[0], in[0], c->mix_wet[0], c->mix_dry[0]);
  out[1] = h35k_mix_sample(wet[1], in[1], c->mix_wet[1], c->mix_dry[1]);
}

void h35k_modfactory2_state_init(h35k_modfactory2_state *state,
                                 const h35k_modfactory2_config *config) {
  memset(state, 0, sizeof *state);
  state->core.bus[BUS_FULL] = 0x7FFF;
  state->core.bus[BUS_NEG_FULL] = (int16_t)-0x8000;
  state->core.bus[BUS_NOISE] = H35K_MODFACTORY_CORE_NOISE_REST;
  state->core.noise_carry = H35K_MODFACTORY_CORE_NOISE_CARRY_REST;
  for (unsigned k = 0; k < 2u; k++) {
    state->coef[k] = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(config->cutoff[k])), 0u);
  }
  state->knob = config->knob;
  state->knob_target = config->knob;
  state->knob_prev = config->knob;
  state->knob_raw = config->knob_raw;
  state->knob_clock = H35K_MODFACTORY_CORE_KNOB_CLOCK_REST;
  state->core.bus[BUS_KNOB] = config->knob;
}

H35K_PROCESS_DEFINE(modfactory2, modfactory2_frame)

void h35k_modfactory2_align(h35k_modfactory2_state *state, const h35k_modfactory2_config *config,
                            double seconds) {
  const uint64_t frames = h35k_align_frames(seconds);
  /* the LFO steps on loop slot 0, the detuners on slot 2 and the noise on slot 3 */
  const uint64_t lfo_loops = (frames + 3u) / 4u;
  if (config->lfo_mode == 0) {
    h35k_modfactory_core_lfo_align(&state->phase, &state->phase_lo, config->lfo_rate, lfo_loops);
  } else {
    const int held = h35k_modfactory_core_ramp_align(&state->phase, &state->phase_lo,
                                                     config->lfo_rate, lfo_loops);
    state->ramp = held ? 2 : 0;
    state->toggle = 0;
    if (held) {
      state->lfo = h35k_modfactory_core_lfo_wave[config->lfo_wave + H35K_MODFACTORY_CORE_LFO_MASK];
    }
  }
  h35k_modfactory_core_noise_align(&state->core.bus[BUS_NOISE], &state->core.noise_carry,
                                   frames / 4u);
  for (unsigned k = 0; k < 2u; k++) {
    detune_align(config, k, (frames + 1u) / 4u, &state->pos[k], &state->frac[k], &state->xfade[k],
                 &state->offset[k]);
  }
  state->slot = (uint8_t)(frames & 3u);
}
