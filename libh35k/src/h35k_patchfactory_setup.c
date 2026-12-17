#include "h35k_patchfactory_setup.h"

#include "h35k_fixed_math.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_PATCHFACTORY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* $2587/$2603: coarse semitone and fine cent tables for 1000 * 2^(cents/1200). */
static int16_t cutoff_word(int hz) {
  const int16_t v = (int16_t)h35k_clamp(hz, 0, 7000);
  return h35k_add_i16(h35k_q15_mul(v, 21905), h35k_mul_u16_lo(v, 4));
}

static int16_t q_word(int q) {
  const int16_t v = (int16_t)h35k_clamp(q, 0, 1000);
  return h35k_add_i16(h35k_scale_q15(v), -32767);
}

static int16_t delay_word(int delay) {
  const int16_t v = (int16_t)h35k_clamp(delay, 0, 32000);
  return h35k_add_i16(h35k_q15_mul(v, 14450), 1);
}

static int16_t scale_word(int scale) {
  return h35k_scale_q15((int16_t)h35k_clamp(scale, -1000, 1000));
}

static uint8_t patch_source(int source) { return (uint8_t)h35k_clamp(source, 0, 15); }

int h35k_patchfactory_setup_config(const h35k_patchfactory_setup_raw *raw,
                                   h35k_patchfactory_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);

  config->cutoff[0] = cutoff_word(raw->cutoff_1);
  config->cutoff[1] = cutoff_word(raw->cutoff_2);
  config->q[0] = q_word(raw->q_factor_1);
  config->q[1] = q_word(raw->q_factor_2);
  config->delay[0] = delay_word(raw->delay_1);
  config->delay[1] = delay_word(raw->delay_2);
  config->scale[0] = scale_word(raw->scale_1);
  config->scale[1] = scale_word(raw->scale_2);

  const int coarse = h35k_clamp(raw->coarse_fine, coarse_fine_MIN, coarse_fine_MAX);
  config->pitch_step = h35k_scale_q15((int16_t)(1000 - h35k_pitch_ratio(coarse)));

  const int low_note = h35k_clamp(raw->low_note, low_note_MIN, low_note_MAX);
  const int high_note = h35k_clamp(raw->high_note, high_note_MIN, high_note_MAX);
  const int source = h35k_clamp(raw->source, source_MIN, source_MAX);
  config->low_note = (uint8_t)low_note;
  config->high_note = (uint8_t)high_note;
  config->initial_splice = h35k_deglitch_setup(low_note, high_note, source, &config->deglitch);

  const int16_t p_delay = (int16_t)h35k_clamp(raw->p_delay, p_delay_MIN, p_delay_MAX);
  config->deglitch_offset = h35k_deglitch_offset(low_note, high_note, p_delay);
  config->pdelay =
      (int16_t)((uint16_t)config->initial_splice + (uint16_t)h35k_mul_u16_lo(p_delay, 44));
  config->crossfade_step =
      (int16_t)(h35k_div_u16(0x7FFFu, (uint16_t)config->initial_splice, NULL) + 5u);

  config->filt_in[0] = patch_source(raw->filt_1_in);
  config->filt_in[1] = patch_source(raw->filt_2_in);
  config->delay_in[0] = patch_source(raw->delay_1_in);
  config->delay_in[1] = patch_source(raw->delay_2_in);
  config->scale_in[0] = patch_source(raw->scale_1_in);
  config->scale_in[1] = patch_source(raw->scale_2_in);
  config->sum1_in[0] = patch_source(raw->sum_1a_in);
  config->sum1_in[1] = patch_source(raw->sum_1b_in);
  config->sum2_in[0] = patch_source(raw->sum_2a_in);
  config->sum2_in[1] = patch_source(raw->sum_2b_in);
  config->shift_in = patch_source(raw->shift_in);
  config->left_out = patch_source(raw->left_out);
  config->right_out = patch_source(raw->right_out);

  h35k_mix_codes(h35k_clamp(raw->left_mix, left_mix_MIN, left_mix_MAX), &config->mix_dry[0],
                 &config->mix_wet[0]);
  h35k_mix_codes(h35k_clamp(raw->right_mix, right_mix_MIN, right_mix_MAX), &config->mix_dry[1],
                 &config->mix_wet[1]);
  return 0;
}
