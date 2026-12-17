/* The shift core's frame (h35k_shift_core.h) as the pieces it is built from.
 * For core sources only.
 */
#ifndef H35K_SHIFT_KERNEL_H
#define H35K_SHIFT_KERNEL_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_da_kernel.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_shift_core.h"

enum {
  H35K_SHIFT_KERNEL_STEADY = 0,
  H35K_SHIFT_KERNEL_SPLICE = 1,
  H35K_SHIFT_KERNEL_CROSSFADE = 2
};

static inline uint8_t h35k_shift_kernel_steady_prefix(h35k_shift_core_voice *v,
                                                      uint16_t compare_base, int16_t delay_target,
                                                      int16_t splice_len) {
  const int32_t diff = (int32_t)compare_base - (int32_t)(uint16_t)delay_target;
  if (diff < 0) {
    v->splice = h35k_q15_from_acc(h35k_sat_sub_high(0, splice_len), 0u);
    return H35K_SHIFT_KERNEL_SPLICE;
  }
  v->splice = splice_len;
  return diff - (int32_t)(uint16_t)splice_len > 0 ? H35K_SHIFT_KERNEL_SPLICE
                                                  : H35K_SHIFT_KERNEL_STEADY;
}

static inline void h35k_shift_kernel_sync(h35k_shift_core_state *state,
                                          const h35k_shift_core_config *config) {
  if (config->mode == H35K_SHIFT_CORE_MODE_REVERSE) {
    for (unsigned ch = 0u; ch < H35K_CHANNELS; ch++) {
      if (config->initial_splice[ch] != state->last_init_splice[ch]) {
        state->last_init_splice[ch] = config->initial_splice[ch];
        state->voice[ch].active_splice = config->initial_splice[ch];
      }
    }
  } else if (config->low_note != state->last_low_note ||
             config->high_note != state->last_high_note) {
    state->last_low_note = config->low_note;
    state->last_high_note = config->high_note;
    state->voice[0].active_splice = config->initial_splice[0];
    state->voice[1].active_splice = config->initial_splice[1];
    state->pitch_period = config->initial_splice[0];
  }

  if (config->mode != H35K_SHIFT_CORE_MODE_DIATONIC) {
    state->voice[0].synth_w = (uint16_t)config->synth_word[0];
    state->voice[1].synth_w = (uint16_t)config->synth_word[1];
  }
}

static inline void h35k_shift_kernel_analyze(h35k_shift_core_state *state,
                                             const h35k_shift_core_config *config, unsigned ch) {
  const uint16_t base = (uint16_t)(state->write_ptr + config->deglitch_offset[ch]);
  /* Layered and Dual publish the same DSP3 result register, not the last jump on this side. */
  (void)h35k_deglitch_analyze(&config->deglitch, state->delay, base, &state->tracker_history,
                              &state->tracker_splice);
  state->voice[ch].active_splice = state->tracker_splice;
}

static inline int16_t h35k_shift_kernel_feedback_in(int16_t out, int16_t in,
                                                    const h35k_shift_core_config *config,
                                                    unsigned ch) {
  return h35k_mix_sample(out, in, (int16_t)config->feedback_code[ch], 256);
}

static inline void
h35k_shift_kernel_publish(h35k_shift_core_state *state, unsigned ch, int period, int publish,
                          h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS], size_t *count) {
  h35k_shift_core_voice *v = &state->voice[ch];
  v->written += h35k_da_publish(&v->converter, ch, period, publish,
                                v->out[v->written == 0u ? 0u : 1u], conversions, count);
}

