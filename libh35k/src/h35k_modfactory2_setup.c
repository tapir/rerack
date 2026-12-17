#include "h35k_modfactory2_setup.h"

#include "h35k_fixed_math.h"
#include "h35k_modfactory_design.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_MODFACTORY2_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* Highcut coefficients, four runs of 10, 9, 9 and 20 words. */
static const int16_t k_highcut[48] = {
    0x7FFF, 0x7FFA, 0x7FF6, 0x7FF1, 0x7FEC, 0x7FE8, 0x7FE3, 0x7FDE, 0x7FDA, 0x7FD5, 0x7FD0, 0x7FA2,
    0x7F73, 0x7F45, 0x7F16, 0x7EE8, 0x7EBA, 0x7E8C, 0x7E5E, 0x7E2F, 0x7C66, 0x7AA4, 0x78E8, 0x7732,
    0x7582, 0x73D9, 0x7235, 0x7098, 0x6F00, 0x6042, 0x537A, 0x4864, 0x3EC7, 0x3671, 0x2F37, 0x28F2,
    0x2382, 0x1ECB, 0x1AB4, 0x1728, 0x1415, 0x116A, 0x0F1A, 0x0D19, 0x0B5C, 0x09DA, 0x088B, 0x0000,
};

/* The base board's limits: the delays' ms and the detuners' ms and samples, and the
 * frames the delays read past a word's 32-sample step. */
enum { MAX_DELAY_MS = 550, MAX_DETUNE_MS = 175, MAX_DETUNE_SAMPLES = 8000 };
static const int k_delay_offset[2] = {7, 9};

static int16_t highcut_word(int hz) {
  return k_highcut[h35k_modfactory_design_decade_index(hz, 20u)];
}

/* The highcut's modulation: the run's step less the highcut word. */
/* $28E8 means the cutoff word at Highcut + Cut Mod less the one at Highcut,
 * but converting Highcut overwrites the first result with that range's step,
 * except below 10 Hz. */
static int16_t cut_mod_word(int hz, int mod) {
  int16_t top;
  if (hz < 10) {
    top = highcut_word(h35k_clamp(hz + mod, 0, 20000));
  } else {
    top = (int16_t)(hz < 100 ? 10 : hz < 1000 ? 100 : 1000);
  }
  return (int16_t)(uint16_t)((uint16_t)top - (uint16_t)highcut_word(hz));
}

/* Cents to the detuner's rate: the pitch ratio's distance from unity, by
 * five quarters. */
static int16_t detune_word(int cents) {
  const int16_t ratio = h35k_pitch_ratio(cents);
  int16_t diff = (int16_t)(uint16_t)(1000u - (uint16_t)ratio);
  diff = (int16_t)(uint16_t)((uint16_t)diff + (uint16_t)(int16_t)(diff >> 2));
  return h35k_rate_q15(diff);
}

