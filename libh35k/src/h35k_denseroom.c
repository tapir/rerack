#include "h35k_denseroom.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum { DENSEROOM_TANK_DRIVE = 20000 };

static int16_t damp_step(int16_t prev, int16_t tap, int16_t cut, int16_t decay) {
  int32_t acc = h35k_mul16(prev, cut);
  acc = h35k_mac(acc, tap, decay);
  return h35k_q15_from_acc(acc, 1u);
}

static void update_pointers(h35k_denseroom_state *state, const h35k_denseroom_config *config) {
  uint16_t pos = state->write_pos;

  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    pos = (uint16_t)(pos + config->line_delay[i]);
    state->line_pos[i] = pos;
  }
  pos = (uint16_t)(pos + config->predelay);
  state->pre_pos = pos;
  for (unsigned i = 0u; i < H35K_DENSEROOM_ALLPASSES; i++) {
    pos = (uint16_t)(pos + config->ap_delay[i]);
    state->ap_pos[i] = pos;
  }
}

static void denseroom_frame(h35k_denseroom_state *state, const h35k_denseroom_config *config,
                            const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  int16_t *delay = state->delay;

  const int16_t high_cut = config->high_cut;
  const int16_t decay = config->decay;
  const int16_t *front_gain = config->front_gain;
  const int16_t *back_gain = config->back_gain;
  const int16_t *tap_gain_l = config->tap_gain_l;
  const int16_t *tap_gain_r = config->tap_gain_r;
  const int16_t *ap_gain = config->ap_gain;

  int32_t ap_acc = h35k_acc_from_high(state->pre_tap_prev);
  int32_t ap_p = h35k_mul16(ap_gain[0], state->ap_tap[0]);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  const int16_t ap0_in = h35k_q15_from_acc(ap_acc, 0u);

  ap_acc = h35k_acc_from_high(state->ap_tap[0]);
  ap_p = h35k_mul16(ap_gain[0], ap0_in);
  ap_acc = h35k_sat_sub32(ap_acc, ap_p);
  ap_acc = h35k_sat_sub32(ap_acc, ap_p);

  ap_p = h35k_mul16(ap_gain[1], state->ap_tap[1]);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  const int16_t ap1_in = h35k_q15_from_acc(ap_acc, 0u);

  ap_acc = h35k_acc_from_high(state->ap_tap[1]);
  ap_p = h35k_mul16(ap_gain[1], ap1_in);
  ap_acc = h35k_sat_sub32(ap_acc, ap_p);
  ap_acc = h35k_sat_sub32(ap_acc, ap_p);

  ap_p = h35k_mul16(ap_gain[2], state->ap_tap[2]);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  ap_acc = h35k_sat_add32(ap_acc, ap_p);
  const int16_t ap2_in = h35k_q15_from_acc(ap_acc, 0u);

  ap_acc = h35k_acc_from_q15(state->ap_tap[2], 15u);
  ap_acc = h35k_msub(ap_acc, ap_gain[2], ap2_in);
  ap_acc = h35k_sat_add_shift(ap_acc, state->diff_out, 15u);
  const int16_t next_diff_out = h35k_q15_from_acc(ap_acc, 0u);

  delay[state->write_pos] = state->tank_in[0];

  int16_t tap[H35K_DENSEROOM_LINES];
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    tap[i] = delay[state->line_pos[i]];
    delay[(uint16_t)(state->line_pos[i] + 1u)] = i < 5u ? state->tank_in[i + 1u] : state->in_prev;
  }

  const int16_t pre_tap = delay[state->pre_pos];
  delay[(uint16_t)(state->pre_pos + 1u)] = ap0_in;

  state->ap_tap[0] = delay[state->ap_pos[0]];
  delay[(uint16_t)(state->ap_pos[0] + 1u)] = ap1_in;
  state->ap_tap[1] = delay[state->ap_pos[1]];
  delay[(uint16_t)(state->ap_pos[1] + 1u)] = ap2_in;
  state->ap_tap[2] = delay[state->ap_pos[2]];

  /* 6x6 Hadamard feedback matrix from the 6 damped tank states and diffuser drive. */
  const int16_t d0 = state->damp[0];
  const int16_t d1 = state->damp[1];
  const int16_t d2 = state->damp[2];
  const int16_t d3 = state->damp[3];
  const int16_t d4 = state->damp[4];
  const int16_t d5 = state->damp[5];
  const int32_t drive = h35k_mul16(state->diff_out, DENSEROOM_TANK_DRIVE);

  int32_t m0 = h35k_sat_add_shift(drive, d0, 14u);
  m0 = h35k_sat_add_shift(m0, d1, 14u);
  m0 = h35k_sat_add_shift(m0, d2, 15u);
  m0 = h35k_sat_add_shift(m0, d3, 15u);
  m0 = h35k_sat_add_shift(m0, d4, 15u);
  m0 = h35k_sat_add_shift(m0, d5, 15u);
  state->tank_in[0] = h35k_q15_from_acc(m0, 0u);

  int32_t m2 = h35k_sat_sub_shift(m0, d0, 15u);
  m2 = h35k_sat_sub_high(m2, d3);
  m2 = h35k_sat_sub_high(m2, d5);
  state->tank_in[2] = h35k_q15_from_acc(m2, 0u);

  int32_t m1 = h35k_sat_add_shift(drive, d0, 15u);
  m1 = h35k_sat_add_shift(m1, d1, 15u);
  m1 = h35k_sat_add_shift(m1, d2, 14u);
  m1 = h35k_sat_add_shift(m1, d3, 14u);
  m1 = h35k_sat_sub_shift(m1, d4, 15u);
  m1 = h35k_sat_sub_shift(m1, d5, 15u);
  state->tank_in[1] = h35k_q15_from_acc(m1, 0u);

  int32_t m3 = h35k_sat_sub_high(m1, d0);
  m3 = h35k_sat_sub_shift(m3, d3, 15u);
  m3 = h35k_sat_add_high(m3, d5);
  state->tank_in[3] = h35k_q15_from_acc(m3, 0u);

  int32_t m4 = h35k_sat_sub_shift(drive, d0, 15u);
  m4 = h35k_sat_add_shift(m4, d1, 15u);
  m4 = h35k_sat_sub_shift(m4, d2, 15u);
  m4 = h35k_sat_add_shift(m4, d3, 15u);
  m4 = h35k_sat_add_shift(m4, d4, 14u);
  m4 = h35k_sat_sub_shift(m4, d5, 14u);
  state->tank_in[4] = h35k_q15_from_acc(m4, 0u);

  int32_t m5 = h35k_sat_sub_high(m4, d1);
  m5 = h35k_sat_add_high(m5, d2);
  m5 = h35k_sat_sub_shift(m5, d4, 15u);
  state->tank_in[5] = h35k_q15_from_acc(m5, 0u);

  /* One-pole high-cut damping: lines 0..3 use current taps; lines 4..5 use previous taps. */
  for (unsigned i = 0u; i < 4u; i++) {
    state->damp[i] = damp_step(state->damp[i], tap[i], high_cut, decay);
  }
  state->damp[4] = damp_step(d4, state->tap_late_prev[0], high_cut, decay);
  state->damp[5] = damp_step(d5, state->tap_late_prev[1], high_cut, decay);

  int32_t acc_r = h35k_mul16(state->diff_out, back_gain[1]);
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    acc_r = h35k_mac(acc_r, tap[i], tap_gain_r[i]);
  }
  acc_r = h35k_mac(acc_r, pre_tap, front_gain[1]);
  const int16_t wet_r = h35k_q15_from_acc_doubled(acc_r);

  int32_t acc_l = h35k_mul16(state->diff_out, back_gain[0]);
  acc_l = h35k_mac(acc_l, pre_tap, front_gain[0]);
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    acc_l = h35k_mac(acc_l, tap[i], tap_gain_l[i]);
  }
  const int16_t wet_l = h35k_q15_from_acc_doubled(acc_l);

  state->write_pos = (uint16_t)(state->write_pos - 1u);
  update_pointers(state, config);

  state->tap_late_prev[0] = tap[4];
  state->tap_late_prev[1] = tap[5];
  state->pre_tap_prev = pre_tap;
  state->diff_out = next_diff_out;
  state->in_prev = in[0];

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_denseroom_state_init(h35k_denseroom_state *state, const h35k_denseroom_config *config) {
  memset(state, 0, sizeof *state);
  update_pointers(state, config);
}

H35K_PROCESS_DEFINE(denseroom, denseroom_frame)
