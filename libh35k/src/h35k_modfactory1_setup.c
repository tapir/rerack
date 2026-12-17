#include "h35k_modfactory1_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_modfactory_design.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_MODFACTORY1_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* The delays' limit, $70DC, in ms, and the frames the patch bay's four-slot loop
 * reads past a delay word's 32-sample step. */
enum { MAX_DELAY_MS = 700, DELAY_OFFSET = 7 };

int h35k_modfactory1_setup_config(const h35k_modfactory1_setup_raw *raw,
                                  h35k_modfactory1_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  const int patch[H35K_MODFACTORY1_DESTS] = {
      raw->left_out,    raw->right_out,       raw->mix_1a_in,      raw->mix_1b_in,
      raw->mix_2a_in,   raw->mix_2b_in,       raw->mix_3a_in,      raw->mix_3b_in,
      raw->mix_4a_in,   raw->mix_4b_in,       raw->am_1_in,        raw->am_1_mod,
      raw->am_2_in,     raw->am_2_mod,        raw->delay_1_in,     raw->delay_1_mod_in,
      raw->delay_2_in,  raw->delay_2_mod_in,  raw->filter_1_in,    raw->filter_1_mod_in,
      raw->filter_2_in, raw->filter_2_mod_in, raw->env_1_in,       raw->env_2_in,
      raw->lfo_1_in,    raw->lfo_2_in,        raw->mod_scale_1_in, raw->mod_scale_2_in,
  };
  for (unsigned d = 0; d < H35K_MODFACTORY1_DESTS; d++) {
    config->core.dest[d] = (uint8_t)h35k_clamp(patch[d], 0, H35K_MODFACTORY1_SOURCES - 1);
  }

  const int knob[2] = {raw->knob_1, raw->knob_2};
  const int cutoff[2] = {raw->cutoff_1, raw->cutoff_2};
  const int q[2] = {raw->q_1, raw->q_2};
  const int type[2] = {raw->type_1, raw->type_2};
  const int mod_amount[2] = {raw->mod_amount_1, raw->mod_amount_2};
  const int delay[2] = {raw->delay_1, raw->delay_2};
  const int delay_bpm[2] = {raw->delay_1_bpm, raw->delay_2_bpm};
  const int feedback[2] = {raw->delay_1_feedback, raw->delay_2_feedback};
  const int loop[2] = {raw->loop_1, raw->loop_2};
  const int delay_mod[2] = {raw->delay_1_mod, raw->delay_2_mod};
  const int lfo_freq[2] = {raw->lfo_1_freq, raw->lfo_2_freq};
  const int lfo_bpm[2] = {raw->lfo_1_bpm, raw->lfo_2_bpm};
  const int wave[2] = {raw->lfo_1_wave, raw->lfo_2_wave};
  const int lfo_threshold[2] = {raw->lfo_1_threshold, raw->lfo_2_threshold};
  const int lfo_mod[2] = {raw->lfo_1_mod, raw->lfo_2_mod};
  const int attack[2] = {raw->env_1_attack, raw->env_2_attack};
  const int decay[2] = {raw->env_1_decay, raw->env_2_decay};
  const int env_threshold[2] = {raw->env_1_threshold, raw->env_2_threshold};
  const int ratio[2] = {raw->env_1_ratio, raw->env_2_ratio};
  const int am_amount[2] = {raw->am_1_amount, raw->am_2_amount};
  const int am_offset[2] = {raw->am_1_offset, raw->am_2_offset};
  const int mix_amount[8] = {raw->mix_1a, raw->mix_1b, raw->mix_2a, raw->mix_2b,
                             raw->mix_3a, raw->mix_3b, raw->mix_4a, raw->mix_4b};
  const int mod_scale[2] = {raw->mod_scale_1, raw->mod_scale_2};
  const int bpm = h35k_clamp(raw->bpm, bpm_MIN, bpm_MAX);

  h35k_modfactory_design_patch_amounts(&config->core, mix_amount, am_amount, am_offset, mod_scale);
  for (unsigned k = 0; k < 2u; k++) {
    config->knob_raw[k] = (int16_t)h35k_clamp(knob[k], 0, 1000);
    config->knob[k] = h35k_scale_q15(config->knob_raw[k]);

    const int16_t f = (int16_t)h35k_clamp(cutoff[k], 0, 7000);
    config->cutoff[k] = h35k_add_i16(h35k_mul_u16_lo(f, 4), h35k_q15_mul(f, 21905));
    const int16_t qv = (int16_t)h35k_clamp(q[k], 1, 1000);
    config->q[k] =
        h35k_add_i16(h35k_add_i16(h35k_mul_u16_lo(qv, 32), h35k_q15_mul(qv, 25132)), -32767);
    config->filter_type[k] = (uint8_t)h35k_clamp(type[k], 0, 2);
    const int16_t m = (int16_t)h35k_clamp(mod_amount[k], -7000, 7000);
    config->cutoff_mod[k] = h35k_add_i16(h35k_q15_mul_frac(m, 4), h35k_q15_mul(m, 21905));

    config->delay[k] = h35k_modfactory_design_delay_word(delay[k], delay_bpm[k], bpm, raw->beat_ms,
                                                         MAX_DELAY_MS, DELAY_OFFSET, NULL);
    config->delay_depth[k] = h35k_modfactory_design_delay_depth(delay_mod[k], config->delay[k]);
    const int on = h35k_clamp(loop[k], 0, 1);
    config->feedback[k] =
        on != 0 ? (int16_t)-0x8000 : h35k_percent_q15((int16_t)h35k_clamp(feedback[k], -100, 100));
    if (on != 0) {
      config->core.dest[H35K_MODFACTORY1_DELAY_1_IN + 2u * k] = 0;
    }

    config->lfo_rate[k] =
        h35k_modfactory_design_lfo_rate(lfo_freq[k], lfo_bpm[k], bpm, raw->beat_ms, NULL);
    h35k_modfactory_design_lfo_wave(wave[k], &config->lfo_wave[k], &config->lfo_mode[k]);
    config->lfo_rearm[k] = h35k_modfactory_design_lfo_threshold(lfo_threshold[k]);
    config->lfo_mod[k] = h35k_modfactory_design_lfo_mod(lfo_mod[k]);

    config->attack[k] = h35k_modfactory_design_env_time(attack[k]);
    config->release[k] = h35k_modfactory_design_env_time(decay[k]);
    config->env_threshold[k] = h35k_modfactory_design_env_threshold(env_threshold[k]);
    config->env_ratio[k] = h35k_modfactory_design_env_ratio(ratio[k]);
  }

  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}

int h35k_modfactory1_tempo(const h35k_modfactory1_setup_raw *raw,
                           h35k_tempo_result out[H35K_MODFACTORY1_TEMPO_RESULTS]) {
  if (raw == NULL || out == NULL) {
    return 0;
  }
  const int bpm = h35k_clamp(raw->bpm, bpm_MIN, bpm_MAX);
  (void)h35k_modfactory_design_delay_word(raw->delay_1, raw->delay_1_bpm, bpm, raw->beat_ms,
                                          MAX_DELAY_MS, DELAY_OFFSET, &out[0]);
  (void)h35k_modfactory_design_delay_word(raw->delay_2, raw->delay_2_bpm, bpm, raw->beat_ms,
                                          MAX_DELAY_MS, DELAY_OFFSET, &out[1]);
  (void)h35k_modfactory_design_lfo_rate(raw->lfo_1_freq, raw->lfo_1_bpm, bpm, raw->beat_ms,
                                        &out[2]);
  (void)h35k_modfactory_design_lfo_rate(raw->lfo_2_freq, raw->lfo_2_bpm, bpm, raw->beat_ms,
                                        &out[3]);
  return H35K_MODFACTORY1_TEMPO_RESULTS;
}
