#include "ifx_pitch_setup.h"

#include "ifx_analog_design.h"
#include "ifx_hush_design.h"
#include "ifx_mixer_design.h"
#include "ifx_pitch_design.h"

/* Exclusive maxima: the knob list's windows, the MCU's at EPROM 0x12C8 and
 * the library's ANALOG_DIRECT and OUTPUT_LEVEL. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum) + 1,
  IFX_PITCH_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int ifx_pitch_setup_config(const ifx_pitch_setup_raw *raw, ifx_pitch_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

#define KNOB_CLAMP(key, member, name, minimum, maximum, def)                                       \
  const int key = ifx_window(raw->member, key##_MIN, key##_MAX);
  IFX_PITCH_SETUP_KNOBS(KNOB_CLAMP)
#undef KNOB_CLAMP

  ifx_hush_design_words hush_words;
  ifx_hush_design_words_make(hush_threshold, hush_release, &hush_words);

  config->coef[IFX_PITCH_COEF_WET] = ifx_mixer_design_level(pitch_level);
  config->coef[IFX_PITCH_COEF_DIRECT_LEFT] = ifx_mixer_design_level(direct_left);
  config->coef[IFX_PITCH_COEF_DIRECT_RIGHT] = ifx_mixer_design_level(direct_right);
  config->coef[IFX_PITCH_COEF_FLAGS] = ifx_mixer_design_flags(hush, direct_hush);
  config->coef[IFX_PITCH_COEF_HUSH_THRESHOLD] = hush_words.threshold;
  config->coef[IFX_PITCH_COEF_HUSH_SLOPE] = hush_words.slope;
  config->coef[IFX_PITCH_COEF_HUSH_RELEASE] = hush_words.release;
  config->coef[IFX_PITCH_COEF_REG_LEFT] = ifx_mixer_design_level(regen_left);
  config->coef[IFX_PITCH_COEF_REG_RIGHT] = ifx_mixer_design_level(regen_right);

  const struct {
    int pitch;
    int fine;
    int level;
    int pan;
    int delay;
  } voices[4] = {
      {pitch1, fine1, level1, pan1, delay1},
      {pitch2, fine2, level2, pan2, delay2},
      {pitch3, fine3, level3, pan3, delay3},
      {pitch4, fine4, level4, pan4, delay4},
  };
  for (unsigned voice = 0; voice < 4u; voice++) {
    ifx_pitch_design_voice(voices[voice].pitch, voices[voice].fine, voices[voice].level,
                           voices[voice].pan, voices[voice].delay,
                           &config->coef[IFX_PITCH_COEF_VOICES + 8u * voice]);
  }
  config->direct_latch[0] = ifx_analog_design_latch(analog_direct, direct_hush, direct_left);
  config->direct_latch[1] = ifx_analog_design_latch(analog_direct, direct_hush, direct_right);
  config->output_gain = ifx_analog_design_output(output_level);
  return 0;
}
