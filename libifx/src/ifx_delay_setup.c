#include "ifx_delay_setup.h"

#include "ifx_analog_design.h"
#include "ifx_dsp_math.h"
#include "ifx_ducker_design.h"
#include "ifx_hush_design.h"
#include "ifx_mixer_design.h"

/* Exclusive maxima: the knob list's windows, the MCU's at EPROM 0x12C8 and
 * the library's ANALOG_DIRECT and OUTPUT_LEVEL. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum) + 1,
  IFX_DELAY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

enum {
  DAMP_STEP = 0x00902E,
  SAMPLES_PER_STEP = 196, /* 5 ms */
};

static const int32_t k_mute_flags[mute_type_MAX] = {
    IFX_DELAY_FLAG_MUTE_PRE,
    IFX_DELAY_FLAG_MUTE_POST,
    IFX_DELAY_FLAG_MUTE_PRE | IFX_DELAY_FLAG_MUTE_POST,
};

static const int32_t k_type_flags[delay_type_MAX] = {
    IFX_DELAY_FLAG_STEREO,
    IFX_DELAY_FLAG_PINGPONG,
    IFX_DELAY_FLAG_2TAP,
};

/* A time of 0 reads as one step. */
static int32_t time_word(int time) { return SAMPLES_PER_STEP * (time == 0 ? 1 : time); }

int ifx_delay_setup_config(const ifx_delay_setup_raw *raw, ifx_delay_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

#define KNOB_CLAMP(key, member, name, minimum, maximum, def)                                       \
  const int key = ifx_window(raw->member, key##_MIN, key##_MAX);
  IFX_DELAY_SETUP_KNOBS(KNOB_CLAMP)
#undef KNOB_CLAMP

  ifx_hush_design_words hush_words;
  ifx_hush_design_words_make(hush_threshold, hush_release, &hush_words);
  ifx_ducker_design_words ducker_words;
  ifx_ducker_design_words_make(ducker_sensitivity, ducker_attenuation, ducker_release,
                               &ducker_words);

  config->coef[IFX_DELAY_COEF_WET] = ifx_mixer_design_level(delay_level);
  config->coef[IFX_DELAY_COEF_DIRECT_LEFT] = ifx_mixer_design_level(direct_left);
  config->coef[IFX_DELAY_COEF_DIRECT_RIGHT] = ifx_mixer_design_level(direct_right);
  config->coef[IFX_DELAY_COEF_FLAGS] = ifx_mixer_design_flags(hush, direct_hush);
  config->coef[IFX_DELAY_COEF_HUSH_THRESHOLD] = hush_words.threshold;
  config->coef[IFX_DELAY_COEF_HUSH_SLOPE] = hush_words.slope;
  config->coef[IFX_DELAY_COEF_HUSH_RELEASE] = hush_words.release;
  config->coef[IFX_DELAY_COEF_DELAY_FLAGS] =
      (delay != 0 ? IFX_DELAY_FLAG_ON : 0) | k_mute_flags[mute_type] | k_type_flags[delay_type];
  config->coef[IFX_DELAY_COEF_DAMP] = ifx_move_a0(ifx_mpy(hf_damp, DAMP_STEP));
  config->coef[IFX_DELAY_COEF_TIME1] = time_word(time1);
  config->coef[IFX_DELAY_COEF_TIME2] = time_word(time2);
  ifx_mixer_design_pan(ifx_mixer_design_level(level1), pan1,
                       &config->coef[IFX_DELAY_COEF_GAIN1_LEFT],
                       &config->coef[IFX_DELAY_COEF_GAIN1_RIGHT]);
  ifx_mixer_design_pan(ifx_mixer_design_level(level2), pan2,
                       &config->coef[IFX_DELAY_COEF_GAIN2_LEFT],
                       &config->coef[IFX_DELAY_COEF_GAIN2_RIGHT]);
  config->coef[IFX_DELAY_COEF_REG_LEFT] = ifx_mixer_design_level(regen1);
  config->coef[IFX_DELAY_COEF_REG_RIGHT] = ifx_mixer_design_level(regen2);
  config->coef[IFX_DELAY_COEF_DUCK_THRESHOLD] = ducker_words.threshold;
  config->coef[IFX_DELAY_COEF_DUCK_ATTEN] = ducker_words.attenuation;
  config->coef[IFX_DELAY_COEF_DUCK_RELEASE] = ducker_words.release;
  config->coef[IFX_DELAY_COEF_DUCKER] = ducker;
  config->direct_latch[0] = ifx_analog_design_latch(analog_direct, direct_hush, direct_left);
  config->direct_latch[1] = ifx_analog_design_latch(analog_direct, direct_hush, direct_right);
  config->output_gain = ifx_analog_design_output(output_level);
  return 0;
}
