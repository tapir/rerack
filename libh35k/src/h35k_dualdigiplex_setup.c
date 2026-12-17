#include "h35k_dualdigiplex_setup.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_DUALDIGIPLEX_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_dualdigiplex_setup_config(const h35k_dualdigiplex_setup_raw *raw,
                                   h35k_dualdigiplex_config *config) {
  static const uint16_t k_offsets[H35K_DIGIPLEX_CORE_LINES] = {
      0u, 0x7FFFu, 0x7FFFu, 0x8000u, 0xFFFEu, 0xFFFEu,
  };
  static const int16_t k_base_init[H35K_DIGIPLEX_CORE_LINES] = {
      0x561E, 0x0459, 0x0005, 0x6720, 0x006F, 0x0069,
  };
  static const uint16_t k_delay_ms[H35K_DIGIPLEX_CORE_LINES] = {500u, 25u, 0u, 600u, 2u, 2u};

  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t delay_l = (int16_t)h35k_clamp(raw->left_delay, left_delay_MIN, left_delay_MAX);
  const int16_t delay_r = (int16_t)h35k_clamp(raw->right_delay, right_delay_MIN, right_delay_MAX);
  const int16_t fb_l =
      (int16_t)h35k_clamp(raw->left_feedback, left_feedback_MIN, left_feedback_MAX);
  const int16_t fb_r =
      (int16_t)h35k_clamp(raw->right_feedback, right_feedback_MIN, right_feedback_MAX);
  const int16_t mix_l = (int16_t)h35k_clamp(raw->left_mix, left_mix_MIN, left_mix_MAX);
  const int16_t mix_r = (int16_t)h35k_clamp(raw->right_mix, right_mix_MIN, right_mix_MAX);
  const int16_t repeat = (int16_t)h35k_clamp(raw->repeat, repeat_MIN, repeat_MAX);
  const int16_t glide_speed =
      (int16_t)h35k_clamp(raw->glide_speed, glide_speed_MIN, glide_speed_MAX);
  const int16_t glide_enable =
      (int16_t)h35k_clamp(raw->glide_enable, glide_enable_MIN, glide_enable_MAX);
  const int16_t input_mode = (int16_t)h35k_clamp(raw->input_mode, input_mode_MIN, input_mode_MAX);

  memset(config, 0, sizeof *config);
  config->raw[H35K_DUALDIGIPLEX_LEFT_DELAY] = delay_l;
  config->raw[H35K_DUALDIGIPLEX_RIGHT_DELAY] = delay_r;
  config->raw[H35K_DUALDIGIPLEX_LEFT_FEEDBACK] = fb_l;
  config->raw[H35K_DUALDIGIPLEX_RIGHT_FEEDBACK] = fb_r;
  config->raw[H35K_DUALDIGIPLEX_LEFT_MIX] = mix_l;
  config->raw[H35K_DUALDIGIPLEX_RIGHT_MIX] = mix_r;
  config->raw[H35K_DUALDIGIPLEX_REPEAT] = repeat;
  config->raw[H35K_DUALDIGIPLEX_GLIDE_SPEED] = glide_speed;
  config->raw[H35K_DUALDIGIPLEX_GLIDE_ENABLE] = glide_enable;
  config->raw[H35K_DUALDIGIPLEX_INPUT_MODE] = input_mode;

  config->core.gain_l[0] = 0x7850;
  config->core.gain_r[3] = 0x7850;
  config->core.feedback[0] = h35k_digiplex_design_feedback_word(fb_l, 0x7FFF);
  config->core.feedback[3] = h35k_digiplex_design_feedback_word(fb_r, 0x7FFF);
  config->core.input_mono = input_mode != 0 ? -1 : 0;
  config->core.repeat_flag = repeat != 0 ? -1 : 0;

  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    config->core.line_offset[i] = k_offsets[i];
    config->core.base_delay[i] = k_base_init[i];
    config->core.target[i] = k_base_init[i];
  }
  config->core.init_current[0] = 0x55F0;
  config->core.init_current[3] = 0x6721;

  int gliding = 0;
  if (delay_l != 500) {
    const int16_t word = h35k_digiplex_design_delay_word((uint16_t)delay_l, 0x0001, 0x7FFF);
    config->core.base_delay[0] = word;
    config->core.target[0] = word;
    config->core.rate[0] = 0x1999;
    gliding = 1;
  }
  if (delay_r != 600) {
    const int16_t word = h35k_digiplex_design_delay_word((uint16_t)delay_r, 0x0002, 0x7FFF);
    config->core.base_delay[3] = word;
    config->core.target[3] = word;
    config->core.rate[3] = 0x1999;
    gliding = 1;
  }
  if (gliding != 0 && glide_speed != 20) {
    const int16_t rate =
        h35k_digiplex_design_glide_rate(h35k_digiplex_design_glide_internal(glide_speed));
    for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
      const uint16_t ms = i == 0u ? (uint16_t)delay_l : i == 3u ? (uint16_t)delay_r : k_delay_ms[i];
      const int16_t w =
          h35k_digiplex_design_delay_word(ms, h35k_digiplex_design_delay_coeff[i], 0x7FFF);
      config->core.base_delay[i] = w;
      config->core.target[i] = w;
      config->core.rate[i] = rate;
    }
  }

  h35k_mix_codes(mix_l, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix_r, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
