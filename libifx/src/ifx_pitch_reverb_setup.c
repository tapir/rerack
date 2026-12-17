#include "ifx_pitch_reverb_setup.h"

#include "ifx_analog_design.h"
#include "ifx_ducker_design.h"
#include "ifx_hush_design.h"
#include "ifx_mixer_design.h"
#include "ifx_pitch_design.h"
#include "ifx_reverb_net_design.h"

/* Exclusive maxima: the knob list's windows, the MCU's at EPROM 0x12C8 and
 * the library's ANALOG_DIRECT and OUTPUT_LEVEL. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum) + 1,
  IFX_PITCH_REVERB_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int ifx_pitch_reverb_setup_config(const ifx_pitch_reverb_setup_raw *raw,
                                  ifx_pitch_reverb_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

#define KNOB_CLAMP(key, member, name, minimum, maximum, def)                                       \
  const int key = ifx_window(raw->member, key##_MIN, key##_MAX);
  IFX_PITCH_REVERB_SETUP_KNOBS(KNOB_CLAMP)
#undef KNOB_CLAMP

  ifx_hush_design_words hush_words;
  ifx_hush_design_words_make(hush_threshold, hush_release, &hush_words);
  ifx_ducker_design_words ducker_words;
  ifx_ducker_design_words_make(ducker_sensitivity, ducker_attenuation, ducker_release,
                               &ducker_words);
  ifx_reverb_net_design_words reverb_words;
  ifx_reverb_net_design_words_make(reverb_decay, hf_damp, dir_in_pan, &reverb_words);

  config->coef[IFX_PITCH_REVERB_COEF_WET] = ifx_mixer_design_level(effects_level);
  config->coef[IFX_PITCH_REVERB_COEF_DIRECT_LEFT] = ifx_mixer_design_level(direct_left);
  config->coef[IFX_PITCH_REVERB_COEF_DIRECT_RIGHT] = ifx_mixer_design_level(direct_right);
  config->coef[IFX_PITCH_REVERB_COEF_FLAGS] =
      ifx_mixer_design_flags(hush, direct_hush) |
      (rev_input != 0 ? IFX_PITCH_REVERB_FLAG_REV_INPUT : 0);
  config->coef[IFX_PITCH_REVERB_COEF_PITCH_LEVEL] = ifx_mixer_design_level(pitch_level);
  config->coef[IFX_PITCH_REVERB_COEF_DELAY_LEVEL] = ifx_mixer_design_level(delay_level);
  config->coef[IFX_PITCH_REVERB_COEF_REVERB_LEVEL] = ifx_mixer_design_level(reverb_level);
  config->coef[IFX_PITCH_REVERB_COEF_REG_LEFT] = ifx_mixer_design_level(regen_left);
  config->coef[IFX_PITCH_REVERB_COEF_REG_RIGHT] = ifx_mixer_design_level(regen_right);
  config->coef[IFX_PITCH_REVERB_COEF_HUSH_THRESHOLD] = hush_words.threshold;
  config->coef[IFX_PITCH_REVERB_COEF_HUSH_SLOPE] = hush_words.slope;
  config->coef[IFX_PITCH_REVERB_COEF_HUSH_RELEASE] = hush_words.release;
  config->coef[IFX_PITCH_REVERB_COEF_DUCKER] = ducker;
  config->coef[IFX_PITCH_REVERB_COEF_DUCK_THRESHOLD] = ducker_words.threshold;
  config->coef[IFX_PITCH_REVERB_COEF_DUCK_ATTEN] = ducker_words.attenuation;
  config->coef[IFX_PITCH_REVERB_COEF_DUCK_RELEASE] = ducker_words.release;
  config->coef[IFX_PITCH_REVERB_COEF_PAN_LEFT] = reverb_words.pan_left;
  config->coef[IFX_PITCH_REVERB_COEF_PAN_RIGHT] = reverb_words.pan_right;
  ifx_reverb_net_design_mix(mix_dir_dly, &config->coef[IFX_PITCH_REVERB_COEF_MIX_LEFT],
                            &config->coef[IFX_PITCH_REVERB_COEF_MIX_RIGHT]);
  config->coef[IFX_PITCH_REVERB_COEF_FEEDBACK] = reverb_words.feedback;
  config->coef[IFX_PITCH_REVERB_COEF_DAMP] = reverb_words.damp;

  const struct {
    int pitch;
    int fine;
    int level;
    int pan;
    int delay;
  } voices[2] = {
      {pitch1, fine1, level1, pan1, delay1},
      {pitch2, fine2, level2, pan2, delay2},
  };
  for (unsigned voice = 0; voice < 2u; voice++) {
    ifx_pitch_design_voice(voices[voice].pitch, voices[voice].fine, voices[voice].level,
                           voices[voice].pan, voices[voice].delay,
                           &config->coef[IFX_PITCH_REVERB_COEF_VOICES + 8u * voice]);
  }

  int32_t *const delay_voice = &config->coef[IFX_PITCH_REVERB_COEF_VOICES + 16u];
  ifx_pitch_design_voice(0, 0, level3, pan3, delay3, delay_voice);
  delay_voice[0] = 0;
  delay_voice[1] = 0;
  delay_voice[2] = 0;
  config->direct_latch[0] = ifx_analog_design_latch(analog_direct, direct_hush, direct_left);
  config->direct_latch[1] = ifx_analog_design_latch(analog_direct, direct_hush, direct_right);
  config->output_gain = ifx_analog_design_output(output_level);
  return 0;
}
