#include "h35k_stringmodeller.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum { CHORUS_MIN_DELAY = 100, NOISE_A_REST = 0x0053, NOISE_B_REST = 0x0096, PHASES = 6 };

static const uint16_t k_voice_base[H35K_STRINGMODELLER_VOICES] = {
    0x6E28u, 0x85FCu, 0x9DD0u, 0xB5A4u, 0xCD78u, 0xE54Cu,
};

static int16_t voice_fir_full(int16_t dither, int16_t excite, int16_t gate, const int16_t fir[5],
                              int16_t z[4], int16_t tap) {
  int32_t acc = (int32_t)(uint16_t)dither;

  acc = h35k_mac(acc, excite, gate);
  acc = h35k_mac(acc, z[3], fir[4]);
  acc = h35k_mac(acc, z[2], fir[3]);
  acc = h35k_mac(acc, z[1], fir[2]);
  acc = h35k_mac(acc, z[0], fir[1]);
  acc = h35k_mac(acc, tap, fir[0]);
  z[3] = z[2];
  z[2] = z[1];
  z[1] = z[0];
  z[0] = tap;
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t sum_three(int16_t a, int16_t b, int16_t c) {
  int32_t acc = h35k_acc_from_high(a);
  acc = h35k_sat_add_high(acc, b);
  acc = h35k_sat_add_high(acc, c);
  return h35k_q15_from_acc(acc, 0u);
}

static void decay_voice_gate(int16_t *gate, int16_t step) {
  if (*gate > 0) {
    *gate = h35k_low16(h35k_sat_sub_shift((int32_t)*gate, step, 0u));
  } else {
    *gate = 0;
  }
}

/* The sweep reverses at its top on phase 0 and at its bottom on phase 1, and phase 4
 * takes the direction back to the speed knob's. */
static int16_t chorus_direction(unsigned phase, int16_t position, int16_t step, int16_t speed,
                                int16_t max_delay) {
  if (phase == 0u && position >= max_delay) {
    return (int16_t)-speed;
  }
  if (phase == 1u && position <= CHORUS_MIN_DELAY) {
    return speed;
  }
  if (phase == 4u) {
    return step < 0 ? (int16_t)-speed : speed;
  }
  return step;
}

static void sync_knobs(h35k_stringmodeller_state *state, const h35k_stringmodeller_config *config) {
  if (memcmp(config->raw, state->live.raw, sizeof config->raw) == 0) {
    return;
  }
  for (unsigned k = 0u; k < H35K_STRINGMODELLER_KNOBS; k++) {
    if (config->raw[k] != state->live.raw[k]) {
      h35k_stringmodeller_apply_knob(&state->live, k, config->raw[k], state->voice_gate);
    }
  }
}

/* How many further blocks of `delta` leave x on the side of `threshold` it is on. */
static uint64_t chorus_stable(int64_t x, int64_t delta, int64_t threshold) {
  if (delta == 0 || (delta > 0) == (x >= threshold)) {
    return UINT64_MAX;
  }
  return delta > 0 ? (uint64_t)((threshold - x + delta - 1) / delta - 1)
                   : (uint64_t)((x - threshold) / -delta);
}

/* The sweep from the rest state in bounded time, a block of six frames (the phase
 * cycle) at a time. A block moves the sweep by a fixed amount as long as it tests its
 * two turns the same way, so the blocks up to the next change are one jump; the sweep
 * repeats from the state of an earlier block it comes back to (Brent's cycle search),
 * which it does within a few turns, and a depth of 0 within a few thousand blocks. */
static void chorus_align(const h35k_stringmodeller_config *config, uint64_t frames,
                         int32_t *position, int16_t *step) {
  const int64_t top = (int64_t)config->chorus_max_delay * 65536;
  const int64_t bottom = (CHORUS_MIN_DELAY + 1) * 65536;
  int32_t at = 0;
  int16_t direction = 0;
  int32_t seen_at = 0;
  int16_t seen_direction = 0;
  uint64_t seen_frames = 0u;
  uint64_t blocks = 0u;
  uint64_t window = 1u;

  while (frames >= PHASES) {
    const int32_t from = at;
    const int16_t was = direction;
    int32_t at_top = 0;
    int32_t at_bottom = 0;
    for (unsigned phase = 0u; phase < PHASES; phase++) {
      at = h35k_sat_add_shift(at, direction, 0u);
      at_top = phase == 0u ? at : at_top;
      at_bottom = phase == 1u ? at : at_bottom;
      direction = chorus_direction(phase, h35k_q15_from_acc(at, 0u), direction,
                                   config->chorus_speed, config->chorus_max_delay);
    }
    frames -= PHASES;
    if (direction == was) {
      const int64_t delta = (int64_t)at - from;
      uint64_t more = chorus_stable(at_top, delta, top);
      const uint64_t again = chorus_stable(at_bottom, delta, bottom);
      more = again < more ? again : more;
      more = frames / PHASES < more ? frames / PHASES : more;
      at += (int32_t)((int64_t)more * delta);
      frames -= more * PHASES;
    }
    if (seen_frames != 0u && at == seen_at && direction == seen_direction) {
      frames %= seen_frames - frames;
    }
    if (++blocks == window) {
      seen_at = at;
      seen_direction = direction;
      seen_frames = frames;
      blocks = 0u;
      window *= 2u;
    }
  }
  for (unsigned phase = 0u; phase < frames; phase++) {
    at = h35k_sat_add_shift(at, direction, 0u);
    direction = chorus_direction(phase, h35k_q15_from_acc(at, 0u), direction, config->chorus_speed,
                                 config->chorus_max_delay);
  }
  *position = at;
  *step = direction;
}

static void stringmodeller_frame(h35k_stringmodeller_state *state,
                                 const h35k_stringmodeller_config *config,
                                 const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  sync_knobs(state, config);

  const h35k_stringmodeller_config *p = &state->live;
  const unsigned phase = state->phase;
  int16_t *delay = state->delay;

  /* Bank 1 (voices 0..2): voice 0 starts with previous excitation/dither before delay I/O. */
  int32_t v0_acc = (int32_t)(uint16_t)state->noise_b1;
  v0_acc = h35k_mac(v0_acc, state->excite_b1, state->voice_gate[0]);
  v0_acc = h35k_mac(v0_acc, state->voice_z[0][3], p->voice[0].fir[4]);
  state->write_pos_b1 = state->write_pos;

  state->voice_tap[0] = delay[state->voice_rpos[0]];
  delay[state->voice_wpos[0]] = state->voice_write[0];
  state->voice_tap[1] = delay[state->voice_rpos[1]];
  delay[state->voice_wpos[1]] = state->voice_write[1];
  delay[state->voice_wpos[2]] = state->voice_write[2];
  state->voice_tap[2] = delay[state->voice_rpos[2]];

  state->noise_a = (int16_t)((uint16_t)state->noise_b + (uint16_t)state->noise_a);
  state->write_pos = (uint16_t)(state->write_pos - 1u);

  int32_t svf_acc = h35k_acc_from_high(state->svf_low);
  int32_t svf_p = h35k_mul16(state->svf_freq_prev, state->svf_band);
  svf_acc = h35k_sat_add32(svf_acc, svf_p);
  svf_acc = h35k_sat_add32(svf_acc, svf_p);
  state->svf_low = h35k_q15_from_acc(svf_acc, 0u);

  svf_acc = h35k_acc_from_high(state->noise_a);
  svf_p = h35k_mul16(state->svf_band, p->noise_q);
  svf_acc = h35k_sat_add32(svf_acc, svf_p);
  svf_acc = h35k_sat_add32(svf_acc, svf_p);
  svf_acc = h35k_sat_sub_high(svf_acc, state->svf_low);
  const int16_t svf_high = h35k_q15_from_acc(svf_acc, 0u);

  svf_p = h35k_mul16(p->noise_freq, svf_high);
  svf_acc = h35k_sat_add32(svf_p, svf_p);
  svf_acc = h35k_sat_add_high(svf_acc, state->svf_band);
  state->svf_band = h35k_q15_from_acc(svf_acc, 0u);

  int32_t ex_acc = h35k_mac(state->dc_offset, state->in_prev, p->in_amt);
  ex_acc = h35k_mac(ex_acc, state->svf_low, p->low_amt);
  ex_acc = h35k_mac(ex_acc, state->svf_band, p->band_amt);
  ex_acc = h35k_mac(ex_acc, svf_high, p->high_amt);
  const int16_t next_excite = h35k_q15_from_acc(ex_acc, 0u);

  /* Bank 1 receives previous excitation & new noise, publishes its previous sum, finishes 0..2. */
  const int16_t bank1_sum_out = state->bank1_sum;
  state->excite_b1 = state->excite_prev;
  state->noise_b1 = state->noise_a;

  v0_acc = h35k_mac(v0_acc, state->voice_z[0][2], p->voice[0].fir[3]);
  v0_acc = h35k_mac(v0_acc, state->voice_z[0][1], p->voice[0].fir[2]);
  v0_acc = h35k_mac(v0_acc, state->voice_z[0][0], p->voice[0].fir[1]);
  v0_acc = h35k_mac(v0_acc, state->voice_tap[0], p->voice[0].fir[0]);
  state->voice_z[0][3] = state->voice_z[0][2];
  state->voice_z[0][2] = state->voice_z[0][1];
  state->voice_z[0][1] = state->voice_z[0][0];
  state->voice_z[0][0] = state->voice_tap[0];
  state->voice_write[0] = h35k_q15_from_acc(v0_acc, 0u);

  for (unsigned v = 1u; v < 3u; v++) {
    state->voice_wpos[v] = (uint16_t)(state->write_pos_b1 + k_voice_base[v]);
    state->voice_rpos[v] = (uint16_t)(state->voice_wpos[v] + p->voice[v].delay);
    state->voice_write[v] = voice_fir_full(state->noise_b1, state->excite_b1, state->voice_gate[v],
                                           p->voice[v].fir, state->voice_z[v], state->voice_tap[v]);
  }
  state->bank1_sum = sum_three(state->voice_tap[0], state->voice_tap[1], state->voice_tap[2]);

  if (phase == 0u) {
    decay_voice_gate(&state->voice_gate[0], p->voice[0].gate_step);
  } else if (phase == 1u) {
    decay_voice_gate(&state->voice_gate[1], p->voice[1].gate_step);
  } else if (phase == 3u) {
    decay_voice_gate(&state->voice_gate[2], p->voice[2].gate_step);
  }

  int32_t sum_acc = h35k_sat_add_high(h35k_acc_from_high(state->bank2_sum), state->bank1_sum_d1);
  delay[state->write_pos] = state->sum_prev;
  state->sum_prev = h35k_q15_from_acc(sum_acc, 0u);

  const int16_t c0 = delay[state->chorus_pos];
  const int16_t c1 = delay[(uint16_t)(state->chorus_pos + 1u)];

  const int32_t chorus_wet = h35k_mul16(state->chorus_out, p->chorus_mix);
  const int16_t wet_l = h35k_q15_from_acc(h35k_sat_sub32(sum_acc, chorus_wet), 0u);
  const int16_t wet_r =
      h35k_q15_from_acc(h35k_sat_add32(h35k_acc_from_high(state->sum_prev), chorus_wet), 0u);

  int32_t ci = h35k_mul16(c0, state->chorus_w0);
  ci = h35k_mac(ci, c1, state->chorus_w1);
  const int16_t ci_hi = h35k_q15_from_acc(ci, 0u);
  ci = h35k_sat_add_high(ci, ci_hi);
  ci = h35k_sat_add_high(ci, ci_hi);
  state->chorus_out = h35k_q15_from_acc(ci, 0u);

  state->chorus_phase = h35k_sat_add_shift(state->chorus_phase, state->chorus_step, 0u);
  const int16_t chorus_int = h35k_q15_from_acc(state->chorus_phase, 0u);
  const uint16_t chorus_frac = (uint16_t)state->chorus_phase;
  state->chorus_w1 = (int16_t)(chorus_frac >> 1);
  state->chorus_w0 = (int16_t)(0x7FFF - state->chorus_w1);
  state->chorus_pos = (uint16_t)(state->write_pos + (uint16_t)chorus_int);

  state->chorus_step =
      chorus_direction(phase, chorus_int, state->chorus_step, p->chorus_speed, p->chorus_max_delay);
  if (phase == 3u) {
    const int16_t dc_hi = h35k_q15_from_acc(state->dc_offset, 0u);
    state->dc_offset = h35k_sat_sub_shift(state->dc_offset, next_excite, 10u);
    state->dc_offset = h35k_sat_sub_shift(state->dc_offset, dc_hi, 0u);
  }

  state->bank1_sum_d1 = bank1_sum_out;
  state->in_prev = in[0];
  state->svf_freq_prev = p->noise_freq;

  /* Bank 2 (voices 3..5): voices 3..4 filter previous taps, voice 5 filters current tap. */
  state->voice_write[3] = voice_fir_full(state->noise_b2, state->excite_b2, state->voice_gate[3],
                                         p->voice[3].fir, state->voice_z[3], state->voice_tap[3]);

  state->voice_wpos[4] = (uint16_t)(state->write_pos_b2 + k_voice_base[4]);
  state->voice_rpos[4] = (uint16_t)(state->voice_wpos[4] + p->voice[4].delay);
  state->voice_write[4] = voice_fir_full(state->noise_b2, state->excite_b2, state->voice_gate[4],
                                         p->voice[4].fir, state->voice_z[4], state->voice_tap[4]);

  state->voice_wpos[5] = (uint16_t)(state->write_pos_b2 + k_voice_base[5]);
  state->voice_rpos[5] = (uint16_t)(state->voice_wpos[5] + p->voice[5].delay);
  int32_t v5_acc = (int32_t)(uint16_t)state->noise_b2;
  v5_acc = h35k_mac(v5_acc, state->excite_b2, state->voice_gate[5]);
  v5_acc = h35k_mac(v5_acc, state->voice_z[5][3], p->voice[5].fir[4]);
  v5_acc = h35k_mac(v5_acc, state->voice_z[5][2], p->voice[5].fir[3]);
  v5_acc = h35k_mac(v5_acc, state->voice_z[5][1], p->voice[5].fir[2]);
  v5_acc = h35k_mac(v5_acc, state->voice_z[5][0], p->voice[5].fir[1]);

  state->noise_b2 = state->noise_a;
  state->excite_b2 = state->excite_prev;

  state->voice_tap[3] = delay[state->voice_rpos[3]];
  delay[state->voice_wpos[3]] = state->voice_write[3];
  state->voice_tap[4] = delay[state->voice_rpos[4]];
  delay[state->voice_wpos[4]] = state->voice_write[4];
  state->voice_tap[5] = delay[state->voice_rpos[5]];
  delay[state->voice_wpos[5]] = state->voice_write[5];

  v5_acc = h35k_mac(v5_acc, state->voice_tap[5], p->voice[5].fir[0]);
  state->voice_z[5][3] = state->voice_z[5][2];
  state->voice_z[5][2] = state->voice_z[5][1];
  state->voice_z[5][1] = state->voice_z[5][0];
  state->voice_z[5][0] = state->voice_tap[5];
  state->voice_write[5] = h35k_q15_from_acc(v5_acc, 0u);

  state->bank2_sum = sum_three(state->voice_tap[3], state->voice_tap[4], state->voice_tap[5]);

  if (phase == 0u) {
    decay_voice_gate(&state->voice_gate[3], p->voice[3].gate_step);
  } else if (phase == 1u) {
    decay_voice_gate(&state->voice_gate[4], p->voice[4].gate_step);
  } else if (phase == 3u) {
    decay_voice_gate(&state->voice_gate[5], p->voice[5].gate_step);
  }

  /* Prepare next frame's phase, Fibonacci noise half-step, and head-voice delay pointers. */
  state->excite_prev = next_excite;
  state->phase = (uint8_t)((phase + 1u) % PHASES);
  state->noise_b = (int16_t)((uint16_t)state->noise_a + (uint16_t)state->noise_b);
  state->voice_wpos[0] = (uint16_t)(state->write_pos_b1 + k_voice_base[0]);
  state->voice_rpos[0] = (uint16_t)(state->voice_wpos[0] + p->voice[0].delay);
  state->voice_wpos[3] = (uint16_t)(state->write_pos_b2 + k_voice_base[3]);
  state->voice_rpos[3] = (uint16_t)(state->voice_wpos[3] + p->voice[3].delay);
  state->write_pos_b2 = state->write_pos;

  out[0] = h35k_mix_sample(wet_l, in[0], p->mix_wet[0], p->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], p->mix_wet[1], p->mix_dry[1]);
}

