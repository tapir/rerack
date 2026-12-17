#include "ifx_reverb_setup.h"

#include "ifx_analog_design.h"
#include "ifx_dsp_math.h"
#include "ifx_hush_design.h"
#include "ifx_mixer_design.h"
#include "ifx_reverb_net_design.h"
#include "ifx_tables.h"

/* Exclusive maxima: the knob list's windows, the MCU's at EPROM 0x12C8 and
 * the library's ANALOG_DIRECT and OUTPUT_LEVEL. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum) + 1,
  IFX_REVERB_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

enum {
  LOW_FREQ_STEP = 0x00A3D7,
  SAMPLES_PER_MS = 39,
};

/* The LOW FREQ word runs from -1.0 at 0 to 0.98 at 99. */
static int32_t low_freq_word(int value) {
  const uint32_t low = (uint32_t)ifx_a0(ifx_mpy(LOW_FREQ_STEP, value));
  return ifx_s24(2u * low + 0x800000u);
}

int ifx_reverb_setup_config(const ifx_reverb_setup_raw *raw, ifx_reverb_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

#define KNOB_CLAMP(key, member, name, minimum, maximum, def)                                       \
  const int key = ifx_window(raw->member, key##_MIN, key##_MAX);
  IFX_REVERB_SETUP_KNOBS(KNOB_CLAMP)
#undef KNOB_CLAMP

  ifx_hush_design_words hush_words;
  ifx_hush_design_words_make(hush_threshold, hush_release, &hush_words);
  ifx_reverb_net_design_words reverb_words;
  ifx_reverb_net_design_words_make(reverb_decay, hf_damp, dir_in_pan, &reverb_words);

  config->coef[IFX_REVERB_COEF_WET] = ifx_mixer_design_level(reverb_level);
  config->coef[IFX_REVERB_COEF_DIRECT_LEFT] = ifx_mixer_design_level(direct_left);
  config->coef[IFX_REVERB_COEF_DIRECT_RIGHT] = ifx_mixer_design_level(direct_right);
  config->coef[IFX_REVERB_COEF_FLAGS] =
      ifx_mixer_design_flags(hush, direct_hush) | (gate != 0 ? IFX_REVERB_FLAG_GATE : 0);
  config->coef[IFX_REVERB_COEF_HUSH_THRESHOLD] = hush_words.threshold;
  config->coef[IFX_REVERB_COEF_HUSH_SLOPE] = hush_words.slope;
  config->coef[IFX_REVERB_COEF_HUSH_RELEASE] = hush_words.release;
  config->coef[IFX_REVERB_COEF_DECAY] = reverb_words.decay;
  config->coef[IFX_REVERB_COEF_DAMP] = reverb_words.damp;
  config->coef[IFX_REVERB_COEF_FEEDBACK] = reverb_words.feedback;
  config->coef[IFX_REVERB_COEF_LOW_FREQ] = low_freq_word(low_freq);
  config->coef[IFX_REVERB_COEF_TYPE] = reverb_type;
  config->coef[IFX_REVERB_COEF_PAN_LEFT] = reverb_words.pan_left;
  config->coef[IFX_REVERB_COEF_PAN_RIGHT] = reverb_words.pan_right;
  config->coef[IFX_REVERB_COEF_PREDELAY_LEFT] = SAMPLES_PER_MS * predelay_left;
  config->coef[IFX_REVERB_COEF_PREDELAY_RIGHT] = SAMPLES_PER_MS * predelay_right;
  config->coef[IFX_REVERB_COEF_GATE_DECAY] = ifx_gate_decay_table[gate_decay & 0x1F];
  config->coef[IFX_REVERB_COEF_GATE_THRESHOLD] = ifx_hush_threshold_table[gate_threshold & 0x1F];
  config->coef[IFX_REVERB_COEF_GATE_HOLD] = ifx_gate_hold_table[gate_hold & 0x7F];
  config->direct_latch[0] = ifx_analog_design_latch(analog_direct, direct_hush, direct_left);
  config->direct_latch[1] = ifx_analog_design_latch(analog_direct, direct_hush, direct_right);
  config->output_gain = ifx_analog_design_output(output_level);
  return 0;
}