int h35k_modfactory2_setup_config(const h35k_modfactory2_setup_raw *raw,
                                  h35k_modfactory2_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);
  const int patch[H35K_MODFACTORY2_DESTS] = {
      raw->left_out,       raw->right_out,       raw->mix_1a_in,      raw->mix_1b_in,
      raw->mix_2a_in,      raw->mix_2b_in,       raw->mix_3a_in,      raw->mix_3b_in,
      raw->mix_4a_in,      raw->mix_4b_in,       raw->am_1_in,        raw->am_1_mod,
      raw->am_2_in,        raw->am_2_mod,        raw->delay_1_in,     raw->delay_1_mod_in,
      raw->delay_1_cut_in, raw->delay_2_in,      raw->delay_2_mod_in, raw->delay_2_cut_in,
      raw->detune_1_in,    raw->detune_1_mod_in, raw->detune_2_in,    raw->detune_2_mod_in,
      raw->env_in,         raw->lfo_in,          raw->mod_scale_1_in, raw->mod_scale_2_in,
  };
  for (unsigned d = 0; d < H35K_MODFACTORY2_DESTS; d++) {
    config->core.dest[d] = (uint8_t)h35k_clamp(patch[d], 0, H35K_MODFACTORY2_SOURCES - 1);
  }

  const int detune[2] = {raw->detune_1, raw->detune_2};
  const int detune_delay[2] = {raw->detune_1_delay, raw->detune_2_delay};
  const int detune_bpm[2] = {raw->detune_1_bpm, raw->detune_2_bpm};
  const int mod_amount[2] = {raw->mod_amount_1, raw->mod_amount_2};
  const int fade_length[2] = {raw->fade_length_1, raw->fade_length_2};
  const int splice[2] = {raw->splice_1, raw->splice_2};
  const int delay[2] = {raw->delay_1, raw->delay_2};
  const int delay_bpm[2] = {raw->delay_1_bpm, raw->delay_2_bpm};
  const int feedback[2] = {raw->feedback_1, raw->feedback_2};
  const int highcut[2] = {raw->highcut_1, raw->highcut_2};
  const int loop[2] = {raw->loop_1, raw->loop_2};
  const int delay_mod[2] = {raw->delay_mod_1, raw->delay_mod_2};
  const int cut_mod[2] = {raw->cut_mod_1, raw->cut_mod_2};
  const int am_amount[2] = {raw->am_1_amount, raw->am_2_amount};
  const int am_offset[2] = {raw->am_1_offset, raw->am_2_offset};
  const int mix_amount[8] = {raw->mix_1a, raw->mix_1b, raw->mix_2a, raw->mix_2b,
                             raw->mix_3a, raw->mix_3b, raw->mix_4a, raw->mix_4b};
  const int mod_scale[2] = {raw->mod_scale_1, raw->mod_scale_2};
  const int bpm = h35k_clamp(raw->bpm, bpm_MIN, bpm_MAX);

  h35k_modfactory_design_patch_amounts(&config->core, mix_amount, am_amount, am_offset, mod_scale);
  for (unsigned k = 0; k < 2u; k++) {
    config->delay[k] = h35k_modfactory_design_delay_word(delay[k], delay_bpm[k], bpm, raw->beat_ms,
                                                         MAX_DELAY_MS, k_delay_offset[k], NULL);
    config->delay_depth[k] = h35k_modfactory_design_delay_depth(delay_mod[k], config->delay[k]);
    const int on = h35k_clamp(loop[k], 0, 1);
    config->feedback[k] =
        on != 0 ? (int16_t)-0x8000 : h35k_percent_q15((int16_t)h35k_clamp(feedback[k], -100, 100));
    if (on != 0) {
      config->core.dest[H35K_MODFACTORY2_DELAY_1_IN + 3u * k] = 0;
    }
    const int hz = h35k_clamp(highcut[k], 0, 20000);
    config->cutoff[k] = highcut_word(hz);
    config->cutoff_mod[k] = cut_mod_word(hz, h35k_clamp(cut_mod[k], 0, 20000));

    const int16_t rate = detune_word(h35k_clamp(detune[k], -100, 100));
    const int16_t mod = detune_word(h35k_clamp(mod_amount[k], -1200, 1200));
    config->detune_rate[k] = rate;
    config->detune_mod[k] = mod;
    const int16_t samples = h35k_modfactory_design_detune_samples(
        detune_delay[k], detune_bpm[k], bpm, raw->beat_ms, MAX_DETUNE_MS, NULL);
    int16_t target =
        h35k_add_i16(samples, h35k_ms_to_samples((int16_t)h35k_clamp(splice[k], 1, 700)));
    if (target <= 0 || target > MAX_DETUNE_SAMPLES) {
      target = MAX_DETUNE_SAMPLES;
    }
    const int16_t gap = (int16_t)(target - samples);
    int16_t interval = samples < gap ? samples : gap;
    const int16_t bound = (int16_t)(8191 - target);
    if (bound <= interval) {
      interval = bound;
    }
    /* the fade must finish before the read reaches either end of the window */
    const int sum = abs(rate) + abs(mod);
    int16_t speed = 0;
    if (sum >= 1024) {
      speed = (int16_t)(uint16_t)((uint16_t)((uint16_t)(sum << 2) / (uint16_t)interval) << 4);
    } else if (sum != 0) {
      speed = (int16_t)(uint16_t)((uint16_t)((uint16_t)(sum << 5) / (uint16_t)interval) << 1);
    }
    const int16_t fade = (int16_t)(2972u / (uint16_t)h35k_clamp(fade_length[k], 1, 1000));
    config->detune_low[k] = samples;
    config->detune_high[k] = target;
    config->detune_splice[k] = gap;
    config->detune_fade[k] = fade > speed ? fade : speed;
  }

  config->lfo_rate =
      h35k_modfactory_design_lfo_rate(raw->lfo_freq, raw->lfo_bpm, bpm, raw->beat_ms, NULL);
  h35k_modfactory_design_lfo_wave(raw->lfo_wave, &config->lfo_wave, &config->lfo_mode);
  config->lfo_rearm = h35k_modfactory_design_lfo_threshold(raw->lfo_threshold);
  config->lfo_mod = h35k_modfactory_design_lfo_mod(raw->lfo_mod);

  config->attack = h35k_modfactory_design_env_time(raw->env_attack);
  config->release = h35k_modfactory_design_env_time(raw->env_decay);
  config->env_threshold = h35k_modfactory_design_env_threshold(raw->env_threshold);
  config->env_ratio = h35k_modfactory_design_env_ratio(raw->env_ratio);

  config->knob_raw = (int16_t)h35k_clamp(raw->mod_knob, mod_knob_MIN, mod_knob_MAX);
  config->knob = h35k_scale_q15(config->knob_raw);

  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}

int h35k_modfactory2_tempo(const h35k_modfactory2_setup_raw *raw,
                           h35k_tempo_result out[H35K_MODFACTORY2_TEMPO_RESULTS]) {
  if (raw == NULL || out == NULL) {
    return 0;
  }
  const int bpm = h35k_clamp(raw->bpm, bpm_MIN, bpm_MAX);
  (void)h35k_modfactory_design_delay_word(raw->delay_1, raw->delay_1_bpm, bpm, raw->beat_ms,
                                          MAX_DELAY_MS, k_delay_offset[0], &out[0]);
  (void)h35k_modfactory_design_delay_word(raw->delay_2, raw->delay_2_bpm, bpm, raw->beat_ms,
                                          MAX_DELAY_MS, k_delay_offset[1], &out[1]);
  (void)h35k_modfactory_design_detune_samples(raw->detune_1_delay, raw->detune_1_bpm, bpm,
                                              raw->beat_ms, MAX_DETUNE_MS, &out[2]);
  (void)h35k_modfactory_design_detune_samples(raw->detune_2_delay, raw->detune_2_bpm, bpm,
                                              raw->beat_ms, MAX_DETUNE_MS, &out[3]);
  (void)h35k_modfactory_design_lfo_rate(raw->lfo_freq, raw->lfo_bpm, bpm, raw->beat_ms, &out[4]);
  return H35K_MODFACTORY2_TEMPO_RESULTS;
}
