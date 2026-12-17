/* Dual Delay setup, Delay block subtype 2: the twenty coefficient words X+0..19,
 * the Mix pair X:0x098ED0/X:0x098ED1 and both tap offsets, from Delay 1, Delay 2,
 * Tempo 1, Tempo 2, Feedback 1, Feedback 2, Feedback Hi-Cut, Feedback Lo-Cut,
 * Pan 1, Pan 2 and Mix, all published by P:0x09423F.
 */
#include "gm2_dualdelay_setup.h"

#include "gm2_delay_design.h"
#include "gm2_mix.h"

/* The descriptor windows P:0x0832CB clamps the raw values into. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  GM2_DUALDELAY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int gm2_dualdelay_setup_config(const gm2_context *context, const gm2_dualdelay_setup_raw *raw,
                               gm2_dualdelay_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }

  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, rate);

  gm2_mix_words(raw->out_level, raw->mix, &config->wet, &config->dry);

  gm2_delay_design_matrix(GM2_DELAY_DESIGN_DUALDELAY, raw->feedback_1, raw->feedback_2,
                          &config->coef[GM2_DELAY_CORE_INPUT]);
  gm2_delay_design_output(GM2_DELAY_DESIGN_DUALDELAY, 0, raw->pan_1, raw->pan_2, config->wet,
                          &config->coef[GM2_DELAY_CORE_OUTPUT]);
  gm2_delay_design_filters(&rate_words, GM2_DELAY_DESIGN_DUALDELAY, raw->fb_hi_cut, raw->fb_lo_cut,
                           &config->coef[GM2_DELAY_CORE_FILTER]);

  config->tap_offset[0] = gm2_delay_design_tap(&rate_words, raw->delay_1, delay_1_MIN, delay_1_MAX,
                                               raw->tempo_1, raw->beat_ms, 0u);
  config->tap_offset[1] = gm2_delay_design_tap(&rate_words, raw->delay_2, delay_2_MIN, delay_2_MAX,
                                               raw->tempo_2, raw->beat_ms, 1u);
  return 0;
}

unsigned gm2_dualdelay_tempo(const gm2_context *context, const gm2_dualdelay_setup_raw *raw,
                             gm2_tempo_result out[GM2_DUALDELAY_TEMPO_ENTRIES]) {
  gm2_dualdelay_config config;
  if (raw == NULL || out == NULL || gm2_dualdelay_setup_config(context, raw, &config) != 0) {
    return 0;
  }
  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, gm2_context_rate(context));
  out[0] = gm2_delay_design_tempo(&rate_words, config.tap_offset[0], 0u, raw->tempo_1);
  out[1] = gm2_delay_design_tempo(&rate_words, config.tap_offset[1], 1u, raw->tempo_2);
  return GM2_DUALDELAY_TEMPO_ENTRIES;
}
