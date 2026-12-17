#include "h35k.h"
#include "h35k_diatonicshift.h"
#include "h35k_diatonicshift_setup.h"
#include "h35k_effect.h"

/* delay + splice_step + 2 synths + initial_splice + 9 deglitch + key + 2 voices + quan +
 * 12 scale1 + 12 scale2 + 4 Mix + 2 Feedback = 48 words. */
#define DIATONICSHIFT_SETUP_WORDS 48u

/* A 1,000 ms delay reads 44,000 frames back. */
#define DIATONICSHIFT_DELAY_HOLD H35K_EFFECT_HOLD

/* Per-note user scale entries have no glides; shorter audio segments keep the
 * fixture compact while still testing every scale note. */
#define DIATONICSHIFT_SCALE_SHORT 512u

static const h35k_knob k_knobs[H35K_DIATONICSHIFT_KNOBS] = {
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"rightmix", 0, 100, 100, 0, 0, 0, 0},
    {"l fdback", 0, 100, 0, 0, 0, 0, 0},
    {"r fdback", 0, 100, 0, 0, 0, 0, 0},
    {"key", 0, 11, 0, 0, 0, 0, 0},
    {"l voice", 0, 20, 9, 0, 0, 0, 0},
    {"r voice", 0, 20, 11, 0, 0, 0, 0},
    {"delay", 0, 1000, 25, DIATONICSHIFT_DELAY_HOLD, 0, 0, 0},
    {"low note", 0, 46, 12, 0, 0, 0, 0},
    {"highnote", 0, 4, 2, 0, 0, 0, 0},
    {"source", 5, 95, 70, 0, 0, 0, 0},
    {"sc1 c", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 db", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 d", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 eb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 e", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 f", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 gb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 g", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 ab", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 a", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 bb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc1 b", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 c", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 db", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 d", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 eb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 e", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 f", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 gb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 g", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 ab", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 a", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 bb", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"sc2 b", -2400, 1200, 0, 0, DIATONICSHIFT_SCALE_SHORT, 0, 0},
    {"quantize", 0, 1, 1, 0, 0, 0, 0},
};

static void diatonicshift_raw(const int32_t *values, h35k_diatonicshift_setup_raw *raw) {
  *raw = (h35k_diatonicshift_setup_raw){
      .left_mix = (int)values[H35K_DIATONICSHIFT_LEFT_MIX],
      .right_mix = (int)values[H35K_DIATONICSHIFT_RIGHT_MIX],
      .left_feedback = (int)values[H35K_DIATONICSHIFT_LEFT_FEEDBACK],
      .right_feedback = (int)values[H35K_DIATONICSHIFT_RIGHT_FEEDBACK],
      .key = (int)values[H35K_DIATONICSHIFT_KEY],
      .left_voice = (int)values[H35K_DIATONICSHIFT_LEFT_VOICE],
      .right_voice = (int)values[H35K_DIATONICSHIFT_RIGHT_VOICE],
      .delay = (int)values[H35K_DIATONICSHIFT_DELAY],
      .low_note = (int)values[H35K_DIATONICSHIFT_LOW_NOTE],
      .high_note = (int)values[H35K_DIATONICSHIFT_HIGH_NOTE],
      .source = (int)values[H35K_DIATONICSHIFT_SOURCE],
      .quantize = (int)values[H35K_DIATONICSHIFT_QUANTIZE],
  };
  for (unsigned i = 0u; i < 12u; i++) {
    raw->scale_1[i] = (int)values[H35K_DIATONICSHIFT_SCALE_1_C + i];
    raw->scale_2[i] = (int)values[H35K_DIATONICSHIFT_SCALE_2_C + i];
  }
}

static void diatonicshift_words(const h35k_diatonicshift_config *config, int16_t *words) {
  const h35k_shift_core_config *c = &config->core;
  words[0] = c->delay_target[0];
  words[1] = c->splice_step[0];
  words[2] = c->synth_word[0];
  words[3] = c->synth_word[1];
  words[4] = c->initial_splice[0];
  for (unsigned i = 0u; i < 5u; i++) {
    words[5u + i] = c->deglitch.filter[i];
  }
  words[10] = c->deglitch.table_words;
  words[11] = c->deglitch.shortest;
  words[12] = c->deglitch.multiplier;
  words[13] = c->deglitch.threshold;
  words[14] = (int16_t)config->key;
  words[15] = (int16_t)config->voice[0];
  words[16] = (int16_t)config->voice[1];
  words[17] = (int16_t)config->quantize_off;
  for (unsigned i = 0u; i < 12u; i++) {
    words[18u + i] = config->scale_1[i];
    words[30u + i] = config->scale_2[i];
  }
  words[42] = c->mix_dry[0];
  words[43] = c->mix_wet[0];
  words[44] = c->mix_dry[1];
  words[45] = c->mix_wet[1];
  words[46] = (int16_t)c->feedback_code[0];
  words[47] = (int16_t)c->feedback_code[1];
}

H35K_EFFECT_DEFINE_DA(diatonicshift, diatonicshift, k_knobs, diatonicshift_raw, diatonicshift_words,
                      DIATONICSHIFT_SETUP_WORDS)
