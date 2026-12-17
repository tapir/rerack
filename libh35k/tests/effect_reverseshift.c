#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_reverseshift.h"
#include "h35k_reverseshift_setup.h"

/* 2 splice_steps + 2 initial_splices + glide + 2 synths + 4 Mix + 2 Feedback. */
#define REVERSESHIFT_SETUP_WORDS 13u

/* A 1,400 ms reverse grain completes in ~30,800 frames at unity pitch. */
#define REVERSESHIFT_LENGTH_HOLD 36000u

static const h35k_knob k_knobs[H35K_REVERSESHIFT_KNOBS] = {
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"rightmix", 0, 100, 100, 0, 0, 0, 0},
    {"l fdback", 0, 100, 0, 0, 0, 0, 0},
    {"r fdback", 0, 100, 0, 0, 0, 0, 0},
    {"l pitch", -2400, 1200, 0, 0, 0, 0, 0},
    {"l length", 1, 1400, 1399, REVERSESHIFT_LENGTH_HOLD, 0, 0, 0},
    {"r pitch", -2400, 1200, 0, 0, 0, 0, 0},
    {"r length", 1, 1400, 1400, REVERSESHIFT_LENGTH_HOLD, 0, 0, 0},
    {"sustain", 0, 1, 1, 0, 0, 0, 0},
};

static void reverseshift_raw(const int32_t *values, h35k_reverseshift_setup_raw *raw) {
  *raw = (h35k_reverseshift_setup_raw){
      .left_mix = (int)values[H35K_REVERSESHIFT_LEFT_MIX],
      .right_mix = (int)values[H35K_REVERSESHIFT_RIGHT_MIX],
      .left_feedback = (int)values[H35K_REVERSESHIFT_LEFT_FEEDBACK],
      .right_feedback = (int)values[H35K_REVERSESHIFT_RIGHT_FEEDBACK],
      .left_pitch = (int)values[H35K_REVERSESHIFT_LEFT_PITCH],
      .left_length = (int)values[H35K_REVERSESHIFT_LEFT_LENGTH],
      .right_pitch = (int)values[H35K_REVERSESHIFT_RIGHT_PITCH],
      .right_length = (int)values[H35K_REVERSESHIFT_RIGHT_LENGTH],
      .sustain = (int)values[H35K_REVERSESHIFT_SUSTAIN],
  };
}

static void reverseshift_words(const h35k_reverseshift_config *config, int16_t *words) {
  const h35k_shift_core_config *c = &config->core;
  words[0] = c->splice_step[0];
  words[1] = c->splice_step[1];
  words[2] = c->initial_splice[0];
  words[3] = c->initial_splice[1];
  words[4] = (int16_t)c->glide;
  words[5] = c->synth_word[0];
  words[6] = c->synth_word[1];
  words[7] = c->mix_dry[0];
  words[8] = c->mix_wet[0];
  words[9] = c->mix_dry[1];
  words[10] = c->mix_wet[1];
  words[11] = (int16_t)c->feedback_code[0];
  words[12] = (int16_t)c->feedback_code[1];
}

H35K_EFFECT_DEFINE_DA(reverseshift, reverseshift, k_knobs, reverseshift_raw, reverseshift_words,
                      REVERSESHIFT_SETUP_WORDS)
