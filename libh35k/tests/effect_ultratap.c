#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_ultratap.h"
#include "h35k_ultratap_setup.h"

#define ULTRATAP_SETUP_WORDS 61u

static const h35k_knob k_knobs[H35K_ULTRATAP_KNOBS] = {
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"right mix", 0, 100, 100, 0, 0, 0, 0},
    {"length", 1, 100, 100, 0, 0, 0, 0},
    {"diffusor", 0, 100, 0, 0, 0, 0, 0},
    {"width", -100, 100, 100, 0, 0, 0, 0},
    {"stereo/mono", 0, 1, 0, 0, 0, 0, 0},
    {"spacing", 0, 6, 0, 0, 0, 0, 0},
    {"weights", 0, 6, 0, 0, 0, 0, 0},
    {"pans", 0, 9, 0, 0, 0, 0, 0},
    {"tap delay 1", 0, 8000, 1, 65536, 768, 0, 0},
    {"tap delay 2", 0, 8000, 2, 0, 768, 0, 0},
    {"tap delay 3", 0, 8000, 4, 0, 768, 0, 0},
    {"tap delay 4", 0, 8000, 8, 0, 768, 0, 0},
    {"tap delay 5", 0, 8000, 16, 0, 768, 0, 0},
    {"tap delay 6", 0, 8000, 32, 0, 768, 0, 0},
    {"tap delay 7", 0, 8000, 64, 0, 768, 0, 0},
    {"tap delay 8", 0, 8000, 128, 0, 768, 0, 0},
    {"tap delay 9", 0, 8000, 256, 0, 768, 0, 0},
    {"tap delay 10", 0, 8000, 512, 0, 768, 0, 0},
    {"tap delay 11", 0, 8000, 1024, 0, 768, 0, 0},
    {"tap delay 12", 0, 8000, 2048, 0, 768, 0, 0},
    {"tap level 1", -1000, 1000, 80, 0, 768, 0, 0},
    {"tap level 2", -1000, 1000, -160, 0, 768, 0, 0},
    {"tap level 3", -1000, 1000, 240, 0, 768, 0, 0},
    {"tap level 4", -1000, 1000, -320, 0, 768, 0, 0},
    {"tap level 5", -1000, 1000, 400, 0, 768, 0, 0},
    {"tap level 6", -1000, 1000, -480, 0, 768, 0, 0},
    {"tap level 7", -1000, 1000, 560, 0, 768, 0, 0},
    {"tap level 8", -1000, 1000, -640, 0, 768, 0, 0},
    {"tap level 9", -1000, 1000, 720, 0, 768, 0, 0},
    {"tap level 10", -1000, 1000, -800, 0, 768, 0, 0},
    {"tap level 11", -1000, 1000, 880, 0, 768, 0, 0},
    {"tap level 12", -1000, 1000, -960, 0, 768, 0, 0},
    {"pan 1", -11, 11, -11, 0, 768, 0, 0},
    {"pan 2", -11, 11, -9, 0, 768, 0, 0},
    {"pan 3", -11, 11, -7, 0, 768, 0, 0},
    {"pan 4", -11, 11, -5, 0, 768, 0, 0},
    {"pan 5", -11, 11, -3, 0, 768, 0, 0},
    {"pan 6", -11, 11, -1, 0, 768, 0, 0},
    {"pan 7", -11, 11, 1, 0, 768, 0, 0},
    {"pan 8", -11, 11, 3, 0, 768, 0, 0},
    {"pan 9", -11, 11, 5, 0, 768, 0, 0},
    {"pan 10", -11, 11, 7, 0, 768, 0, 0},
    {"pan 11", -11, 11, 9, 0, 768, 0, 0},
    {"pan 12", -11, 11, 11, 0, 768, 0, 0},
    {"allpass 1", 0, 8000, 1287, 0, 768, 0, 0},
    {"allpass 2", 0, 8000, 1413, 0, 768, 0, 0},
    {"allpass 3", 0, 8000, 1667, 0, 768, 0, 0},
    {"allpass 4", 0, 8000, 1891, 65536, 768, 0, 0},
    {"feedback", -100, 99, 30, 0, 0, 0, 0},
    {"fb tap", 1, 12, 12, 0, 0, 0, 0},
};

static void ultratap_raw(const int32_t *values, h35k_ultratap_setup_raw *raw) {
  *raw = (h35k_ultratap_setup_raw){
      .left_mix = (int)values[H35K_ULTRATAP_LEFT_MIX],
      .right_mix = (int)values[H35K_ULTRATAP_RIGHT_MIX],
      .length = (int)values[H35K_ULTRATAP_LENGTH],
      .diffusor = (int)values[H35K_ULTRATAP_DIFFUSOR],
      .width = (int)values[H35K_ULTRATAP_WIDTH],
      .stereo = (int)values[H35K_ULTRATAP_STEREO],
      .spacing = (int)values[H35K_ULTRATAP_SPACING],
      .weights = (int)values[H35K_ULTRATAP_WEIGHTS],
      .pans = (int)values[H35K_ULTRATAP_PANS],
      .feedback = (int)values[H35K_ULTRATAP_FEEDBACK],
      .fb_tap = (int)values[H35K_ULTRATAP_FB_TAP],
  };
  for (unsigned i = 0; i < 12u; i++) {
    raw->tap_delay[i] = (int)values[H35K_ULTRATAP_TAP_DELAY1 + i];
    raw->tap_level[i] = (int)values[H35K_ULTRATAP_TAP_LEVEL1 + i];
    raw->pan[i] = (int)values[H35K_ULTRATAP_PAN1 + i];
  }
  for (unsigned i = 0; i < 4u; i++) {
    raw->allpass[i] = (int)values[H35K_ULTRATAP_ALLPASS1 + i];
  }
}

static void ultratap_words(const h35k_ultratap_config *config, int16_t *words) {
  unsigned at = 0u;
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    words[at++] = config->gain_b[i];
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    words[at++] = config->gain_a[i];
  }
  words[at++] = (int16_t)(config->fb_tap + 10u);
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    words[at++] = config->ap_coef;
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    words[at++] = config->ap_neg;
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    words[at++] = config->ap_fwd;
  }
  words[at++] = config->in_r_gain;
  words[at++] = config->in_l_gain;
  words[at++] = config->feedback;
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    words[at++] = (int16_t)config->tap_delay[i];
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    words[at++] = (int16_t)config->ap_delay[i];
  }
  words[at++] = 0x7FFF;
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(ultratap, ultratap, k_knobs, ultratap_raw, ultratap_words, ULTRATAP_SETUP_WORDS)
