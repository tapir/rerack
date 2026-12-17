#include "h35k.h"
#include "h35k_denseroom.h"
#include "h35k_denseroom_setup.h"
#include "h35k_effect.h"

#define DENSEROOM_SETUP_WORDS 36u

static const h35k_knob k_knobs[H35K_DENSEROOM_KNOBS] = {
    {"predelay", 0, 500, 25, H35K_EFFECT_HOLD, 0, 0, 0},
    {"rev time", 0, 69, 25, 0, 0, 0, 0},
    {"high cut", 0, 100, 50, 0, 0, 0, 0},
    {"size", 1, 1000, 1000, 0, 0, 0, 0},
    {"position", 0, 23, 12, 0, 0, 0, 0},
    {"pan", 0, 20, 10, 0, 0, 0, 0},
    {"early mix", 0, 100, 50, 0, 0, 0, 0},
    {"diffusion", 0, 100, 100, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"delay 1", 0, 5000, 1409, 0, 768, 0, 0},
    {"delay 2", 0, 5000, 1637, 0, 768, 0, 0},
    {"delay 3", 0, 5000, 1831, 0, 768, 0, 0},
    {"delay 4", 0, 5000, 2017, 0, 768, 0, 0},
    {"delay 5", 0, 5000, 2309, 0, 768, 0, 0},
    {"delay 6", 0, 5000, 2543, H35K_EFFECT_HOLD, 768, 0, 0},
    {"allpass delay 1", 0, 5000, 457, 0, 768, 0, 0},
    {"allpass delay 2", 0, 5000, 613, 0, 768, 0, 0},
    {"allpass delay 3", 0, 5000, 777, 0, 768, 0, 0},
    {"allpass gain 1", -1000, 1000, 500, 0, 768, 0, 0},
    {"allpass gain 2", -1000, 1000, 550, 0, 768, 0, 0},
    {"allpass gain 3", -1000, 1000, 600, 0, 768, 0, 0},
    {"tap pan 1", 0, 20, 10, 0, 768, 0, 0},
    {"tap pan 2", 0, 20, 10, 0, 768, 0, 0},
    {"tap pan 3", 0, 20, 0, 0, 768, 0, 0},
    {"tap pan 4", 0, 20, 20, 0, 768, 0, 0},
    {"tap pan 5", 0, 20, 0, 0, 768, 0, 0},
    {"tap pan 6", 0, 20, 20, 0, 768, 0, 0},
    {"tap level 1", -100, 100, 25, 0, 768, 0, 0},
    {"tap level 2", -100, 100, 25, 0, 768, 0, 0},
    {"tap level 3", -100, 100, 50, 0, 768, 0, 0},
    {"tap level 4", -100, 100, 50, 0, 768, 0, 0},
    {"tap level 5", -100, 100, 100, 0, 768, 0, 0},
    {"tap level 6", -100, 100, 100, 0, 768, 0, 0},
};

static void denseroom_raw(const int32_t *values, h35k_denseroom_setup_raw *raw) {
  *raw = (h35k_denseroom_setup_raw){
      .predelay = (int)values[H35K_DENSEROOM_PREDELAY],
      .rev_time = (int)values[H35K_DENSEROOM_REV_TIME],
      .high_cut = (int)values[H35K_DENSEROOM_HIGH_CUT],
      .size = (int)values[H35K_DENSEROOM_SIZE],
      .position = (int)values[H35K_DENSEROOM_POSITION],
      .pan = (int)values[H35K_DENSEROOM_PAN],
      .early_mix = (int)values[H35K_DENSEROOM_EARLY_MIX],
      .diffusion = (int)values[H35K_DENSEROOM_DIFFUSION],
      .mix = (int)values[H35K_DENSEROOM_MIX],
  };
  for (unsigned i = 0; i < 6u; i++) {
    raw->delay[i] = (int)values[H35K_DENSEROOM_DELAY1 + i];
  }
  for (unsigned i = 0; i < 3u; i++) {
    raw->ap_delay[i] = (int)values[H35K_DENSEROOM_AP_DELAY1 + i];
  }
  for (unsigned i = 0; i < 3u; i++) {
    raw->ap_gain[i] = (int)values[H35K_DENSEROOM_AP_GAIN1 + i];
  }
  for (unsigned i = 0; i < 6u; i++) {
    raw->pan_line[i] = (int)values[H35K_DENSEROOM_PAN_LINE1 + i];
  }
  for (unsigned i = 0; i < 6u; i++) {
    raw->level[i] = (int)values[H35K_DENSEROOM_LEVEL1 + i];
  }
}

static void denseroom_words(const h35k_denseroom_config *config, int16_t *words) {
  unsigned at = 0u;
  words[at++] = config->high_cut;
  words[at++] = config->decay;
  words[at++] = config->front_gain[1];
  words[at++] = config->back_gain[1];
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    words[at++] = config->tap_gain_r[i];
  }
  words[at++] = config->front_gain[0];
  words[at++] = config->back_gain[0];
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    words[at++] = config->tap_gain_l[i];
  }
  words[at++] = 20000;
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    words[at++] = (int16_t)config->line_delay[i];
  }
  words[at++] = (int16_t)config->predelay;
  for (unsigned i = 0u; i < H35K_DENSEROOM_ALLPASSES; i++) {
    words[at++] = (int16_t)config->ap_delay[i];
  }
  for (unsigned i = 0u; i < H35K_DENSEROOM_ALLPASSES; i++) {
    words[at++] = config->ap_gain[i];
  }
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(denseroom, denseroom, k_knobs, denseroom_raw, denseroom_words,
                   DENSEROOM_SETUP_WORDS)
