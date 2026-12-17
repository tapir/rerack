#include "h35k_multishift_setup.h"

#include "h35k_fixed_math.h"

#include <stdlib.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_MULTISHIFT_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

enum { MULTISHIFT_TIMER_BOOT = 4964 };

static void update_pitch(h35k_multishift_config *params, unsigned s) {
  h35k_multishift_side_params *sp = &params->side[s];
  const int16_t cents =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_PITCH : H35K_MULTISHIFT_RIGHT_PITCH];
  const int16_t direction =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_DIRECTION : H35K_MULTISHIFT_RIGHT_DIRECTION];
  const int16_t xfade =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_XFADE : H35K_MULTISHIFT_RIGHT_XFADE];

  int16_t t = (int16_t)(1000 - h35k_pitch_ratio(cents));
  t = (int16_t)(t + (t >> 2));
  int16_t rate = (int16_t)(h35k_rate_q15(t) >> 1);
  if (direction != 0) {
    rate = (int16_t)(4096 - rate);
  }
  sp->rate = rate;

  int16_t step;
  if (direction == 0 && abs(cents) <= 200 && xfade == 0) {
    step = sp->splice_step;
  } else {
    step = (int16_t)(2 * h35k_q15_mul(sp->max_splice_coef, (int16_t)abs(rate)) + 1);
  }
  sp->xfade_step_base = step;
  if (step > sp->xfade_step || sp->timer_pending == 0u) {
    sp->xfade_step = step;
  }
}

static void update_pitch_delay(h35k_multishift_config *params, unsigned s) {
  h35k_multishift_side_params *sp = &params->side[s];
  const int16_t delay =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_PITCH_DELAY : H35K_MULTISHIFT_RIGHT_PITCH_DELAY];
  const int16_t splice_ms =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_SPLICE : H35K_MULTISHIFT_RIGHT_SPLICE];
  const int16_t cents =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_PITCH : H35K_MULTISHIFT_RIGHT_PITCH];
  const int16_t direction =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_DIRECTION : H35K_MULTISHIFT_RIGHT_DIRECTION];
  const int16_t xfade =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_XFADE : H35K_MULTISHIFT_RIGHT_XFADE];

  const int upper = 675 - splice_ms;
  const int clamped = h35k_clamp(delay, 0, upper < 0 ? 0 : upper);
  sp->window_low = h35k_add_i16(h35k_ms_to_samples((int16_t)clamped), sp->splice_base);
  sp->window_high = h35k_add_i16(sp->window_low, sp->splice_samples);

  if (direction != 1 && abs(cents) <= 200 && xfade != 0) {
    sp->xfade_step = sp->splice_step;
    sp->timer_pending = 1u;
    sp->timer_count = 5000;
  }
}

static void update_splice(h35k_multishift_config *params, unsigned s) {
  h35k_multishift_side_params *sp = &params->side[s];
  const int16_t ms =
      params->raw[s == 0u ? H35K_MULTISHIFT_LEFT_SPLICE : H35K_MULTISHIFT_RIGHT_SPLICE];

  sp->splice_samples = h35k_ms_to_samples(ms);
  sp->splice_base = sp->splice_samples < H35K_MULTISHIFT_SPLICE_LIMIT
                        ? sp->splice_samples
                        : H35K_MULTISHIFT_SPLICE_LIMIT;
  const int16_t divisor = (int16_t)((sp->splice_base >> 1) - 3);
  sp->shortest = divisor;
  sp->max_splice_coef =
      h35k_mul_u16_lo((int16_t)(divisor != 0 ? (int16_t)(32767 / divisor) : 0), 12);
  sp->splice_step = (int16_t)(sp->max_splice_coef >> 6);
  update_pitch_delay(params, s);
  update_pitch(params, s);
}

static void update_mix_bus(h35k_multishift_config *params, unsigned bus) {
  const int16_t level = params->raw[H35K_MULTISHIFT_LEFT_PITCH_LEVEL + bus];
  const int16_t pan = params->raw[H35K_MULTISHIFT_LEFT_PITCH_PAN + bus];
  const int16_t pan_word = h35k_percent_q15(h35k_q15_mul_frac(5, (int16_t)(pan - 10)));
  const int16_t spread = h35k_add_i16(h35k_q15_mul(pan_word, params->image_scale), 16383);
  const int16_t lvl_q15 = h35k_percent_q15(level);
  const int16_t right = h35k_q15_mul(lvl_q15, spread);
  const int16_t left = h35k_add_i16(lvl_q15, (int16_t)(0u - (uint16_t)right));

  params->side[0].mix_gain[bus] = left;
  params->side[1].mix_gain[bus] = right;
}

static void update_feedback_gain(h35k_multishift_config *params, unsigned s, unsigned slot) {
  const unsigned knob = s == 0u ? (H35K_MULTISHIFT_LEFT_FEEDBACK_1 + slot)
                                : (H35K_MULTISHIFT_RIGHT_FEEDBACK_1 + slot);
  params->side[s].fb_gain[slot] =
      h35k_q15_mul(h35k_percent_q15(params->raw[knob]), params->fb_scale);
}

