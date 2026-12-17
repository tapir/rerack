/* The Stutter DSP frame (h35k_stutter.h) as the pieces it is built from. For
 * core sources only.
 */
#ifndef H35K_STUTTER_KERNEL_H
#define H35K_STUTTER_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_da_kernel.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_stutter.h"

enum { STAGE_COMPUTE = 0, STAGE_SPLICE = 1, STAGE_REVERSE = 2, STAGE_HOLD = 3 };

/* $3ACC..$3B28: sequencer action lists by Program (0..3), terminated by -1. */
static const int8_t k_sequencer_list[4][20] = {
    {12, 9, 32, 0, 0, 0, 18, 9, 32, 0, 0, 0, 24, 7, 0, 8, 32, 0, -1},
    {26, 0, 12, 0, 18, 0, 24, 28, 16, 14, 0, 0, 10, 20, 0, 0, 32, 0, -1},
    {0, 0, 24, 28, -1},
    {0, 9, 0, 0, 7, 0, 0, 0, 8, 0, -1},
};

static inline void apply_pitch(h35k_stutter_state *state, const h35k_stutter_config *config,
                               unsigned side, int16_t offset) {
  const int16_t pitch = h35k_add_i16(config->pitch_cents[side], offset);
  state->voice[side].synth_w = (uint16_t)h35k_synth_divide(pitch);
}

static inline void apply_offset(h35k_stutter_state *state, const h35k_stutter_config *config,
                                int selector, int16_t offset) {
  if (selector != 0) {
    apply_pitch(state, config, 1u, offset);
  }
  if (selector != 1) {
    apply_pitch(state, config, 0u, offset);
  }
}

static inline void apply_stutter(h35k_stutter_state *state, int side, int16_t length,
                                 int16_t count) {
  if (side != 0) {
    state->voice[1].stutter_length = length;
    state->voice[1].stutter_count = count;
  }
  if (side != 1) {
    state->voice[0].stutter_length = length;
    state->voice[0].stutter_count = count;
  }
}

static inline void start_sweep(h35k_stutter_state *state, unsigned gen, uint8_t dir, int8_t sel) {
  state->sweep_sel[gen][dir - 1u] = sel;
  state->sweep_dir[gen] = dir;
  state->sweep_timer[gen] = 1;
  state->sweep_active[gen] = 1u;
}

static inline void stop_sweep(h35k_stutter_state *state, unsigned gen, int16_t acc) {
  state->sweep_dir[gen] = 0u;
  state->sweep_active[gen] = 0u;
  state->sweep_acc[gen] = acc;
}

static inline int16_t random_offset(h35k_stutter_state *state, int16_t bound) {
  const int16_t draw = h35k_prng_range(state->prng, bound);
  return (int16_t)((uint16_t)draw + (uint16_t)draw - (uint16_t)bound);
}

static inline void run_action(h35k_stutter_state *state, const h35k_stutter_config *config,
                              unsigned action) {
  if (action == 0u || action > 35u) {
    return;
  }
  const int side = (int)((action - 1u) % 3u);
  switch (action) {
  case 1:
  case 2:
  case 3:
    apply_stutter(state, side, config->stutter_len[0], config->stutter_cnt[0]);
    break;
  case 4:
  case 5:
  case 6:
    apply_stutter(state, side, config->stutter_len[1], config->stutter_cnt[1]);
    break;
  case 7:
  case 8:
  case 9: {
    const int16_t count = h35k_prng_range(state->prng, 16);
    const uint16_t span = h35k_div_u16(60000u, (uint16_t)count, NULL);
    const int16_t length = h35k_add_i16(1000, h35k_prng_range(state->prng, (int)(int16_t)span));
    apply_stutter(state, side, length, count);
    break;
  }
  case 10:
  case 11:
  case 12:
    start_sweep(state, 0u, 1u, (int8_t)side);
    break;
  case 13:
  case 14:
  case 15:
    start_sweep(state, 1u, 1u, (int8_t)side);
    break;
  case 16:
  case 17:
  case 18:
    start_sweep(state, 0u, 2u, (int8_t)side);
    break;
  case 19:
  case 20:
  case 21:
    start_sweep(state, 1u, 2u, (int8_t)side);
    break;
  case 22:
    start_sweep(state, 0u, 1u, 0);
    start_sweep(state, 1u, 2u, 1);
    break;
  case 23:
    start_sweep(state, 0u, 2u, 0);
    start_sweep(state, 1u, 1u, 1);
    break;
  case 24:
  case 25:
  case 26: {
    const int16_t offset = random_offset(state, state->random_pitch_bound);
    stop_sweep(state, 0u, offset);
    apply_offset(state, config, (int)(action - 24u), offset);
    break;
  }
  case 27:
  case 28:
  case 29: {
    const int16_t offset = random_offset(state, 0);
    stop_sweep(state, 1u, offset);
    apply_offset(state, config, (int)(action - 27u), offset);
    break;
  }
  case 30:
  case 31:
  case 32:
    stop_sweep(state, 0u, 0);
    apply_offset(state, config, (int)(action - 30u), 0);
    break;
  case 33:
  case 34:
  case 35:
    stop_sweep(state, 1u, 0);
    apply_offset(state, config, (int)(action - 33u), 0);
    break;
  default:
    break;
  }
}

