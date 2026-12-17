#include "h35k_multishift.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum { DEGLITCH_SCALE = 0x0BB0, DEGLITCH_MAX_DEC = 1024 };

static int16_t dot32(const int16_t x[32], const int16_t y[32]) {
  int32_t acc = 0;
  for (unsigned k = 0; k < 32u; k++) {
    acc = h35k_mac(acc, y[k], x[k]);
  }
  return h35k_q15_from_acc(acc, 1u);
}

static void correlate_pass(const int16_t *samples, int16_t *lags_out, int16_t count, int16_t first,
                           int16_t span) {
  const int16_t span_blocks = (int16_t)(span >> 2);
  const unsigned iters = (unsigned)(uint16_t)count & 0x01FFu;
  const unsigned n = iters == 0u ? 512u : iters;

  for (int16_t block = 0; block < span_blocks || block <= 32; block = (int16_t)(block + 32)) {
    const int16_t *x = samples + block;
    const int16_t *y = x + first;
    for (unsigned lag = 0u; lag < n; lag++) {
      int16_t val = dot32(x, y + lag);
      if (block != 0) {
        val = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(lags_out[lag]), val), 0u);
      }
      lags_out[lag] = val;
    }
  }
}

static int16_t find_splice_n(const int16_t *decimated, unsigned filled, int16_t splice,
                             int16_t shortest) {
  int16_t span = (int16_t)((splice >> 2) & ~0x1F);
  span = (int16_t)(span + 0x20);
  const unsigned total = (unsigned)(uint16_t)h35k_q15_from_acc(
      h35k_sat_add_shift(h35k_acc_from_q15(splice, 14u), span, 14u), 0u);

  int16_t work[DEGLITCH_MAX_DEC];
  memset(work, 0, sizeof work);
  for (unsigned i = 0u; i < filled && i < DEGLITCH_MAX_DEC; i++) {
    work[i] = decimated[i];
  }

  int16_t low = 0x7FFF;
  int16_t high = INT16_MIN;
  for (unsigned i = 0u; i < total; i++) {
    const int16_t x = work[i];
    if (h35k_sat_sub_high(h35k_acc_from_high(x), low) <= 0) {
      low = x;
    } else if (h35k_sat_sub_high(h35k_acc_from_high(x), high) >= 0) {
      high = x;
    }
  }
  const int16_t middle =
      h35k_q15_from_acc(h35k_sat_add_shift(h35k_acc_from_q15(high, 15u), low, 15u), 0u);
  const int16_t half =
      h35k_q15_from_acc(h35k_sat_sub_shift(h35k_acc_from_q15(high, 15u), low, 15u), 0u);
  int16_t gain;
  if (half == 0) {
    gain = 0x7FFF;
  } else {
    int32_t acc = 0x3FFF;
    for (unsigned i = 0u; i < 16u; i++) {
      acc = h35k_div_step(acc, half);
    }
    gain = h35k_low16(acc);
    if (gain == 0) {
      gain = 1;
    }
  }

  /* Center and scale every word through the exact normalized tail. */
  for (unsigned i = 0u; i < DEGLITCH_MAX_DEC; i++) {
    int16_t x = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(work[i]), middle), 0u);
    x = h35k_low16(h35k_mul16(x, gain));
    work[i] = h35k_q15_from_acc(h35k_mul16(x, DEGLITCH_SCALE), 1u);
    const int32_t rem = h35k_sat_sub_shift(
        h35k_sat_sub_shift(h35k_sat_sub_shift(h35k_acc_from_high((int16_t)(i + 1u)), splice, 14u),
                           span, 14u),
        0x7FFF, 4u);
    if (rem >= 0) {
      break;
    }
  }

  /* Correlate lags [shortest/4 .. splice/4). */
  const int16_t first_lag = (int16_t)(shortest >> 2);
  const int16_t lag_count =
      h35k_q15_from_acc(h35k_sat_sub_shift(h35k_acc_from_q15(splice, 14u), shortest, 14u), 0u);
  int16_t lags[512];
  memset(lags, 0, sizeof lags);
  if (lag_count > 0) {
    correlate_pass(work, lags, lag_count, first_lag, span);
  }

  /* Argmax >= 0, ties to the later lag. */
  int16_t peak = 0;
  int16_t best = splice;
  for (int16_t i = 0; i < lag_count; i++) {
    if (h35k_sat_sub_high(h35k_acc_from_high(lags[i]), peak) >= 0) {
      peak = lags[i];
      best = (int16_t)((int32_t)(i << 2) + shortest);
    }
  }
  return best;
}

