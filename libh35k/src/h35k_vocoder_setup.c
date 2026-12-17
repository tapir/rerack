#include "h35k_vocoder_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_VOCODER_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_vocoder_setup_config(const h35k_vocoder_setup_raw *raw, h35k_vocoder_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int formant_speed = h35k_clamp(raw->formant_speed, formant_speed_MIN, formant_speed_MAX);
  const int envelope_speed =
      h35k_clamp(raw->envelope_speed, envelope_speed_MIN, envelope_speed_MAX);
  const int formant_shift = h35k_clamp(raw->formant_shift, formant_shift_MIN, formant_shift_MAX);
  const int depth = h35k_clamp(raw->depth, depth_MIN, depth_MAX);
  const int width = h35k_clamp(raw->width, width_MIN, width_MAX);
  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  const int max_resonance = h35k_clamp(raw->max_resonance, max_resonance_MIN, max_resonance_MAX);
  const int min_error = h35k_clamp(raw->min_error, min_error_MIN, min_error_MAX);
  const int gate_threshold =
      h35k_clamp(raw->gate_threshold, gate_threshold_MIN, gate_threshold_MAX);

  memset(config, 0, sizeof *config);

  config->formant_speed = h35k_scale_q15((int16_t)formant_speed);
  config->formant_keep = (int16_t)(0x7FFF - config->formant_speed);
  config->envelope_speed = h35k_scale_q15((int16_t)envelope_speed);
  config->envelope_keep = (int16_t)(0x7FFF - config->envelope_speed);
  config->formant_shift = h35k_scale_q15((int16_t)(formant_shift >> 1));
  config->depth = h35k_percent_q15((int16_t)depth);
  config->width = h35k_tenth_ms_to_samples((int16_t)width);
  config->gate_threshold = h35k_percent_q15((int16_t)(gate_threshold >> 2));
  config->max_resonance = h35k_scale_q15((int16_t)max_resonance);
  config->min_error = h35k_scale_q15((int16_t)min_error);

  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