static inline void step_sweep(h35k_stutter_state *state, const h35k_stutter_config *config,
                              unsigned gen) {
  const unsigned dir = state->sweep_dir[gen];
  if (dir == 0u) {
    return;
  }
  const int down = dir == 2u;
  const int16_t rate = down ? config->sweep_dn_rate[gen] : config->sweep_up_rate[gen];
  const int16_t limit = down ? config->sweep_dn_min[gen] : config->sweep_up_max[gen];
  const int sel = state->sweep_sel[gen][dir - 1u];
  const int32_t sum = (int32_t)state->sweep_acc[gen] + (down ? -(int32_t)rate : (int32_t)rate);
  if (sum > 32767 || sum < -32768) {
    state->sweep_acc[gen] = 0;
    state->sweep_dir[gen] = 0u;
    apply_offset(state, config, sel, 0);
  } else {
    state->sweep_acc[gen] = (int16_t)sum;
    apply_offset(state, config, sel, h35k_q15_mul((int16_t)sum, limit));
    state->sweep_timer[gen] = 1;
    state->sweep_active[gen] = 1u;
  }
}

static inline void tick_control(h35k_stutter_state *state, const h35k_stutter_config *config) {
  if (state->seq_active != 0u && --state->seq_timer <= 0) {
    state->seq_active = 0u;
    if (config->auto_off == 0u) {
      const int8_t *list = k_sequencer_list[config->program & 3u];
      for (unsigned i = 0u; i < 2u; i++) {
        if (list[state->seq_index] < 0) {
          state->seq_index = 0u;
        }
        run_action(state, config, (unsigned)list[state->seq_index++]);
      }
      state->seq_timer = config->seq_period;
      state->seq_active = 1u;
    }
  }
  if (state->sweep_active[1] != 0u && --state->sweep_timer[1] <= 0) {
    state->sweep_active[1] = 0u;
    step_sweep(state, config, 1u);
  }
  if (state->sweep_active[0] != 0u && --state->sweep_timer[0] <= 0) {
    state->sweep_active[0] = 0u;
    step_sweep(state, config, 0u);
  }
}

static inline void sync_knobs(h35k_stutter_state *state, const h35k_stutter_config *config) {
  for (unsigned t = 0u; t < 4u; t++) {
    if (config->trigger[t] != state->last_trigger[t]) {
      state->last_trigger[t] = config->trigger[t];
      run_action(state, config, config->trigger_action[t][0]);
      run_action(state, config, config->trigger_action[t][1]);
    }
  }
  if (config->auto_off != state->last_auto_off) {
    state->last_auto_off = config->auto_off;
    if (config->auto_off == 0u) {
      state->seq_index = 0u;
      state->seq_timer = config->seq_period;
      state->seq_active = 1u;
    }
  }
  if (config->seq_period != state->last_seq_period) {
    state->last_seq_period = config->seq_period;
    state->seq_timer = config->seq_period;
    state->seq_active = 1u;
  }
  if (config->program != state->last_program) {
    state->last_program = config->program;
    state->seq_index = 0u;
  }
  for (unsigned ch = 0u; ch < H35K_CHANNELS; ch++) {
    if (config->pitch_cents[ch] != state->last_pitch_cents[ch]) {
      state->last_pitch_cents[ch] = config->pitch_cents[ch];
      state->voice[ch].synth_w = (uint16_t)config->synth_word[ch];
    }
    if (config->random_pitch[ch] != state->last_random_pitch[ch]) {
      state->last_random_pitch[ch] = config->random_pitch[ch];
      state->random_pitch_bound = config->random_pitch[ch];
    }
  }
  if (config->low_note != state->last_low_note || config->high_note != state->last_high_note) {
    state->last_low_note = config->low_note;
    state->last_high_note = config->high_note;
    state->voice[0].active_splice = config->initial_splice;
  }
}

static inline void ramp_tail(h35k_stutter_voice *v, uint16_t write_ptr) {
  if (v->ramp < 0) {
    return;
  }
  const int32_t dist = (int32_t)(uint16_t)(write_ptr + (uint16_t)v->stutter_length - v->ramp_mark);
  v->ramp = h35k_q15_from_acc(h35k_sat_sub_shift(dist, 1, 5u), 0u);
}