static void load_defaults(h35k_multishift_config *params) {
  static const int16_t k_default_raw[H35K_MULTISHIFT_KNOBS] = {
      12, 25, 175, -12, 25,  350, 100, 0, 100, 50, 50, 50, 50, 0, 20, 7,  14,
      70, 70, 0,   2,   -70, 70,  0,   2, 0,   1,  1,  16, 0,  1, 1,  16,
  };

  memset(params, 0, sizeof *params);
  memcpy(params->raw, k_default_raw, sizeof k_default_raw);
  params->image_scale = 0x7FFF;

  for (unsigned s = 0u; s < H35K_CHANNELS; s++) {
    h35k_multishift_side_params *sp = &params->side[s];
    sp->rate = s == 0u ? -13 : 13;
    sp->window_low = 0x0711;
    sp->window_high = 0x09D3;
    sp->xfade_step = 17;
    sp->xfade_step_base = 1;
    sp->splice_step = 17;
    sp->max_splice_coef = 1116;
    sp->splice_samples = 706;
    sp->splice_base = 706;
    sp->shortest = 350;
    sp->fixed_delay = s == 0u ? 0x1E26u : 0x3C4Bu;
    sp->fb_src[0] = 0u;
    sp->fb_src[1] = 2u;
    sp->deglitch = 1u;
    sp->timer_count = MULTISHIFT_TIMER_BOOT;
    sp->timer_pending = 1u;
  }
  for (unsigned b = 0u; b < 4u; b++) {
    update_mix_bus(params, b);
  }

  h35k_mix_codes(100, &params->mix_dry[0], &params->mix_wet[0]);
  h35k_mix_codes(100, &params->mix_dry[1], &params->mix_wet[1]);
}

void h35k_multishift_apply_knob(h35k_multishift_config *params, unsigned knob, int16_t value) {
  params->raw[knob] = value;

  switch (knob) {
  case H35K_MULTISHIFT_LEFT_PITCH:
  case H35K_MULTISHIFT_LEFT_DIRECTION:
  case H35K_MULTISHIFT_LEFT_XFADE:
    update_pitch(params, 0u);
    break;
  case H35K_MULTISHIFT_RIGHT_PITCH:
  case H35K_MULTISHIFT_RIGHT_DIRECTION:
  case H35K_MULTISHIFT_RIGHT_XFADE:
    update_pitch(params, 1u);
    break;
  case H35K_MULTISHIFT_LEFT_PITCH_DELAY:
    update_pitch_delay(params, 0u);
    break;
  case H35K_MULTISHIFT_RIGHT_PITCH_DELAY:
    update_pitch_delay(params, 1u);
    break;
  case H35K_MULTISHIFT_LEFT_DELAY:
    params->side[0].fixed_delay = (uint16_t)h35k_ms_to_samples(value);
    break;
  case H35K_MULTISHIFT_RIGHT_DELAY:
    params->side[1].fixed_delay = (uint16_t)h35k_ms_to_samples(value);
    break;
  case H35K_MULTISHIFT_MIX:
    h35k_mix_codes(value, &params->mix_dry[0], &params->mix_wet[0]);
    h35k_mix_codes(value, &params->mix_dry[1], &params->mix_wet[1]);
    break;
  case H35K_MULTISHIFT_FEEDBACK:
    params->fb_scale = h35k_scale_q15(value);
    update_feedback_gain(params, 0u, 0u);
    update_feedback_gain(params, 0u, 1u);
    update_feedback_gain(params, 1u, 0u);
    update_feedback_gain(params, 1u, 1u);
    break;
  case H35K_MULTISHIFT_IMAGE:
    params->image_scale = h35k_percent_q15(value);
    for (unsigned b = 0u; b < 4u; b++) {
      update_mix_bus(params, b);
    }
    break;
  case H35K_MULTISHIFT_LEFT_FEEDBACK_1:
    update_feedback_gain(params, 0u, 0u);
    break;
  case H35K_MULTISHIFT_LEFT_FEEDBACK_2:
    update_feedback_gain(params, 0u, 1u);
    break;
  case H35K_MULTISHIFT_RIGHT_FEEDBACK_1:
    update_feedback_gain(params, 1u, 0u);
    break;
  case H35K_MULTISHIFT_RIGHT_FEEDBACK_2:
    update_feedback_gain(params, 1u, 1u);
    break;
  case H35K_MULTISHIFT_LEFT_FEEDBACK_1_SOURCE:
    params->side[0].fb_src[0] = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_LEFT_FEEDBACK_2_SOURCE:
    params->side[0].fb_src[1] = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_RIGHT_FEEDBACK_1_SOURCE:
    params->side[1].fb_src[0] = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_RIGHT_FEEDBACK_2_SOURCE:
    params->side[1].fb_src[1] = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_LEFT_DEGLITCH:
    params->side[0].deglitch = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_RIGHT_DEGLITCH:
    params->side[1].deglitch = (uint8_t)value;
    break;
  case H35K_MULTISHIFT_LEFT_SPLICE:
    update_splice(params, 0u);
    break;
  case H35K_MULTISHIFT_RIGHT_SPLICE:
    update_splice(params, 1u);
    break;
  default:
    if (knob >= H35K_MULTISHIFT_LEFT_PITCH_LEVEL && knob <= H35K_MULTISHIFT_RIGHT_DELAY_LEVEL) {
      update_mix_bus(params, knob - H35K_MULTISHIFT_LEFT_PITCH_LEVEL);
    } else if (knob >= H35K_MULTISHIFT_LEFT_PITCH_PAN && knob <= H35K_MULTISHIFT_RIGHT_DELAY_PAN) {
      update_mix_bus(params, knob - H35K_MULTISHIFT_LEFT_PITCH_PAN);
    }
    break;
  }
}

