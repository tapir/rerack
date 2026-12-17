#include "h35k_sweptcombs_setup.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_SWEPTCOMBS_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static void update_line_pan(h35k_digiplex_core_params *params,
                            const int16_t raw[H35K_SWEPTCOMBS_KNOBS], unsigned line) {
  const int16_t level = raw[H35K_SWEPTCOMBS_LEVEL1 + line];
  const int16_t pan = raw[H35K_SWEPTCOMBS_PAN1 + line];

  if (level == 0) {
    params->gain_r[line] = 0;
    params->gain_l[line] = 0;
    return;
  }
  const int16_t image_factor = h35k_q15_mul_frac(raw[H35K_SWEPTCOMBS_IMAGE], 327);
  const int16_t scaled = h35k_q15_mul_frac(level, 14);
  const int16_t centre = h35k_q15_mul_frac(scaled, 11);
  const int16_t offset = h35k_q15_mul(h35k_q15_mul_frac(pan, scaled), image_factor);

  params->gain_r[line] = h35k_add_i16(centre, offset);
  params->gain_l[line] = h35k_add_i16(centre, (int16_t)(0u - (uint16_t)offset));
}

static void update_line_feedback(h35k_digiplex_core_params *params,
                                 const int16_t raw[H35K_SWEPTCOMBS_KNOBS], unsigned line) {
  const int16_t fb_factor = h35k_percent_q15_low(raw[H35K_SWEPTCOMBS_M_FDBACK]);
  params->feedback[line] =
      h35k_digiplex_design_feedback_word(raw[H35K_SWEPTCOMBS_FDBACK1 + line], fb_factor);
}

void h35k_sweptcombs_apply_knob(h35k_digiplex_core_params *params,
                                h35k_digiplex_design_sweep *sweep,
                                int16_t raw[H35K_SWEPTCOMBS_KNOBS], unsigned knob, int16_t value,
                                int16_t target[6], int16_t current[6]) {
  raw[knob] = value;
  switch (knob) {
  case H35K_SWEPTCOMBS_M_DELAY:
    h35k_digiplex_design_sweep_apply_m_delay(sweep, value, params->rate, params->base_delay,
                                             params->depth, target, current);
    return;
  case H35K_SWEPTCOMBS_M_RATE:
    h35k_digiplex_design_sweep_apply_m_rate(sweep, value, params->rate);
    break;
  case H35K_SWEPTCOMBS_M_DEPTH:
    h35k_digiplex_design_sweep_apply_m_depth(sweep, value, params->depth);
    break;
  case H35K_SWEPTCOMBS_M_FDBACK:
    for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
      update_line_feedback(params, raw, i);
    }
    break;
  case H35K_SWEPTCOMBS_IMAGE:
    for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
      update_line_pan(params, raw, i);
    }
    break;
  case H35K_SWEPTCOMBS_REPEAT:
    params->repeat_flag = value != 0 ? -1 : 0;
    break;
  case H35K_SWEPTCOMBS_GLIDE_SPEED:
    h35k_digiplex_design_sweep_apply_glide_speed(sweep, value, params->rate, params->base_delay,
                                                 params->depth, target, current);
    return;
  case H35K_SWEPTCOMBS_GLIDE_ENABLE:
    h35k_digiplex_design_sweep_apply_glide_enable(sweep, value);
    break;
  case H35K_SWEPTCOMBS_STEREO:
    params->input_mono = value != 0 ? -1 : 0;
    break;
  default:
    if (knob >= H35K_SWEPTCOMBS_RATE1 && knob <= H35K_SWEPTCOMBS_RATE6) {
      h35k_digiplex_design_sweep_apply_rate(sweep, knob - H35K_SWEPTCOMBS_RATE1, value,
                                            params->rate);
    } else if (knob >= H35K_SWEPTCOMBS_DEPTH1 && knob <= H35K_SWEPTCOMBS_DEPTH6) {
      h35k_digiplex_design_sweep_apply_depth(sweep, knob - H35K_SWEPTCOMBS_DEPTH1, value,
                                             params->depth);
    } else if (knob >= H35K_SWEPTCOMBS_DELAY1 && knob <= H35K_SWEPTCOMBS_DELAY6) {
      h35k_digiplex_design_sweep_apply_delay(sweep, knob - H35K_SWEPTCOMBS_DELAY1, value,
                                             params->rate, params->base_delay, params->depth,
                                             target, current);
      return;
    } else if (knob >= H35K_SWEPTCOMBS_FDBACK1 && knob <= H35K_SWEPTCOMBS_FDBACK6) {
      update_line_feedback(params, raw, knob - H35K_SWEPTCOMBS_FDBACK1);
    } else if (knob >= H35K_SWEPTCOMBS_PAN1 && knob <= H35K_SWEPTCOMBS_PAN6) {
      update_line_pan(params, raw, knob - H35K_SWEPTCOMBS_PAN1);
    } else if (knob >= H35K_SWEPTCOMBS_LEVEL1 && knob <= H35K_SWEPTCOMBS_LEVEL6) {
      update_line_pan(params, raw, knob - H35K_SWEPTCOMBS_LEVEL1);
    }
    break;
  }
  h35k_digiplex_design_sweep_tick(sweep, 0, params->rate, params->base_delay, params->depth, target,
                                  current);
}

