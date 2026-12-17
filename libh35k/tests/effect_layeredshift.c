#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_layeredshift.h"
#include "h35k_layeredshift_setup.h"

/* 4 DSP words + 2 synth words + initial splice + 9 deglitch words + 4 Mix + 2 Feedback codes. */
#define LAYEREDSHIFT_SETUP_WORDS 22u

/* A 1,000 ms delay reads 44,000 frames back. */
#define LAYEREDSHIFT_DELAY_HOLD H35K_EFFECT_HOLD

static const h35k_knob k_knobs[H35K_LAYEREDSHIFT_KNOBS] = {
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"rightmix", 0, 100, 100, 0, 0, 0, 0},
    {"l fdback", 0, 100, 0, 0, 0, 0, 0},
    {"r fdback", 0, 100, 0, 0, 0, 0, 0},
    {"l pitch", -2400, 1200, 12, 0, 0, 0, 0},
    {"l delay", 0, 1000, 25, LAYEREDSHIFT_DELAY_HOLD, 0, 0, 0},
    {"r pitch", -2400, 1200, -12, 0, 0, 0, 0},
    {"r delay", 0, 1000, 25, LAYEREDSHIFT_DELAY_HOLD, 0, 0, 0},
    {"low note", 0, 46, 12, 0, 0, 0, 0},
    {"highnote", 0, 4, 2, 0, 0, 0, 0},
    {"source", 5, 95, 94, 0, 0, 0, 0},
    {"sustain", 0, 1, 1, 0, 0, 0, 0},
};

static void layeredshift_raw(const int32_t *values, h35k_layeredshift_setup_raw *raw) {
  *raw = (h35k_layeredshift_setup_raw){
      .left_mix = (int)values[H35K_LAYEREDSHIFT_LEFT_MIX],
      .right_mix = (int)values[H35K_LAYEREDSHIFT_RIGHT_MIX],
      .left_feedback = (int)values[H35K_LAYEREDSHIFT_LEFT_FEEDBACK],
      .right_feedback = (int)values[H35K_LAYEREDSHIFT_RIGHT_FEEDBACK],
      .left_pitch = (int)values[H35K_LAYEREDSHIFT_LEFT_PITCH],
      .left_delay = (int)values[H35K_LAYEREDSHIFT_LEFT_DELAY],
      .right_pitch = (int)values[H35K_LAYEREDSHIFT_RIGHT_PITCH],
      .right_delay = (int)values[H35K_LAYEREDSHIFT_RIGHT_DELAY],
      .low_note = (int)values[H35K_LAYEREDSHIFT_LOW_NOTE],
      .high_note = (int)values[H35K_LAYEREDSHIFT_HIGH_NOTE],
      .source = (int)values[H35K_LAYEREDSHIFT_SOURCE],
      .sustain = (int)values[H35K_LAYEREDSHIFT_SUSTAIN],
  };
}

static void layeredshift_words(const h35k_layeredshift_config *config, int16_t *words) {
  const h35k_shift_core_config *c = &config->core;
  words[0] = c->delay_target[0];
  words[1] = c->delay_target[1];
  words[2] = c->splice_step[0];
  words[3] = (int16_t)c->glide;
  words[4] = c->synth_word[0];
  words[5] = c->synth_word[1];
  words[6] = c->initial_splice[0];
  for (unsigned i = 0u; i < 5u; i++) {
    words[7u + i] = c->deglitch.filter[i];
  }
  words[12] = c->deglitch.table_words;
  words[13] = c->deglitch.shortest;
  words[14] = c->deglitch.multiplier;
  words[15] = c->deglitch.threshold;
  words[16] = c->mix_dry[0];
  words[17] = c->mix_wet[0];
  words[18] = c->mix_dry[1];
  words[19] = c->mix_wet[1];
  words[20] = (int16_t)c->feedback_code[0];
  words[21] = (int16_t)c->feedback_code[1];
}

H35K_EFFECT_DEFINE_DA(layeredshift, layeredshift, k_knobs, layeredshift_raw, layeredshift_words,
                      LAYEREDSHIFT_SETUP_WORDS)