static inline int hold_step(h35k_stutter_voice *v, uint16_t write_ptr, uint16_t delay_target,
                            uint16_t glide_step) {
  if (v->stutter_count > 0) {
    if (v->ramp >= 0) {
      ramp_tail(v, write_ptr);
      return 0;
    }
    v->stutter_count = (int16_t)((uint16_t)v->stutter_count - 1u);
    v->splice = (int16_t)(0u - (uint16_t)v->stutter_length);
    v->delay_cur = (uint16_t)(v->delay_cur + (uint16_t)v->stutter_length);
    v->ramp = 1;
    v->ramp_mark = write_ptr;
    return 1;
  }
  if (v->ramp >= 0) {
    ramp_tail(v, write_ptr);
  } else if ((int32_t)v->delay_cur - (int32_t)delay_target > 0) {
    v->delay_cur = (uint16_t)(v->delay_cur - glide_step);
  } else {
    v->delay_cur = delay_target;
  }
  return 0;
}

static inline uint8_t prefix_stage(h35k_stutter_voice *v, int16_t splice, int negate_now) {
  v->splice = splice;
  const int32_t diff = (int32_t)v->base - (int32_t)v->delay_cur;
  if (diff < 0) {
    if (negate_now) {
      v->splice = (int16_t)(0u - (uint16_t)v->splice);
    }
    return STAGE_REVERSE;
  }
  return diff - (int32_t)(uint16_t)v->splice > 0 ? STAGE_SPLICE : STAGE_HOLD;
}