static int16_t avg4(const int16_t *delay, uint16_t base) {
  int32_t acc = h35k_acc_from_q15(delay[base], 14u);
  acc = h35k_sat_add_shift(acc, delay[(uint16_t)(base + 1u)], 14u);
  acc = h35k_sat_add_shift(acc, delay[(uint16_t)(base + 2u)], 14u);
  acc = h35k_sat_add_shift(acc, delay[(uint16_t)(base + 3u)], 14u);
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t decimate_and_search(const int16_t *delay, uint16_t write_pos, int16_t window_low,
                                   int16_t window_high, int hit_low, int16_t splice,
                                   int16_t shortest) {
  int16_t span = (int16_t)((splice >> 2) & ~0x1F);
  span = (int16_t)(span + 0x20);
  const unsigned total = (unsigned)(uint16_t)h35k_q15_from_acc(
      h35k_sat_add_shift(h35k_acc_from_q15(splice, 14u), span, 14u), 0u);
  const unsigned blocks = (total + 3u) / 4u;
  int16_t dec[DEGLITCH_MAX_DEC];
  memset(dec, 0, sizeof dec);

  int backward = 0;
  uint16_t addr;
  if (hit_low != 0 && (uint16_t)window_low >= (uint16_t)span) {
    backward = 1;
    addr = (uint16_t)(write_pos - (uint16_t)(window_low - span) - 16u);
  } else if (hit_low == 0) {
    addr = (uint16_t)(write_pos - (uint16_t)window_high);
  } else {
    addr = (uint16_t)(write_pos - (uint16_t)(total * 4u));
  }

  for (unsigned b = 0u; b < blocks; b++) {
    const int16_t a0 = avg4(delay, addr);
    const int16_t a1 = avg4(delay, (uint16_t)(addr + 4u));
    const int16_t a2 = avg4(delay, (uint16_t)(addr + 8u));
    const int16_t a3 = avg4(delay, (uint16_t)(addr + 12u));
    const unsigned pos = 4u * b;
    if (backward != 0) {
      if (pos < DEGLITCH_MAX_DEC) {
        dec[pos] = a3;
      }
      if (pos + 1u < DEGLITCH_MAX_DEC) {
        dec[pos + 1u] = a2;
      }
      if (pos + 2u < DEGLITCH_MAX_DEC) {
        dec[pos + 2u] = a1;
      }
      if (pos + 3u < DEGLITCH_MAX_DEC) {
        dec[pos + 3u] = a0;
      }
      addr = (uint16_t)(addr - 16u);
    } else {
      if (pos < DEGLITCH_MAX_DEC) {
        dec[pos] = a0;
      }
      if (pos + 1u < DEGLITCH_MAX_DEC) {
        dec[pos + 1u] = a1;
      }
      if (pos + 2u < DEGLITCH_MAX_DEC) {
        dec[pos + 2u] = a2;
      }
      if (pos + 3u < DEGLITCH_MAX_DEC) {
        dec[pos + 3u] = a3;
      }
      addr = (uint16_t)(addr + 16u);
    }
  }
  return find_splice_n(dec, blocks * 4u, splice, shortest);
}

static int16_t output_mix(const int16_t bus[4], const int16_t gain[4]) {
  int32_t acc = 0;
  for (unsigned i = 0u; i < 4u; i++) {
    acc = h35k_mac(acc, bus[i], gain[i]);
  }
  return h35k_q15_from_acc(h35k_sat_add_high(acc, h35k_q15_from_acc(acc, 0u)), 0u);
}

static int16_t feedback_sum(int16_t dry_in, const int16_t bus[4], const uint8_t src[2],
                            const int16_t gain[2]) {
  int32_t acc = h35k_acc_from_high(dry_in);
  for (unsigned i = 0u; i < 2u; i++) {
    const int32_t p = h35k_mul16(bus[src[i] & 3u], gain[i]);
    acc = h35k_sat_add32(acc, p);
    acc = h35k_sat_add32(acc, p);
  }
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t pitch_interp(int16_t frac, int16_t s0, int16_t s1) {
  int32_t acc = h35k_msub(h35k_mul16(frac, s0), frac, s1);
  acc = h35k_sat_add_shift(acc, s1, 15u);
  return h35k_q15_from_acc(acc, 1u);
}

static int16_t pitch_xfade(int16_t frac, int16_t xfade, const int16_t cur[2],
                           const int16_t old[2]) {
  int32_t acc = h35k_acc_from_q15(cur[1], 15u);
  acc = h35k_msub(acc, frac, cur[1]);
  acc = h35k_mac(acc, frac, cur[0]);
  const int16_t v_new = h35k_q15_from_acc(acc, 1u);

  acc = h35k_acc_from_q15(old[1], 15u);
  acc = h35k_msub(acc, frac, old[1]);
  acc = h35k_mac(acc, frac, old[0]);
  const int16_t v_old = h35k_q15_from_acc(acc, 1u);

  acc = h35k_msub(acc, xfade, v_old);
  acc = h35k_mac(acc, xfade, v_new);
  return h35k_q15_from_acc(acc, 1u);
}

static void sync_knobs(h35k_multishift_state *state, const h35k_multishift_config *config) {
  if (memcmp(config->raw, state->live.raw, sizeof config->raw) == 0) {
    return;
  }
  for (unsigned k = 0u; k < H35K_MULTISHIFT_KNOBS; k++) {
    if (config->raw[k] != state->live.raw[k]) {
      h35k_multishift_apply_knob(&state->live, k, config->raw[k]);
    }
  }
}

static void tick_timers(h35k_multishift_state *state) {
  for (unsigned s = 0u; s < H35K_CHANNELS; s++) {
    h35k_multishift_side_params *sp = &state->live.side[s];
    if (sp->timer_pending == 0u) {
      continue;
    }
    if (sp->timer_count > 1) {
      sp->timer_count--;
    } else {
      sp->timer_pending = 0u;
      sp->xfade_step = sp->xfade_step_base;
    }
  }
}

/* One pitch voice: its output from the words at its two taps, then its tap,
 * splice and crossfade moved on. */
static inline __attribute__((always_inline)) int16_t voice_step(
    uint16_t *tap_ptr, uint16_t *old_ptr, int16_t *tap_dist, int16_t *tap_frac, int16_t *xfade_pos,
    int16_t *splice_jump, uint8_t *steady, const h35k_multishift_side_params *sp,
    const int16_t *delay, const int16_t cur[2], const int16_t old[2], uint16_t next_write) {
  const int16_t pitch_out = *steady != 0u ? pitch_interp(*tap_frac, cur[0], cur[1])
                                          : pitch_xfade(*tap_frac, *xfade_pos, cur, old);

  int32_t tap_acc = h35k_sat_add_shift((int32_t)(uint16_t)*tap_frac, sp->rate, 4u);
  tap_acc = h35k_sat_add_shift(tap_acc, *tap_dist, 15u);
  *tap_dist = h35k_q15_from_acc(tap_acc, 1u);
  *tap_frac = (int16_t)((uint16_t)tap_acc & 0x7FFFu);

  if (*steady != 0u) {
    const int32_t diff_lo =
        h35k_sat_sub_u16((int32_t)(uint16_t)*tap_dist, (uint16_t)sp->window_low);
    const int32_t diff_hi =
        h35k_sat_sub_u16((int32_t)(uint16_t)*tap_dist, (uint16_t)sp->window_high);
    if (diff_lo <= 0 || diff_hi >= 0) {
      int16_t splice_len = sp->splice_samples;
      if (sp->deglitch != 0u && splice_len <= H35K_MULTISHIFT_SPLICE_LIMIT) {
        splice_len = decimate_and_search(delay, (uint16_t)(next_write - 1u), sp->window_low,
                                         sp->window_high, diff_lo <= 0, splice_len, sp->shortest);
      }
      const int16_t mag = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(splice_len)), 0u);
      *splice_jump = diff_lo <= 0 ? h35k_q15_from_acc(h35k_sat_sub_high(0, mag), 0u) : mag;
      *xfade_pos = 0;
      *tap_dist = (int16_t)((uint16_t)*tap_dist - (uint16_t)*splice_jump);
      *steady = 0u;
    }
    *tap_ptr = (uint16_t)(next_write - (uint16_t)*tap_dist);
    *old_ptr = (uint16_t)(*tap_ptr - (uint16_t)*splice_jump);
  } else {
    *tap_ptr = (uint16_t)(next_write - (uint16_t)*tap_dist);
    *old_ptr = (uint16_t)(*tap_ptr - (uint16_t)*splice_jump);
    const int32_t sum = (int32_t)*xfade_pos + sp->xfade_step;
    *xfade_pos =
        h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(*xfade_pos), sp->xfade_step), 0u);
    *steady = (sum > INT16_MAX || sum < INT16_MIN) ? 1u : 0u;
  }
  return pitch_out;
}

