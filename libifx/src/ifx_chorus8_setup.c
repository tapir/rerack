#include "ifx_chorus8_setup.h"

#include "ifx_analog_design.h"
#include "ifx_chorus_design.h"
#include "ifx_hush_design.h"
#include "ifx_mixer_design.h"

/* Exclusive maxima: the knob list's windows, the MCU's at EPROM 0x12C8 and
 * the library's ANALOG_DIRECT and OUTPUT_LEVEL. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum) + 1,
  IFX_CHORUS8_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int ifx_chorus8_setup_config(const ifx_chorus8_setup_raw *raw, ifx_chorus8_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

#define KNOB_CLAMP(key, member, name, minimum, maximum, def)                                       \
  const int key = ifx_window(raw->member, key##_MIN, key##_MAX);
  IFX_CHORUS8_SETUP_KNOBS(KNOB_CLAMP)
#undef KNOB_CLAMP

  ifx_hush_design_words hush_words;
  ifx_hush_design_words_make(hush_threshold, hush_release, &hush_words);

  config->coef[IFX_CHORUS8_COEF_WET] = ifx_mixer_design_level(chorus_level);
  config->coef[IFX_CHORUS8_COEF_DIRECT_LEFT] = ifx_mixer_design_level(direct_left);
  config->coef[IFX_CHORUS8_COEF_DIRECT_RIGHT] = ifx_mixer_design_level(direct_right);
  config->coef[IFX_CHORUS8_COEF_FLAGS] = ifx_mixer_design_flags(hush, direct_hush);
  config->coef[IFX_CHORUS8_COEF_HUSH_THRESHOLD] = hush_words.threshold;
  config->coef[IFX_CHORUS8_COEF_HUSH_SLOPE] = hush_words.slope;
  config->coef[IFX_CHORUS8_COEF_HUSH_RELEASE] = hush_words.release;
  config->coef[IFX_CHORUS8_COEF_REG_LEFT] = ifx_mixer_design_level(regen_left);
  config->coef[IFX_CHORUS8_COEF_REG_RIGHT] = ifx_mixer_design_level(regen_right);

  const struct {
    int level;
    int pan;
    int delay;
    int depth;
    int rate;
  } voices[8] = {
      {level1, pan1, delay1, depth1, rate1}, {level2, pan2, delay2, depth2, rate2},
      {level3, pan3, delay3, depth3, rate3}, {level4, pan4, delay4, depth4, rate4},
      {level5, pan5, delay5, depth5, rate5}, {level6, pan6, delay6, depth6, rate6},
      {level7, pan7, delay7, depth7, rate7}, {level8, pan8, delay8, depth8, rate8},
  };
  for (unsigned voice = 0; voice < 8u; voice++) {
    ifx_chorus_design_voice(voices[voice].level, voices[voice].pan, voices[voice].delay,
                            voices[voice].depth, voices[voice].rate,
                            &config->coef[IFX_CHORUS8_COEF_VOICES + 8u * voice]);
  }
  config->direct_latch[0] = ifx_analog_design_latch(analog_direct, direct_hush, direct_left);
  config->direct_latch[1] = ifx_analog_design_latch(analog_direct, direct_hush, direct_right);
  config->output_gain = ifx_analog_design_output(output_level);
  return 0;
}