static inline size_t
h35k_stutter_kernel_conversions(h35k_stutter_state *state, const h35k_stutter_config *config,
                                const int16_t in[H35K_CHANNELS],
                                h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  sync_knobs(state, config);
  if (state->tick_phase == 0u) {
    tick_control(state, config);
  }

  const uint16_t read_ptr = state->write_ptr;
  h35k_stutter_voice *left = &state->voice[0];
  h35k_stutter_voice *right = &state->voice[1];
  const int left_period = 4096 - left->synth_w;
  const int right_period = 4096 - right->synth_w;
  size_t count = 0u;
  left->written += h35k_da_publish(&left->converter, 0u, left_period, 64,
                                   left->out[left->written == 0u ? 0u : 1u], conversions, &count);
  right->written +=
      h35k_da_publish(&right->converter, 1u, right_period, 72,
                      right->out[right->written == 0u ? 0u : 1u], conversions, &count);
  right->written +=
      h35k_da_publish(&right->converter, 1u, right_period, 328,
                      right->out[right->written == 0u ? 0u : 1u], conversions, &count);
  int need_prefix[H35K_CHANNELS] = {0, 0};

  /* Right channel (DSP1). */
  {
    h35k_stutter_voice *v = right;
    const uint8_t stage = v->stage;
    int ramp_done = 0;
    if (stage == STAGE_COMPUTE) {
      v->phase = h35k_q15_from_acc(
          h35k_sat_add_high(h35k_acc_from_high(v->phase), config->splice_step), 0u);
      ramp_done = v->phase == 0x7FFF;
    } else if (stage != STAGE_HOLD) {
      if (stage == STAGE_REVERSE) {
        v->splice = (int16_t)(0u - (uint16_t)v->splice);
      }
      v->phase = 0;
    }
    v->base = (uint16_t)(v->base - v->written + 1u);
    const uint16_t tap_a = (uint16_t)(v->base + read_ptr);
    if (stage == STAGE_COMPUTE) {
      const uint16_t tap_b = (uint16_t)(tap_a + (uint16_t)v->splice_off);
      const int16_t a0 = state->delay[tap_a];
      const int16_t a1 = state->delay[(uint16_t)(tap_a + 1u)];
      const int16_t b0 = state->delay[tap_b];
      const int16_t b1 = state->delay[(uint16_t)(tap_b + 1u)];
      v->out[0] = h35k_crossfade(v->phase, a1, b1);
      v->out[1] = h35k_crossfade(v->phase, a0, b0);
      if (ramp_done) {
        need_prefix[1] = 1;
      } else {
        ramp_tail(v, read_ptr);
      }
    } else if (stage != STAGE_HOLD) {
      v->out[1] = state->delay[tap_a];
      v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      v->base = (uint16_t)(v->base - (uint16_t)v->splice);
      v->splice_off = v->splice;
      ramp_tail(v, read_ptr);
      v->stage = STAGE_COMPUTE;
    } else {
      v->out[1] = state->delay[tap_a];
      v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      if (hold_step(v, read_ptr, (uint16_t)config->delay_target[1], (uint16_t)config->glide_step)) {
        v->stage = STAGE_SPLICE;
      } else {
        need_prefix[1] = 1;
      }
    }
    v->written = 0u;
  }

  /* Left channel (DSP2) + shared delay write with analog left feedback. */
  {
    h35k_stutter_voice *v = left;
    const uint8_t stage = v->stage;
    v->base = (uint16_t)(v->base - v->written + 1u);
    v->written = 0u;
    const uint16_t tap_a = (uint16_t)(v->base + read_ptr);
    if (stage == STAGE_COMPUTE) {
      const uint16_t tap_b = (uint16_t)(tap_a + (uint16_t)v->splice_off);
      const int16_t a0 = state->delay[tap_a];
      const int16_t a1 = state->delay[(uint16_t)(tap_a + 1u)];
      const int16_t b0 = state->delay[tap_b];
      const int16_t b1 = state->delay[(uint16_t)(tap_b + 1u)];
      v->out[0] = h35k_crossfade_ov(v->phase, a1, b1, &v->ov);
      v->out[1] = h35k_crossfade_ov(v->phase, a0, b0, &v->ov);
    } else {
      v->out[1] = state->delay[tap_a];
      v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      if (stage != STAGE_HOLD) {
        v->base = (uint16_t)(v->base - (uint16_t)v->splice);
        v->splice_off = v->splice;
      }
    }

    v->written +=
        h35k_da_publish(&v->converter, 0u, left_period, 368, v->out[0], conversions, &count);
    h35k_da_edges(&v->converter, 0u, left_period, 472, conversions, &count);
    const int16_t first =
        h35k_mix_sample(v->converter.held, in[0], (int16_t)config->feedback_code, 256);
    v->written += h35k_da_publish(&v->converter, 0u, left_period, 640,
                                  v->out[v->written == 0u ? 0u : 1u], conversions, &count);
    h35k_da_edges(&v->converter, 0u, left_period, 752, conversions, &count);
    const int16_t second =
        h35k_mix_sample(v->converter.held, in[0], (int16_t)config->feedback_code, 256);
    state->write_ptr = (uint16_t)(state->write_ptr - 1u);
    h35k_deglitch_read(&state->tracker_clock, state->delay);
    int16_t published;
    const int channel =
        h35k_deglitch_step(&state->tracker_clock, &state->tracker_history, &config->deglitch,
                           state->delay, (uint16_t)(state->write_ptr - 1u), config->deglitch_offset,
                           H35K_DEGLITCH_ALTERNATE, &state->tracker_splice, &published);
    if (channel >= 0) {
      state->voice[channel].active_splice = published;
    }
    state->delay[state->write_ptr] = state->prev_fb_in;
    state->prev_fb_in = (int16_t)h35k_asr64((int32_t)first + second, 1u);

    if (stage == STAGE_COMPUTE) {
      ramp_tail(v, state->write_ptr);
      v->phase = h35k_q15_from_acc(
          h35k_sat_add_high_ov(h35k_acc_from_high(v->phase), config->splice_step, &v->ov), 0u);
      if (v->ov != 0u) {
        v->ov = 0u;
        need_prefix[0] = 1;
      }
    } else if (stage != STAGE_HOLD) {
      v->phase = 0;
      v->stage = STAGE_COMPUTE;
    } else if (hold_step(v, state->write_ptr, (uint16_t)config->delay_target[0],
                         (uint16_t)config->glide_step)) {
      v->stage = STAGE_SPLICE;
    } else {
      need_prefix[0] = 1;
    }
  }

  /* Pitch-tracked splice updates and stage transitions. */
  for (unsigned ch = 0u; ch < H35K_CHANNELS; ch++) {
    h35k_stutter_voice *v = &state->voice[ch];
    if (need_prefix[ch]) {
      v->stage = prefix_stage(v, v->active_splice, ch == 0u);
    }
  }

  right->written +=
      h35k_da_publish(&right->converter, 1u, right_period, 632, right->out[0], conversions, &count);
  h35k_da_edges(&left->converter, 0u, left_period, H35K_DA_FRAME_EIGHTHS - 1, conversions, &count);
  h35k_da_edges(&right->converter, 1u, right_period, H35K_DA_FRAME_EIGHTHS - 1, conversions,
                &count);
  left->converter.next -= H35K_DA_FRAME_EIGHTHS;
  right->converter.next -= H35K_DA_FRAME_EIGHTHS;

  h35k_da_sort(conversions, count);
  state->tick_phase = (uint8_t)((state->tick_phase + 1u) % H35K_TICK_FRAMES);
  return count;
}

#endif /* H35K_STUTTER_KERNEL_H */
