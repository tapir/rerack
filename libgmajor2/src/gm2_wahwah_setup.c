#include "gm2_wahwah_setup.h"

#include "gm2_dsp_math.h"
#include "gm2_mix.h"
#include "gm2_swf.h"
#include "gm2_wah_design.h"

/* The descriptor windows P:0x0832CB clamps the raw values into. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  GM2_WAHWAH_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int gm2_wahwah_setup_config(const gm2_context *context, const gm2_wahwah_setup_raw *raw,
                            gm2_wahwah_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  const int sweep = gm2_clamp_raw(raw->sweep, sweep_MIN, sweep_MAX);

  config->shift = gm2_wah_design_shift(raw->range);
  /* P:0x09250B: the divide leaves 100 % a hair above one, so the word rails. */
  config->sweep = gm2_swf_to_q23(gm2_swf_div(gm2_swf_from_int(sweep), gm2_swf_hundred));
  gm2_mix_words(raw->out_level, raw->mix, &config->wet, &config->dry);
  return 0;
}