int h35k_multishift_setup_config(const h35k_multishift_setup_raw *raw,
                                 h35k_multishift_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t clamped[H35K_MULTISHIFT_KNOBS] = {
      (int16_t)h35k_clamp(raw->left_pitch, left_pitch_MIN, left_pitch_MAX),
      (int16_t)h35k_clamp(raw->left_pitch_delay, left_pitch_delay_MIN, left_pitch_delay_MAX),
      (int16_t)h35k_clamp(raw->left_delay, left_delay_MIN, left_delay_MAX),
      (int16_t)h35k_clamp(raw->right_pitch, right_pitch_MIN, right_pitch_MAX),
      (int16_t)h35k_clamp(raw->right_pitch_delay, right_pitch_delay_MIN, right_pitch_delay_MAX),
      (int16_t)h35k_clamp(raw->right_delay, right_delay_MIN, right_delay_MAX),
      (int16_t)h35k_clamp(raw->mix, mix_MIN, mix_MAX),
      (int16_t)h35k_clamp(raw->feedback, feedback_MIN, feedback_MAX),
      (int16_t)h35k_clamp(raw->image, image_MIN, image_MAX),
      (int16_t)h35k_clamp(raw->left_pitch_level, left_pitch_level_MIN, left_pitch_level_MAX),
      (int16_t)h35k_clamp(raw->right_pitch_level, right_pitch_level_MIN, right_pitch_level_MAX),
      (int16_t)h35k_clamp(raw->left_delay_level, left_delay_level_MIN, left_delay_level_MAX),
      (int16_t)h35k_clamp(raw->right_delay_level, right_delay_level_MIN, right_delay_level_MAX),
      (int16_t)h35k_clamp(raw->left_pitch_pan, left_pitch_pan_MIN, left_pitch_pan_MAX),
      (int16_t)h35k_clamp(raw->right_pitch_pan, right_pitch_pan_MIN, right_pitch_pan_MAX),
      (int16_t)h35k_clamp(raw->left_delay_pan, left_delay_pan_MIN, left_delay_pan_MAX),
      (int16_t)h35k_clamp(raw->right_delay_pan, right_delay_pan_MIN, right_delay_pan_MAX),
      (int16_t)h35k_clamp(raw->left_feedback_1, left_feedback_1_MIN, left_feedback_1_MAX),
      (int16_t)h35k_clamp(raw->left_feedback_2, left_feedback_2_MIN, left_feedback_2_MAX),
      (int16_t)h35k_clamp(raw->left_feedback_1_source, left_feedback_1_source_MIN,
                          left_feedback_1_source_MAX),
      (int16_t)h35k_clamp(raw->left_feedback_2_source, left_feedback_2_source_MIN,
                          left_feedback_2_source_MAX),
      (int16_t)h35k_clamp(raw->right_feedback_1, right_feedback_1_MIN, right_feedback_1_MAX),
      (int16_t)h35k_clamp(raw->right_feedback_2, right_feedback_2_MIN, right_feedback_2_MAX),
      (int16_t)h35k_clamp(raw->right_feedback_1_source, right_feedback_1_source_MIN,
                          right_feedback_1_source_MAX),
      (int16_t)h35k_clamp(raw->right_feedback_2_source, right_feedback_2_source_MIN,
                          right_feedback_2_source_MAX),
      (int16_t)h35k_clamp(raw->left_direction, left_direction_MIN, left_direction_MAX),
      (int16_t)h35k_clamp(raw->left_xfade, left_xfade_MIN, left_xfade_MAX),
      (int16_t)h35k_clamp(raw->left_deglitch, left_deglitch_MIN, left_deglitch_MAX),
      (int16_t)h35k_clamp(raw->left_splice, left_splice_MIN, left_splice_MAX),
      (int16_t)h35k_clamp(raw->right_direction, right_direction_MIN, right_direction_MAX),
      (int16_t)h35k_clamp(raw->right_xfade, right_xfade_MIN, right_xfade_MAX),
      (int16_t)h35k_clamp(raw->right_deglitch, right_deglitch_MIN, right_deglitch_MAX),
      (int16_t)h35k_clamp(raw->right_splice, right_splice_MIN, right_splice_MAX),
  };

  load_defaults(config);
  for (unsigned k = 0u; k < H35K_MULTISHIFT_KNOBS; k++) {
    if (clamped[k] != config->raw[k]) {
      h35k_multishift_apply_knob(config, k, clamped[k]);
    }
  }
  return 0;
}
