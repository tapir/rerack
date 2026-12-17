#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_stereoshift.h"
#include "h35k_stereoshift_setup.h"

/* delay + splice_step + synth + initial_splice + 9 deglitch + deg_mode + 4 Mix + 1 Feedback. */
#define STEREOSHIFT_SETUP_WORDS 19u

/* A 500 ms delay reads 22,000 frames back. */
#define STEREOSHIFT_DELAY_HOLD 28000u

static const h35k_knob k_knobs[H35K_STEREOSHIFT_KNOBS] = {
    {"mix", 0, 100, 100, 0, 0, 0, 0},        {"feedback", 0, 100, 0, 0, 0, 0, 0},
    {"pitch", -2400, 1200, 700, 0, 0, 0, 0}, {"delay", 0, 500, 25, STEREOSHIFT_DELAY_HOLD, 0, 0, 0},
    {"low note", 0, 46, 12, 0, 0, 0, 0},     {"highnote", 0, 4, 2, 0, 0, 0, 0},
    {"source", 5, 95, 90, 0, 0, 0, 0},       {"deg mode", 0, 1, 0, 0, 0, 0, 0},
};

static void stereoshift_raw(const int32_t *values, h35k_stereoshift_setup_raw *raw) {
  *raw = (h35k_stereoshift_setup_raw){
      .mix = (int)values[H35K_STEREOSHIFT_MIX],
      .feedback = (int)values[H35K_STEREOSHIFT_FEEDBACK],
      .pitch = (int)values[H35K_STEREOSHIFT_PITCH],
      .delay = (int)values[H35K_STEREOSHIFT_DELAY],
      .low_note = (int)values[H35K_STEREOSHIFT_LOW_NOTE],
      .high_note = (int)values[H35K_STEREOSHIFT_HIGH_NOTE],
      .source = (int)values[H35K_STEREOSHIFT_SOURCE],
      .deglitch_mode = (int)values[H35K_STEREOSHIFT_DEGLITCH_MODE],
  };
}

static void stereoshift_words(const h35k_stereoshift_config *config, int16_t *words) {
  const h35k_shift_core_config *c = &config->core;
  words[0] = c->delay_target[0];
  words[1] = c->splice_step[0];
  words[2] = c->synth_word[1];
  words[3] = c->initial_splice[0];
  for (unsigned i = 0u; i < 5u; i++) {
    words[4u + i] = c->deglitch.filter[i];
  }
  words[9] = c->deglitch.table_words;
  words[10] = c->deglitch.shortest;
  words[11] = c->deglitch.multiplier;
  words[12] = c->deglitch.threshold;
  words[13] = (int16_t)c->stereo_deglitch_both;
  words[14] = c->mix_dry[0];
  words[15] = c->mix_wet[0];
  words[16] = c->mix_dry[1];
  words[17] = c->mix_wet[1];
  words[18] = (int16_t)c->feedback_code[0];
}

H35K_EFFECT_DEFINE_DA(stereoshift, stereoshift, k_knobs, stereoshift_raw, stereoshift_words,
                      STEREOSHIFT_SETUP_WORDS)
