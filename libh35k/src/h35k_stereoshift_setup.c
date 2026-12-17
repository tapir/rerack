#include "h35k_stereoshift_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_shift_design.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_STEREOSHIFT_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_stereoshift_setup_config(const h35k_stereoshift_setup_raw *raw,
                                  h35k_stereoshift_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  h35k_shift_core_config *c = &config->core;
  c->mode = H35K_SHIFT_CORE_MODE_STEREO;

  h35k_shift_design_mix(c, 0u, raw->mix);
  h35k_shift_design_mix(c, 1u, raw->mix);
  const uint8_t fb = h35k_feedback_code(raw->feedback);
  c->feedback_code[0] = fb;
  c->feedback_code[1] = fb;

  const int16_t synth = h35k_synth_divide(raw->pitch);
  c->synth_word[0] = synth;
  c->synth_word[1] = synth;
  h35k_shift_design_deglitch_delays(c, raw->low_note, raw->high_note, raw->source, raw->delay,
                                    raw->delay, 500);
  /* Stereo Shift uses half the normalized scale (1500 vs 3000) so summing L+R
   * correlations in mode 1 stays within Q15 headroom. */
  c->deglitch.scale = 1500;
  c->glide = 1u;
  c->stereo_deglitch_both =
      (uint8_t)h35k_clamp(raw->deglitch_mode, deglitch_mode_MIN, deglitch_mode_MAX);
  return 0;
}