static inline size_t
h35k_shift_kernel_conversions(h35k_shift_core_state *state, const h35k_shift_core_config *config,
                              const int16_t in[H35K_CHANNELS],
                              h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  h35k_shift_kernel_sync(state, config);

  const int stereo =
      config->mode == H35K_SHIFT_CORE_MODE_DUAL || config->mode == H35K_SHIFT_CORE_MODE_STEREO;
  const int reverse = config->mode == H35K_SHIFT_CORE_MODE_REVERSE;
  const int locked_stereo = config->mode == H35K_SHIFT_CORE_MODE_STEREO;
  const int right_period = 4096 - state->voice[1].synth_w;
  const int left_period = locked_stereo ? right_period : 4096 - state->voice[0].synth_w;
  const uint16_t right_half = stereo ? 0x8000u : 0u;
  const uint16_t glide = (uint16_t)config->glide;
  const uint16_t left_write = state->write_ptr;
  /* A voice's base makes up for the move its write reference made, which the
   * effect takes from this frame's glide and so skips or repeats a word when
   * Sustain turns; the right reference lags the left by a frame. */
  const uint16_t left_moved = glide;
  const uint16_t right_moved = glide;
  size_t count = 0u;

  /* The early writes draw from the previous tap pair. */
  h35k_shift_kernel_publish(state, 0u, left_period, 64, conversions, &count);
  h35k_shift_kernel_publish(state, 1u, right_period, 72, conversions, &count);

  /* The right delay write precedes both tap reads. */
  if (stereo) {
    h35k_da_edges(&state->voice[1].converter, 1u, right_period, 88, conversions, &count);
    state->delay[state->right_write_ptr] =
        h35k_shift_kernel_feedback_in(state->voice[1].converter.held, in[1], config, 1u);
  }
  state->right_write_ptr = (uint16_t)(state->left_write_prev + right_half);

  /* Left channel (DSP1 $0410) read and stage update. */
  int left_check_prefix = 0;
  int left_finished_xfade = 0;
  {
    h35k_shift_core_voice *v = &state->voice[0];
    const uint8_t stage = v->stage;
    v->base = reverse ? (uint16_t)(v->base + v->written + left_moved)
                      : (uint16_t)(v->base - v->written + left_moved);
    v->written = 0u;
    const uint16_t tap_a = (uint16_t)(v->base + left_write);
    if (stage == H35K_SHIFT_KERNEL_CROSSFADE) {
      const uint16_t tap_b = (uint16_t)(tap_a + (uint16_t)v->splice_off);
      const int16_t a0 = state->delay[tap_a];
      const int16_t a1 = state->delay[(uint16_t)(tap_a + 1u)];
      const int16_t b0 = state->delay[tap_b];
      const int16_t b1 = state->delay[(uint16_t)(tap_b + 1u)];
      if (reverse) {
        v->out[0] = h35k_crossfade_ov(v->phase, a0, b0, &v->ov);
        v->out[1] = h35k_crossfade_ov(v->phase, a1, b1, &v->ov);
      } else {
        v->out[0] = h35k_crossfade_ov(v->phase, a1, b1, &v->ov);
        v->out[1] = h35k_crossfade_ov(v->phase, a0, b0, &v->ov);
      }
      v->phase = h35k_q15_from_acc(
          h35k_sat_add_high_ov(h35k_acc_from_high(v->phase), config->splice_step[0], &v->ov), 0u);
      if (v->ov != 0u) {
        v->ov = 0u;
        v->stage = H35K_SHIFT_KERNEL_STEADY;
        left_finished_xfade = 1;
      }
    } else if (stage == H35K_SHIFT_KERNEL_SPLICE) {
      if (reverse) {
        v->out[0] = state->delay[tap_a];
        v->out[1] = state->delay[(uint16_t)(tap_a + 1u)];
      } else {
        v->out[1] = state->delay[tap_a];
        v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      }
      v->base = (uint16_t)(v->base - (uint16_t)v->splice);
      v->splice_off = v->splice;
      v->phase = 0;
      v->stage = H35K_SHIFT_KERNEL_CROSSFADE;
    } else {
      if (reverse) {
        v->out[0] = state->delay[tap_a];
        v->out[1] = state->delay[(uint16_t)(tap_a + 1u)];
      } else {
        v->out[1] = state->delay[tap_a];
        v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      }
      left_check_prefix = 1;
    }
  }

  h35k_shift_kernel_publish(state, 1u, right_period, 328, conversions, &count);

  /* Right channel (DSP2 $0411) read and stage update. */
  int right_check_prefix = 0;
  int right_finished_xfade = 0;
  {
    h35k_shift_core_voice *v = &state->voice[1];
    const uint8_t stage = v->stage;
    if (stage == H35K_SHIFT_KERNEL_CROSSFADE) {
      v->phase = h35k_q15_from_acc(
          h35k_sat_add_high(h35k_acc_from_high(v->phase), config->splice_step[1]), 0u);
    } else if (stage == H35K_SHIFT_KERNEL_SPLICE) {
      v->phase = 0;
    }
    v->base = reverse ? (uint16_t)(v->base + v->written + right_moved)
                      : (uint16_t)(v->base - v->written + right_moved);
    v->written = 0u;
    const uint16_t tap_a = (uint16_t)(v->base + state->right_write_ptr);
    if (stage == H35K_SHIFT_KERNEL_CROSSFADE) {
      const uint16_t tap_b = (uint16_t)(tap_a + (uint16_t)v->splice_off);
      const int16_t a0 = state->delay[tap_a];
      const int16_t a1 = state->delay[(uint16_t)(tap_a + 1u)];
      const int16_t b0 = state->delay[tap_b];
      const int16_t b1 = state->delay[(uint16_t)(tap_b + 1u)];
      if (reverse) {
        v->out[0] = h35k_crossfade(v->phase, a0, b0);
        v->out[1] = h35k_crossfade(v->phase, a1, b1);
      } else {
        v->out[0] = h35k_crossfade(v->phase, a1, b1);
        v->out[1] = h35k_crossfade(v->phase, a0, b0);
      }
      if (v->phase == 0x7FFF) {
        v->stage = H35K_SHIFT_KERNEL_STEADY;
        right_finished_xfade = 1;
      }
    } else if (stage == H35K_SHIFT_KERNEL_SPLICE) {
      if (reverse) {
        v->out[0] = state->delay[tap_a];
        v->out[1] = state->delay[(uint16_t)(tap_a + 1u)];
      } else {
        v->out[1] = state->delay[tap_a];
        v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      }
      v->base = (uint16_t)(v->base - (uint16_t)v->splice);
      v->splice_off = v->splice;
      v->stage = H35K_SHIFT_KERNEL_CROSSFADE;
    } else {
      if (reverse) {
        v->out[0] = state->delay[tap_a];
        v->out[1] = state->delay[(uint16_t)(tap_a + 1u)];
      } else {
        v->out[1] = state->delay[tap_a];
        v->out[0] = state->delay[(uint16_t)(tap_a + 1u)];
      }
      right_check_prefix = 1;
    }
  }

  /* Left delay write (DSP1 cycle 72) and write-pointer step. */
  h35k_shift_kernel_publish(state, 0u, left_period, 368, conversions, &count);
  h35k_shift_kernel_publish(state, 0u, left_period, 640, conversions, &count);
  h35k_shift_kernel_publish(state, 1u, right_period, 632, conversions, &count);
  h35k_da_edges(&state->voice[0].converter, 0u, left_period, 680, conversions, &count);
  int16_t left_fb_in =
      h35k_shift_kernel_feedback_in(state->voice[0].converter.held, in[0], config, 0u);
  if (!stereo) {
    h35k_da_edges(&state->voice[0].converter, 0u, left_period, 752, conversions, &count);
    const int16_t second =
        h35k_shift_kernel_feedback_in(state->voice[0].converter.held, in[0], config, 0u);
    left_fb_in = (int16_t)h35k_asr64((int32_t)left_fb_in + second, 1u);
  }
  state->delay[left_write] = state->prev_left_fb_in;
  state->left_write_prev = left_write;
  state->write_ptr = (uint16_t)(left_write - glide);
  state->prev_left_fb_in = left_fb_in;

  /* Pitch-tracked splice updates upon completing a crossfade. */
  if (!reverse && (left_finished_xfade || right_finished_xfade)) {
    if (locked_stereo) {
      if (left_finished_xfade) {
        const uint16_t left_base = (uint16_t)(state->write_ptr + config->deglitch_offset[0]);
        const uint16_t right_base = (uint16_t)(state->write_ptr + config->deglitch_offset[1]);
        (void)h35k_deglitch_analyze_stereo(&config->deglitch, state->delay, left_base, right_base,
                                           (int)config->stereo_deglitch_both,
                                           &state->tracker_history, &state->stereo_period,
                                           &state->stereo_fraction, &state->voice[0].active_splice);
      }
    } else if (config->mode == H35K_SHIFT_CORE_MODE_DIATONIC) {
      if (left_finished_xfade) {
        const uint16_t base = (uint16_t)(state->write_ptr + config->deglitch_offset[0]);
        (void)h35k_deglitch_analyze_diatonic(&config->deglitch, state->delay, base,
                                             &state->tracker_history,
                                             &state->voice[0].active_splice, &state->pitch_period);
      }
    } else {
      /* On a shared crossfade boundary the right search takes the history first. */
      if (right_finished_xfade) {
        h35k_shift_kernel_analyze(state, config, 1u);
      }
      if (left_finished_xfade) {
        h35k_shift_kernel_analyze(state, config, 0u);
      }
    }
  }

  /* End-of-steady prefix splice checks (cycles 100..101). */
  if (left_check_prefix) {
    state->voice[0].stage =
        h35k_shift_kernel_steady_prefix(&state->voice[0], state->voice[0].base,
                                        config->delay_target[0], state->voice[0].active_splice);
  }
  if (right_check_prefix) {
    const uint16_t cmp_base = locked_stereo ? state->voice[0].base : state->voice[1].base;
    const int16_t splice_len = (locked_stereo || config->mode == H35K_SHIFT_CORE_MODE_DIATONIC)
                                   ? state->voice[0].active_splice
                                   : state->voice[1].active_splice;
    state->voice[1].stage = h35k_shift_kernel_steady_prefix(&state->voice[1], cmp_base,
                                                            config->delay_target[1], splice_len);
  }

  h35k_da_edges(&state->voice[0].converter, 0u, left_period, H35K_DA_FRAME_EIGHTHS - 1, conversions,
                &count);
  h35k_da_edges(&state->voice[1].converter, 1u, right_period, H35K_DA_FRAME_EIGHTHS - 1,
                conversions, &count);
  for (unsigned ch = 0u; ch < H35K_CHANNELS; ++ch) {
    state->voice[ch].converter.next -= H35K_DA_FRAME_EIGHTHS;
  }

  h35k_da_sort(conversions, count);
  return count;
}

#endif /* H35K_SHIFT_KERNEL_H */
