#include "h35k.h"
#include "h35k_banddelay.h"
#include "h35k_banddelay_setup.h"
#include "h35k_effect.h"

#define BANDDELAY_SETUP_WORDS 46u

static const h35k_knob k_knobs[H35K_BANDDELAY_KNOBS] = {
    {"delay", 0, 10000, 10000, 0, 0, 0, 2},
    {"frequency", -12800, 12800, 0, 0, 0, 0, 4},
    {"q factor", 0, 10000, 5000, 0, 0, 0, 2},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"global pan", -100, 100, 100, 0, 0, 0, 0},
    {"f1 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f1 q", 0, 999, 999, 0, 768, 0, 0},
    {"f1 delay", 0, 14860, 0, 0, 768, 0, 2},
    {"f1 out", -100, 100, 100, 0, 768, 0, 0},
    {"f1 pan", 0, 22, 0, 0, 768, 0, 0},
    {"f1 note", 0, 128, 30, 0, 768, 0, 0},
    {"f2 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f2 q", 0, 999, 999, 0, 768, 0, 0},
    {"f2 delay", 0, 14860, 2000, 0, 768, 0, 2},
    {"f2 out", -100, 100, -100, 0, 768, 0, 0},
    {"f2 pan", 0, 22, 3, 0, 768, 0, 0},
    {"f2 note", 0, 128, 37, 0, 768, 0, 0},
    {"f3 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f3 q", 0, 999, 999, 0, 768, 0, 0},
    {"f3 delay", 0, 14860, 4000, 0, 768, 0, 2},
    {"f3 out", -100, 100, 100, 0, 768, 0, 0},
    {"f3 pan", 0, 22, 6, 0, 768, 0, 0},
    {"f3 note", 0, 128, 42, 0, 768, 0, 0},
    {"f4 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f4 q", 0, 999, 999, 0, 768, 0, 0},
    {"f4 delay", 0, 14860, 6000, 0, 768, 0, 2},
    {"f4 out", -100, 100, -100, 0, 768, 0, 0},
    {"f4 pan", 0, 22, 9, 0, 768, 0, 0},
    {"f4 note", 0, 128, 49, 0, 768, 0, 0},
    {"f5 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f5 q", 0, 999, 999, 0, 768, 0, 0},
    {"f5 delay", 0, 14860, 8000, 0, 768, 0, 2},
    {"f5 out", -100, 100, 100, 0, 768, 0, 0},
    {"f5 pan", 0, 22, 13, 0, 768, 0, 0},
    {"f5 note", 0, 128, 54, 0, 768, 0, 0},
    {"f6 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f6 q", 0, 999, 999, 0, 768, 0, 0},
    {"f6 delay", 0, 14860, 10000, 0, 768, 0, 2},
    {"f6 out", -100, 100, -100, 0, 768, 0, 0},
    {"f6 pan", 0, 22, 16, 0, 768, 0, 0},
    {"f6 note", 0, 128, 61, 0, 768, 0, 0},
    {"f7 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f7 q", 0, 999, 999, 0, 768, 0, 0},
    {"f7 delay", 0, 14860, 12000, 0, 768, 0, 2},
    {"f7 out", -100, 100, 100, 0, 768, 0, 0},
    {"f7 pan", 0, 22, 19, 0, 768, 0, 0},
    {"f7 note", 0, 128, 66, 0, 768, 0, 0},
    {"f8 freq", 0, 12800, 0, 0, 768, 0, 2},
    {"f8 q", 0, 999, 999, 0, 768, 0, 0},
    {"f8 delay", 0, 14860, 14000, H35K_EFFECT_HOLD, 768, 0, 2},
    {"f8 out", -100, 100, -100, 0, 768, 0, 0},
    {"f8 pan", 0, 22, 22, 0, 768, 0, 0},
    {"f8 note", 0, 128, 73, 0, 768, 0, 0},
    {"note mode", 0, 3, 0, 0, 0, 0, 0},
    {"fbk delay", 0, 14860, 0, H35K_EFFECT_HOLD, 0, 0, 2},
    {"feedback", -10000, 10000, 0, 0, 0, 0, 4},
};

static void banddelay_raw(const int32_t *values, h35k_banddelay_setup_raw *raw) {
  *raw = (h35k_banddelay_setup_raw){
      .delay = (int)values[H35K_BANDDELAY_DELAY],
      .frequency = (int)values[H35K_BANDDELAY_FREQUENCY],
      .q_factor = (int)values[H35K_BANDDELAY_Q_FACTOR],
      .mix = (int)values[H35K_BANDDELAY_MIX],
      .global_pan = (int)values[H35K_BANDDELAY_GLOBAL_PAN],
      .note_mode = (int)values[H35K_BANDDELAY_NOTE_MODE],
      .feedback_delay = (int)values[H35K_BANDDELAY_FEEDBACK_DELAY],
      .feedback = (int)values[H35K_BANDDELAY_FEEDBACK],
  };
  for (unsigned i = 0u; i < H35K_BANDDELAY_BANDS; i++) {
    const int32_t *band = &values[H35K_BANDDELAY_F1_FREQUENCY + i * H35K_BANDDELAY_BAND_KNOBS];
    raw->band[i] = (h35k_banddelay_setup_band){
        .frequency = (int)band[0],
        .q = (int)band[1],
        .delay = (int)band[2],
        .output = (int)band[3],
        .pan = (int)band[4],
        .note = (int)band[5],
    };
  }
}

static void banddelay_words(const h35k_banddelay_config *config, int16_t *words) {
  unsigned at = 0u;
  for (unsigned i = 0u; i < H35K_BANDDELAY_BANDS; i++) {
    words[at++] = config->band[i].freq;
    words[at++] = config->band[i].q;
    words[at++] = config->band[i].gain_l;
    words[at++] = config->band[i].gain_r;
    words[at++] = (int16_t)config->band[i].delay;
  }
  words[at++] = (int16_t)config->feedback_delay;
  words[at++] = config->feedback;
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(banddelay, banddelay, k_knobs, banddelay_raw, banddelay_words,
                   BANDDELAY_SETUP_WORDS)
