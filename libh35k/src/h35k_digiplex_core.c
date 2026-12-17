#include "h35k_digiplex_core.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"

#include <string.h>

/* The lines whose upward glide steps the random words: 0 and 3 in a cycle's first
 * frame, 1 and 4 in its second. */
enum { RNG_LINES = 0x1B, PRIME_FRAMES = 3 };

static int16_t mix_three(int16_t base, const int16_t tap[3], const int16_t gain[3]) {
  int32_t acc = h35k_acc_from_high(base);

  for (unsigned i = 0u; i < 3u; i++) {
    const int32_t p = h35k_mul16(tap[i], gain[i]);
    acc = h35k_sat_add32(acc, p);
    acc = h35k_sat_add32(acc, p);
  }
  return h35k_q15_from_acc(acc, 0u);
}

static inline __attribute__((always_inline)) void
write_bank_inputs(int16_t out_w[3], const int16_t tap[3], const int16_t fb[3], int16_t dry_in,
                  uint8_t repeat_hold) {
  if (repeat_hold != 0u) {
    out_w[0] = tap[0];
    out_w[1] = tap[1];
    out_w[2] = tap[2];
    return;
  }
  for (unsigned i = 0u; i < 3u; i++) {
    const int32_t p = h35k_mul16(tap[i], fb[i]);
    int32_t acc = h35k_acc_from_high(dry_in);
    acc = h35k_sat_add32(acc, p);
    acc = h35k_sat_add32(acc, p);
    out_w[i] = h35k_q15_from_acc(acc, 0u);
  }
}

void h35k_digiplex_core_step_rng(int16_t *rng_a, int16_t *rng_b) {
  const int32_t a = h35k_sat_add_shift((int32_t)(uint16_t)*rng_a, *rng_b, 0u);
  *rng_b = h35k_low16(a);
  *rng_a = h35k_low16(h35k_sat_add_shift(a, *rng_a, 0u));
}

void h35k_digiplex_core_jump_rng(int16_t *rng_a, int16_t *rng_b, uint64_t steps) {
  uint16_t first = (uint16_t)*rng_b;
  uint16_t second = (uint16_t)*rng_a;
  h35k_align_fibonacci(&first, &second, steps);
  *rng_b = h35k_s16(first);
  *rng_a = h35k_s16(second);
}

static int step_glide(h35k_digiplex_core_state *state, const h35k_digiplex_core_params *params,
                      unsigned line, int16_t rng_word) {
  const int32_t diff = h35k_sat_sub_u16((int32_t)(uint16_t)state->line_target[line],
                                        (uint16_t)state->line_cur[line]);

  if (diff > 0) {
    int32_t acc = h35k_acc_from_q15(state->line_cur[line], 15u);
    acc = h35k_sat_add_u16(acc, (uint16_t)state->line_frac[line]);
    acc = h35k_sat_add_shift(acc, params->rate[line], 0u);
    state->line_cur[line] = h35k_q15_from_acc(acc, 1u);
    state->line_frac[line] = (int16_t)((uint16_t)acc & 0x7FFFu);
    return 1;
  }
  if (diff < 0) {
    int32_t acc = h35k_acc_from_q15(state->line_cur[line], 15u);
    acc = h35k_sat_add_u16(acc, (uint16_t)state->line_frac[line]);
    acc = h35k_sat_sub_shift(acc, params->rate[line], 0u);
    state->line_cur[line] = h35k_q15_from_acc(acc, 1u);
    state->line_frac[line] = (int16_t)((uint16_t)acc & 0x7FFFu);
    return 0;
  }
  state->line_frac[line] = 0;
  int32_t acc = h35k_sat_abs32(h35k_mul16(rng_word, params->depth[line]));
  acc = h35k_sat_add_shift(acc, params->base_delay[line], 15u);
  state->line_target[line] = h35k_q15_from_acc(acc, 1u);
  return 0;
}

