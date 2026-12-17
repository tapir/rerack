#include "h35k_sweptreverb.h"

#include "h35k_align.h"
#include "h35k_digiplex_core.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

static void step_glide(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *p,
                       unsigned line) {
  const int32_t diff =
      h35k_sat_sub_high(h35k_acc_from_high(state->line_target[line]), state->line_cur[line]);

  if (diff > 0) {
    int32_t acc = h35k_acc_from_q15(state->line_cur[line], 15u);
    acc = h35k_sat_add_u16(acc, (uint16_t)state->line_frac[line]);
    acc = h35k_sat_add_shift(acc, p->rate[line], 0u);
    state->line_cur[line] = h35k_q15_from_acc(acc, 1u);
    state->line_frac[line] = (int16_t)((uint16_t)acc & 0x7FFFu);
  } else if (diff < 0) {
    int32_t acc = h35k_acc_from_q15(state->line_cur[line], 15u);
    acc = h35k_sat_add_u16(acc, (uint16_t)state->line_frac[line]);
    acc = h35k_sat_sub_shift(acc, p->rate[line], 0u);
    state->line_cur[line] = h35k_q15_from_acc(acc, 1u);
    state->line_frac[line] = (int16_t)((uint16_t)acc & 0x7FFFu);
  } else {
    int32_t acc = h35k_sat_abs32(h35k_mul16(state->rng_prev, p->depth[line]));
    acc = h35k_sat_add_shift(acc, p->base_delay[line], 15u);
    state->line_target[line] = h35k_q15_from_acc(acc, 1u);
  }
}

static void step_sweeps(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *p,
                        unsigned phase) {
  if (phase == 0u) {
    step_glide(state, p, 0u);
    step_glide(state, p, 3u);
    h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    state->rng_prev = state->rng_a;
  } else if (phase == 1u) {
    step_glide(state, p, 1u);
    step_glide(state, p, 4u);
    h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    state->rng_prev = state->rng_a;
  } else {
    step_glide(state, p, 2u);
    step_glide(state, p, 5u);
  }
}

static void sync_knobs(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *config) {
  if (memcmp(config->raw, state->live.raw, sizeof config->raw) == 0) {
    return;
  }
  for (unsigned k = 0u; k < H35K_SWEPTREVERB_KNOBS; k++) {
    if (config->raw[k] != state->live.raw[k]) {
      h35k_sweptreverb_apply_knob(&state->live, k, config->raw[k], state->line_target,
                                  state->line_cur);
    }
  }
}

