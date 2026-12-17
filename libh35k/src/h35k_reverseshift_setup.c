#include "h35k_reverseshift_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_shift_design.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_REVERSESHIFT_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static void setup_length(h35k_shift_core_config *c, unsigned ch, int length_ms) {
  const int16_t len = (int16_t)h35k_clamp(length_ms, 1, 1400);
  const int16_t product = h35k_mul_u16_lo(len, 44);
  const int mag = product < 0 ? -(int)product : (int)product;
  const uint16_t div = (uint16_t)(mag >> 3);
  c->initial_splice[ch] = product;
  c->splice_step[ch] = div != 0u ? (int16_t)(h35k_div_u16(0x7FFFu, div, NULL) + 1u) : 0;
}

int h35k_reverseshift_setup_config(const h35k_reverseshift_setup_raw *raw,
                                   h35k_reverseshift_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  h35k_shift_core_config *c = &config->core;
  c->mode = H35K_SHIFT_CORE_MODE_REVERSE;

  h35k_shift_design_mix(c, 0u, raw->left_mix);
  h35k_shift_design_mix(c, 1u, raw->right_mix);
  c->feedback_code[0] = h35k_feedback_code(raw->left_feedback);
  c->feedback_code[1] = h35k_feedback_code(raw->right_feedback);

  c->synth_word[0] = h35k_synth_divide(raw->left_pitch);
  c->synth_word[1] = h35k_synth_divide(raw->right_pitch);
  setup_length(c, 0u, raw->left_length);
  setup_length(c, 1u, raw->right_length);
  c->glide = (uint8_t)h35k_clamp(raw->sustain, sustain_MIN, sustain_MAX);
  return 0;
}