int h35k_sweptcombs_setup_config(const h35k_sweptcombs_setup_raw *raw,
                                 h35k_sweptcombs_config *config) {
  static const int16_t k_default_raw[H35K_SWEPTCOMBS_KNOBS] = {
      0,   10,  50,  80, 100, 1,  100, 20,  0,   0,   9,   8,   8,   7,   9,   8,
      40,  40,  40,  40, 40,  40, 179, 183, 191, 188, 185, 184, 100, 100, 100, 100,
      100, 100, -11, 11, -11, 11, -11, 11,  40,  40,  40,  40,  40,  40,
  };
  static const uint16_t k_offsets[H35K_DIGIPLEX_CORE_LINES] = {
      0x0000u, 0x2A94u, 0x5528u, 0x7FBCu, 0xAA50u, 0xD4E4u,
  };
  static const int16_t k_default_rate[H35K_DIGIPLEX_CORE_LINES] = {
      0x0127, 0x0106, 0x0106, 0x00E5, 0x0127, 0x0106,
  };

  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t value[H35K_SWEPTCOMBS_KNOBS] = {
      (int16_t)h35k_clamp(raw->m_delay, m_delay_MIN, m_delay_MAX),
      (int16_t)h35k_clamp(raw->m_rate, m_rate_MIN, m_rate_MAX),
      (int16_t)h35k_clamp(raw->m_depth, m_depth_MIN, m_depth_MAX),
      (int16_t)h35k_clamp(raw->m_fdback, m_fdback_MIN, m_fdback_MAX),
      (int16_t)h35k_clamp(raw->image, image_MIN, image_MAX),
      (int16_t)h35k_clamp(raw->repeat, repeat_MIN, repeat_MAX),
      (int16_t)h35k_clamp(raw->mix, mix_MIN, mix_MAX),
      (int16_t)h35k_clamp(raw->glide_speed, glide_speed_MIN, glide_speed_MAX),
      (int16_t)h35k_clamp(raw->glide_enable, glide_enable_MIN, glide_enable_MAX),
      (int16_t)h35k_clamp(raw->stereo, stereo_MIN, stereo_MAX),
      (int16_t)h35k_clamp(raw->rate[0], rate_0_MIN, rate_0_MAX),
      (int16_t)h35k_clamp(raw->rate[1], rate_1_MIN, rate_1_MAX),
      (int16_t)h35k_clamp(raw->rate[2], rate_2_MIN, rate_2_MAX),
      (int16_t)h35k_clamp(raw->rate[3], rate_3_MIN, rate_3_MAX),
      (int16_t)h35k_clamp(raw->rate[4], rate_4_MIN, rate_4_MAX),
      (int16_t)h35k_clamp(raw->rate[5], rate_5_MIN, rate_5_MAX),
      (int16_t)h35k_clamp(raw->depth[0], depth_0_MIN, depth_0_MAX),
      (int16_t)h35k_clamp(raw->depth[1], depth_1_MIN, depth_1_MAX),
      (int16_t)h35k_clamp(raw->depth[2], depth_2_MIN, depth_2_MAX),
      (int16_t)h35k_clamp(raw->depth[3], depth_3_MIN, depth_3_MAX),
      (int16_t)h35k_clamp(raw->depth[4], depth_4_MIN, depth_4_MAX),
      (int16_t)h35k_clamp(raw->depth[5], depth_5_MIN, depth_5_MAX),
      (int16_t)h35k_clamp(raw->delay[0], delay_0_MIN, delay_0_MAX),
      (int16_t)h35k_clamp(raw->delay[1], delay_1_MIN, delay_1_MAX),
      (int16_t)h35k_clamp(raw->delay[2], delay_2_MIN, delay_2_MAX),
      (int16_t)h35k_clamp(raw->delay[3], delay_3_MIN, delay_3_MAX),
      (int16_t)h35k_clamp(raw->delay[4], delay_4_MIN, delay_4_MAX),
      (int16_t)h35k_clamp(raw->delay[5], delay_5_MIN, delay_5_MAX),
      (int16_t)h35k_clamp(raw->fdback[0], fdback_0_MIN, fdback_0_MAX),
      (int16_t)h35k_clamp(raw->fdback[1], fdback_1_MIN, fdback_1_MAX),
      (int16_t)h35k_clamp(raw->fdback[2], fdback_2_MIN, fdback_2_MAX),
      (int16_t)h35k_clamp(raw->fdback[3], fdback_3_MIN, fdback_3_MAX),
      (int16_t)h35k_clamp(raw->fdback[4], fdback_4_MIN, fdback_4_MAX),
      (int16_t)h35k_clamp(raw->fdback[5], fdback_5_MIN, fdback_5_MAX),
      (int16_t)h35k_clamp(raw->pan[0], pan_0_MIN, pan_0_MAX),
      (int16_t)h35k_clamp(raw->pan[1], pan_1_MIN, pan_1_MAX),
      (int16_t)h35k_clamp(raw->pan[2], pan_2_MIN, pan_2_MAX),
      (int16_t)h35k_clamp(raw->pan[3], pan_3_MIN, pan_3_MAX),
      (int16_t)h35k_clamp(raw->pan[4], pan_4_MIN, pan_4_MAX),
      (int16_t)h35k_clamp(raw->pan[5], pan_5_MIN, pan_5_MAX),
      (int16_t)h35k_clamp(raw->level[0], level_0_MIN, level_0_MAX),
      (int16_t)h35k_clamp(raw->level[1], level_1_MIN, level_1_MAX),
      (int16_t)h35k_clamp(raw->level[2], level_2_MIN, level_2_MAX),
      (int16_t)h35k_clamp(raw->level[3], level_3_MIN, level_3_MAX),
      (int16_t)h35k_clamp(raw->level[4], level_4_MIN, level_4_MAX),
      (int16_t)h35k_clamp(raw->level[5], level_5_MIN, level_5_MAX),
  };

  memset(config, 0, sizeof *config);
  memcpy(config->raw, k_default_raw, sizeof k_default_raw);
  h35k_digiplex_design_sweep_init(&config->sweep, 0, 10, 50, &k_default_raw[H35K_SWEPTCOMBS_DELAY1],
                                  &k_default_raw[H35K_SWEPTCOMBS_DEPTH1],
                                  &k_default_raw[H35K_SWEPTCOMBS_RATE1]);

  config->core.repeat_flag = -1;
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    config->core.line_offset[i] = k_offsets[i];
    config->core.rate[i] = k_default_rate[i];
    config->core.base_delay[i] = h35k_digiplex_design_delay_coeff[i];
    config->core.depth[i] = 0x036E;
    config->core.target[i] = h35k_digiplex_design_delay_coeff[i];
    config->core.init_current[i] = h35k_digiplex_design_delay_coeff[i];
    update_line_pan(&config->core, config->raw, i);
    update_line_feedback(&config->core, config->raw, i);
  }

  for (unsigned k = 0u; k < H35K_SWEPTCOMBS_KNOBS; k++) {
    if (value[k] != config->raw[k]) {
      h35k_sweptcombs_apply_knob(&config->core, &config->sweep, config->raw, k, value[k],
                                 config->core.target, config->core.init_current);
    }
  }
  h35k_digiplex_design_sweep_settle(&config->sweep, config->core.rate, config->core.base_delay,
                                    config->core.depth, config->core.target,
                                    config->core.init_current);

  h35k_mix_codes(value[H35K_SWEPTCOMBS_MIX], &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(value[H35K_SWEPTCOMBS_MIX], &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
