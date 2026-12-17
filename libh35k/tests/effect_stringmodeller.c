#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_stringmodeller.h"
#include "h35k_stringmodeller_setup.h"

#define STRINGMODELLER_SETUP_WORDS 62u

static const h35k_knob k_knobs[H35K_STRINGMODELLER_KNOBS] = {
    {"pitch", -10000, 10000, 2400, 0, 0, 0, 4},
    {"decay", 0, 100, 60, 0, 0, 0, 0},
    {"release", 0, 100, 60, 0, 0, 0, 0},
    {"sustain", 0, 1, 0, 0, 0, 0, 0},
    {"gate", 1, 100, 40, 0, 0, 0, 0},
    {"gate mode", 0, 2, 2, 0, 0, 0, 0},
    {"hold", 0, 1, 0, 0, 0, 0, 0},
    {"offset", -10000, 10000, 0, 0, 0, 0, 4},
    {"freq", 0, 10000, 9000, 0, 0, 0, 2},
    {"q", 0, 100, 0, 0, 0, 0, 0},
    {"bright", 0, 100, 100, 0, 0, 0, 0},
    {"high amt", -100, 100, 0, 0, 0, 0, 0},
    {"band amt", -100, 100, 0, 0, 0, 0, 0},
    {"low amt", -100, 100, 0, 0, 0, 0, 0},
    {"in amt", -100, 100, 25, 0, 0, 0, 0},
    {"chorus", 0, 100, 100, 0, 0, 0, 0},
    {"speed", 0, 100, 40, 0, 0, 0, 0},
    {"depth", 0, 100, 8, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"k decay", -100, 100, 0, 0, 768, 0, 0},
    {"k gate", -100, 100, 0, 0, 768, 0, 0},
    {"k level", -100, 100, 0, 0, 768, 0, 0},
    {"k bright", -100, 100, 0, 0, 768, 0, 0},
    {"v decay", -100, 100, 0, 0, 768, 0, 0},
    {"v gate", -100, 100, 0, 0, 768, 0, 0},
    {"v level", -100, 100, 0, 0, 768, 0, 0},
    {"v bright", -100, 100, 0, 0, 768, 0, 0},
    {"k release", -100, 100, 0, 0, 768, 0, 0},
    {"note 1", 0, 127, 26, 0, 768, 0, 0},
    {"note 2", 0, 127, 28, 0, 768, 0, 0},
    {"note 3", 0, 127, 30, 0, 768, 0, 0},
    {"note 4", 0, 127, 32, 0, 768, 0, 0},
    {"note 5", 0, 127, 34, 0, 768, 0, 0},
    {"note 6", 0, 127, 36, 0, 768, 0, 0},
    {"start 1", 0, 127, 0, 0, 768, 0, 0},
    {"start 2", 0, 127, 0, 0, 768, 0, 0},
    {"start 3", 0, 127, 0, 0, 768, 0, 0},
    {"start 4", 0, 127, 0, 0, 768, 0, 0},
    {"start 5", 0, 127, 0, 0, 768, 0, 0},
    {"start 6", 0, 127, 0, 0, 768, 0, 0},
};

static void stringmodeller_raw(const int32_t *values, h35k_stringmodeller_setup_raw *raw) {
  *raw = (h35k_stringmodeller_setup_raw){
      .pitch = (int)values[H35K_STRINGMODELLER_PITCH],
      .decay = (int)values[H35K_STRINGMODELLER_DECAY],
      .release = (int)values[H35K_STRINGMODELLER_RELEASE],
      .sustain = (int)values[H35K_STRINGMODELLER_SUSTAIN],
      .gate = (int)values[H35K_STRINGMODELLER_GATE],
      .gate_mode = (int)values[H35K_STRINGMODELLER_GATE_MODE],
      .hold = (int)values[H35K_STRINGMODELLER_HOLD],
      .offset = (int)values[H35K_STRINGMODELLER_OFFSET],
      .noise_frequency = (int)values[H35K_STRINGMODELLER_NOISE_FREQUENCY],
      .noise_q = (int)values[H35K_STRINGMODELLER_NOISE_Q],
      .bright = (int)values[H35K_STRINGMODELLER_BRIGHT],
      .high_amount = (int)values[H35K_STRINGMODELLER_HIGH_AMOUNT],
      .band_amount = (int)values[H35K_STRINGMODELLER_BAND_AMOUNT],
      .low_amount = (int)values[H35K_STRINGMODELLER_LOW_AMOUNT],
      .in_amount = (int)values[H35K_STRINGMODELLER_IN_AMOUNT],
      .chorus = (int)values[H35K_STRINGMODELLER_CHORUS],
      .speed = (int)values[H35K_STRINGMODELLER_SPEED],
      .depth = (int)values[H35K_STRINGMODELLER_DEPTH],
      .mix = (int)values[H35K_STRINGMODELLER_MIX],
      .k_decay = (int)values[H35K_STRINGMODELLER_K_DECAY],
      .k_gate = (int)values[H35K_STRINGMODELLER_K_GATE],
      .k_level = (int)values[H35K_STRINGMODELLER_K_LEVEL],
      .k_bright = (int)values[H35K_STRINGMODELLER_K_BRIGHT],
      .v_decay = (int)values[H35K_STRINGMODELLER_V_DECAY],
      .v_gate = (int)values[H35K_STRINGMODELLER_V_GATE],
      .v_level = (int)values[H35K_STRINGMODELLER_V_LEVEL],
      .v_bright = (int)values[H35K_STRINGMODELLER_V_BRIGHT],
      .k_release = (int)values[H35K_STRINGMODELLER_K_RELEASE],
  };
  for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
    raw->note[v] = (int)values[H35K_STRINGMODELLER_NOTE1 + v];
    raw->start[v] = (int)values[H35K_STRINGMODELLER_START1 + v];
  }
}

static void stringmodeller_words(const h35k_stringmodeller_config *config, int16_t *words) {
  unsigned at = 0u;
  words[at++] = config->noise_q;
  words[at++] = config->noise_freq;
  words[at++] = config->high_amt;
  words[at++] = config->band_amt;
  words[at++] = config->low_amt;
  words[at++] = config->in_amt;
  words[at++] = config->chorus_speed;
  words[at++] = (int16_t)-config->chorus_speed;
  words[at++] = config->chorus_max_delay;
  words[at++] = config->chorus_mix;
  for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
    words[at++] = config->voice[v].gate_level;
    words[at++] = (int16_t)config->voice[v].delay;
    for (unsigned i = 0u; i < 5u; i++) {
      words[at++] = config->voice[v].fir[i];
    }
    words[at++] = config->voice[v].gate_step;
  }
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

static size_t stringmodeller_phase_words(const h35k_stringmodeller_state *state, uint32_t *words) {
  words[0] = state->phase;
  words[1] = (uint32_t)state->chorus_phase;
  words[2] = (uint16_t)state->chorus_step;
  words[3] = (uint16_t)state->noise_a;
  words[4] = (uint16_t)state->noise_b;
  return 5u;
}

H35K_EFFECT_DEFINE_ALIGN(stringmodeller, stringmodeller, k_knobs, stringmodeller_raw,
                         stringmodeller_words, STRINGMODELLER_SETUP_WORDS,
                         stringmodeller_phase_words)