static inline __attribute__((always_inline)) void
sweptreverb_run(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *config,
                const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  sync_knobs(state, config);
  if (state->tick_phase == 0u) {
    h35k_digiplex_design_sweep_tick(&state->live.sweep, 1, state->live.rate, state->live.base_delay,
                                    state->live.depth, state->line_target, state->line_cur);
  }
  state->tick_phase = (uint8_t)((state->tick_phase + 1u) % H35K_TICK_FRAMES);

  const unsigned phase = state->phase;
  const h35k_sweptreverb_config *p = &state->live;
  int16_t *delay = state->delay;

  /* Snapshot current line addresses, then advance write base and rebuild for next frame. */
  uint16_t w_addr[H35K_SWEPTREVERB_LINES];
  uint16_t r_addr[H35K_SWEPTREVERB_LINES];
  w_addr[0] = state->write_pos;
  for (unsigned i = 1u; i < H35K_SWEPTREVERB_LINES; i++) {
    w_addr[i] = state->write_addr[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    r_addr[i] = state->read_addr[i];
  }

  state->write_pos = (uint16_t)(state->write_pos - 1u);
  state->write_addr[0] = state->write_pos;
  state->read_addr[0] = (uint16_t)(state->write_pos + (uint16_t)state->line_cur[0]);
  for (unsigned i = 1u; i < H35K_SWEPTREVERB_LINES; i++) {
    const uint16_t w = (uint16_t)(state->write_pos + p->line_offset[i]);
    state->write_addr[i] = w;
    state->read_addr[i] = (uint16_t)(w + (uint16_t)state->line_cur[i]);
  }
  /* Step the two modulated lines assigned to this phase and latch incoming fractional positions. */
  const int16_t incoming_frac0 = state->pending_frac[0];
  const int16_t incoming_frac1 = state->pending_frac[1];
  step_sweeps(state, p, phase);
  if (phase == 0u) {
    state->pending_frac[0] = state->line_frac[2];
    state->pending_frac[1] = state->line_frac[5];
    state->filter_coef[1] = incoming_frac0;
    state->filter_coef[4] = incoming_frac1;
  } else if (phase == 1u) {
    state->pending_frac[0] = state->line_frac[0];
    state->pending_frac[1] = state->line_frac[3];
    state->filter_coef[2] = incoming_frac0;
    state->filter_coef[5] = incoming_frac1;
  } else {
    state->pending_frac[0] = state->line_frac[1];
    state->pending_frac[1] = state->line_frac[4];
    state->filter_coef[0] = incoming_frac0;
    state->filter_coef[3] = incoming_frac1;
  }

  /* Write the 6 tank inputs into the delay buffer, then compute next frame's 6x6 Hadamard tank. */
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    delay[w_addr[i]] = state->tank_in[i];
  }

  const int32_t drive = h35k_mul16(state->in_prev, p->input_gain);
  const int16_t f0 = state->tank_fb[0];
  const int16_t f1 = state->tank_fb[1];
  const int16_t f2 = state->tank_fb[2];
  const int16_t f3 = state->tank_fb[3];
  const int16_t f4 = state->tank_fb[4];
  const int16_t f5 = state->tank_fb[5];

  int32_t acc;
  acc = h35k_sat_sub_shift(drive, f0, 14u);
  acc = h35k_sat_add_shift(acc, f1, 14u);
  acc = h35k_sat_add_shift(acc, f2, 15u);
  acc = h35k_sat_add_shift(acc, f3, 15u);
  acc = h35k_sat_add_shift(acc, f4, 15u);
  acc = h35k_sat_add_shift(acc, f5, 15u);
  state->tank_in[0] = h35k_q15_from_acc(acc, 0u);

  acc = h35k_sat_sub_shift(drive, f0, 15u);
  acc = h35k_sat_add_shift(acc, f1, 15u);
  acc = h35k_sat_add_shift(acc, f2, 14u);
  acc = h35k_sat_add_shift(acc, f3, 14u);
  acc = h35k_sat_sub_shift(acc, f4, 15u);
  acc = h35k_sat_sub_shift(acc, f5, 15u);
  state->tank_in[1] = h35k_q15_from_acc(acc, 0u);

  acc = h35k_sat_add_shift(drive, f0, 14u);
  acc = h35k_sat_add_shift(acc, f1, 14u);
  acc = h35k_sat_add_shift(acc, f2, 15u);
  acc = h35k_sat_sub_shift(acc, f3, 15u);
  acc = h35k_sat_add_shift(acc, f4, 15u);
  acc = h35k_sat_sub_shift(acc, f5, 15u);
  state->tank_in[2] = h35k_q15_from_acc(acc, 0u);

  acc = h35k_sat_add_shift(drive, f0, 15u);
  acc = h35k_sat_add_shift(acc, f1, 15u);
  acc = h35k_sat_add_shift(acc, f2, 14u);
  acc = h35k_sat_sub_shift(acc, f3, 14u);
  acc = h35k_sat_sub_shift(acc, f4, 15u);
  acc = h35k_sat_add_shift(acc, f5, 15u);
  state->tank_in[3] = h35k_q15_from_acc(acc, 0u);

  acc = h35k_sat_add_shift(drive, f0, 15u);
  acc = h35k_sat_add_shift(acc, f1, 15u);
  acc = h35k_sat_sub_shift(acc, f2, 15u);
  acc = h35k_sat_add_shift(acc, f3, 15u);
  acc = h35k_sat_add_shift(acc, f4, 14u);
  acc = h35k_sat_sub_shift(acc, f5, 14u);
  state->tank_in[4] = h35k_q15_from_acc(acc, 0u);

  acc = h35k_sat_add_shift(drive, f0, 15u);
  acc = h35k_sat_sub_shift(acc, f1, 15u);
  acc = h35k_sat_add_shift(acc, f2, 15u);
  acc = h35k_sat_add_shift(acc, f3, 15u);
  acc = h35k_sat_sub_shift(acc, f4, 14u);
  acc = h35k_sat_sub_shift(acc, f5, 14u);
  state->tank_in[5] = h35k_q15_from_acc(acc, 0u);

  state->in_prev = in[0];

  /* Read adjacent delay taps, scale feedback paths, and interpolate all 6 lines. */
  const int16_t scaled2 =
      h35k_q15_from_acc(h35k_mul16(state->fb_gain_active, state->filter_out[2]), 1u);
  const int16_t scaled3 =
      h35k_q15_from_acc(h35k_mul16(state->fb_gain_active, state->filter_out[3]), 1u);
  const int16_t scaled4 =
      h35k_q15_from_acc(h35k_mul16(state->fb_gain_active, state->filter_out[4]), 1u);
  const int16_t scaled5 =
      h35k_q15_from_acc(h35k_mul16(state->fb_gain_active, state->filter_out[5]), 1u);

  const int16_t tap_b[H35K_SWEPTREVERB_LINES] = {
      delay[r_addr[0]],
      delay[(uint16_t)(r_addr[1] + 1u)],
      delay[(uint16_t)(r_addr[2] + 1u)],
      delay[(uint16_t)(r_addr[3] + 1u)],
      delay[(uint16_t)(r_addr[4] + 1u)],
      delay[(uint16_t)(r_addr[5] + 1u)],
  };
  const int16_t tap_a[H35K_SWEPTREVERB_LINES] = {
      delay[(uint16_t)(r_addr[0] + 1u)], delay[(uint16_t)(r_addr[1] + 2u)],
      delay[(uint16_t)(r_addr[2] + 2u)], delay[(uint16_t)(r_addr[3] + 2u)],
      delay[(uint16_t)(r_addr[4] + 2u)], delay[(uint16_t)(r_addr[5] + 2u)],
  };
  state->filter_out[1] = h35k_crossfade(state->filter_coef[1], tap_a[1], tap_b[1]);
  state->filter_out[2] = h35k_crossfade(state->filter_coef[2], tap_a[2], tap_b[2]);
  state->filter_out[4] = h35k_crossfade(state->filter_coef[4], tap_a[4], tap_b[4]);
  state->filter_out[5] = h35k_crossfade(state->filter_coef[5], tap_a[5], tap_b[5]);
  const int16_t wet_r = state->filter_out[0];
  const int16_t wet_l = state->filter_out[1];
  state->filter_out[0] = h35k_crossfade(state->filter_coef[0], tap_a[0], tap_b[0]);
  if (phase != 2u) {
    state->fb_gain_active = p->feedback_gain;
  }
  state->filter_out[3] = h35k_crossfade(state->filter_coef[3], tap_a[3], tap_b[3]);

  state->tank_fb[0] = h35k_q15_from_acc(h35k_mul16(p->feedback_gain, state->out_prev[0]), 1u);
  state->tank_fb[1] = h35k_q15_from_acc(h35k_mul16(p->feedback_gain, state->out_prev[1]), 1u);
  state->tank_fb[2] = scaled2;
  state->tank_fb[3] = scaled3;
  state->tank_fb[4] = scaled4;
  state->tank_fb[5] = scaled5;
  state->out_prev[0] = wet_r;
  state->out_prev[1] = wet_l;

  state->phase = (uint8_t)((phase + 1u) % 3u);

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

static void sweptreverb_frame(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *config,
                              const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  sweptreverb_run(state, config, in, out);
}

void h35k_sweptreverb_state_init(h35k_sweptreverb_state *state,
                                 const h35k_sweptreverb_config *config) {
  memset(state, 0, sizeof *state);
  state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
  state->live = *config;
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    state->line_cur[i] = config->init_current[i];
    state->line_target[i] = config->target[i];
  }
}

