#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_patchfactory.h"
#include "h35k_patchfactory_setup.h"

/* 21 DSP1 words + 3 DSP2 words + initial splice + 9 deglitch words + 4 Mix codes. */
#define PATCHFACTORY_SETUP_WORDS 38u

/* A Delay at its maximum reads 32,000 frames back. */
#define PATCHFACTORY_DELAY_HOLD 40000u

static const h35k_knob k_knobs[H35K_PATCHFACTORY_KNOBS] = {
    {"cutoff 1", 0, 7000, 500, 0, 0, 0, 0},
    {"cutoff 2", 0, 7000, 2000, 0, 0, 0, 0},
    {"q fact 1", 0, 1000, 0, 0, 0, 0, 0},
    {"q fact 2", 0, 1000, 0, 0, 0, 0, 0},
    {"delay 1", 0, 32000, 20870, PATCHFACTORY_DELAY_HOLD, 0, 0, 2},
    {"delay 2", 0, 32000, 31390, PATCHFACTORY_DELAY_HOLD, 0, 0, 2},
    {"scale 1", -1000, 1000, 440, 0, 0, 0, 0},
    {"scale 2", -1000, 1000, 440, 0, 0, 0, 0},
    {"coarse", -4800, 1200, -100, 0, 0, 0, 0},
    {"p delay", 0, 500, 25, PATCHFACTORY_DELAY_HOLD, 0, 0, 0},
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"rightmix", 0, 100, 100, 0, 0, 0, 0},
    {"low note", 0, 59, 12, 0, 0, 0, 0},
    {"highnote", 0, 4, 2, 0, 0, 0, 0},
    {"source", 0, 100, 90, 0, 0, 0, 0},
    {"filt1 in", 0, 15, 3, 0, 0, 0, 0},
    {"filt2 in", 0, 15, 4, 0, 0, 0, 0},
    {"delay1in", 0, 15, 14, 0, 0, 0, 0},
    {"delay2in", 0, 15, 14, 0, 0, 0, 0},
    {"scale1in", 0, 15, 3, 0, 0, 0, 0},
    {"scale2in", 0, 15, 4, 0, 0, 0, 0},
    {"sum1a in", 0, 15, 5, 0, 0, 0, 0},
    {"sum1b in", 0, 15, 6, 0, 0, 0, 0},
    {"sum2a in", 0, 15, 0, 0, 0, 0, 0},
    {"sum2b in", 0, 15, 1, 0, 0, 0, 0},
    {"shift in", 0, 15, 2, 0, 0, 0, 0},
    {"l output", 0, 15, 9, 0, 0, 0, 0},
    {"r output", 0, 15, 10, 0, 0, 0, 0},
};

static void patchfactory_raw(const int32_t *values, h35k_patchfactory_setup_raw *raw) {
  *raw = (h35k_patchfactory_setup_raw){
      .cutoff_1 = (int)values[H35K_PATCHFACTORY_CUTOFF_1],
      .cutoff_2 = (int)values[H35K_PATCHFACTORY_CUTOFF_2],
      .q_factor_1 = (int)values[H35K_PATCHFACTORY_Q_FACTOR_1],
      .q_factor_2 = (int)values[H35K_PATCHFACTORY_Q_FACTOR_2],
      .delay_1 = (int)values[H35K_PATCHFACTORY_DELAY_1],
      .delay_2 = (int)values[H35K_PATCHFACTORY_DELAY_2],
      .scale_1 = (int)values[H35K_PATCHFACTORY_SCALE_1],
      .scale_2 = (int)values[H35K_PATCHFACTORY_SCALE_2],
      .coarse_fine = (int)values[H35K_PATCHFACTORY_COARSE_FINE],
      .p_delay = (int)values[H35K_PATCHFACTORY_P_DELAY],
      .left_mix = (int)values[H35K_PATCHFACTORY_LEFT_MIX],
      .right_mix = (int)values[H35K_PATCHFACTORY_RIGHT_MIX],
      .low_note = (int)values[H35K_PATCHFACTORY_LOW_NOTE],
      .high_note = (int)values[H35K_PATCHFACTORY_HIGH_NOTE],
      .source = (int)values[H35K_PATCHFACTORY_SOURCE],
      .filt_1_in = (int)values[H35K_PATCHFACTORY_FILT_1_IN],
      .filt_2_in = (int)values[H35K_PATCHFACTORY_FILT_2_IN],
      .delay_1_in = (int)values[H35K_PATCHFACTORY_DELAY_1_IN],
      .delay_2_in = (int)values[H35K_PATCHFACTORY_DELAY_2_IN],
      .scale_1_in = (int)values[H35K_PATCHFACTORY_SCALE_1_IN],
      .scale_2_in = (int)values[H35K_PATCHFACTORY_SCALE_2_IN],
      .sum_1a_in = (int)values[H35K_PATCHFACTORY_SUM_1A_IN],
      .sum_1b_in = (int)values[H35K_PATCHFACTORY_SUM_1B_IN],
      .sum_2a_in = (int)values[H35K_PATCHFACTORY_SUM_2A_IN],
      .sum_2b_in = (int)values[H35K_PATCHFACTORY_SUM_2B_IN],
      .shift_in = (int)values[H35K_PATCHFACTORY_SHIFT_IN],
      .left_out = (int)values[H35K_PATCHFACTORY_LEFT_OUT],
      .right_out = (int)values[H35K_PATCHFACTORY_RIGHT_OUT],
  };
}

static void patchfactory_words(const h35k_patchfactory_config *config, int16_t *words) {
  words[0] = config->cutoff[0];
  words[1] = config->cutoff[1];
  words[2] = config->q[0];
  words[3] = config->q[1];
  words[4] = config->delay[0];
  words[5] = config->delay[1];
  words[6] = config->scale[0];
  words[7] = config->scale[1];
  words[8] = (int16_t)config->filt_in[0];
  words[9] = (int16_t)config->filt_in[1];
  words[10] = (int16_t)config->delay_in[0];
  words[11] = (int16_t)config->delay_in[1];
  words[12] = (int16_t)config->scale_in[0];
  words[13] = (int16_t)config->scale_in[1];
  words[14] = (int16_t)config->sum1_in[0];
  words[15] = (int16_t)config->sum1_in[1];
  words[16] = (int16_t)config->sum2_in[0];
  words[17] = (int16_t)config->sum2_in[1];
  words[18] = (int16_t)config->left_out;
  words[19] = (int16_t)config->right_out;
  words[20] = (int16_t)config->shift_in;
  words[21] = config->pitch_step;
  words[22] = config->pdelay;
  words[23] = config->crossfade_step;
  words[24] = config->initial_splice;
  for (unsigned i = 0u; i < 5u; i++) {
    words[25u + i] = config->deglitch.filter[i];
  }
  words[30] = config->deglitch.table_words;
  words[31] = config->deglitch.shortest;
  words[32] = config->deglitch.multiplier;
  words[33] = config->deglitch.threshold;
  words[34] = config->mix_dry[0];
  words[35] = config->mix_wet[0];
  words[36] = config->mix_dry[1];
  words[37] = config->mix_wet[1];
}

static size_t patchfactory_phase_words(const h35k_patchfactory_state *state, uint32_t *words) {
  words[0] = (uint16_t)state->noise_a;
  words[1] = (uint16_t)state->noise_b;
  return 2u;
}

H35K_EFFECT_DEFINE_ALIGN(patchfactory, patchfactory, k_knobs, patchfactory_raw, patchfactory_words,
                         PATCHFACTORY_SETUP_WORDS, patchfactory_phase_words)
