#include "h35k_diatonicshift_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_shift_design.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_DIATONICSHIFT_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_diatonicshift_setup_config(const h35k_diatonicshift_setup_raw *raw,
                                    h35k_diatonicshift_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  h35k_shift_core_config *c = &config->core;
  c->mode = H35K_SHIFT_CORE_MODE_DIATONIC;

  h35k_shift_design_mix(c, 0u, raw->left_mix);
  h35k_shift_design_mix(c, 1u, raw->right_mix);
  c->feedback_code[0] = h35k_feedback_code(raw->left_feedback);
  c->feedback_code[1] = h35k_feedback_code(raw->right_feedback);

  config->key = (uint8_t)h35k_clamp(raw->key, key_MIN, key_MAX);
  config->voice[0] = (uint8_t)h35k_clamp(raw->left_voice, left_voice_MIN, left_voice_MAX);
  config->voice[1] = (uint8_t)h35k_clamp(raw->right_voice, right_voice_MIN, right_voice_MAX);
  config->quantize_off = (uint8_t)h35k_clamp(raw->quantize, quantize_MIN, quantize_MAX);
  /* Every step shares the first step's window. */
  for (unsigned i = 0u; i < 12u; i++) {
    config->scale_1[i] = (int16_t)h35k_clamp(raw->scale_1[i], scale_1_0_MIN, scale_1_0_MAX);
    config->scale_2[i] = (int16_t)h35k_clamp(raw->scale_2[i], scale_2_0_MIN, scale_2_0_MAX);
  }

  h35k_shift_design_deglitch_delays(c, raw->low_note, raw->high_note, raw->source, raw->delay,
                                    raw->delay, 1000);
  c->glide = 1u;

  /* At rest no note is tracked. */
  h35k_diatonicshift_synth_words(config, 0, c->synth_word);
  return 0;
}
