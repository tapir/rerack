#include "h35k_layeredshift_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_shift_design.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_LAYEREDSHIFT_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_layeredshift_setup_config(const h35k_layeredshift_setup_raw *raw,
                                   h35k_layeredshift_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  h35k_shift_core_config *c = &config->core;
  c->mode = H35K_SHIFT_CORE_MODE_LAYERED;

  h35k_shift_design_mix(c, 0u, raw->left_mix);
  h35k_shift_design_mix(c, 1u, raw->right_mix);
  c->feedback_code[0] = h35k_feedback_code(raw->left_feedback);
  c->feedback_code[1] = h35k_feedback_code(raw->right_feedback);

  c->synth_word[0] = h35k_synth_divide(raw->left_pitch);
  c->synth_word[1] = h35k_synth_divide(raw->right_pitch);
  h35k_shift_design_deglitch_delays(c, raw->low_note, raw->high_note, raw->source, raw->left_delay,
                                    raw->right_delay, 1000);
  c->glide = (uint8_t)h35k_clamp(raw->sustain, sustain_MIN, sustain_MAX);
  return 0;
}
