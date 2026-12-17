/* Ping Pong Delay setup, Delay block subtype 0: the twenty coefficient words
 * X+0..19, the Mix pair X:0x098ED0/X:0x098ED1 and both tap offsets, from Delay,
 * Tempo, Width, Feedback, Feedback Hi-Cut, Feedback Lo-Cut and Mix, all published
 * by the block's activation P:0x09423F.
 */
#include "gm2_pingpong_setup.h"

#include "gm2_delay_design.h"
#include "gm2_mix.h"

/* The descriptor windows P:0x0832CB clamps the raw values into. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  GM2_PINGPONG_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int gm2_pingpong_setup_config(const gm2_context *context, const gm2_pingpong_setup_raw *raw,
                              gm2_pingpong_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }

  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, rate);

  gm2_mix_words(raw->out_level, raw->mix, &config->wet, &config->dry);

  gm2_delay_design_matrix(GM2_DELAY_DESIGN_PINGPONG, raw->feedback, 0,
                          &config->coef[GM2_DELAY_CORE_INPUT]);
  gm2_delay_design_output(GM2_DELAY_DESIGN_PINGPONG, raw->width, 0, 0, config->wet,
                          &config->coef[GM2_DELAY_CORE_OUTPUT]);
  gm2_delay_design_filters(&rate_words, GM2_DELAY_DESIGN_PINGPONG, raw->fb_hi_cut, raw->fb_lo_cut,
                           &config->coef[GM2_DELAY_CORE_FILTER]);

  /* Both lines run at the one delay time. */
  for (unsigned line = 0; line < GM2_DELAY_CORE_LINES; line++) {
    config->tap_offset[line] = gm2_delay_design_tap(&rate_words, raw->delay, delay_MIN, delay_MAX,
                                                    raw->tempo, raw->beat_ms, line);
  }
  return 0;
}

unsigned gm2_pingpong_tempo(const gm2_context *context, const gm2_pingpong_setup_raw *raw,
                            gm2_tempo_result out[GM2_PINGPONG_TEMPO_ENTRIES]) {
  gm2_pingpong_config config;
  if (raw == NULL || out == NULL || gm2_pingpong_setup_config(context, raw, &config) != 0) {
    return 0;
  }
  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, gm2_context_rate(context));
  out[0] = gm2_delay_design_tempo(&rate_words, config.tap_offset[0], 0u, raw->tempo);
  return GM2_PINGPONG_TEMPO_ENTRIES;
}
