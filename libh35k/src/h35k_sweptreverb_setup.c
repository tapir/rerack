#include "h35k_sweptreverb_setup.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_SWEPTREVERB_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

void h35k_sweptreverb_apply_knob(h35k_sweptreverb_config *params, unsigned knob, int16_t value,
                                 int16_t target[6], int16_t current[6]) {
  params->raw[knob] = value;
  switch (knob) {
  case H35K_SWEPTREVERB_M_DELAY:
    h35k_digiplex_design_sweep_apply_m_delay(&params->sweep, value, params->rate,
                                             params->base_delay, params->depth, target, current);
    return;
  case H35K_SWEPTREVERB_M_RATE:
    h35k_digiplex_design_sweep_apply_m_rate(&params->sweep, value, params->rate);
    break;
  case H35K_SWEPTREVERB_M_DEPTH:
    h35k_digiplex_design_sweep_apply_m_depth(&params->sweep, value, params->depth);
    break;
  case H35K_SWEPTREVERB_M_FDBACK:
    if (params->raw[H35K_SWEPTREVERB_REPEAT] != 0) {
      params->feedback_gain = h35k_digiplex_design_reverb_feedback(value);
      params->input_gain = 0x7FFF;
    }
    break;
  case H35K_SWEPTREVERB_REPEAT:
    if (value != 0) {
      params->feedback_gain =
          h35k_digiplex_design_reverb_feedback(params->raw[H35K_SWEPTREVERB_M_FDBACK]);
      params->input_gain = 0x7FFF;
    } else {
      params->feedback_gain = 0x78AF;
      params->input_gain = 0;
    }
    break;
  case H35K_SWEPTREVERB_GLIDE_SPEED:
    h35k_digiplex_design_sweep_apply_glide_speed(
        &params->sweep, value, params->rate, params->base_delay, params->depth, target, current);
    return;
  case H35K_SWEPTREVERB_GLIDE_ENABLE:
    h35k_digiplex_design_sweep_apply_glide_enable(&params->sweep, value);
    break;
  default:
    if (knob >= H35K_SWEPTREVERB_RATE1 && knob < H35K_SWEPTREVERB_RATE1 + H35K_SWEPTREVERB_LINES) {
      h35k_digiplex_design_sweep_apply_rate(&params->sweep, knob - H35K_SWEPTREVERB_RATE1, value,
                                            params->rate);
    } else if (knob >= H35K_SWEPTREVERB_DEPTH1 &&
               knob < H35K_SWEPTREVERB_DEPTH1 + H35K_SWEPTREVERB_LINES) {
      h35k_digiplex_design_sweep_apply_depth(&params->sweep, knob - H35K_SWEPTREVERB_DEPTH1, value,
                                             params->depth);
    } else if (knob >= H35K_SWEPTREVERB_DELAY1 &&
               knob < H35K_SWEPTREVERB_DELAY1 + H35K_SWEPTREVERB_LINES) {
      h35k_digiplex_design_sweep_apply_delay(&params->sweep, knob - H35K_SWEPTREVERB_DELAY1, value,
                                             params->rate, params->base_delay, params->depth,
                                             target, current);
      return;
    }
    break;
  }
  h35k_digiplex_design_sweep_tick(&params->sweep, 0, params->rate, params->base_delay,
                                  params->depth, target, current);
}

int h35k_sweptreverb_setup_config(const h35k_sweptreverb_setup_raw *raw,
                                  h35k_sweptreverb_config *config) {
  static const int16_t k_default_raw[H35K_SWEPTREVERB_KNOBS] = {
      100, 10, 2,  70, 100, 1,  20, 0,  9,  8,  7,  10, 6,
      5,   40, 40, 40, 40,  40, 40, 45, 51, 57, 63, 79, 91,
  };
  static const uint16_t k_offsets[H35K_SWEPTREVERB_LINES] = {
      0x0000u, 0x2A94u, 0x5528u, 0x7FBCu, 0xAA50u, 0xD4E4u,
  };
  static const int16_t k_default_rate[H35K_SWEPTREVERB_LINES] = {
      0x0127, 0x0106, 0x00E5, 0x0148, 0x00C5, 0x00A4,
  };
  static const int16_t k_default_base[H35K_SWEPTREVERB_LINES] = {
      0x07E7, 0x08CC, 0x09CC, 0x0ACF, 0x0DA4, 0x0FAD,
  };

  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t value[H35K_SWEPTREVERB_KNOBS] = {
      (int16_t)h35k_clamp(raw->m_delay, m_delay_MIN, m_delay_MAX),
      (int16_t)h35k_clamp(raw->m_rate, m_rate_MIN, m_rate_MAX),
      (int16_t)h35k_clamp(raw->m_depth, m_depth_MIN, m_depth_MAX),
      (int16_t)h35k_clamp(raw->m_fdback, m_fdback_MIN, m_fdback_MAX),
      (int16_t)h35k_clamp(raw->mix, mix_MIN, mix_MAX),
      (int16_t)h35k_clamp(raw->repeat, repeat_MIN, repeat_MAX),
      (int16_t)h35k_clamp(raw->glide_speed, glide_speed_MIN, glide_speed_MAX),
      (int16_t)h35k_clamp(raw->glide_enable, glide_enable_MIN, glide_enable_MAX),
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
  };

  memset(config, 0, sizeof *config);
  memcpy(config->raw, k_default_raw, sizeof k_default_raw);
  h35k_digiplex_design_sweep_init(
      &config->sweep, 100, 10, 2, &k_default_raw[H35K_SWEPTREVERB_DELAY1],
      &k_default_raw[H35K_SWEPTREVERB_DEPTH1], &k_default_raw[H35K_SWEPTREVERB_RATE1]);

  config->feedback_gain = 0x547A;
  config->input_gain = 0x7FFF;
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    config->line_offset[i] = k_offsets[i];
    config->rate[i] = k_default_rate[i];
    config->base_delay[i] = k_default_base[i];
    config->depth[i] = 0x0023;
    config->target[i] = k_default_base[i];
    config->init_current[i] = k_default_base[i];
  }

  for (unsigned k = 0u; k < H35K_SWEPTREVERB_KNOBS; k++) {
    if (value[k] != config->raw[k]) {
      h35k_sweptreverb_apply_knob(config, k, value[k], config->target, config->init_current);
    }
  }
  h35k_digiplex_design_sweep_settle(&config->sweep, config->rate, config->base_delay, config->depth,
                                    config->target, config->init_current);

  h35k_mix_codes(value[H35K_SWEPTREVERB_MIX], &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(value[H35K_SWEPTREVERB_MIX], &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