H35K_PROCESS_DEFINE(sweptreverb, sweptreverb_frame)

typedef struct {
  h35k_sweptreverb_state *state;
  const h35k_sweptreverb_config *config;
} sweep_context;

static void sweep_rest(const void *context) {
  const sweep_context *c = context;
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    c->state->line_cur[i] = c->config->init_current[i];
    c->state->line_target[i] = c->config->target[i];
    c->state->line_frac[i] = 0;
  }
  c->state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  c->state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
  c->state->rng_prev = 0;
}

static void sweep_anchor(const void *context, uint64_t cycles) {
  const sweep_context *c = context;
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    c->state->line_cur[i] = c->config->base_delay[i];
    c->state->line_target[i] = c->config->base_delay[i];
    c->state->line_frac[i] = 0;
  }
  c->state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  c->state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
  h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, 2u * cycles);
  c->state->rng_prev = c->state->rng_a;
}

static void sweep_frame(const void *context, unsigned phase) {
  const sweep_context *c = context;
  step_sweeps(c->state, c->config, phase);
}

static uint64_t sweep_skip(const void *context, uint64_t cycles) {
  const sweep_context *c = context;
  unsigned ups = 0u;
  const uint64_t taken = h35k_digiplex_core_glide_skip(
      c->state->line_cur, c->state->line_frac, c->state->line_target, c->config->rate,
      c->config->depth, c->config->base_delay, 0, 0u, cycles, &ups);
  if (taken != 0u) {
    h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, 2u * taken);
    c->state->rng_prev = c->state->rng_a;
  }
  return taken;
}

static void sweep_idle(const void *context, uint64_t cycles, unsigned frames) {
  const sweep_context *c = context;
  h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, 2u * cycles + frames);
  c->state->rng_prev = c->state->rng_a;
}

void h35k_sweptreverb_align(h35k_sweptreverb_state *state, const h35k_sweptreverb_config *config,
                            double seconds) {
  static const h35k_digiplex_core_sweeper sweeper = {sweep_rest, sweep_anchor, sweep_frame,
                                                     sweep_skip, sweep_idle};
  sweep_context context = {state, config};
  const uint64_t frames = h35k_align_frames(seconds);

  h35k_digiplex_core_sweep(&sweeper, &context, frames);
  state->phase = (uint8_t)(frames % 3u);
  state->tick_phase = (uint8_t)(frames % H35K_TICK_FRAMES);
}
