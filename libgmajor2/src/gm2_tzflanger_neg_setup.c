#include "gm2_tzflanger_neg_setup.h"

#include "gm2_lfo.h"
#include "gm2_moddelay_design.h"
#include "gm2_rate.h"

int gm2_tzflanger_neg_setup_config(const gm2_context *context,
                                   const gm2_tzflanger_neg_setup_raw *raw,
                                   gm2_tzflanger_neg_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }

  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, rate);

  const gm2_moddelay_design_raw design = {
      .speed = raw->speed,
      .depth = raw->depth,
      .tempo = raw->tempo,
      .feedback = raw->feedback,
      .fb_cut = raw->fb_cut,
      .beat_ms = raw->beat_ms,
      .out_level = raw->out_level,
  };
  gm2_moddelay_design(&rate_words, GM2_MODDELAY_DESIGN_TZFLANGER_NEG, &design, config);
  return 0;
}

unsigned gm2_tzflanger_neg_tempo(const gm2_context *context, const gm2_tzflanger_neg_setup_raw *raw,
                                 gm2_tempo_result out[GM2_TZFLANGER_NEG_TEMPO_ENTRIES]) {
  gm2_tzflanger_neg_config config;
  if (raw == NULL || out == NULL || gm2_tzflanger_neg_setup_config(context, raw, &config) != 0) {
    return 0;
  }
  out[0] = gm2_lfo_tempo(context, config.coef[GM2_MODDELAY_CORE_LFO_STEP], 1u, raw->speed,
                         raw->tempo, raw->beat_ms);
  return GM2_TZFLANGER_NEG_TEMPO_ENTRIES;
}
