#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_phaser.h"
#include "h35k_phaser_setup.h"

#define PHASER_SETUP_WORDS 25u

static const h35k_knob k_knobs[H35K_PHASER_KNOBS] = {
    {"mix", 0, 100, 100, 0, 0, 0, 0},        {"feedback", -100, 100, 63, 0, 0, 0, 0},
    {"swp rate", 0, 10000, 22, 0, 0, 0, 2},  {"env rate", 0, 100, 41, 0, 0, 0, 0},
    {"adsrrate", 0, 1000, 1000, 0, 0, 0, 0}, {"mode", 0, 2, 0, 0, 0, 0, 0},
    {"botmfreq", 0, 1000, 0, 0, 0, 0, 0},    {"top freq", 0, 1000, 1000, 0, 0, 0, 0},
    {"attack", 0, 10000, 160, 0, 0, 0, 2},   {"decay", 0, 10000, 130, 0, 0, 0, 2},
    {"sustain", 0, 1000, 300, 0, 0, 0, 0},   {"release", 0, 10000, 15, 0, 0, 0, 2},
    {"a thresh", 0, 100, 60, 0, 0, 0, 0},    {"r thresh", 0, 100, 40, 0, 0, 0, 0},
    {"env=ch 1", 0, 1, 0, 0, 0, 0, 0},       {"env exp", 0, 1, 1, 0, 0, 0, 0},
};

static void phaser_raw(const int32_t *values, h35k_phaser_setup_raw *raw) {
  *raw = (h35k_phaser_setup_raw){
      .mix = (int)values[H35K_PHASER_MIX],
      .feedback = (int)values[H35K_PHASER_FEEDBACK],
      .sweep_rate = (int)values[H35K_PHASER_SWEEP_RATE],
      .env_decay = (int)values[H35K_PHASER_ENV_DECAY],
      .adsr_rate = (int)values[H35K_PHASER_ADSR_RATE],
      .mode = (int)values[H35K_PHASER_MODE],
      .sweep_bottom = (int)values[H35K_PHASER_SWEEP_BOTTOM],
      .sweep_top = (int)values[H35K_PHASER_SWEEP_TOP],
      .adsr_attack = (int)values[H35K_PHASER_ADSR_ATTACK],
      .adsr_decay = (int)values[H35K_PHASER_ADSR_DECAY],
      .adsr_sustain = (int)values[H35K_PHASER_ADSR_SUSTAIN],
      .adsr_release = (int)values[H35K_PHASER_ADSR_RELEASE],
      .attack_threshold = (int)values[H35K_PHASER_ATTACK_THRESHOLD],
      .release_threshold = (int)values[H35K_PHASER_RELEASE_THRESHOLD],
      .env_channel = (int)values[H35K_PHASER_ENV_CHANNEL],
      .env_exponential = (int)values[H35K_PHASER_ENV_EXPONENTIAL],
  };
}

static void phaser_words(const h35k_phaser_config *config, int16_t *words) {
  words[0] = config->mix_gain;
  words[1] = config->feedback;
  words[2] = config->input_gain;
  words[3] = config->sweep_rate;
  words[4] = config->env_decay;
  words[5] = config->adsr_attack;
  words[6] = config->adsr_decay;
  words[7] = config->adsr_release;
  words[8] = (int16_t)config->mode;
  words[9] = config->adsr_sustain;
  words[10] = config->attack_threshold;
  words[11] = config->release_threshold;
  words[12] = config->sweep_base[0];
  words[13] = config->sweep_base[1];
  words[14] = config->sweep_base[2];
  words[15] = config->sweep_span[0];
  words[16] = config->sweep_span[1];
  words[17] = config->sweep_span[2];
  words[18] = config->sweep_inverted == 0u ? 10
              : config->mode == 0u         ? 22
              : config->mode == 1u         ? 26
                                           : 28;
  words[19] = (int16_t)config->env_channel;
  words[20] = (int16_t)config->env_exponential;
  words[21] = config->mix_dry[0];
  words[22] = config->mix_wet[0];
  words[23] = config->mix_dry[1];
  words[24] = config->mix_wet[1];
}

static size_t phaser_phase_words(const h35k_phaser_state *state, uint32_t *words) {
  words[0] = (uint32_t)state->lfo_phase;
  return 1u;
}

H35K_EFFECT_DEFINE_ALIGN(phaser, phaser, k_knobs, phaser_raw, phaser_words, PHASER_SETUP_WORDS,
                         phaser_phase_words)
