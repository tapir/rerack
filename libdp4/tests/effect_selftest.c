/* The self-test effect's knob table and native adapter (see tests/dp4_selftest.h).
 * Offsets are the ones the OS's parameter code uses: byte 0 is the algorithm
 * number, the algorithm's own knobs follow, Volume sits at 32 and Mix at 33. The
 * setup words are four GPR words of unit 0 in the native config's order. */
#include "dp4_effect.h"
#include "dp4_selftest.h"

static const dp4_knob k_knobs[] = {
    {"Gain", 0, DP4_SELFTEST_GAIN_MAX, 64, 0, 1u, 1u},
    {"Delay", 0, DP4_SELFTEST_DELAY_MAX, 2, 0, 2u, 1u},
    {"Mix", 0, DP4_SELFTEST_PERCENT_MAX, 100, 0, 33u, 1u},
    {"Volume", 0, DP4_SELFTEST_PERCENT_MAX, 100, 0, 32u, 1u},
};

static const dp4_word_ref k_words[] = {
    {0u, 0x10u},
    {0u, 0x11u},
    {0u, 0x12u},
    {0u, 0x13u},
};

static void selftest_raw(const int32_t *values, dp4_selftest_setup_raw *raw) {
  *raw = (dp4_selftest_setup_raw){
      .gain = (int)values[0],
      .delay = (int)values[1],
      .mix = (int)values[2],
      .volume = (int)values[3],
  };
}

static void selftest_words(const dp4_selftest_config *config, int32_t *words) {
  for (unsigned i = 0; i < DP4_SELFTEST_WORDS; i++) {
    words[i] = config->coef[i];
  }
}

/* Algorithm 0, factory preset 50, its 1U class, one ESP unit, and 512-frame
 * segments: the fixture stays a few hundred kilobytes. */
DP4_EFFECT_DEFINE(selftest, selftest, k_knobs, selftest_raw, selftest_words, DP4_SELFTEST_WORDS,
                  k_words, 512u, 0u, 50u, 0u, 1u)
