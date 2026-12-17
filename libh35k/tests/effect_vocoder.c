#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_vocoder.h"
#include "h35k_vocoder_setup.h"

/* DSP1's 7 words, DSP3's 3 hook words, then the 4 Mix MDAC codes. */
#define VOCODER_SETUP_WORDS 14u

static const h35k_knob k_knobs[H35K_VOCODER_KNOBS] = {
    {"f speed", 0, 100, 10, 0, 0, 0, 0},   {"envspeed", 0, 100, 20, 0, 0, 0, 0},
    {"f shift", 0, 1000, 0, 0, 0, 0, 0},   {"depth", 0, 100, 100, 0, 0, 0, 0},
    {"width", 0, 100, 50, 0, 0, 0, 0},     {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"max res", 0, 1000, 999, 0, 0, 0, 0}, {"min err", 0, 1000, 20, 0, 0, 0, 0},
    {"gate", 0, 100, 5, 0, 0, 0, 0},
};

static void vocoder_raw(const int32_t *values, h35k_vocoder_setup_raw *raw) {
  *raw = (h35k_vocoder_setup_raw){
      .formant_speed = (int)values[H35K_VOCODER_FORMANT_SPEED],
      .envelope_speed = (int)values[H35K_VOCODER_ENVELOPE_SPEED],
      .formant_shift = (int)values[H35K_VOCODER_FORMANT_SHIFT],
      .depth = (int)values[H35K_VOCODER_DEPTH],
      .width = (int)values[H35K_VOCODER_WIDTH],
      .mix = (int)values[H35K_VOCODER_MIX],
      .max_resonance = (int)values[H35K_VOCODER_MAX_RESONANCE],
      .min_error = (int)values[H35K_VOCODER_MIN_ERROR],
      .gate_threshold = (int)values[H35K_VOCODER_GATE_THRESHOLD],
  };
}

static void vocoder_words(const h35k_vocoder_config *config, int16_t *words) {
  words[0] = config->formant_speed;
  words[1] = config->formant_keep;
  words[2] = config->envelope_speed;
  words[3] = config->envelope_keep;
  words[4] = config->formant_shift;
  words[5] = config->depth;
  words[6] = config->width;
  words[7] = config->gate_threshold;
  words[8] = config->max_resonance;
  words[9] = config->min_error;
  words[10] = config->mix_dry[0];
  words[11] = config->mix_wet[0];
  words[12] = config->mix_dry[1];
  words[13] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(vocoder, vocoder, k_knobs, vocoder_raw, vocoder_words, VOCODER_SETUP_WORDS)
