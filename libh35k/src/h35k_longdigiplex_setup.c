#include "h35k_longdigiplex_setup.h"

#include "h35k_digiplex_design.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_LONGDIGIPLEX_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_longdigiplex_setup_config(const h35k_longdigiplex_setup_raw *raw,
                                   h35k_longdigiplex_config *config) {
  static const int16_t k_base_init[H35K_DIGIPLEX_CORE_LINES] = {
      (int16_t)0xAC10, 0x058D, 0x089D, 0x0581, 0x0597, 0x0CF5,
  };
  static const uint16_t k_delay_ms[H35K_DIGIPLEX_CORE_LINES] = {1000u, 32u, 50u, 32u, 32u, 75u};

  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t delay = (int16_t)h35k_clamp(raw->delay, delay_MIN, delay_MAX);
  const int16_t feedback = (int16_t)h35k_clamp(raw->feedback, feedback_MIN, feedback_MAX);
  const int16_t repeat = (int16_t)h35k_clamp(raw->repeat, repeat_MIN, repeat_MAX);
  const int16_t mix = (int16_t)h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  const int16_t glide_speed =
      (int16_t)h35k_clamp(raw->glide_speed, glide_speed_MIN, glide_speed_MAX);
  const int16_t glide_enable =
      (int16_t)h35k_clamp(raw->glide_enable, glide_enable_MIN, glide_enable_MAX);

  memset(config, 0, sizeof *config);
  config->raw[H35K_LONGDIGIPLEX_DELAY] = delay;
  config->raw[H35K_LONGDIGIPLEX_FEEDBACK] = feedback;
  config->raw[H35K_LONGDIGIPLEX_REPEAT] = repeat;
  config->raw[H35K_LONGDIGIPLEX_MIX] = mix;
  config->raw[H35K_LONGDIGIPLEX_GLIDE_SPEED] = glide_speed;
  config->raw[H35K_LONGDIGIPLEX_GLIDE_ENABLE] = glide_enable;

  config->core.gain_r[0] = 0x7850;
  config->core.gain_l[0] = 0x7850;
  config->core.feedback[0] = h35k_digiplex_design_feedback_word(feedback, 0x7FFF);
  config->core.repeat_flag = repeat != 0 ? -1 : 0;
  for (unsigned i = 1u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    config->core.line_offset[i] = (uint16_t)(int16_t)-2;
  }
  for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    config->core.base_delay[i] = k_base_init[i];
    config->core.target[i] = k_base_init[i];
  }
  config->core.init_current[0] = (int16_t)0xAC10;

  if (delay != 1000) {
    const int16_t word = h35k_digiplex_design_delay_word(
        (uint16_t)delay, h35k_digiplex_design_delay_coeff[0], 0x7FFF);
    const int16_t rate =
        h35k_digiplex_design_glide_rate(h35k_digiplex_design_glide_internal(glide_speed));
    if (glide_speed != 20) {
      for (unsigned i = 0u; i < H35K_DIGIPLEX_CORE_LINES; i++) {
        const uint16_t ms = i == 0u ? (uint16_t)delay : k_delay_ms[i];
        const int16_t w =
            h35k_digiplex_design_delay_word(ms, h35k_digiplex_design_delay_coeff[i], 0x7FFF);
        config->core.base_delay[i] = w;
        config->core.target[i] = w;
        config->core.rate[i] = rate;
      }
    } else {
      config->core.base_delay[0] = word;
      config->core.target[0] = word;
      config->core.rate[0] = 0x1999;
    }
  }

  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