static void step_sweeps(h35k_digiplex_core_state *state, const h35k_digiplex_core_params *params,
                        unsigned phase) {
  if (phase == 0u) {
    if (step_glide(state, params, 0u, state->rng_a) != 0) {
      h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    }
    if (step_glide(state, params, 3u, state->rng_b) != 0) {
      h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    }
    h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
  } else if (phase == 1u) {
    if (step_glide(state, params, 1u, state->rng_a) != 0) {
      h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    }
    if (step_glide(state, params, 4u, state->rng_b) != 0) {
      h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
    }
    h35k_digiplex_core_step_rng(&state->rng_a, &state->rng_b);
  } else {
    (void)step_glide(state, params, 2u, state->rng_a);
    (void)step_glide(state, params, 5u, state->rng_a);
  }
}

static void compute_addresses(h35k_digiplex_core_state *state,
                              const h35k_digiplex_core_params *params) {
  const uint16_t base = state->write_pos;

  state->write_addr[0] = base;
  state->read_addr[0] = (uint16_t)(base + (uint16_t)state->line_cur[0]);
  for (unsigned i = 1u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    const uint16_t w = (uint16_t)(base + params->line_offset[i]);
    state->write_addr[i] = w;
    state->read_addr[i] = (uint16_t)(w + (uint16_t)state->line_cur[i]);
  }
  state->write_pos = (uint16_t)(base - 1u);
}

static inline __attribute__((always_inline)) void
digiplex_frame(h35k_digiplex_core_state *state, const h35k_digiplex_core_params *params,
               const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  const unsigned phase = state->phase;

  /* Snapshot current line addresses and fractional positions before updating for next frame. */
  uint16_t w_addr[H35K_DIGIPLEX_CORE_LINES];
  uint16_t r_addr[H35K_DIGIPLEX_CORE_LINES];
  w_addr[0] = state->write_pos;
  for (unsigned i = 1u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    w_addr[i] = state->write_addr[i];
  }
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    r_addr[i] = state->read_addr[i];
  }

  const unsigned frac_idx1 = (phase + 1u) % 3u;
  const int16_t next_frac1 = state->line_frac[frac_idx1];
  const int16_t next_frac2 = state->line_frac[3u + frac_idx1];

  compute_addresses(state, params);

  step_sweeps(state, params, phase);

  int16_t *delay = state->delay;
  delay[w_addr[3]] = state->bank2_write[0];
  delay[w_addr[4]] = state->bank2_write[1];
  delay[w_addr[5]] = state->bank2_write[2];

  const int16_t b2_prev[3] = {
      delay[r_addr[3]],
      delay[(uint16_t)(r_addr[4] + 1u)],
      delay[(uint16_t)(r_addr[5] + 1u)],
  };
  const int16_t b2_cur[3] = {
      delay[(uint16_t)(r_addr[3] + 1u)],
      delay[(uint16_t)(r_addr[4] + 2u)],
      delay[(uint16_t)(r_addr[5] + 2u)],
  };

  const unsigned slot = 2u - phase;
  state->bank2_frac[slot] = next_frac2;
  const int16_t b2_tap[3] = {
      h35k_crossfade(state->bank2_frac[0], b2_cur[0], b2_prev[0]),
      h35k_crossfade(state->bank2_frac[2], b2_cur[1], b2_prev[1]),
      h35k_crossfade(state->bank2_frac[1], b2_cur[2], b2_prev[2]),
  };

  const int16_t next_b2_r = mix_three(0, b2_tap, &params->gain_r[3]);
  const int16_t next_b2_l = mix_three(0, b2_tap, &params->gain_l[3]);
  write_bank_inputs(state->bank2_write, b2_tap, &params->feedback[3], state->bank2_in_prev,
                    state->repeat_hold);
  state->bank2_in_prev = params->input_mono != 0 ? in[0] : in[1];

  /* Bank 1 (lines 0..2): tap interpolation, stereo output mix, delay I/O, feedback write. */
  const int16_t b1_tap[3] = {
      h35k_crossfade(state->bank1_frac[0], state->bank1_tap_cur[0], state->bank1_tap_prev[0]),
      h35k_crossfade(state->bank1_frac[2], state->bank1_tap_cur[1], state->bank1_tap_prev[1]),
      h35k_crossfade(state->bank1_frac[1], state->bank1_tap_cur[2], state->bank1_tap_prev[2]),
  };

  out[1] = mix_three(state->bank2_mix[0], b1_tap, &params->gain_r[0]);
  out[0] = mix_three(state->bank2_mix[1], b1_tap, &params->gain_l[0]);

  delay[w_addr[0]] = state->bank1_write[0];
  delay[w_addr[1]] = state->bank1_write[1];
  delay[w_addr[2]] = state->bank1_write[2];

  state->bank1_tap_prev[0] = delay[r_addr[0]];
  state->bank1_tap_cur[0] = delay[(uint16_t)(r_addr[0] + 1u)];
  state->bank1_tap_prev[1] = delay[(uint16_t)(r_addr[1] + 1u)];
  state->bank1_tap_cur[1] = delay[(uint16_t)(r_addr[1] + 2u)];
  state->bank1_tap_prev[2] = delay[(uint16_t)(r_addr[2] + 1u)];
  state->bank1_tap_cur[2] = delay[(uint16_t)(r_addr[2] + 2u)];

  write_bank_inputs(state->bank1_write, b1_tap, &params->feedback[0], state->in_l_prev,
                    state->repeat_hold);
  state->bank1_frac[slot] = next_frac1;
  state->bank2_mix[0] = next_b2_r;
  state->bank2_mix[1] = next_b2_l;
  state->in_l_prev = in[0];

  if (phase == 2u) {
    state->repeat_hold = params->repeat_flag == 0 ? 1u : 0u;
  }
  state->phase = (uint8_t)((phase + 1u) % 3u);
}