void h35k_stringmodeller_state_init(h35k_stringmodeller_state *state,
                                    const h35k_stringmodeller_config *config) {
  memset(state, 0, sizeof *state);
  state->live = *config;
  for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
    state->voice_gate[v] = config->voice[v].gate_level;
  }
  state->noise_a = NOISE_A_REST;
  state->noise_b = NOISE_B_REST;
  state->voice_wpos[0] = k_voice_base[0];
  state->voice_rpos[0] = (uint16_t)(k_voice_base[0] + state->live.voice[0].delay);
  state->voice_wpos[3] = k_voice_base[3];
  state->voice_rpos[3] = (uint16_t)(k_voice_base[3] + state->live.voice[3].delay);
}

H35K_PROCESS_DEFINE(stringmodeller, stringmodeller_frame)

void h35k_stringmodeller_align(h35k_stringmodeller_state *state,
                               const h35k_stringmodeller_config *config, double seconds) {
  const uint64_t frames = h35k_align_frames(seconds);
  uint16_t first = NOISE_A_REST;
  uint16_t second = NOISE_B_REST;

  chorus_align(config, frames, &state->chorus_phase, &state->chorus_step);
  h35k_align_fibonacci(&first, &second, frames);
  state->noise_a = h35k_s16(first);
  state->noise_b = h35k_s16(second);
  state->phase = (uint8_t)(frames % PHASES);
}
