#include "h35k.h"
#include "h35k_digiplex_words.h"
#include "h35k_effect.h"
#include "h35k_longdigiplex.h"
#include "h35k_longdigiplex_setup.h"

#define LONGDIGIPLEX_SETUP_WORDS (H35K_DIGIPLEX_SETUP_WORDS + 4u)

static const h35k_knob k_knobs[H35K_LONGDIGIPLEX_KNOBS] = {
    {"delay", 0, 1400, 1000, H35K_EFFECT_HOLD, 0, 0, 0},
    {"feedback", -100, 99, 25, 0, 0, 0, 0},
    {"repeat", 0, 1, 1, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"glide sp", 0, 100, 20, 0, 0, 0, 0},
    {"glide en", 0, 1, 0, 0, 0, 0, 0},
};

static void longdigiplex_raw(const int32_t *values, h35k_longdigiplex_setup_raw *raw) {
  *raw = (h35k_longdigiplex_setup_raw){
      .delay = (int)values[H35K_LONGDIGIPLEX_DELAY],
      .feedback = (int)values[H35K_LONGDIGIPLEX_FEEDBACK],
      .repeat = (int)values[H35K_LONGDIGIPLEX_REPEAT],
      .mix = (int)values[H35K_LONGDIGIPLEX_MIX],
      .glide_speed = (int)values[H35K_LONGDIGIPLEX_GLIDE_SPEED],
      .glide_enable = (int)values[H35K_LONGDIGIPLEX_GLIDE_ENABLE],
  };
}

static void longdigiplex_words(const h35k_longdigiplex_config *config, int16_t *words) {
  h35k_digiplex_pack_words(&config->core, config->mix_dry, config->mix_wet, words);
}

H35K_EFFECT_DEFINE(longdigiplex, longdigiplex, k_knobs, longdigiplex_raw, longdigiplex_words,
                   LONGDIGIPLEX_SETUP_WORDS)
