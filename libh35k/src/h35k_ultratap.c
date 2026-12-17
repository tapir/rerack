#include "h35k_ultratap.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static int16_t diffuser_step(int16_t x, int16_t tap, int16_t c, int16_t neg_c, int16_t fwd,
                             int16_t *write_out) {
  int32_t acc = h35k_acc_from_high(x);
  int32_t p = h35k_mul16(tap, c);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  *write_out = h35k_q15_from_acc(acc, 0u);

  p = h35k_mul16(x, neg_c);
  acc = h35k_sat_add32(p, p);
  p = h35k_mul16(tap, fwd);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t scale_output(int16_t x) {
  const int32_t p = h35k_mul16(0x7FFF, x);
  return h35k_q15_from_acc(h35k_sat_add32(p, p), 0u);
}

static void update_pointers(h35k_ultratap_state *state, const h35k_ultratap_config *p) {
  uint16_t pos = state->write_pos;

  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    pos = (uint16_t)(pos + p->ap_delay[i]);
    state->ap_ptr[i] = pos;
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    pos = (uint16_t)(pos + p->tap_delay[i]);
    state->tap_ptr[i] = pos;
  }
  state->write_pos = (uint16_t)(state->write_pos - 1u);
}

static void sync_knobs(h35k_ultratap_state *state, const h35k_ultratap_config *config) {
  if (memcmp(config->raw, state->live.raw, sizeof config->raw) == 0) {
    return;
  }
  for (unsigned k = 0u; k < H35K_ULTRATAP_KNOBS; k++) {
    if (config->raw[k] != state->live.raw[k]) {
      h35k_ultratap_apply_knob(&state->live, k, config->raw[k]);
    }
  }
}

static void ultratap_frame(h35k_ultratap_state *state, const h35k_ultratap_config *config,
                           const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  sync_knobs(state, config);
  const h35k_ultratap_config *p = &state->live;

  int16_t *delay = state->delay;
  const uint16_t base = state->write_pos;
  const int16_t tap0_old = state->tap0_prev;
  int16_t tap[H35K_ULTRATAP_TAPS];
  tap[0] = delay[state->tap_ptr[0]];
  for (unsigned i = 1u; i < H35K_ULTRATAP_TAPS; i++) {
    tap[i] = delay[(uint16_t)(state->tap_ptr[i] + 1u)];
  }
  state->tap0_prev = tap[0];

  update_pointers(state, p);

  const int16_t *gain_b = p->gain_b;
  const int16_t *gain_a = p->gain_a;
  const int16_t ap_coef = p->ap_coef;
  const int16_t ap_neg = p->ap_neg;
  const int16_t ap_fwd = p->ap_fwd;
  const int16_t in_r_gain = p->in_r_gain;
  const int16_t in_l_gain = p->in_l_gain;
  const int16_t feedback = p->feedback;

  /* Two 12-tap mixers: left (gain_b) uses previous tap 0/gain 0; right uses current tap 0. */
  int32_t acc_l = h35k_mac(0, state->gain_b0_prev, tap0_old);
  for (unsigned i = 1u; i < H35K_ULTRATAP_TAPS; i++) {
    acc_l = h35k_mac(acc_l, tap[i], gain_b[i]);
  }
  const int16_t next_mix_l = h35k_q15_from_acc_doubled(acc_l);
  state->gain_b0_prev = gain_b[0];

  int32_t acc_r = 0;
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    acc_r = h35k_mac(acc_r, tap[i], gain_a[i]);
  }
  const int16_t next_mix_r = h35k_q15_from_acc_doubled(acc_r);

  const int16_t fb_sample = tap[state->fb_tap_prev];

  /* Input diffusers 0 and 1 run on previous-frame diffuser taps. */
  int16_t ap0_write = 0;
  int16_t ap1_write = 0;
  const int16_t ap0_out =
      diffuser_step(state->head_in, state->ap_tap[0], ap_coef, ap_neg, ap_fwd, &ap0_write);
  const int16_t ap1_out =
      diffuser_step(ap0_out, state->ap_tap[1], ap_coef, ap_neg, ap_fwd, &ap1_write);

  delay[(uint16_t)(base + 1u)] = ap0_write;
  state->ap_tap[0] = delay[state->ap_ptr[0]];
  delay[(uint16_t)(state->ap_ptr[0] + 1u)] = ap1_write;
  state->ap_tap[1] = delay[state->ap_ptr[1]];
  delay[(uint16_t)(state->ap_ptr[1] + 1u)] = state->ap_write[0];
  state->ap_tap[2] = delay[state->ap_ptr[2]];
  delay[(uint16_t)(state->ap_ptr[2] + 1u)] = state->ap_write[1];
  state->ap_tap[3] = delay[state->ap_ptr[3]];
  delay[(uint16_t)(state->ap_ptr[3] + 1u)] = state->head_write;

  /* The right A/D read is at the frame boundary, before the next left read. */
  int32_t in_p = h35k_mul16(in[1], in_r_gain);
  int32_t in_acc = h35k_sat_add32(in_p, in_p);
  in_p = h35k_mul16(state->in_l_prev, in_l_gain);
  in_acc = h35k_sat_add32(in_acc, in_p);
  in_acc = h35k_sat_add32(in_acc, in_p);
  const int16_t in_sum = h35k_q15_from_acc(in_acc, 0u);

  /* Input diffusers 2 and 3 run on this frame's fresh diffuser taps. */
  const int16_t ap2_out =
      diffuser_step(ap1_out, state->ap_tap[2], ap_coef, ap_neg, ap_fwd, &state->ap_write[0]);
  state->head_write =
      diffuser_step(ap2_out, state->ap_tap[3], ap_coef, ap_neg, ap_fwd, &state->ap_write[1]);

  /* Wet outputs (both channels have 2-frame latency through the output scaling stage). */
  const int16_t wet_l = state->out_l_prev;
  const int16_t wet_r = scale_output(state->mix_r_d1);
  state->mix_r_d1 = state->mix_r_prev;
  state->out_l_prev = scale_output(state->mix_l_prev);

  /* Feedback sum into diffuser head for next frame. */
  int32_t fb_p = h35k_mul16(state->fb_prev, feedback);
  int32_t fb_acc = h35k_acc_from_high(in_sum);
  fb_acc = h35k_sat_add32(fb_acc, fb_p);
  fb_acc = h35k_sat_add32(fb_acc, fb_p);
  state->head_in = h35k_q15_from_acc(fb_acc, 0u);
  state->fb_prev = fb_sample;

  state->mix_l_prev = next_mix_l;
  state->mix_r_prev = next_mix_r;
  state->fb_tap_prev = p->fb_tap;
  state->in_l_prev = in[0];

  out[0] = h35k_mix_sample(wet_l, in[0], p->mix_wet[0], p->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], p->mix_wet[1], p->mix_dry[1]);
}

void h35k_ultratap_state_init(h35k_ultratap_state *state, const h35k_ultratap_config *config) {
  memset(state, 0, sizeof *state);
  state->live = *config;
  state->fb_tap_prev = config->fb_tap;
  state->gain_b0_prev = config->gain_b[0];
  update_pointers(state, &state->live);
}

H35K_PROCESS_DEFINE(ultratap, ultratap_frame)
