#include "h35k_banddelay.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static int16_t svf_update_low(int16_t low, int16_t band, int16_t freq) {
  int32_t acc = h35k_acc_from_high(low);
  const int32_t p = h35k_mul16(freq, band);

  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t svf_finish_band(int16_t tap, int16_t low, int16_t band, int16_t freq,
                               int32_t q_prod) {
  int32_t acc = h35k_acc_from_high(tap);
  acc = h35k_sat_add32(acc, q_prod);
  acc = h35k_sat_add32(acc, q_prod);
  acc = h35k_sat_sub_high(acc, low);
  const int16_t high = h35k_q15_from_acc(acc, 0u);

  const int32_t f_prod = h35k_mul16(freq, high);
  acc = h35k_sat_add32(f_prod, f_prod);
  acc = h35k_sat_add_high(acc, band);
  return h35k_q15_from_acc(acc, 0u);
}

static void svf_step(int16_t tap, const h35k_banddelay_band *b, int16_t *low, int16_t *band) {
  const int16_t next_low = svf_update_low(*low, *band, b->freq);
  const int32_t q_prod = h35k_mul16(*band, b->q);

  *low = next_low;
  *band = svf_finish_band(tap, next_low, *band, b->freq, q_prod);
}

static void mix_bank(const int16_t band_out[4], const h35k_banddelay_band bands[4],
                     int16_t out[2]) {
  int32_t acc_l = 0;
  int32_t acc_r = 0;

  for (unsigned i = 0u; i < 4u; i++) {
    acc_l = h35k_mac(acc_l, bands[i].gain_l, band_out[i]);
    acc_r = h35k_mac(acc_r, bands[i].gain_r, band_out[i]);
  }
  out[0] = h35k_q15_from_acc(acc_l, 0u);
  out[1] = h35k_q15_from_acc(acc_r, 0u);
}

static int16_t scale_sum_x6(int16_t a, int16_t b) {
  int32_t acc = h35k_sat_add_high(h35k_acc_from_high(a), b);
  const int16_t sum = h35k_q15_from_acc(acc, 0u);

  for (unsigned i = 0u; i < 5u; i++) {
    acc = h35k_sat_add_high(acc, sum);
  }
  return h35k_q15_from_acc(acc, 0u);
}

/* The band filters' frame on one state set, in the effect's pipeline order. */
static inline __attribute__((always_inline)) void
banddelay_filter_run(const int16_t tap[H35K_BANDDELAY_BANDS],
                     const h35k_banddelay_band bands[H35K_BANDDELAY_BANDS],
                     int16_t svf_band[H35K_BANDDELAY_BANDS], int16_t svf_low[H35K_BANDDELAY_BANDS],
                     int16_t tap_prev[4], int32_t head_q_prod[2]) {
  svf_band[0] =
      svf_finish_band(tap_prev[0], svf_low[0], svf_band[0], bands[0].freq, head_q_prod[0]);
  tap_prev[0] = tap[0];
  for (unsigned i = 1u; i < 4u; i++) {
    svf_step(tap[i], &bands[i], &svf_low[i], &svf_band[i]);
  }

  svf_band[4] =
      svf_finish_band(tap_prev[1], svf_low[4], svf_band[4], bands[4].freq, head_q_prod[1]);
  tap_prev[1] = tap[4];
  svf_step(tap_prev[2], &bands[5], &svf_low[5], &svf_band[5]);
  tap_prev[2] = tap[5];
  svf_step(tap_prev[3], &bands[6], &svf_low[6], &svf_band[6]);
  tap_prev[3] = tap[6];
  svf_step(tap[7], &bands[7], &svf_low[7], &svf_band[7]);

  svf_low[0] = svf_update_low(svf_low[0], svf_band[0], bands[0].freq);
  head_q_prod[0] = h35k_mul16(svf_band[0], bands[0].q);
  svf_low[4] = svf_update_low(svf_low[4], svf_band[4], bands[4].freq);
  head_q_prod[1] = h35k_mul16(svf_band[4], bands[4].q);
}

static void banddelay_frame(h35k_banddelay_state *state, const h35k_banddelay_config *config,
                            const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  int16_t tap[H35K_BANDDELAY_BANDS];
  for (unsigned i = 0u; i < H35K_BANDDELAY_BANDS; i++) {
    tap[i] = state->delay[(uint16_t)(state->write_pos + config->band[i].delay)];
  }
  const int16_t fb_tap = state->delay[(uint16_t)(state->write_pos + config->feedback_delay)];

  const int16_t wet_l = state->wet_out[0];
  const int16_t wet_r = state->wet_out[1];

  int32_t fb_acc = h35k_acc_from_q15(state->in_prev, 14u);
  const int32_t fb_prod = h35k_mul16(state->fb_tap_prev, config->feedback);
  fb_acc = h35k_sat_add32(fb_acc, fb_prod);
  fb_acc = h35k_sat_add32(fb_acc, fb_prod);
  const int16_t delay_in = h35k_q15_from_acc(fb_acc, 0u);

  state->wet_out[0] = scale_sum_x6(state->bank2_out[0], state->bank1_out[0]);
  state->wet_out[1] = scale_sum_x6(state->bank2_out[1], state->bank1_out[1]);
  state->in_prev = in[0];
  state->fb_tap_prev = fb_tap;

  banddelay_filter_run(tap, config->band, state->svf_band, state->svf_low, state->tap_prev,
                       state->head_q_prod);
  mix_bank(&state->svf_band[0], &config->band[0], state->bank1_out);
  mix_bank(&state->svf_band[4], &config->band[4], state->bank2_out);

  state->write_pos = (uint16_t)(state->write_pos - 1u);
  state->delay[state->write_pos] = delay_in;

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_banddelay_state_init(h35k_banddelay_state *state, const h35k_banddelay_config *config) {
  (void)config;
  memset(state, 0, sizeof *state);
}

H35K_PROCESS_DEFINE(banddelay, banddelay_frame)