void h35k_digiplex_core_process_frame(h35k_digiplex_core_state *state,
                                      const h35k_digiplex_core_params *params,
                                      const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  digiplex_frame(state, params, in, out);
}

int h35k_digiplex_core_send_delay(h35k_digiplex_core_state *state,
                                  h35k_digiplex_core_params *params, unsigned line, int16_t word,
                                  int16_t glide_rate, int glide_off) {
  params->base_delay[line] = word;
  params->target[line] = word;
  state->line_target[line] = word;
  if (glide_off != 0) {
    state->line_cur[line] = word;
    return 0;
  }
  params->rate[line] = glide_rate;
  params->depth[line] = 0;
  return 1;
}

uint64_t h35k_digiplex_core_glide_skip(int16_t cur[6], int16_t frac[6], const int16_t target[6],
                                       const int16_t rate[6], const int16_t depth[6],
                                       const int16_t base[6], int retarget_clears_frac,
                                       unsigned rng_lines, uint64_t cycles, unsigned *rng_ups) {
  uint64_t taken = cycles;
  unsigned ups = 0u;

  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    if (cur[i] == target[i]) {
      if (depth[i] != 0 || target[i] != base[i] || (retarget_clears_frac != 0 && frac[i] != 0)) {
        return 0u;
      }
      continue;
    }
    const int rising = target[i] > cur[i];
    if (rising && ((rng_lines >> i) & 1u) != 0u) {
      ups++;
    }
    if (rate[i] == 0) {
      continue;
    }
    /* A step moves a line less than a word, so it lands on its target's word. */
    const uint32_t step = (uint32_t)(int32_t)rate[i];
    const uint32_t at = (uint32_t)(int32_t)cur[i] * 32768u + (uint32_t)(int32_t)frac[i];
    const uint32_t goal = (uint32_t)(int32_t)target[i] * 32768u;
    const uint32_t steps =
        rising ? (goal - at + step - 1u) / step : (at - goal - 32768u) / step + 1u;
    taken = steps < taken ? steps : taken;
  }
  *rng_ups = ups;
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    if (cur[i] != target[i] && rate[i] != 0) {
      const int64_t distance = (int64_t)taken * rate[i];
      const int64_t moved =
          (int64_t)cur[i] * 32768 + frac[i] + (target[i] > cur[i] ? distance : -distance);
      cur[i] = (int16_t)h35k_asr64(moved, 15u);
      frac[i] = (int16_t)(moved & 0x7FFF);
    }
  }
  return taken;
}

