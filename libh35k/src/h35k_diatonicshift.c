#include "h35k_diatonicshift.h"

#include "h35k_fixed_math.h"
#include "h35k_process.h"
#include "h35k_shift_design.h"

#include <string.h>

/* $2229: 85-entry period-x10 threshold table mapping tracked period to chromatic note. */
static const int16_t k_note_table[85] = {
    13101, 12366, 11672, 11017, 10398, 9815, 9264, 8744, 8253, 7790, 7353, 6940, 6551, 6183, 5836,
    5508,  5199,  4907,  4632,  4372,  4127, 3895, 3676, 3470, 3275, 3091, 2918, 2754, 2600, 2454,
    2316,  2186,  2063,  1947,  1838,  1735, 1638, 1546, 1459, 1377, 1300, 1227, 1158, 1093, 1032,
    974,   919,   868,   819,   773,   729,  689,  650,  613,  579,  546,  516,  487,  460,  434,
    409,   386,   365,   344,   325,   307,  289,  273,  258,  243,  230,  217,  205,  193,  182,
    172,   162,   153,   145,   137,   129,  122,  115,  108,  -1,
};

/* $2211: 10-entry quotient thresholds for 5-cent quantization error steps. */
static const int16_t k_cents_threshold[10] = {692, 230, 138, 98, 76, 62, 53, 46, 40, 36};

/* $1BC3 -> $2049..$2210: diatonic intervals (cents) for the 19 built-in voices. */
static const int16_t k_voice_rows[19][12] = {
    {-1200, -1200, -1200, -1200, -1200, -1200, -1200, -1200, -1200, -1200, -1200, -1200},
    {-1000, -1000, -1000, -1050, -1100, -1000, -1000, -1000, -1000, -1000, -1050, -1100},
    {-800, -850, -900, -900, -900, -800, -800, -800, -850, -900, -900, -900},
    {-700, -700, -700, -700, -700, -600, -650, -700, -700, -700, -700, -700},
    {-500, -500, -500, -500, -500, -500, -500, -500, -500, -500, -550, -600},
    {-300, -300, -300, -350, -400, -300, -300, -300, -350, -400, -400, -400},
    {-100, -150, -200, -200, -200, -100, -150, -200, -200, -200, -200, -200},
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {200, 200, 200, 150, 100, 150, 200, 200, 200, 200, 150, 100},
    {400, 350, 300, 300, 300, 400, 400, 400, 350, 300, 300, 300},
    {500, 500, 500, 500, 500, 600, 550, 500, 500, 500, 500, 500},
    {700, 700, 700, 700, 700, 700, 700, 700, 700, 700, 650, 600},
    {900, 900, 900, 850, 800, 900, 900, 900, 850, 800, 800, 800},
    {1100, 1050, 1000, 1000, 1000, 1100, 1050, 1000, 1000, 1000, 1000, 1000},
    {1200, 1200, 1200, 1200, 1200, 1200, 1200, 1200, 1200, 1200, 1200, 1200},
    {5, -100, -200, -300, -400, -500, -600, -700, -800, -900, -1000, -1100},
    {-500, -600, -700, -800, -900, -1000, -1100, -1200, -1300, -1400, -1500, -1600},
    {1200, 1100, 1000, 900, 800, 700, 600, 500, 400, 300, 200, 100},
    {700, 600, 500, 400, 300, 200, 100, 5, -100, -200, -300, -400},
};

void h35k_diatonicshift_synth_words(const h35k_diatonicshift_config *config, int16_t note,
                                    int16_t synth_word[H35K_CHANNELS]) {
  unsigned index = 0u;
  while (index < 84u && k_note_table[index] >= note) {
    index++;
  }
  const int16_t value = k_note_table[index];
  int cents = 50;
  if (value != note) {
    int step = -5;
    uint16_t quotient =
        h35k_div_u16((uint16_t)value, (uint16_t)((uint16_t)note - (uint16_t)value), NULL);
    int on_note = 0;
    if ((int16_t)quotient <= 34) {
      cents = -50;
      step = 5;
      /* $2227, the word before the table, is 32767. */
      const int16_t prev = index > 0u ? k_note_table[index - 1u] : 32767;
      if (prev == note) {
        on_note = 1;
      } else {
        quotient = h35k_div_u16((uint16_t)prev, (uint16_t)((uint16_t)prev - (uint16_t)note), NULL);
      }
    }
    for (unsigned i = 0u; i < 10u && !on_note; i++) {
      if (k_cents_threshold[i] < (int16_t)quotient) {
        break;
      }
      cents += step;
    }
  }

  const unsigned col = (index + 12u - (unsigned)config->key) % 12u;
  for (unsigned side = 0u; side < H35K_CHANNELS; side++) {
    const unsigned voice = config->voice[side];
    int16_t interval;
    if (voice < 19u) {
      interval = k_voice_rows[voice][col];
    } else if (voice == 19u) {
      interval = config->scale_1[col];
    } else {
      interval = config->scale_2[col];
    }
    const int pitch = config->quantize_off != 0u ? (int)interval - 1 : (int)interval - cents;
    synth_word[side] = h35k_synth_divide(pitch);
  }
}

