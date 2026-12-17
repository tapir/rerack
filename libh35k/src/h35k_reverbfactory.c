#include "h35k_reverbfactory.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum { REVERBFACTORY_TANK_DRIVE = 0x727B };

static int16_t low_shelf_step(int16_t x, const int16_t eq[5], int16_t *z_lo, int32_t *acc_out) {
  int32_t p = h35k_mul16(*z_lo, eq[1]);
  int32_t acc = h35k_sat_add32(p, p);

  p = h35k_mul16(x, eq[0]);
  acc = h35k_sat_add32(acc, p);
  *z_lo = h35k_q15_from_acc(acc, 0u);
  acc = h35k_sat_add_high(acc, x);
  acc = h35k_sat_sub32(acc, p);
  if (acc_out != NULL) {
    *acc_out = acc;
  }
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t high_shelf_step(int32_t acc, int16_t x, const int16_t eq[5], int16_t *z_hi) {
  int32_t p = h35k_mul16(*z_hi, eq[3]);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  p = h35k_mul16(x, eq[2]);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  *z_hi = h35k_q15_from_acc(acc, 0u);
  p = h35k_mul16(x, eq[4]);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t full_eq_step(int16_t x, const int16_t eq[5], int16_t *z_lo, int16_t *z_hi) {
  int32_t acc = 0;
  const int16_t mid = low_shelf_step(x, eq, z_lo, &acc);
  return high_shelf_step(acc, mid, eq, z_hi);
}

static void hadamard_tank(int16_t out[H35K_REVERBFACTORY_LINES], int16_t pre_tap,
                          const int16_t f[H35K_REVERBFACTORY_LINES]) {
  const int32_t drive = h35k_mul16(pre_tap, REVERBFACTORY_TANK_DRIVE);

  int32_t m0 = h35k_sat_add_shift(drive, f[0], 14u);
  m0 = h35k_sat_add_shift(m0, f[1], 14u);
  m0 = h35k_sat_add_shift(m0, f[2], 15u);
  m0 = h35k_sat_add_shift(m0, f[3], 15u);
  m0 = h35k_sat_add_shift(m0, f[4], 15u);
  m0 = h35k_sat_add_shift(m0, f[5], 15u);
  out[0] = h35k_q15_from_acc(m0, 0u);

  int32_t m2 = h35k_sat_sub_shift(m0, f[0], 15u);
  m2 = h35k_sat_sub_high(m2, f[3]);
  m2 = h35k_sat_sub_high(m2, f[5]);
  out[2] = h35k_q15_from_acc(m2, 0u);

  int32_t m1 = h35k_sat_add_shift(drive, f[0], 15u);
  m1 = h35k_sat_add_shift(m1, f[1], 15u);
  m1 = h35k_sat_add_shift(m1, f[2], 14u);
  m1 = h35k_sat_add_shift(m1, f[3], 14u);
  m1 = h35k_sat_sub_shift(m1, f[4], 15u);
  m1 = h35k_sat_sub_shift(m1, f[5], 15u);
  out[1] = h35k_q15_from_acc(m1, 0u);

  int32_t m3 = h35k_sat_sub_high(m1, f[0]);
  m3 = h35k_sat_sub_shift(m3, f[3], 15u);
  m3 = h35k_sat_add_high(m3, f[5]);
  out[3] = h35k_q15_from_acc(m3, 0u);

  int32_t m4 = h35k_sat_sub_shift(drive, f[0], 15u);
  m4 = h35k_sat_add_shift(m4, f[1], 15u);
  m4 = h35k_sat_sub_shift(m4, f[2], 15u);
  m4 = h35k_sat_add_shift(m4, f[3], 15u);
  m4 = h35k_sat_add_shift(m4, f[4], 14u);
  m4 = h35k_sat_sub_shift(m4, f[5], 14u);
  out[4] = h35k_q15_from_acc(m4, 0u);

  int32_t m5 = h35k_sat_sub_high(m4, f[1]);
  m5 = h35k_sat_add_high(m5, f[2]);
  m5 = h35k_sat_sub_shift(m5, f[4], 15u);
  out[5] = h35k_q15_from_acc(m5, 0u);
}

static void close_gate(h35k_reverbfactory_state *state, const h35k_reverbfactory_config *config) {
  state->gate_timer_active = 0u;
  if (config->gate_enable != 0u) {
    state->gate_off = 1u;
  }
}

static void reverbfactory_frame(h35k_reverbfactory_state *state,
                                const h35k_reverbfactory_config *config,
                                const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  if (config->gate_enable != state->last_gate_enable) {
    state->last_gate_enable = config->gate_enable;
    state->gate_off = config->gate_enable;
  }

  if (state->tick_phase == 0u && state->gate_timer_active != 0u) {
    if (state->gate_timer > 1) {
      state->gate_timer--;
    } else {
      close_gate(state, config);
    }
  }
  state->tick_phase = (uint8_t)((state->tick_phase + 1u) % H35K_TICK_FRAMES);

  const unsigned phase = state->phase;
  int16_t *delay = state->delay;
  uint16_t p[8];
  memcpy(p, state->ptr, sizeof p);

  /* Each later line's head sits one word above the tail of the line before it. */
  int16_t tap[H35K_REVERBFACTORY_LINES];
  delay[p[0]] = state->tank_in[0];
  for (unsigned i = 1u; i <= H35K_REVERBFACTORY_LINES; i++) {
    tap[i - 1u] = delay[p[i]];
    delay[(uint16_t)(p[i] + 1u)] =
        i < H35K_REVERBFACTORY_LINES ? state->tank_in[i] : state->in_prev;
  }
  const int16_t tap0 = tap[0];
  const int16_t tap1 = tap[1];
  const int16_t tap2 = tap[2];
  const int16_t tap3 = tap[3];
  const int16_t tap4 = tap[4];
  const int16_t tap5 = tap[5];
  const int16_t next_pre_tap = delay[p[7]];
  const int16_t *on_eq = config->on_eq;
  const int16_t *off_eq = config->off_eq;

  /* Wet stereo output from tap0 and delayed taps 4 and 5. */
  const int16_t wet_r = h35k_q15_from_acc(
      h35k_sat_add_shift(h35k_acc_from_high(state->tap4_prev), state->tap0_prev, 15u), 0u);
  const int16_t wet_l =
      h35k_q15_from_acc(h35k_sat_add_shift(h35k_acc_from_high(state->tap5_prev), tap0, 15u), 0u);

  /* Previous-frame EQ outputs feed this frame's 6x6 Hadamard tank and lines 3/5 low shelves. */
  const int16_t f_in[H35K_REVERBFACTORY_LINES] = {
      state->eq_out[0],    state->eq_out[1], state->eq_out[2],
      state->line3_lo_out, state->eq_out[4], state->line5_lo_out,
  };
  const int16_t line3_hi_prev = state->eq_out[3];
  const int16_t line5_hi_prev = state->eq_out[5];

  /* Step the 6 shelving EQ + decay filters using the active On/Off coefficient set. */
  const int16_t *eq = state->gate_off != 0u ? off_eq : on_eq;
  state->eq_out[0] = full_eq_step(tap0, eq, &state->eq_lo_z[0], &state->eq_hi_z[0]);
  state->eq_out[1] = full_eq_step(tap1, eq, &state->eq_lo_z[1], &state->eq_hi_z[1]);
  state->eq_out[2] = full_eq_step(tap2, eq, &state->eq_lo_z[2], &state->eq_hi_z[2]);
  state->eq_out[3] = high_shelf_step(h35k_acc_from_high(tap3), tap3, eq, &state->eq_hi_z[3]);
  state->eq_out[4] = full_eq_step(tap4, eq, &state->eq_lo_z[4], &state->eq_hi_z[4]);
  state->eq_out[5] = high_shelf_step(h35k_acc_from_high(tap5), tap5, eq, &state->eq_hi_z[5]);

  /* Hadamard feedback matrix uses previous pre_tap and f_in. */
  hadamard_tank(state->tank_in, state->pre_tap, f_in);

  /* Low shelves for lines 3 and 5; on phase 0 the gate switch applies between them. */
  const int16_t *tank_eq0 = state->tank_gate_off != 0u ? off_eq : on_eq;
  state->line3_lo_out = low_shelf_step(line3_hi_prev, tank_eq0, &state->eq_lo_z[3], NULL);
  if (phase == 0u) {
    state->tank_gate_off = state->gate_off;
  }
  const int16_t *tank_eq1 = state->tank_gate_off != 0u ? off_eq : on_eq;
  state->line5_lo_out = low_shelf_step(line5_hi_prev, tank_eq1, &state->eq_lo_z[5], NULL);

  /* 3-phase input-level gate detector on predelay tap. */
  if (phase == 0u) {
    const int16_t rect = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(state->det_in)), 0u);
    const int32_t decayed = h35k_mul16(rect, config->speed_decay);
    state->det_env =
        h35k_sat_sub_shift(decayed, rect, 15u) < 0 ? rect : h35k_q15_from_acc(decayed, 1u);
  } else if (phase == 1u) {
    if (state->cross_prod <= 0) {
      if (state->det_diff < 0) {
        if (config->gate_ticks <= 0) {
          close_gate(state, config);
        } else {
          state->gate_timer = config->gate_ticks;
          state->gate_timer_active = 1u;
        }
      } else {
        state->gate_off = 0u;
      }
    }
    state->det_diff_prev = state->det_diff;
  } else {
    state->det_diff = h35k_q15_from_acc(
        h35k_sat_sub_high(h35k_acc_from_high(state->det_env), config->threshold), 0u);
    state->cross_prod = h35k_q15_from_acc(h35k_mul16(state->det_diff, state->det_diff_prev), 0u);
    state->det_in = next_pre_tap;
  }

  uint16_t pos = (uint16_t)(state->ptr[0] - 1u);
  state->ptr[0] = pos;
  for (unsigned i = 0u; i < H35K_REVERBFACTORY_LINES; i++) {
    pos = (uint16_t)(pos + config->line_delay[i]);
    state->ptr[1u + i] = pos;
  }
  state->ptr[7] = (uint16_t)(pos + config->predelay);

  state->tap0_prev = tap0;
  state->tap4_prev = tap4;
  state->tap5_prev = tap5;
  state->pre_tap = next_pre_tap;
  state->in_prev = in[0];
  state->phase = (uint8_t)((phase + 1u) % 3u);

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_reverbfactory_state_init(h35k_reverbfactory_state *state,
                                   const h35k_reverbfactory_config *config) {
  memset(state, 0, sizeof *state);
  state->det_diff = INT16_MIN;
  state->ptr[0] = (uint16_t)(int16_t)-2;
  state->gate_off = config->gate_enable;
  state->last_gate_enable = config->gate_enable;
}

H35K_PROCESS_DEFINE(reverbfactory, reverbfactory_frame)
