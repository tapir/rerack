#include "h35k.h"
#include "h35k_digiplex_words.h"
#include "h35k_dualdigiplex.h"
#include "h35k_dualdigiplex_setup.h"
#include "h35k_effect.h"

#define DUALDIGIPLEX_SETUP_WORDS (H35K_DIGIPLEX_SETUP_WORDS + 4u)

static const h35k_knob k_knobs[H35K_DUALDIGIPLEX_KNOBS] = {
    {"l delay", 0, 700, 500, H35K_EFFECT_HOLD, 0, 0, 0},
    {"r delay", 0, 700, 600, H35K_EFFECT_HOLD, 0, 0, 0},
    {"l fdback", -100, 99, 25, 0, 0, 0, 0},
    {"r fdback", -100, 99, 25, 0, 0, 0, 0},
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"right mix", 0, 100, 100, 0, 0, 0, 0},
    {"repeat", 0, 1, 1, 0, 0, 0, 0},
    {"glide sp", 0, 100, 20, 0, 0, 0, 0},
    {"glide en", 0, 1, 0, 0, 0, 0, 0},
    {"stereo/mono", 0, 1, 0, 0, 0, 0, 0},
};

static void dualdigiplex_raw(const int32_t *values, h35k_dualdigiplex_setup_raw *raw) {
  *raw = (h35k_dualdigiplex_setup_raw){
      .left_delay = (int)values[H35K_DUALDIGIPLEX_LEFT_DELAY],
      .right_delay = (int)values[H35K_DUALDIGIPLEX_RIGHT_DELAY],
      .left_feedback = (int)values[H35K_DUALDIGIPLEX_LEFT_FEEDBACK],
      .right_feedback = (int)values[H35K_DUALDIGIPLEX_RIGHT_FEEDBACK],
      .left_mix = (int)values[H35K_DUALDIGIPLEX_LEFT_MIX],
      .right_mix = (int)values[H35K_DUALDIGIPLEX_RIGHT_MIX],
      .repeat = (int)values[H35K_DUALDIGIPLEX_REPEAT],
      .glide_speed = (int)values[H35K_DUALDIGIPLEX_GLIDE_SPEED],
      .glide_enable = (int)values[H35K_DUALDIGIPLEX_GLIDE_ENABLE],
      .input_mode = (int)values[H35K_DUALDIGIPLEX_INPUT_MODE],
  };
}

static void dualdigiplex_words(const h35k_dualdigiplex_config *config, int16_t *words) {
  h35k_digiplex_pack_words(&config->core, config->mix_dry, config->mix_wet, words);
}

H35K_EFFECT_DEFINE(dualdigiplex, dualdigiplex, k_knobs, dualdigiplex_raw, dualdigiplex_words,
                   DUALDIGIPLEX_SETUP_WORDS)
