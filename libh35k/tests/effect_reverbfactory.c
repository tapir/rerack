#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_reverbfactory.h"
#include "h35k_reverbfactory_setup.h"

#define REVERBFACTORY_SETUP_WORDS 25u

static const h35k_knob k_knobs[H35K_REVERBFACTORY_KNOBS] = {
    {"predelay", 0, 500, 30, H35K_EFFECT_HOLD, 0, 0, 0},
    {"on decay", 0, 74, 20, 0, 0, 0, 0},
    {"off decay", 0, 74, 20, 0, 0, 0, 0},
    {"gate time", 0, 250, 3, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"on l freq", 0, 3, 1, 0, 0, 0, 0},
    {"on low db", -6, 0, 0, 0, 0, 0, 0},
    {"on h freq", 0, 3, 2, 0, 0, 0, 0},
    {"on hi db", -6, 0, -3, 0, 0, 0, 0},
    {"off l freq", 0, 3, 1, 0, 0, 0, 0},
    {"off low db", -6, 0, 0, 0, 0, 0, 0},
    {"off h freq", 0, 3, 2, 0, 0, 0, 0},
    {"off hi db", -6, 0, -3, 0, 0, 0, 0},
    {"speed", 0, 100, 20, 0, 0, 0, 0},
    {"threshold", 1, 100, 30, 0, 0, 0, 0},
    {"enable", 0, 1, 0, 0, 0, 0, 0},
    {"delay 1", 0, 65535, 1409, 0, 768, 8191, 0},
    {"delay 2", 0, 65535, 1637, 0, 768, 8191, 0},
    {"delay 3", 0, 65535, 1831, 0, 768, 8191, 0},
    {"delay 4", 0, 65535, 2017, 0, 768, 8191, 0},
    {"delay 5", 0, 65535, 2309, 0, 768, 8191, 0},
    {"delay 6", 0, 65535, 2543, H35K_EFFECT_HOLD, 768, 8191, 0},
};

static void reverbfactory_raw(const int32_t *values, h35k_reverbfactory_setup_raw *raw) {
  *raw = (h35k_reverbfactory_setup_raw){
      .predelay = (int)values[H35K_REVERBFACTORY_PREDELAY],
      .on_decay = (int)values[H35K_REVERBFACTORY_ON_DECAY],
      .off_decay = (int)values[H35K_REVERBFACTORY_OFF_DECAY],
      .gate_time = (int)values[H35K_REVERBFACTORY_GATE_TIME],
      .mix = (int)values[H35K_REVERBFACTORY_MIX],
      .on_low_freq = (int)values[H35K_REVERBFACTORY_ON_LOW_FREQ],
      .on_low_db = (int)values[H35K_REVERBFACTORY_ON_LOW_DB],
      .on_high_freq = (int)values[H35K_REVERBFACTORY_ON_HIGH_FREQ],
      .on_high_db = (int)values[H35K_REVERBFACTORY_ON_HIGH_DB],
      .off_low_freq = (int)values[H35K_REVERBFACTORY_OFF_LOW_FREQ],
      .off_low_db = (int)values[H35K_REVERBFACTORY_OFF_LOW_DB],
      .off_high_freq = (int)values[H35K_REVERBFACTORY_OFF_HIGH_FREQ],
      .off_high_db = (int)values[H35K_REVERBFACTORY_OFF_HIGH_DB],
      .speed = (int)values[H35K_REVERBFACTORY_SPEED],
      .threshold = (int)values[H35K_REVERBFACTORY_THRESHOLD],
      .enable = (int)values[H35K_REVERBFACTORY_ENABLE],
  };
  for (unsigned i = 0; i < 6u; i++) {
    raw->delay[i] = (int)values[H35K_REVERBFACTORY_DELAY1 + i];
  }
}

static void reverbfactory_words(const h35k_reverbfactory_config *config, int16_t *words) {
  unsigned at = 0u;
  for (unsigned i = 0u; i < 5u; i++) {
    words[at++] = config->on_eq[i];
  }
  for (unsigned i = 0u; i < 5u; i++) {
    words[at++] = config->off_eq[i];
  }
  words[at++] = config->gate_enable != 0u ? -1 : 0;
  words[at++] = config->threshold;
  words[at++] = config->speed_decay;
  words[at++] = 0x727B;
  for (unsigned i = 0u; i < H35K_REVERBFACTORY_LINES; i++) {
    words[at++] = (int16_t)config->line_delay[i];
  }
  words[at++] = (int16_t)config->predelay;
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(reverbfactory, reverbfactory, k_knobs, reverbfactory_raw, reverbfactory_words,
                   REVERBFACTORY_SETUP_WORDS)