static void track_note(h35k_diatonicshift_state *state, const h35k_diatonicshift_config *config) {
  const int16_t e2 = state->core.pitch_period;
  const int16_t e4 = state->core.voice[0].active_splice;
  int16_t note;
  if (e4 > e2 && e2 > 0) {
    const uint16_t t = h35k_div_u16((uint16_t)((e2 >> 2) + e4), (uint16_t)e2, NULL);
    const uint16_t num = (uint16_t)h35k_mul_u16_lo(e4, 10);
    note = (int16_t)h35k_div_u16(num, t, NULL);
  } else {
    note = h35k_mul_u16_lo(e2, 10);
  }
  int16_t synth_word[H35K_CHANNELS];
  h35k_diatonicshift_synth_words(config, note, synth_word);
  state->core.voice[0].synth_w = (uint16_t)synth_word[0];
  state->core.voice[1].synth_w = (uint16_t)synth_word[1];
}

static inline __attribute__((always_inline)) void
sync_knobs(h35k_diatonicshift_state *state, const h35k_diatonicshift_config *config) {
  int changed = config->key != state->last_key || config->voice[0] != state->last_voice[0] ||
                config->voice[1] != state->last_voice[1] ||
                config->quantize_off != state->last_quantize_off ||
                config->core.low_note != state->core.last_low_note ||
                config->core.high_note != state->core.last_high_note ||
                memcmp(config->scale_1, state->last_scale_1, sizeof config->scale_1) != 0 ||
                memcmp(config->scale_2, state->last_scale_2, sizeof config->scale_2) != 0;
  if (!changed) {
    return;
  }
  if (config->core.low_note != state->core.last_low_note ||
      config->core.high_note != state->core.last_high_note) {
    state->core.last_low_note = config->core.low_note;
    state->core.last_high_note = config->core.high_note;
    state->core.voice[0].active_splice = config->core.initial_splice[0];
    state->core.voice[1].active_splice = config->core.initial_splice[1];
    state->core.pitch_period = config->core.initial_splice[0];
  }
  state->last_key = config->key;
  state->last_voice[0] = config->voice[0];
  state->last_voice[1] = config->voice[1];
  state->last_quantize_off = config->quantize_off;
  memcpy(state->last_scale_1, config->scale_1, sizeof state->last_scale_1);
  memcpy(state->last_scale_2, config->scale_2, sizeof state->last_scale_2);
  track_note(state, config);
}

static inline __attribute__((always_inline)) size_t diatonic_conversions(
    h35k_diatonicshift_state *state, const h35k_diatonicshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  sync_knobs(state, config);
  if (state->core.voice[0].active_splice != state->last_splice ||
      state->core.pitch_period != state->last_pitch_period) {
    state->last_splice = state->core.voice[0].active_splice;
    state->last_pitch_period = state->core.pitch_period;
    track_note(state, config);
  }
  const size_t count =
      h35k_shift_core_process_conversions(&state->core, &config->core, in, conversions);
  if (state->core.voice[0].active_splice != state->last_splice ||
      state->core.pitch_period != state->last_pitch_period) {
    state->last_splice = state->core.voice[0].active_splice;
    state->last_pitch_period = state->core.pitch_period;
    track_note(state, config);
  }
  return count;
}

size_t h35k_diatonicshift_process_conversions(
    h35k_diatonicshift_state *state, const h35k_diatonicshift_config *config,
    const int16_t in[H35K_CHANNELS], h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS]) {
  return diatonic_conversions(state, config, in, conversions);
}

static void diatonicshift_frame(h35k_diatonicshift_state *state,
                                const h35k_diatonicshift_config *config,
                                const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS];
  const size_t count = h35k_diatonicshift_process_conversions(state, config, in, conversions);
  h35k_da_output_frame(&state->core.output, conversions, count, in, config->core.mix_wet,
                       config->core.mix_dry, out);
}

void h35k_diatonicshift_state_init(h35k_diatonicshift_state *state,
                                   const h35k_diatonicshift_config *config) {
  memset(state, 0, sizeof *state);
  h35k_shift_core_state_init(&state->core, &config->core);
  state->last_key = config->key;
  state->last_voice[0] = config->voice[0];
  state->last_voice[1] = config->voice[1];
  state->last_quantize_off = config->quantize_off;
  memcpy(state->last_scale_1, config->scale_1, sizeof state->last_scale_1);
  memcpy(state->last_scale_2, config->scale_2, sizeof state->last_scale_2);
}

H35K_PROCESS_DEFINE(diatonicshift, diatonicshift_frame)