/* At most this many jumps and cycles stepped in one run of the sweep. */
static uint64_t sweep_run(const h35k_digiplex_core_sweeper *sweeper, const void *context,
                          uint64_t cycles) {
  for (unsigned step = 0u; step < H35K_DIGIPLEX_CORE_SWEEP_STEPS && cycles != 0u; step++) {
    const uint64_t taken = sweeper->skip(context, cycles);
    if (taken != 0u) {
      cycles -= taken;
      continue;
    }
    for (unsigned phase = 0u; phase < 3u; phase++) {
      sweeper->frame(context, phase);
    }
    cycles--;
  }
  return cycles;
}

void h35k_digiplex_core_sweep(const h35k_digiplex_core_sweeper *sweeper, const void *context,
                              uint64_t frames) {
  const uint64_t cycles = frames / 3u;
  const unsigned rest = (unsigned)(frames % 3u);

  sweeper->rest(context);
  uint64_t left = sweep_run(sweeper, context, cycles);
  if (left != 0u) {
    const uint64_t window = cycles / 2u < H35K_DIGIPLEX_CORE_SWEEP_WINDOW
                                ? cycles / 2u
                                : H35K_DIGIPLEX_CORE_SWEEP_WINDOW;
    sweeper->anchor(context, cycles - window);
    left = sweep_run(sweeper, context, window);
  }
  if (left != 0u) {
    sweeper->idle(context, left, rest);
    return;
  }
  for (unsigned phase = 0u; phase < rest; phase++) {
    sweeper->frame(context, phase);
  }
}

void h35k_digiplex_core_state_init(h35k_digiplex_core_state *state,
                                   const h35k_digiplex_core_params *params) {
  memset(state, 0, sizeof *state);
  state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    state->line_cur[i] = params->init_current[i];
    state->line_target[i] = params->target[i];
  }
  state->repeat_hold = params->repeat_flag == 0 ? 1u : 0u;
  const int16_t zero[2] = {0, 0};
  int16_t out[2];
  for (unsigned frame = 0u; frame < PRIME_FRAMES; frame++) {
    digiplex_frame(state, params, zero, out);
  }
}

typedef struct {
  h35k_digiplex_core_state *state;
  const h35k_digiplex_core_params *params;
} sweep_context;

static void sweep_rest(const void *context) {
  const sweep_context *c = context;
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    c->state->line_cur[i] = c->params->init_current[i];
    c->state->line_target[i] = c->params->target[i];
    c->state->line_frac[i] = 0;
  }
  c->state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  c->state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
}

static void sweep_anchor(const void *context, uint64_t cycles) {
  const sweep_context *c = context;
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    c->state->line_cur[i] = c->params->base_delay[i];
    c->state->line_target[i] = c->params->base_delay[i];
    c->state->line_frac[i] = 0;
  }
  c->state->rng_a = H35K_DIGIPLEX_CORE_RNG_A_REST;
  c->state->rng_b = H35K_DIGIPLEX_CORE_RNG_B_REST;
  h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, 2u * cycles);
}

static void sweep_frame(const void *context, unsigned phase) {
  const sweep_context *c = context;
  step_sweeps(c->state, c->params, phase);
}

static uint64_t sweep_skip(const void *context, uint64_t cycles) {
  const sweep_context *c = context;
  unsigned ups = 0u;
  const uint64_t taken = h35k_digiplex_core_glide_skip(
      c->state->line_cur, c->state->line_frac, c->state->line_target, c->params->rate,
      c->params->depth, c->params->base_delay, 1, RNG_LINES, cycles, &ups);
  h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, taken * (2u + ups));
  return taken;
}

static void sweep_idle(const void *context, uint64_t cycles, unsigned frames) {
  const sweep_context *c = context;
  h35k_digiplex_core_jump_rng(&c->state->rng_a, &c->state->rng_b, 2u * cycles + frames);
}

void h35k_digiplex_core_align(h35k_digiplex_core_state *state,
                              const h35k_digiplex_core_params *params, uint64_t frames) {
  static const h35k_digiplex_core_sweeper sweeper = {sweep_rest, sweep_anchor, sweep_frame,
                                                     sweep_skip, sweep_idle};
  sweep_context context = {state, params};
  const uint64_t total = frames + PRIME_FRAMES;

  h35k_digiplex_core_sweep(&sweeper, &context, total);
  state->phase = (uint8_t)(total % 3u);
}