static inline __attribute__((always_inline)) void
side_step(h35k_multishift_state *state, const h35k_multishift_side_params *sp, unsigned s,
          int16_t dry_in, const int16_t bus[4], const int16_t cur[2], const int16_t old[2],
          uint16_t next_write) {
  state->fb_write[s] = feedback_sum(dry_in, bus, sp->fb_src, sp->fb_gain);
  state->pitch_out[s] =
      voice_step(&state->tap_ptr[s], &state->old_ptr[s], &state->tap_dist[s], &state->tap_frac[s],
                 &state->xfade_pos[s], &state->splice_jump[s], &state->steady[s], sp, state->delay,
                 cur, old, next_write);
  state->write_pos[s] = next_write;
  state->delay_ptr[s] = (uint16_t)(next_write - sp->fixed_delay);
}

static void multishift_sync(h35k_multishift_state *state, const h35k_multishift_config *config) {
  sync_knobs(state, config);
  if (state->tick_phase == 0u) {
    tick_timers(state);
  }
  state->tick_phase = (uint8_t)((state->tick_phase + 1u) % H35K_TICK_FRAMES);
}

static void multishift_frame(h35k_multishift_state *state, const h35k_multishift_config *config,
                             const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  const h35k_multishift_config *params = &state->live;
  multishift_sync(state, config);

  const int16_t wet_l = state->wet_out[0];
  const int16_t wet_r = state->wet_out[1];
  int16_t *delay = state->delay;

  const uint16_t prev_write_l = state->write_pos[0];
  const uint16_t prev_write_r = state->write_pos[1];
  delay[prev_write_l] = state->fb_write[0];
  const int16_t fixed_l = delay[state->delay_ptr[0]];
  const int16_t l_cur[2] = {
      delay[state->tap_ptr[0]],
      delay[(uint16_t)(state->tap_ptr[0] + 1u)],
  };
  const int16_t l_old[2] = {
      delay[state->old_ptr[0]],
      delay[(uint16_t)(state->old_ptr[0] + 1u)],
  };

  /* Right output mix uses previous fixed_r; steady left output mix also uses previous fixed_r. */
  const int16_t bus_early[4] = {
      state->pitch_out[0],
      state->pitch_out[1],
      fixed_l,
      state->fixed_out[1],
  };
  state->wet_out[1] = output_mix(bus_early, params->side[1].mix_gain);
  if (state->steady[0] != 0u) {
    state->wet_out[0] = output_mix(bus_early, params->side[0].mix_gain);
  }

  delay[prev_write_r] = state->fb_write[1];
  const int16_t fixed_r = delay[state->delay_ptr[1]];
  const int16_t r_cur[2] = {
      delay[state->tap_ptr[1]],
      delay[(uint16_t)(state->tap_ptr[1] + 1u)],
  };
  const int16_t r_old[2] = {
      delay[state->old_ptr[1]],
      delay[(uint16_t)(state->old_ptr[1] + 1u)],
  };

  const int16_t bus_late[4] = {
      state->pitch_out[0],
      state->pitch_out[1],
      fixed_l,
      fixed_r,
  };
  if (state->steady[0] == 0u) {
    state->wet_out[0] = output_mix(bus_late, params->side[0].mix_gain);
  }

  /* Feedback sources use {L pitch, L delay, R pitch, R delay} (indices 0..3). */
  const int16_t fb_bus[4] = {
      state->pitch_out[0],
      fixed_l,
      state->pitch_out[1],
      fixed_r,
  };
  state->fixed_out[0] = fixed_l;
  state->fixed_out[1] = fixed_r;

  const uint16_t next_write_l = (uint16_t)(prev_write_l + 1u);
  const uint16_t next_write_r = (uint16_t)(prev_write_l + 0x8000u);

  side_step(state, &params->side[0], 0u, state->in_l_prev, fb_bus, l_cur, l_old, next_write_l);
  state->in_l_prev = in[0];
  side_step(state, &params->side[1], 1u, in[1], fb_bus, r_cur, r_old, next_write_r);
  out[0] = h35k_mix_sample(wet_l, in[0], params->mix_wet[0], params->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], params->mix_wet[1], params->mix_dry[1]);
}

void h35k_multishift_state_init(h35k_multishift_state *state,
                                const h35k_multishift_config *config) {
  memset(state, 0, sizeof *state);
  state->live = *config;
  state->tap_dist[0] = config->side[0].window_high;
  state->tap_dist[1] = config->side[1].window_high;
}

H35K_PROCESS_DEFINE(multishift, multishift_frame)
