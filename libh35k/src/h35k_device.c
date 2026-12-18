/* H3500 catalog metadata: every effect's knob table and the device descriptor. */
#include "h35k_device.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "h35k.h"

#define RR_CUSTOM_UNITS
#include "h35k_fixed_math.h"
#include "rr_value.h"

static const rr_device device;

static double h35k_device_phaser_hz(int raw, int linked) {
  (void)linked;
  if (raw < 0 || raw > 10000)
    return (double)NAN;
  h35k_phaser_setup_raw setup = {0};
  setup.sweep_rate = raw;
  h35k_phaser_config config = {0};
  if (h35k_phaser_setup_config(&setup, &config) != 0)
    return (double)NAN;
  return (double)config.sweep_rate * 256.0 / 4294967296.0 * (double)H35K_DEVICE_RATE;
}

static double h35k_device_stutter_hz(int raw, int linked) {
  (void)linked;
  if (raw < 0 || raw > 100)
    return (double)NAN;
  h35k_stutter_setup_raw setup = {0};
  setup.speed = raw;
  h35k_stutter_config config = {0};
  if (h35k_stutter_setup_config(&setup, &config) != 0)
    return (double)NAN;
  int period = (int)config.seq_period;
  return (double)H35K_DEVICE_RATE / (double)H35K_TICK_FRAMES / (double)(period > 1 ? period : 1);
}

static int64_t h35k_device_ceil_div(int64_t a, int64_t b) {
  return a <= 0 ? (int64_t)0 : (a + b - 1) / b;
}

/* The chorus sweep turns at 100 samples and 100 + 140 * depth, stepped by 10 * speed units of
   1/65536 sample a frame. The DSP tests the top on one frame in six and the bottom on the next,
   so a turn takes whole sixes and the cycle length only repeats every few cycles. */
static double h35k_device_stringmodeller_hz(int speed, int depth) {
  if (speed < 0 || speed > 100 || depth < 0 || depth > 100)
    return (double)NAN;
  if (speed == 0 || depth == 0)
    return 0.0;
  const int64_t step = 10 * (int64_t)speed;
  const int64_t bottom = 101 * 65536;
  const int64_t top = (100 + 140 * (int64_t)depth) * 65536;
  int64_t position = top;
  int64_t frames = 0;
  for (int cycle = 0; cycle < 600; ++cycle) {
    int64_t down = h35k_device_ceil_div(position - (bottom - 1), step);
    if (down < 1)
      down = 1;
    down += ((1 - down) % 6 + 6) % 6;
    position -= down * step;
    int64_t up = h35k_device_ceil_div(top - position, step);
    if (up < 5)
      up = 5;
    up += ((5 - up) % 6 + 6) % 6;
    position += up * step;
    frames += down + up;
  }
  return (double)H35K_DEVICE_RATE * 600.0 / (double)frames;
}

static const char *const k_choices_key_items[] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
};
static const rr_choices k_choices_key = {k_choices_key_items, 12};
static const char *const k_choices_voice_items[] = {
    "-octave", "-seventh",   "-sixth",     "-fifth",     "-fourth",    "-third",  "-second",
    "unison",  "+second",    "+third",     "+fourth",    "+fifth",     "+sixth",  "+seventh",
    "+octave", "lo ton ped", "lo dom ped", "hi ton ped", "hi dom ped", "scale 1", "scale 2",
};
static const rr_choices k_choices_voice = {k_choices_voice_items, 21};
static const char *const k_choices_high_note_items[] = {
    "C4", "C5", "C6", "C7", "C8",
};
static const rr_choices k_choices_high_note = {k_choices_high_note_items, 5};
static const char *const k_choices_glide_enable_items[] = {
    "On",
    "Off",
};
static const rr_choices k_choices_glide_enable = {k_choices_glide_enable_items, 2};
static const char *const k_choices_stereo_shift_deglitch_mode_items[] = {
    "Lock to Ch 1",
    "Ch 1 and Ch 2",
};
static const rr_choices k_choices_stereo_shift_deglitch_mode = {
    k_choices_stereo_shift_deglitch_mode_items, 2};
static const char *const k_choices_off_on_items[] = {
    "Off",
    "On",
};
static const rr_choices k_choices_off_on = {k_choices_off_on_items, 2};
static const char *const k_choices_swept_combs_stereo_items[] = {
    "Stereo",
    "Mono",
};
static const rr_choices k_choices_swept_combs_stereo = {k_choices_swept_combs_stereo_items, 2};
static const char *const k_choices_reverb_factory_on_low_freq_items[] = {
    "50 Hz",
    "100 Hz",
    "200 Hz",
    "400 Hz",
};
static const rr_choices k_choices_reverb_factory_on_low_freq = {
    k_choices_reverb_factory_on_low_freq_items, 4};
static const char *const k_choices_reverb_factory_on_high_freq_items[] = {
    "2 kHz",
    "4 kHz",
    "8 kHz",
    "12 kHz",
};
static const rr_choices k_choices_reverb_factory_on_high_freq = {
    k_choices_reverb_factory_on_high_freq_items, 4};
static const char *const k_choices_reverb_factory_enable_items[] = {
    "Disabled",
    "Enabled",
};
static const rr_choices k_choices_reverb_factory_enable = {k_choices_reverb_factory_enable_items,
                                                           2};
static const char *const k_choices_ultra_tap_spacing_items[] = {
    "Off",
    "Constant",
    "Lin Increasing",
    "Lin Decreasing",
    "Exp Increasing",
    "Exp Decreasing",
    "Random Spacing",
};
static const rr_choices k_choices_ultra_tap_spacing = {k_choices_ultra_tap_spacing_items, 7};
static const char *const k_choices_ultra_tap_weights_items[] = {
    "Off",
    "Constant",
    "Lin Increasing",
    "Lin Decreasing",
    "Exp Increasing",
    "Exp Decreasing",
    "Random Weights",
};
static const rr_choices k_choices_ultra_tap_weights = {k_choices_ultra_tap_weights_items, 7};
static const char *const k_choices_ultra_tap_pans_items[] = {
    "Off",          "Panned Center", "Panned Left",   "Panned Right", "Alt Left-Right",
    "L to R Sweep", "R to L Sweep",  "Spread Center", "Merge Center", "Random Pans",
};
static const rr_choices k_choices_ultra_tap_pans = {k_choices_ultra_tap_pans_items, 10};
static const char *const k_choices_ultra_tap_fb_tap_items[] = {
    "Tap 1", "Tap 2", "Tap 3", "Tap 4",  "Tap 5",  "Tap 6",
    "Tap 7", "Tap 8", "Tap 9", "Tap 10", "Tap 11", "Tap 12",
};
static const rr_choices k_choices_ultra_tap_fb_tap = {k_choices_ultra_tap_fb_tap_items, 12};
static const char *const k_choices_patch_factory_source_items[] = {
    "Left Input", "Sum 1",     "Sum 2",       "Delay 1",    "Delay 2",    "Scaler 1",
    "Scaler 2",   "Lowpass 1", "Lowpass 2",   "Bandpass 1", "Bandpass 2", "Highpass 1",
    "Highpass 2", "Noise Gen", "Pitch Shift", "Null Input",
};
static const rr_choices k_choices_patch_factory_source = {k_choices_patch_factory_source_items, 16};
static const char *const k_choices_stutter_program_items[] = {
    "Total Random",
    "Random Sweep",
    "Random Pitch",
    "Just Stutter",
};
static const rr_choices k_choices_stutter_program = {k_choices_stutter_program_items, 4};
static const char *const k_choices_stutter_action_items[] = {
    "No Action", "stut1 l",   "stut1 r",   "stut1 l&r", "stut2 l",   "stut2 r",   "stut2 l&r",
    "rands l",   "rands r",   "rands l&r", "swpu1 l",   "swpu1 r",   "swpu1 l&r", "swpu2 l",
    "swpu2 r",   "swpu2 l&r", "swpd1 l",   "swpd1 r",   "swpd1 l&r", "swpd2 l",   "swpd2 r",
    "swpd2 l&r", "sw lu/rd",  "sw ld/ru",  "rpit1 l",   "rpit1 r",   "rpit1 l&r", "rpit2 l",
    "rpit2 r",   "rpit2 l&r", "zero1 l",   "zero1 r",   "zero1 l&r", "zero2 l",   "zero2 r",
};
static const rr_choices k_choices_stutter_action = {k_choices_stutter_action_items, 35};
static const char *const k_choices_multi_shift_feedback_source_items[] = {
    "L Pitch",
    "L Delay",
    "R Pitch",
    "R Delay",
};
static const rr_choices k_choices_multi_shift_feedback_source = {
    k_choices_multi_shift_feedback_source_items, 4};
static const char *const k_choices_multi_shift_direction_items[] = {
    "Forward",
    "Reverse",
};
static const rr_choices k_choices_multi_shift_direction = {k_choices_multi_shift_direction_items,
                                                           2};
static const char *const k_choices_multi_shift_xfade_items[] = {
    "Fast",
    "Slow",
};
static const rr_choices k_choices_multi_shift_xfade = {k_choices_multi_shift_xfade_items, 2};
static const char *const k_choices_band_delay_note_items[] = {
    "Cx",  "C#x", "Dx",  "D#x", "Ex",  "Fx",  "F#x", "Gx",  "G#x", "Ax",  "A#x", "Bx",  "C0",
    "C#0", "D0",  "D#0", "E0",  "F0",  "F#0", "G0",  "G#0", "A0",  "A#0", "B0",  "C1",  "C#1",
    "D1",  "D#1", "E1",  "F1",  "F#1", "G1",  "G#1", "A1",  "A#1", "B1",  "C2",  "C#2", "D2",
    "D#2", "E2",  "F2",  "F#2", "G2",  "G#2", "A2",  "A#2", "B2",  "C3",  "C#3", "D3",  "D#3",
    "E3",  "F3",  "F#3", "G3",  "G#3", "A3",  "A#3", "B3",  "C4",  "C#4", "D4",  "D#4", "E4",
    "F4",  "F#4", "G4",  "G#4", "A4",  "A#4", "B4",  "C5",  "C#5", "D5",  "D#5", "E5",  "F5",
    "F#5", "G5",  "G#5", "A5",  "A#5", "B5",  "C6",  "C#6", "D6",  "D#6", "E6",  "F6",  "F#6",
    "G6",  "G#6", "A6",  "A#6", "B6",  "C7",  "C#7", "D7",  "D#7", "E7",  "F7",  "F#7", "G7",
    "G#7", "A7",  "A#7", "B7",  "C8",  "C#8", "D8",  "D#8", "E8",  "F8",  "F#8", "G8",  "G#8",
    "A8",  "A#8", "B8",  "C9",  "C#9", "D9",  "D#9", "E9",  "F9",  "F#9", "G9",  "G#9",
};
static const rr_choices k_choices_band_delay_note = {k_choices_band_delay_note_items, 129};
static const char *const k_choices_band_delay_note_mode_items[] = {
    "Off",
    "Routed",
    "Ordered",
    "Circular",
};
static const rr_choices k_choices_band_delay_note_mode = {k_choices_band_delay_note_mode_items, 4};
static const char *const k_choices_string_modeller_gate_mode_items[] = {
    "Normal",
    "Keyed",
    "Open",
};
static const rr_choices k_choices_string_modeller_gate_mode = {
    k_choices_string_modeller_gate_mode_items, 3};
static const char *const k_choices_string_modeller_note_items[] = {
    "Cx",  "C#x", "Dx",  "D#x", "Ex",  "Fx",  "F#x", "Gx",  "G#x", "Ax",  "A#x", "Bx",  "C0",
    "C#0", "D0",  "D#0", "E0",  "F0",  "F#0", "G0",  "G#0", "A0",  "A#0", "B0",  "C1",  "C#1",
    "D1",  "D#1", "E1",  "F1",  "F#1", "G1",  "G#1", "A1",  "A#1", "B1",  "C2",  "C#2", "D2",
    "D#2", "E2",  "F2",  "F#2", "G2",  "G#2", "A2",  "A#2", "B2",  "C3",  "C#3", "D3",  "D#3",
    "E3",  "F3",  "F#3", "G3",  "G#3", "A3",  "A#3", "B3",  "C4",  "C#4", "D4",  "D#4", "E4",
    "F4",  "F#4", "G4",  "G#4", "A4",  "A#4", "B4",  "C5",  "C#5", "D5",  "D#5", "E5",  "F5",
    "F#5", "G5",  "G#5", "A5",  "A#5", "B5",  "C6",  "C#6", "D6",  "D#6", "E6",  "F6",  "F#6",
    "G6",  "G#6", "A6",  "A#6", "B6",  "C7",  "C#7", "D7",  "D#7", "E7",  "F7",  "F#7", "G7",
    "G#7", "A7",  "A#7", "B7",  "C8",  "C#8", "D8",  "D#8", "E8",  "F8",  "F#8", "G8",  "G#8",
    "A8",  "A#8", "B8",  "C9",  "C#9", "D9",  "D#9", "E9",  "F9",  "F#9", "G9",
};
static const rr_choices k_choices_string_modeller_note = {k_choices_string_modeller_note_items,
                                                          128};
static const char *const k_choices_phaser_mode_items[] = {
    "Sweep",
    "Envelope",
    "ADSR",
};
static const rr_choices k_choices_phaser_mode = {k_choices_phaser_mode_items, 3};
static const char *const k_choices_phaser_env_channel_items[] = {
    "Channel 1",
    "Channel 2",
};
static const rr_choices k_choices_phaser_env_channel = {k_choices_phaser_env_channel_items, 2};
static const char *const k_choices_phaser_env_shape_items[] = {
    "Linear",
    "Exponential",
};
static const rr_choices k_choices_phaser_env_shape = {k_choices_phaser_env_shape_items, 2};
static const char *const k_choices_mod_factory1_source_items[] = {
    "Zero",      "Left Input", "Right Input", "Mixer 1",     "Mixer 2",     "Mixer 3",  "Mixer 4",
    "Amp Mod 1", "Amp Mod 2",  "Delay 1",     "Delay 2",     "Filter 1",    "Filter 2", "Ducker 1",
    "Ducker 2",  "Envelope 1", "Envelope 2",  "LFO 1",       "LFO 2",       "Knob 1",   "Knob 2",
    "Noise Gen", "Fullscale",  "-Fullscale",  "Mod Scale 1", "Mod Scale 2",
};
static const rr_choices k_choices_mod_factory1_source = {k_choices_mod_factory1_source_items, 26};
static const char *const k_choices_mod_factory1_filter_type_items[] = {
    "Lowpass",
    "Bandpass",
    "Highpass",
};
static const rr_choices k_choices_mod_factory1_filter_type = {
    k_choices_mod_factory1_filter_type_items, 3};
static const char *const k_choices_mod_factory1_wave_items[] = {
    "sine",    "square",     "sawtooth",   "triangle",   "exp saw",    "exp tri",    "trg sine",
    "trg saw", "trg triang", "trg expsaw", "trg exptri", "toggle lin", "toggle exp",
};
static const rr_choices k_choices_mod_factory1_wave = {k_choices_mod_factory1_wave_items, 13};
static const char *const k_choices_mod_factory2_source_items[] = {
    "Zero",      "Left Input", "Right Input", "Mixer 1",     "Mixer 2",  "Mixer 3",
    "Mixer 4",   "Amp Mod 1",  "Amp Mod 2",   "Delay 1",     "Delay 2",  "Detune 1",
    "Detune 2",  "Ducker",     "Envelope",    "LFO",         "Mod Knob", "Noise Gen",
    "Fullscale", "-Fullscale", "Mod Scale 1", "Mod Scale 2",
};
static const rr_choices k_choices_mod_factory2_source = {k_choices_mod_factory2_source_items, 22};

/* The delay memory ends below the firmware's 32000 ms window, so the delay travel stops at
   the effect's memory. */
enum { k_modfactory1_delay_max = 700, k_modfactory2_delay_max = 550 };

#define H35K_ENUM_ROW_(type, prefix, key, member, mn, mx, df)                                      \
  H35K_##prefix##_##key##_MIN = (mn), H35K_##prefix##_##key##_MAX = (mx),                          \
  H35K_##prefix##_##key##_DEF = (df), H35K_##prefix##_##key##_OFF = (int)offsetof(type, member),

#define H35K_DIATONICSHIFT_ROW_(key, member, name, mn, mx, df)                                     \
  H35K_ENUM_ROW_(h35k_diatonicshift_setup_raw, DIATONICSHIFT, key, member, mn, mx, df)
enum { H35K_DIATONICSHIFT_SETUP_KNOBS(H35K_DIATONICSHIFT_ROW_) };
#undef H35K_DIATONICSHIFT_ROW_

#define H35K_LAYEREDSHIFT_ROW_(key, member, name, mn, mx, df)                                      \
  H35K_ENUM_ROW_(h35k_layeredshift_setup_raw, LAYEREDSHIFT, key, member, mn, mx, df)
enum { H35K_LAYEREDSHIFT_SETUP_KNOBS(H35K_LAYEREDSHIFT_ROW_) };
#undef H35K_LAYEREDSHIFT_ROW_

#define H35K_DUALSHIFT_ROW_(key, member, name, mn, mx, df)                                         \
  H35K_ENUM_ROW_(h35k_dualshift_setup_raw, DUALSHIFT, key, member, mn, mx, df)
enum { H35K_DUALSHIFT_SETUP_KNOBS(H35K_DUALSHIFT_ROW_) };
#undef H35K_DUALSHIFT_ROW_

#define H35K_STEREOSHIFT_ROW_(key, member, name, mn, mx, df)                                       \
  H35K_ENUM_ROW_(h35k_stereoshift_setup_raw, STEREOSHIFT, key, member, mn, mx, df)
enum { H35K_STEREOSHIFT_SETUP_KNOBS(H35K_STEREOSHIFT_ROW_) };
#undef H35K_STEREOSHIFT_ROW_

#define H35K_REVERSESHIFT_ROW_(key, member, name, mn, mx, df)                                      \
  H35K_ENUM_ROW_(h35k_reverseshift_setup_raw, REVERSESHIFT, key, member, mn, mx, df)
enum { H35K_REVERSESHIFT_SETUP_KNOBS(H35K_REVERSESHIFT_ROW_) };
#undef H35K_REVERSESHIFT_ROW_

#define H35K_SWEPTCOMBS_ROW_(key, member, name, mn, mx, df)                                        \
  H35K_ENUM_ROW_(h35k_sweptcombs_setup_raw, SWEPTCOMBS, key, member, mn, mx, df)
enum { H35K_SWEPTCOMBS_SETUP_KNOBS(H35K_SWEPTCOMBS_ROW_) };
#undef H35K_SWEPTCOMBS_ROW_

#define H35K_SWEPTREVERB_ROW_(key, member, name, mn, mx, df)                                       \
  H35K_ENUM_ROW_(h35k_sweptreverb_setup_raw, SWEPTREVERB, key, member, mn, mx, df)
enum { H35K_SWEPTREVERB_SETUP_KNOBS(H35K_SWEPTREVERB_ROW_) };
#undef H35K_SWEPTREVERB_ROW_

#define H35K_REVERBFACTORY_ROW_(key, member, name, mn, mx, df)                                     \
  H35K_ENUM_ROW_(h35k_reverbfactory_setup_raw, REVERBFACTORY, key, member, mn, mx, df)
enum { H35K_REVERBFACTORY_SETUP_KNOBS(H35K_REVERBFACTORY_ROW_) };
#undef H35K_REVERBFACTORY_ROW_

#define H35K_ULTRATAP_ROW_(key, member, name, mn, mx, df)                                          \
  H35K_ENUM_ROW_(h35k_ultratap_setup_raw, ULTRATAP, key, member, mn, mx, df)
enum { H35K_ULTRATAP_SETUP_KNOBS(H35K_ULTRATAP_ROW_) };
#undef H35K_ULTRATAP_ROW_

#define H35K_LONGDIGIPLEX_ROW_(key, member, name, mn, mx, df)                                      \
  H35K_ENUM_ROW_(h35k_longdigiplex_setup_raw, LONGDIGIPLEX, key, member, mn, mx, df)
enum { H35K_LONGDIGIPLEX_SETUP_KNOBS(H35K_LONGDIGIPLEX_ROW_) };
#undef H35K_LONGDIGIPLEX_ROW_

#define H35K_DUALDIGIPLEX_ROW_(key, member, name, mn, mx, df)                                      \
  H35K_ENUM_ROW_(h35k_dualdigiplex_setup_raw, DUALDIGIPLEX, key, member, mn, mx, df)
enum { H35K_DUALDIGIPLEX_SETUP_KNOBS(H35K_DUALDIGIPLEX_ROW_) };
#undef H35K_DUALDIGIPLEX_ROW_

#define H35K_PATCHFACTORY_ROW_(key, member, name, mn, mx, df)                                      \
  H35K_ENUM_ROW_(h35k_patchfactory_setup_raw, PATCHFACTORY, key, member, mn, mx, df)
enum { H35K_PATCHFACTORY_SETUP_KNOBS(H35K_PATCHFACTORY_ROW_) };
#undef H35K_PATCHFACTORY_ROW_

#define H35K_STUTTER_ROW_(key, member, name, mn, mx, df)                                           \
  H35K_ENUM_ROW_(h35k_stutter_setup_raw, STUTTER, key, member, mn, mx, df)
enum { H35K_STUTTER_SETUP_KNOBS(H35K_STUTTER_ROW_) };
#undef H35K_STUTTER_ROW_

#define H35K_DENSEROOM_ROW_(key, member, name, mn, mx, df)                                         \
  H35K_ENUM_ROW_(h35k_denseroom_setup_raw, DENSEROOM, key, member, mn, mx, df)
enum { H35K_DENSEROOM_SETUP_KNOBS(H35K_DENSEROOM_ROW_) };
#undef H35K_DENSEROOM_ROW_

#define H35K_VOCODER_ROW_(key, member, name, mn, mx, df)                                           \
  H35K_ENUM_ROW_(h35k_vocoder_setup_raw, VOCODER, key, member, mn, mx, df)
enum { H35K_VOCODER_SETUP_KNOBS(H35K_VOCODER_ROW_) };
#undef H35K_VOCODER_ROW_

#define H35K_MULTISHIFT_ROW_(key, member, name, mn, mx, df)                                        \
  H35K_ENUM_ROW_(h35k_multishift_setup_raw, MULTISHIFT, key, member, mn, mx, df)
enum { H35K_MULTISHIFT_SETUP_KNOBS(H35K_MULTISHIFT_ROW_) };
#undef H35K_MULTISHIFT_ROW_

#define H35K_BANDDELAY_ROW_(key, member, name, mn, mx, df)                                         \
  H35K_ENUM_ROW_(h35k_banddelay_setup_raw, BANDDELAY, key, member, mn, mx, df)
enum { H35K_BANDDELAY_SETUP_KNOBS(H35K_BANDDELAY_ROW_) };
#undef H35K_BANDDELAY_ROW_

#define H35K_STRINGMODELLER_ROW_(key, member, name, mn, mx, df)                                    \
  H35K_ENUM_ROW_(h35k_stringmodeller_setup_raw, STRINGMODELLER, key, member, mn, mx, df)
enum { H35K_STRINGMODELLER_SETUP_KNOBS(H35K_STRINGMODELLER_ROW_) };
#undef H35K_STRINGMODELLER_ROW_

#define H35K_PHASER_ROW_(key, member, name, mn, mx, df)                                            \
  H35K_ENUM_ROW_(h35k_phaser_setup_raw, PHASER, key, member, mn, mx, df)
enum { H35K_PHASER_SETUP_KNOBS(H35K_PHASER_ROW_) };
#undef H35K_PHASER_ROW_

#define H35K_MODFACTORY1_ROW_(key, member, name, mn, mx, df)                                       \
  H35K_ENUM_ROW_(h35k_modfactory1_setup_raw, MODFACTORY1, key, member, mn, mx, df)
enum { H35K_MODFACTORY1_SETUP_KNOBS(H35K_MODFACTORY1_ROW_) };
#undef H35K_MODFACTORY1_ROW_

#define H35K_MODFACTORY2_ROW_(key, member, name, mn, mx, df)                                       \
  H35K_ENUM_ROW_(h35k_modfactory2_setup_raw, MODFACTORY2, key, member, mn, mx, df)
enum { H35K_MODFACTORY2_SETUP_KNOBS(H35K_MODFACTORY2_ROW_) };
#undef H35K_MODFACTORY2_ROW_

#undef H35K_ENUM_ROW_

_Static_assert(k_modfactory1_delay_max <= (int)H35K_MODFACTORY1_delay_1_MAX,
               "the held delay lies inside the library's window");
_Static_assert(k_modfactory2_delay_max <= (int)H35K_MODFACTORY2_delay_1_MAX,
               "the held delay lies inside the library's window");

/* One knob: setup's window and default come from the KNOBS row's enum constants, and the
   field name is the raw member designator. */
#define H35K_PARAM_(prefix_, key_, field_, name_, kind_, unit_, choices_, link_, dec_, sfx_,       \
                    label_, labelRaw_, fixed_, fixedRaw_, rate_, offset_)                          \
  {.field = (field_),                                                                              \
   .name = (name_),                                                                                \
   .min = H35K_##prefix_##_##key_##_MIN,                                                           \
   .max = H35K_##prefix_##_##key_##_MAX,                                                           \
   .def = H35K_##prefix_##_##key_##_DEF,                                                           \
   .kind = (kind_),                                                                                \
   .unit = (unit_),                                                                                \
   .choices = (choices_),                                                                          \
   .rawOffset = (offset_),                                                                         \
   .link = (link_),                                                                                \
   .decimals = (dec_),                                                                             \
   .suffix = (sfx_),                                                                               \
   .label = (label_),                                                                              \
   .labelRaw = (labelRaw_),                                                                        \
   .fixed = (fixed_),                                                                              \
   .fixedRaw = (fixedRaw_),                                                                        \
   .rateHz = (rate_),                                                                              \
   .device = &device}

#define H35K_OFF_(prefix_, key_) ((uint32_t)H35K_##prefix_##_##key_##_OFF)

#define H35K_NUM_(prefix_, key_, name_, dec_, sfx_)                                                \
  H35K_NUM_FIELD_(prefix_, key_, key_, name_, dec_, sfx_)
#define H35K_NUM_FIELD_(prefix_, key_, field_, name_, dec_, sfx_)                                  \
  H35K_PARAM_(prefix_, key_, #field_, name_, RR_INT, RR_FIXED, NULL, -1, dec_, sfx_, NULL, 0, 0,   \
              0, NULL, H35K_OFF_(prefix_, key_))

#define H35K_NUM_FIXED_(prefix_, key_, name_, dec_, sfx_)                                          \
  H35K_NUM_FIXED_FIELD_(prefix_, key_, key_, name_, dec_, sfx_)
#define H35K_NUM_FIXED_FIELD_(prefix_, key_, field_, name_, dec_, sfx_)                            \
  H35K_PARAM_(prefix_, key_, #field_, name_, RR_INT, RR_FIXED, NULL, -1, dec_, sfx_, NULL, 0, 1,   \
              100, NULL, H35K_OFF_(prefix_, key_))

#define H35K_NUM_LABEL_(prefix_, key_, name_, dec_, sfx_, label_, labelRaw_)                       \
  H35K_PARAM_(prefix_, key_, #key_, name_, RR_INT, RR_FIXED, NULL, -1, dec_, sfx_, label_,         \
              labelRaw_, 0, 0, NULL, H35K_OFF_(prefix_, key_))

#define H35K_NUM_RATE_(prefix_, key_, name_, dec_, sfx_, rate_, link_)                             \
  H35K_PARAM_(prefix_, key_, #key_, name_, RR_INT, RR_FIXED, NULL, link_, dec_, sfx_, NULL, 0, 0,  \
              0, rate_, H35K_OFF_(prefix_, key_))

#define H35K_NUM_HELD_(prefix_, key_, name_, dec_, sfx_, maxRaw_)                                  \
  {.field = #key_,                                                                                 \
   .name = (name_),                                                                                \
   .min = H35K_##prefix_##_##key_##_MIN,                                                           \
   .max = (maxRaw_),                                                                               \
   .def = H35K_##prefix_##_##key_##_DEF,                                                           \
   .kind = RR_INT,                                                                                 \
   .unit = RR_FIXED,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = H35K_OFF_(prefix_, key_),                                                          \
   .link = -1,                                                                                     \
   .decimals = (dec_),                                                                             \
   .suffix = (sfx_),                                                                               \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define H35K_CHOICE_(prefix_, key_, name_, list_)                                                  \
  H35K_CHOICE_FIELD_(prefix_, key_, key_, name_, list_)
#define H35K_CHOICE_FIELD_(prefix_, key_, field_, name_, list_)                                    \
  H35K_PARAM_(prefix_, key_, #field_, name_, RR_CHOICE, RR_PLAIN, &(list_), -1, 0, NULL, NULL, 0,  \
              0, 0, NULL, H35K_OFF_(prefix_, key_))

/* Low Note: semitones above 9.2 Hz at the effect's lowest High Note; the linked High Note
   picks the octave the text names. */
#define H35K_LOWNOTE_(prefix_, linkKnob_)                                                          \
  H35K_PARAM_(prefix_, low_note, "low_note", "Low Note", RR_INT, RR_H35K_LOW_NOTE, NULL,           \
              linkKnob_, 0, NULL, NULL, 0, 0, 0, NULL, H35K_OFF_(prefix_, low_note))

/* The device's per-program level offsets: hidden, the host block strip stands in for them,
   kept so knob indexes and older presets keep their meaning. */
#define H35K_LEVEL_(field_, displayName_)                                                          \
  {.field = field_,                                                                                \
   .name = displayName_,                                                                           \
   .min = -48,                                                                                     \
   .max = 48,                                                                                      \
   .def = 0,                                                                                       \
   .kind = RR_INT,                                                                                 \
   .unit = RR_FIXED,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = RR_NO_OFFSET,                                                                      \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = "dB",                                                                                 \
   .label = "Off",                                                                                 \
   .labelRaw = -48,                                                                                \
   .fixed = 1,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define H35K_LEVELS_                                                                               \
  H35K_LEVEL_("left_in_level", "Left In"), H35K_LEVEL_("right_in_level", "Right In"),              \
      H35K_LEVEL_("left_out_level", "Left Out"), H35K_LEVEL_("right_out_level", "Right Out")

static const rr_param k_knobs_diatonicshift[] = {
    H35K_NUM_FIXED_(DIATONICSHIFT, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(DIATONICSHIFT, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(DIATONICSHIFT, left_feedback, "L Feedback", 0, "%"),
    H35K_NUM_(DIATONICSHIFT, right_feedback, "R Feedback", 0, "%"),
    H35K_CHOICE_(DIATONICSHIFT, key, "Key", k_choices_key),
    H35K_CHOICE_(DIATONICSHIFT, left_voice, "Left Voice", k_choices_voice),
    H35K_CHOICE_(DIATONICSHIFT, right_voice, "Right Voice", k_choices_voice),
    H35K_NUM_(DIATONICSHIFT, delay, "Delay", 0, "ms"),
    H35K_LOWNOTE_(DIATONICSHIFT, 9),
    H35K_CHOICE_(DIATONICSHIFT, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(DIATONICSHIFT, source, "Source", 0, ""),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_0, scale_1[0], "Scale 1 C", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_1, scale_1[1], "Scale 1 Db", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_2, scale_1[2], "Scale 1 D", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_3, scale_1[3], "Scale 1 Eb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_4, scale_1[4], "Scale 1 E", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_5, scale_1[5], "Scale 1 F", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_6, scale_1[6], "Scale 1 Gb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_7, scale_1[7], "Scale 1 G", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_8, scale_1[8], "Scale 1 Ab", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_9, scale_1[9], "Scale 1 A", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_10, scale_1[10], "Scale 1 Bb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_1_11, scale_1[11], "Scale 1 B", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_0, scale_2[0], "Scale 2 C", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_1, scale_2[1], "Scale 2 Db", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_2, scale_2[2], "Scale 2 D", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_3, scale_2[3], "Scale 2 Eb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_4, scale_2[4], "Scale 2 E", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_5, scale_2[5], "Scale 2 F", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_6, scale_2[6], "Scale 2 Gb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_7, scale_2[7], "Scale 2 G", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_8, scale_2[8], "Scale 2 Ab", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_9, scale_2[9], "Scale 2 A", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_10, scale_2[10], "Scale 2 Bb", 0, "cents"),
    H35K_NUM_FIELD_(DIATONICSHIFT, scale_2_11, scale_2[11], "Scale 2 B", 0, "cents"),
    H35K_CHOICE_(DIATONICSHIFT, quantize, "Quantize", k_choices_glide_enable),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_layeredshift[] = {
    H35K_NUM_FIXED_(LAYEREDSHIFT, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(LAYEREDSHIFT, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(LAYEREDSHIFT, left_feedback, "L Feedback", 0, "%"),
    H35K_NUM_(LAYEREDSHIFT, right_feedback, "R Feedback", 0, "%"),
    H35K_NUM_(LAYEREDSHIFT, left_pitch, "L Coarse/Fine", 0, "cents"),
    H35K_NUM_(LAYEREDSHIFT, left_delay, "L Delay", 0, "ms"),
    H35K_NUM_(LAYEREDSHIFT, right_pitch, "R Coarse/Fine", 0, "cents"),
    H35K_NUM_(LAYEREDSHIFT, right_delay, "R Delay", 0, "ms"),
    H35K_LOWNOTE_(LAYEREDSHIFT, 9),
    H35K_CHOICE_(LAYEREDSHIFT, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(LAYEREDSHIFT, source, "Source", 0, ""),
    H35K_CHOICE_(LAYEREDSHIFT, sustain, "Sustain", k_choices_glide_enable),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_dualshift[] = {
    H35K_NUM_FIXED_(DUALSHIFT, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(DUALSHIFT, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(DUALSHIFT, left_feedback, "L Feedback", 0, "%"),
    H35K_NUM_(DUALSHIFT, right_feedback, "R Feedback", 0, "%"),
    H35K_NUM_(DUALSHIFT, left_pitch, "L Coarse/Fine", 0, "cents"),
    H35K_NUM_(DUALSHIFT, left_delay, "L Delay", 0, "ms"),
    H35K_NUM_(DUALSHIFT, right_pitch, "R Coarse/Fine", 0, "cents"),
    H35K_NUM_(DUALSHIFT, right_delay, "R Delay", 0, "ms"),
    H35K_LOWNOTE_(DUALSHIFT, 9),
    H35K_CHOICE_(DUALSHIFT, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(DUALSHIFT, source, "Source", 0, ""),
    H35K_CHOICE_(DUALSHIFT, sustain, "Sustain", k_choices_glide_enable),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_stereoshift[] = {
    H35K_NUM_FIXED_(STEREOSHIFT, mix, "Mix", 0, "%"),
    H35K_NUM_(STEREOSHIFT, feedback, "Feedback", 0, "%"),
    H35K_NUM_(STEREOSHIFT, pitch, "Coarse/Fine", 0, "cents"),
    H35K_NUM_(STEREOSHIFT, delay, "Delay", 0, "ms"),
    H35K_LOWNOTE_(STEREOSHIFT, 5),
    H35K_CHOICE_(STEREOSHIFT, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(STEREOSHIFT, source, "Source", 0, ""),
    H35K_CHOICE_(STEREOSHIFT, deglitch_mode, "Deglitch Mode", k_choices_stereo_shift_deglitch_mode),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_reverseshift[] = {
    H35K_NUM_FIXED_(REVERSESHIFT, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(REVERSESHIFT, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(REVERSESHIFT, left_feedback, "L Feedback", 0, "%"),
    H35K_NUM_(REVERSESHIFT, right_feedback, "R Feedback", 0, "%"),
    H35K_NUM_(REVERSESHIFT, left_pitch, "L Coarse/Fine", 0, "cents"),
    H35K_NUM_(REVERSESHIFT, left_length, "L Length", 0, "ms"),
    H35K_NUM_(REVERSESHIFT, right_pitch, "R Coarse/Fine", 0, "cents"),
    H35K_NUM_(REVERSESHIFT, right_length, "R Length", 0, "ms"),
    H35K_CHOICE_(REVERSESHIFT, sustain, "Sustain", k_choices_glide_enable),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_sweptcombs[] = {
    H35K_NUM_(SWEPTCOMBS, m_delay, "m Delay", 0, "%"),
    H35K_NUM_(SWEPTCOMBS, m_rate, "m Rate", 0, "%"),
    H35K_NUM_(SWEPTCOMBS, m_depth, "m Depth", 0, "%"),
    H35K_NUM_(SWEPTCOMBS, m_fdback, "m Fdback", 0, "%"),
    H35K_NUM_(SWEPTCOMBS, image, "Width", 0, "%"),
    H35K_CHOICE_(SWEPTCOMBS, repeat, "Repeat", k_choices_off_on),
    H35K_NUM_FIXED_(SWEPTCOMBS, mix, "Mix", 0, "%"),
    H35K_NUM_(SWEPTCOMBS, glide_speed, "Glide Speed", 0, ""),
    H35K_CHOICE_(SWEPTCOMBS, glide_enable, "Glide Enable", k_choices_glide_enable),
    H35K_CHOICE_(SWEPTCOMBS, stereo, "Stereo/Mono", k_choices_swept_combs_stereo),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_0, rate[0], "Rate 1", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_1, rate[1], "Rate 2", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_2, rate[2], "Rate 3", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_3, rate[3], "Rate 4", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_4, rate[4], "Rate 5", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, rate_5, rate[5], "Rate 6", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_0, depth[0], "Depth 1", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_1, depth[1], "Depth 2", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_2, depth[2], "Depth 3", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_3, depth[3], "Depth 4", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_4, depth[4], "Depth 5", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, depth_5, depth[5], "Depth 6", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_0, delay[0], "Delay 1", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_1, delay[1], "Delay 2", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_2, delay[2], "Delay 3", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_3, delay[3], "Delay 4", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_4, delay[4], "Delay 5", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, delay_5, delay[5], "Delay 6", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_0, fdback[0], "Fdback 1", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_1, fdback[1], "Fdback 2", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_2, fdback[2], "Fdback 3", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_3, fdback[3], "Fdback 4", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_4, fdback[4], "Fdback 5", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, fdback_5, fdback[5], "Fdback 6", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_0, pan[0], "Pan 1", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_1, pan[1], "Pan 2", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_2, pan[2], "Pan 3", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_3, pan[3], "Pan 4", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_4, pan[4], "Pan 5", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, pan_5, pan[5], "Pan 6", 0, ""),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_0, level[0], "Level 1", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_1, level[1], "Level 2", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_2, level[2], "Level 3", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_3, level[3], "Level 4", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_4, level[4], "Level 5", 0, "%"),
    H35K_NUM_FIELD_(SWEPTCOMBS, level_5, level[5], "Level 6", 0, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_sweptreverb[] = {
    H35K_NUM_(SWEPTREVERB, m_delay, "m Delay", 0, "%"),
    H35K_NUM_(SWEPTREVERB, m_rate, "m Rate", 0, "%"),
    H35K_NUM_(SWEPTREVERB, m_depth, "m Depth", 0, "%"),
    H35K_NUM_(SWEPTREVERB, m_fdback, "Fdback", 0, "%"),
    H35K_NUM_FIXED_(SWEPTREVERB, mix, "Mix", 0, "%"),
    H35K_CHOICE_(SWEPTREVERB, repeat, "Repeat", k_choices_off_on),
    H35K_NUM_(SWEPTREVERB, glide_speed, "Glide Speed", 0, ""),
    H35K_CHOICE_(SWEPTREVERB, glide_enable, "Glide En", k_choices_glide_enable),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_0, rate[0], "Rate 1", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_1, rate[1], "Rate 2", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_2, rate[2], "Rate 3", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_3, rate[3], "Rate 4", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_4, rate[4], "Rate 5", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, rate_5, rate[5], "Rate 6", 0, ""),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_0, depth[0], "Depth 1", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_1, depth[1], "Depth 2", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_2, depth[2], "Depth 3", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_3, depth[3], "Depth 4", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_4, depth[4], "Depth 5", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, depth_5, depth[5], "Depth 6", 0, "%"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_0, delay[0], "Delay 1", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_1, delay[1], "Delay 2", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_2, delay[2], "Delay 3", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_3, delay[3], "Delay 4", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_4, delay[4], "Delay 5", 0, "ms"),
    H35K_NUM_FIELD_(SWEPTREVERB, delay_5, delay[5], "Delay 6", 0, "ms"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_reverbfactory[] = {
    H35K_NUM_(REVERBFACTORY, predelay, "Predelay", 0, "ms"),
    H35K_NUM_(REVERBFACTORY, on_decay, "On Decay", 0, ""),
    H35K_NUM_(REVERBFACTORY, off_decay, "Off Decay", 0, ""),
    H35K_NUM_(REVERBFACTORY, gate_time, "Gate Time", 1, "s"),
    H35K_NUM_FIXED_(REVERBFACTORY, mix, "Mix", 0, "%"),
    H35K_CHOICE_(REVERBFACTORY, on_low_freq, "On L Freq", k_choices_reverb_factory_on_low_freq),
    H35K_NUM_(REVERBFACTORY, on_low_db, "On Low dB", 0, "dB"),
    H35K_CHOICE_(REVERBFACTORY, on_high_freq, "On H Freq", k_choices_reverb_factory_on_high_freq),
    H35K_NUM_(REVERBFACTORY, on_high_db, "On HidB", 0, "dB"),
    H35K_CHOICE_(REVERBFACTORY, off_low_freq, "Off L Freq", k_choices_reverb_factory_on_low_freq),
    H35K_NUM_(REVERBFACTORY, off_low_db, "Off Low dB", 0, "dB"),
    H35K_CHOICE_(REVERBFACTORY, off_high_freq, "Off H Freq", k_choices_reverb_factory_on_high_freq),
    H35K_NUM_(REVERBFACTORY, off_high_db, "Off Hi dB", 0, "dB"),
    H35K_NUM_(REVERBFACTORY, speed, "Speed", 0, ""),
    H35K_NUM_(REVERBFACTORY, threshold, "Threshold", 0, "%"),
    H35K_CHOICE_(REVERBFACTORY, enable, "Enable", k_choices_reverb_factory_enable),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_0, delay[0], "Delay 1", 0, "samples"),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_1, delay[1], "Delay 2", 0, "samples"),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_2, delay[2], "Delay 3", 0, "samples"),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_3, delay[3], "Delay 4", 0, "samples"),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_4, delay[4], "Delay 5", 0, "samples"),
    H35K_NUM_FIELD_(REVERBFACTORY, delay_5, delay[5], "Delay 6", 0, "samples"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_ultratap[] = {
    H35K_NUM_FIXED_(ULTRATAP, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(ULTRATAP, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(ULTRATAP, length, "Length", 0, "%"),
    H35K_NUM_(ULTRATAP, diffusor, "Diffusor", 0, "%"),
    H35K_NUM_(ULTRATAP, width, "Width", 0, "%"),
    H35K_CHOICE_(ULTRATAP, stereo, "Stereo/Mono", k_choices_swept_combs_stereo),
    H35K_CHOICE_(ULTRATAP, spacing, "Spacing", k_choices_ultra_tap_spacing),
    H35K_CHOICE_(ULTRATAP, weights, "Weights", k_choices_ultra_tap_weights),
    H35K_CHOICE_(ULTRATAP, pans, "Pans", k_choices_ultra_tap_pans),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_0, tap_delay[0], "Tap Delay 1", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_1, tap_delay[1], "Tap Delay 2", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_2, tap_delay[2], "Tap Delay 3", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_3, tap_delay[3], "Tap Delay 4", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_4, tap_delay[4], "Tap Delay 5", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_5, tap_delay[5], "Tap Delay 6", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_6, tap_delay[6], "Tap Delay 7", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_7, tap_delay[7], "Tap Delay 8", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_8, tap_delay[8], "Tap Delay 9", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_9, tap_delay[9], "Tap Delay 10", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_10, tap_delay[10], "Tap Delay 11", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_delay_11, tap_delay[11], "Tap Delay 12", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_0, tap_level[0], "Tap Level 1", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_1, tap_level[1], "Tap Level 2", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_2, tap_level[2], "Tap Level 3", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_3, tap_level[3], "Tap Level 4", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_4, tap_level[4], "Tap Level 5", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_5, tap_level[5], "Tap Level 6", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_6, tap_level[6], "Tap Level 7", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_7, tap_level[7], "Tap Level 8", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_8, tap_level[8], "Tap Level 9", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_9, tap_level[9], "Tap Level 10", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_10, tap_level[10], "Tap Level 11", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, tap_level_11, tap_level[11], "Tap Level 12", 1, "%"),
    H35K_NUM_FIELD_(ULTRATAP, pan_0, pan[0], "Pan 1", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_1, pan[1], "Pan 2", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_2, pan[2], "Pan 3", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_3, pan[3], "Pan 4", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_4, pan[4], "Pan 5", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_5, pan[5], "Pan 6", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_6, pan[6], "Pan 7", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_7, pan[7], "Pan 8", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_8, pan[8], "Pan 9", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_9, pan[9], "Pan 10", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_10, pan[10], "Pan 11", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, pan_11, pan[11], "Pan 12", 0, ""),
    H35K_NUM_FIELD_(ULTRATAP, allpass_0, allpass[0], "All-pass 1", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, allpass_1, allpass[1], "All-pass 2", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, allpass_2, allpass[2], "All-pass 3", 1, "ms"),
    H35K_NUM_FIELD_(ULTRATAP, allpass_3, allpass[3], "All-pass 4", 1, "ms"),
    H35K_NUM_LABEL_(ULTRATAP, feedback, "Feedback", 0, "%", "Infinite", -100),
    H35K_CHOICE_(ULTRATAP, fb_tap, "Fb Tap", k_choices_ultra_tap_fb_tap),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_longdigiplex[] = {
    H35K_NUM_(LONGDIGIPLEX, delay, "Delay", 0, "ms"),
    H35K_NUM_LABEL_(LONGDIGIPLEX, feedback, "Feedback", 0, "%", "Infinite", -100),
    H35K_CHOICE_(LONGDIGIPLEX, repeat, "Repeat", k_choices_off_on),
    H35K_NUM_FIXED_(LONGDIGIPLEX, mix, "Mix", 0, "%"),
    H35K_NUM_(LONGDIGIPLEX, glide_speed, "Glide Speed", 0, ""),
    H35K_CHOICE_(LONGDIGIPLEX, glide_enable, "Glide Enable", k_choices_glide_enable),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_dualdigiplex[] = {
    H35K_NUM_(DUALDIGIPLEX, left_delay, "L Delay", 0, "ms"),
    H35K_NUM_(DUALDIGIPLEX, right_delay, "R Delay", 0, "ms"),
    H35K_NUM_LABEL_(DUALDIGIPLEX, left_feedback, "L Feedback", 0, "%", "Infinite", -100),
    H35K_NUM_LABEL_(DUALDIGIPLEX, right_feedback, "R Feedback", 0, "%", "Infinite", -100),
    H35K_NUM_FIXED_(DUALDIGIPLEX, left_mix, "L Mix", 0, "%"),
    H35K_NUM_FIXED_(DUALDIGIPLEX, right_mix, "R Mix", 0, "%"),
    H35K_CHOICE_(DUALDIGIPLEX, repeat, "Repeat", k_choices_off_on),
    H35K_NUM_(DUALDIGIPLEX, glide_speed, "Glide Speed", 0, ""),
    H35K_CHOICE_(DUALDIGIPLEX, glide_enable, "Glide Enable", k_choices_glide_enable),
    H35K_CHOICE_(DUALDIGIPLEX, input_mode, "Stereo/Mono", k_choices_swept_combs_stereo),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_patchfactory[] = {
    H35K_NUM_(PATCHFACTORY, cutoff_1, "Cutoff 1", 0, "Hz"),
    H35K_NUM_(PATCHFACTORY, cutoff_2, "Cutoff 2", 0, "Hz"),
    H35K_NUM_(PATCHFACTORY, q_factor_1, "Q Factor 1", 3, ""),
    H35K_NUM_(PATCHFACTORY, q_factor_2, "Q Factor 2", 3, ""),
    H35K_NUM_(PATCHFACTORY, delay_1, "Delay 1", 2, "ms"),
    H35K_NUM_(PATCHFACTORY, delay_2, "Delay 2", 2, "ms"),
    H35K_NUM_(PATCHFACTORY, scale_1, "Scale 1", 1, "%"),
    H35K_NUM_(PATCHFACTORY, scale_2, "Scale 2", 1, "%"),
    H35K_NUM_(PATCHFACTORY, coarse_fine, "Coarse, Fine", 0, "cents"),
    H35K_NUM_(PATCHFACTORY, p_delay, "P Delay", 0, "ms"),
    H35K_NUM_FIXED_(PATCHFACTORY, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(PATCHFACTORY, right_mix, "Right Mix", 0, "%"),
    H35K_LOWNOTE_(PATCHFACTORY, 13),
    H35K_CHOICE_(PATCHFACTORY, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(PATCHFACTORY, source, "Source", 0, ""),
    H35K_CHOICE_(PATCHFACTORY, filt_1_in, "Filt 1 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, filt_2_in, "Filt 2 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, delay_1_in, "Delay 1 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, delay_2_in, "Delay 2 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, scale_1_in, "Scale 1 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, scale_2_in, "Scale 2 In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, sum_1a_in, "Sum 1a In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, sum_1b_in, "Sum 1b In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, sum_2a_in, "Sum 2a In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, sum_2b_in, "Sum 2b In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, shift_in, "Shift In", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, left_out, "L Output", k_choices_patch_factory_source),
    H35K_CHOICE_(PATCHFACTORY, right_out, "R Output", k_choices_patch_factory_source),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_stutter[] = {
    H35K_CHOICE_(STUTTER, trigger_1, "Trigger 1", k_choices_off_on),
    H35K_CHOICE_(STUTTER, trigger_2, "Trigger 2", k_choices_off_on),
    H35K_CHOICE_(STUTTER, trigger_3, "Trigger 3", k_choices_off_on),
    H35K_CHOICE_(STUTTER, trigger_4, "Trigger 4", k_choices_off_on),
    H35K_CHOICE_(STUTTER, auto_off, "Auto On/Off", k_choices_glide_enable),
    H35K_NUM_RATE_(STUTTER, speed, "Speed", 0, "", h35k_device_stutter_hz, -1),
    H35K_CHOICE_(STUTTER, program, "Program", k_choices_stutter_program),
    H35K_NUM_FIXED_(STUTTER, left_mix, "Left Mix", 0, "%"),
    H35K_NUM_FIXED_(STUTTER, right_mix, "Right Mix", 0, "%"),
    H35K_NUM_(STUTTER, length_1, "Length 1", 0, "ms"),
    H35K_NUM_(STUTTER, length_2, "Length 2", 0, "ms"),
    H35K_NUM_(STUTTER, count_1, "Count 1", 0, ""),
    H35K_NUM_(STUTTER, count_2, "Count 2", 0, ""),
    H35K_CHOICE_(STUTTER, trigger_1a, "Trigger 1a", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_1b, "Trigger 1b", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_2a, "Trigger 2a", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_2b, "Trigger 2b", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_3a, "Trigger 3a", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_3b, "Trigger 3b", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_4a, "Trigger 4a", k_choices_stutter_action),
    H35K_CHOICE_(STUTTER, trigger_4b, "Trigger 4b", k_choices_stutter_action),
    H35K_NUM_(STUTTER, left_pitch, "L Coarse/Fine", 0, "cents"),
    H35K_NUM_(STUTTER, left_delay, "L Delay", 0, "ms"),
    H35K_NUM_(STUTTER, right_pitch, "R Coarse/Fine", 0, "cents"),
    H35K_NUM_(STUTTER, right_delay, "R Delay", 0, "ms"),
    H35K_NUM_(STUTTER, left_feedback, "L Fdbck", 0, "%"),
    H35K_NUM_(STUTTER, right_feedback, "R Fdbck", 0, "%"),
    H35K_NUM_(STUTTER, up_1_rate, "Up1 Rate", 0, ""),
    H35K_NUM_(STUTTER, up_1_max, "Up1 Max", 0, "cents"),
    H35K_NUM_(STUTTER, down_1_rate, "Dn1 Rate", 0, ""),
    H35K_NUM_(STUTTER, down_1_min, "Dn1 Min", 0, "cents"),
    H35K_NUM_(STUTTER, up_2_rate, "Up2 Rate", 0, ""),
    H35K_NUM_(STUTTER, up_2_max, "Up2 Max", 0, "cents"),
    H35K_NUM_(STUTTER, down_2_rate, "Dn2 Rate", 0, ""),
    H35K_NUM_(STUTTER, down_2_min, "Dn2 Min", 0, "cents"),
    H35K_NUM_(STUTTER, random_pitch_1, "Rand1 Max", 0, "cents"),
    H35K_NUM_(STUTTER, random_pitch_2, "Rand2 Max", 0, "cents"),
    H35K_LOWNOTE_(STUTTER, 38),
    H35K_CHOICE_(STUTTER, high_note, "High Note", k_choices_high_note),
    H35K_NUM_(STUTTER, source, "Source", 0, ""),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_denseroom[] = {
    H35K_NUM_(DENSEROOM, predelay, "Predelay", 0, "ms"),
    H35K_NUM_(DENSEROOM, rev_time, "Rev Time", 0, ""),
    H35K_NUM_(DENSEROOM, high_cut, "High Cut", 0, "%"),
    H35K_NUM_(DENSEROOM, size, "Size", 1, "%"),
    H35K_NUM_(DENSEROOM, position, "Position", 0, ""),
    H35K_NUM_(DENSEROOM, pan, "Pan", 0, ""),
    H35K_NUM_(DENSEROOM, early_mix, "Early Mix", 0, "%"),
    H35K_NUM_(DENSEROOM, diffusion, "Diffusion", 0, "%"),
    H35K_NUM_FIXED_(DENSEROOM, mix, "Mix", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, delay_0, delay[0], "Delay 1", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, delay_1, delay[1], "Delay 2", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, delay_2, delay[2], "Delay 3", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, delay_3, delay[3], "Delay 4", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, delay_4, delay[4], "Delay 5", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, delay_5, delay[5], "Delay 6", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, ap_delay_0, ap_delay[0], "Allpass Delay 1", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, ap_delay_1, ap_delay[1], "Allpass Delay 2", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, ap_delay_2, ap_delay[2], "Allpass Delay 3", 0, "samples"),
    H35K_NUM_FIELD_(DENSEROOM, ap_gain_0, ap_gain[0], "Allpass Gain 1", 1, "%"),
    H35K_NUM_FIELD_(DENSEROOM, ap_gain_1, ap_gain[1], "Allpass Gain 2", 1, "%"),
    H35K_NUM_FIELD_(DENSEROOM, ap_gain_2, ap_gain[2], "Allpass Gain 3", 1, "%"),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_0, pan_line[0], "Pan 1", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_1, pan_line[1], "Pan 2", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_2, pan_line[2], "Pan 3", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_3, pan_line[3], "Pan 4", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_4, pan_line[4], "Pan 5", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, pan_line_5, pan_line[5], "Pan 6", 0, ""),
    H35K_NUM_FIELD_(DENSEROOM, level_0, level[0], "Level 1", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, level_1, level[1], "Level 2", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, level_2, level[2], "Level 3", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, level_3, level[3], "Level 4", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, level_4, level[4], "Level 5", 0, "%"),
    H35K_NUM_FIELD_(DENSEROOM, level_5, level[5], "Level 6", 0, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_vocoder[] = {
    H35K_NUM_(VOCODER, formant_speed, "Formant Speed", 0, "%"),
    H35K_NUM_(VOCODER, envelope_speed, "Envelope Speed", 0, "%"),
    H35K_NUM_(VOCODER, formant_shift, "Formant Shift", 1, "%"),
    H35K_NUM_(VOCODER, depth, "Depth", 0, "%"),
    H35K_NUM_(VOCODER, width, "Width", 1, "ms"),
    H35K_NUM_FIXED_(VOCODER, mix, "Mix", 0, "%"),
    H35K_NUM_(VOCODER, max_resonance, "Max Resonance", 1, "%"),
    H35K_NUM_(VOCODER, min_error, "Min Error", 1, "%"),
    H35K_NUM_(VOCODER, gate_threshold, "Threshold", 0, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_multishift[] = {
    H35K_NUM_(MULTISHIFT, left_pitch, "L Coarse/Fine", 0, "cents"),
    H35K_NUM_(MULTISHIFT, left_pitch_delay, "L Pitch Delay", 0, "ms"),
    H35K_NUM_(MULTISHIFT, left_delay, "L Delay", 0, "ms"),
    H35K_NUM_(MULTISHIFT, right_pitch, "R Coarse/Fine", 0, "cents"),
    H35K_NUM_(MULTISHIFT, right_pitch_delay, "R Pitch Delay", 0, "ms"),
    H35K_NUM_(MULTISHIFT, right_delay, "R Delay", 0, "ms"),
    H35K_NUM_FIXED_(MULTISHIFT, mix, "Mix", 0, "%"),
    H35K_NUM_(MULTISHIFT, feedback, "Feedback", 1, "%"),
    H35K_NUM_(MULTISHIFT, image, "Image", 0, "%"),
    H35K_NUM_(MULTISHIFT, left_pitch_level, "L Pitch Level", 0, "%"),
    H35K_NUM_(MULTISHIFT, right_pitch_level, "R Pitch Level", 0, "%"),
    H35K_NUM_(MULTISHIFT, left_delay_level, "L Delay Level", 0, "%"),
    H35K_NUM_(MULTISHIFT, right_delay_level, "R Delay Level", 0, "%"),
    H35K_NUM_(MULTISHIFT, left_pitch_pan, "L Pitch Pan", 0, ""),
    H35K_NUM_(MULTISHIFT, right_pitch_pan, "R Pitch Pan", 0, ""),
    H35K_NUM_(MULTISHIFT, left_delay_pan, "L Delay Pan", 0, ""),
    H35K_NUM_(MULTISHIFT, right_delay_pan, "R Delay Pan", 0, ""),
    H35K_NUM_(MULTISHIFT, left_feedback_1, "L Feedback 1", 0, "%"),
    H35K_NUM_(MULTISHIFT, left_feedback_2, "L Feedback 2", 0, "%"),
    H35K_CHOICE_(MULTISHIFT, left_feedback_1_source,
                 "Left fb1=", k_choices_multi_shift_feedback_source),
    H35K_CHOICE_(MULTISHIFT, left_feedback_2_source,
                 "Left fb2=", k_choices_multi_shift_feedback_source),
    H35K_NUM_(MULTISHIFT, right_feedback_1, "R Feedback 1", 0, "%"),
    H35K_NUM_(MULTISHIFT, right_feedback_2, "R Feedback 2", 0, "%"),
    H35K_CHOICE_(MULTISHIFT, right_feedback_1_source,
                 "Right fb1=", k_choices_multi_shift_feedback_source),
    H35K_CHOICE_(MULTISHIFT, right_feedback_2_source,
                 "Right fb2=", k_choices_multi_shift_feedback_source),
    H35K_CHOICE_(MULTISHIFT, left_direction, "L Direction", k_choices_multi_shift_direction),
    H35K_CHOICE_(MULTISHIFT, left_xfade, "L Xfade", k_choices_multi_shift_xfade),
    H35K_CHOICE_(MULTISHIFT, left_deglitch, "L Deglitch", k_choices_off_on),
    H35K_NUM_(MULTISHIFT, left_splice, "L Splice", 0, "ms"),
    H35K_CHOICE_(MULTISHIFT, right_direction, "R Direction", k_choices_multi_shift_direction),
    H35K_CHOICE_(MULTISHIFT, right_xfade, "R Xfade", k_choices_multi_shift_xfade),
    H35K_CHOICE_(MULTISHIFT, right_deglitch, "R Deglitch", k_choices_off_on),
    H35K_NUM_(MULTISHIFT, right_splice, "R Splice", 0, "ms"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_banddelay[] = {
    H35K_NUM_(BANDDELAY, delay, "Delay", 2, "%"),
    H35K_NUM_(BANDDELAY, frequency, "Frequency", 2, "semitones"),
    H35K_NUM_(BANDDELAY, q_factor, "Q Factor", 2, "%"),
    H35K_NUM_FIXED_(BANDDELAY, mix, "Mix", 0, "%"),
    H35K_NUM_(BANDDELAY, global_pan, "Global Pan", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_0_frequency, band[0].frequency, "F1 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_0_q, band[0].q, "F1 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_0_delay, band[0].delay, "F1 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_0_output, band[0].output, "F1 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_0_pan, band[0].pan, "F1 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_0_note, band[0].note, "F1 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_1_frequency, band[1].frequency, "F2 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_1_q, band[1].q, "F2 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_1_delay, band[1].delay, "F2 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_1_output, band[1].output, "F2 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_1_pan, band[1].pan, "F2 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_1_note, band[1].note, "F2 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_2_frequency, band[2].frequency, "F3 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_2_q, band[2].q, "F3 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_2_delay, band[2].delay, "F3 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_2_output, band[2].output, "F3 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_2_pan, band[2].pan, "F3 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_2_note, band[2].note, "F3 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_3_frequency, band[3].frequency, "F4 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_3_q, band[3].q, "F4 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_3_delay, band[3].delay, "F4 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_3_output, band[3].output, "F4 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_3_pan, band[3].pan, "F4 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_3_note, band[3].note, "F4 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_4_frequency, band[4].frequency, "F5 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_4_q, band[4].q, "F5 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_4_delay, band[4].delay, "F5 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_4_output, band[4].output, "F5 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_4_pan, band[4].pan, "F5 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_4_note, band[4].note, "F5 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_5_frequency, band[5].frequency, "F6 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_5_q, band[5].q, "F6 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_5_delay, band[5].delay, "F6 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_5_output, band[5].output, "F6 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_5_pan, band[5].pan, "F6 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_5_note, band[5].note, "F6 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_6_frequency, band[6].frequency, "F7 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_6_q, band[6].q, "F7 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_6_delay, band[6].delay, "F7 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_6_output, band[6].output, "F7 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_6_pan, band[6].pan, "F7 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_6_note, band[6].note, "F7 Note", k_choices_band_delay_note),
    H35K_NUM_FIELD_(BANDDELAY, band_7_frequency, band[7].frequency, "F8 Frequency", 0, "cents"),
    H35K_NUM_FIELD_(BANDDELAY, band_7_q, band[7].q, "F8 Q Factor", 0, ""),
    H35K_NUM_FIELD_(BANDDELAY, band_7_delay, band[7].delay, "F8 Delay", 1, "ms"),
    H35K_NUM_FIELD_(BANDDELAY, band_7_output, band[7].output, "F8 Output", 0, "%"),
    H35K_NUM_FIELD_(BANDDELAY, band_7_pan, band[7].pan, "F8 Pan", 0, ""),
    H35K_CHOICE_FIELD_(BANDDELAY, band_7_note, band[7].note, "F8 Note", k_choices_band_delay_note),
    H35K_CHOICE_(BANDDELAY, note_mode, "Note Mode", k_choices_band_delay_note_mode),
    H35K_NUM_(BANDDELAY, feedback_delay, "Feedback Delay", 1, "ms"),
    H35K_NUM_(BANDDELAY, feedback, "Feedback", 2, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_stringmodeller[] = {
    H35K_NUM_(STRINGMODELLER, pitch, "Pitch", 2, "notes"),
    H35K_NUM_(STRINGMODELLER, decay, "Decay", 0, ""),
    H35K_NUM_(STRINGMODELLER, release, "Release", 0, ""),
    H35K_CHOICE_(STRINGMODELLER, sustain, "Sustain", k_choices_off_on),
    H35K_NUM_(STRINGMODELLER, gate, "Gate", 0, ""),
    H35K_CHOICE_(STRINGMODELLER, gate_mode, "Gate Mode", k_choices_string_modeller_gate_mode),
    H35K_CHOICE_(STRINGMODELLER, hold, "Hold", k_choices_off_on),
    H35K_NUM_(STRINGMODELLER, offset, "Offset", 2, "notes"),
    H35K_NUM_(STRINGMODELLER, noise_frequency, "Freq", 2, ""),
    H35K_NUM_(STRINGMODELLER, noise_q, "Qfac", 0, ""),
    H35K_NUM_(STRINGMODELLER, bright, "Bright", 0, ""),
    H35K_NUM_(STRINGMODELLER, high_amount, "High Amt", 0, "%"),
    H35K_NUM_(STRINGMODELLER, band_amount, "Band Amt", 0, "%"),
    H35K_NUM_(STRINGMODELLER, low_amount, "Low Amt", 0, "%"),
    H35K_NUM_(STRINGMODELLER, in_amount, "In Amt", 0, "%"),
    H35K_NUM_(STRINGMODELLER, chorus, "Chorus", 0, ""),
    H35K_NUM_RATE_(STRINGMODELLER, speed, "Speed", 0, "", h35k_device_stringmodeller_hz, 17),
    H35K_NUM_(STRINGMODELLER, depth, "Depth", 0, ""),
    H35K_NUM_FIXED_(STRINGMODELLER, mix, "Mix", 0, "%"),
    H35K_NUM_(STRINGMODELLER, k_decay, "K Decay", 0, ""),
    H35K_NUM_(STRINGMODELLER, k_gate, "K Gate", 0, ""),
    H35K_NUM_(STRINGMODELLER, k_level, "K Level", 0, ""),
    H35K_NUM_(STRINGMODELLER, k_bright, "K Bright", 0, ""),
    H35K_NUM_(STRINGMODELLER, v_decay, "V Decay", 0, ""),
    H35K_NUM_(STRINGMODELLER, v_gate, "V Gate", 0, ""),
    H35K_NUM_(STRINGMODELLER, v_level, "V Level", 0, ""),
    H35K_NUM_(STRINGMODELLER, v_bright, "V Bright", 0, ""),
    H35K_NUM_(STRINGMODELLER, k_release, "K Release", 0, ""),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_0, note[0], "Note 1", k_choices_string_modeller_note),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_1, note[1], "Note 2", k_choices_string_modeller_note),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_2, note[2], "Note 3", k_choices_string_modeller_note),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_3, note[3], "Note 4", k_choices_string_modeller_note),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_4, note[4], "Note 5", k_choices_string_modeller_note),
    H35K_CHOICE_FIELD_(STRINGMODELLER, note_5, note[5], "Note 6", k_choices_string_modeller_note),
    H35K_NUM_FIELD_(STRINGMODELLER, start_0, start[0], "Start 1", 0, ""),
    H35K_NUM_FIELD_(STRINGMODELLER, start_1, start[1], "Start 2", 0, ""),
    H35K_NUM_FIELD_(STRINGMODELLER, start_2, start[2], "Start 3", 0, ""),
    H35K_NUM_FIELD_(STRINGMODELLER, start_3, start[3], "Start 4", 0, ""),
    H35K_NUM_FIELD_(STRINGMODELLER, start_4, start[4], "Start 5", 0, ""),
    H35K_NUM_FIELD_(STRINGMODELLER, start_5, start[5], "Start 6", 0, ""),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_phaser[] = {
    H35K_NUM_(PHASER, mix, "Phase Mix", 0, "%"),
    H35K_NUM_(PHASER, feedback, "Feedback", 0, "%"),
    H35K_NUM_RATE_(PHASER, sweep_rate, "Sweep Rate", 2, "%", h35k_device_phaser_hz, -1),
    H35K_NUM_(PHASER, env_decay, "Env Decay Rate", 0, ""),
    H35K_NUM_(PHASER, adsr_rate, "ADSR Rate Scaler", 1, "%"),
    H35K_CHOICE_(PHASER, mode, "Sweep Mode", k_choices_phaser_mode),
    H35K_NUM_(PHASER, sweep_bottom, "Sweep Bottom", 1, "%"),
    H35K_NUM_(PHASER, sweep_top, "Sweep Top", 1, "%"),
    H35K_NUM_(PHASER, adsr_attack, "ADSR Attack Rate", 2, "%"),
    H35K_NUM_(PHASER, adsr_decay, "ADSR Decay Rate", 2, "%"),
    H35K_NUM_(PHASER, adsr_sustain, "ADSR Sustain", 1, "%"),
    H35K_NUM_(PHASER, adsr_release, "ADSR Release", 2, "%"),
    H35K_NUM_(PHASER, attack_threshold, "Attack Thresh", 0, "%"),
    H35K_NUM_(PHASER, release_threshold, "Release Thresh", 0, "%"),
    H35K_CHOICE_(PHASER, env_channel, "Envelope Channel", k_choices_phaser_env_channel),
    H35K_CHOICE_(PHASER, env_exponential, "Env Decay Shape", k_choices_phaser_env_shape),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_modfactory1[] = {
    H35K_CHOICE_(MODFACTORY1, left_out, "Left Output", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, right_out, "Right Output", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_1a_in, "Mix 1a In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_1b_in, "Mix 1b In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_2a_in, "Mix 2a In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_2b_in, "Mix 2b In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_3a_in, "Mix 3a In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_3b_in, "Mix 3b In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_4a_in, "Mix 4a In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mix_4b_in, "Mix 4b In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, am_1_in, "AM 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, am_1_mod, "AM 1 Mod", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, am_2_in, "AM 2 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, am_2_mod, "AM 2 Mod", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, delay_1_in, "Delay 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, delay_1_mod_in, "Delay 1 Mod In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, delay_2_in, "Delay 2 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, delay_2_mod_in, "Delay 2 Mod In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, filter_1_in, "Filter 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, filter_1_mod_in, "Filter 1 Mod", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, filter_2_in, "Filter 2 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, filter_2_mod_in, "Filter 2 Mod", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, env_1_in, "Env 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, env_2_in, "Env 2 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, lfo_1_in, "LFO 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, lfo_2_in, "LFO 2 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mod_scale_1_in, "Mod Scale 1 In", k_choices_mod_factory1_source),
    H35K_CHOICE_(MODFACTORY1, mod_scale_2_in, "Mod Scale 2 In", k_choices_mod_factory1_source),
    H35K_NUM_(MODFACTORY1, knob_1, "Knob 1", 1, "%"),
    H35K_NUM_(MODFACTORY1, knob_2, "Knob 2", 1, "%"),
    H35K_NUM_FIXED_(MODFACTORY1, mix, "Mix", 0, "%"),
    H35K_NUM_(MODFACTORY1, bpm, "BPM", 0, "BPM"),
    H35K_NUM_(MODFACTORY1, cutoff_1, "Cutoff 1", 0, "Hz"),
    H35K_NUM_(MODFACTORY1, cutoff_2, "Cutoff 2", 0, "Hz"),
    H35K_NUM_(MODFACTORY1, q_1, "Q Factor 1", 0, ""),
    H35K_NUM_(MODFACTORY1, q_2, "Q Factor 2", 0, ""),
    H35K_CHOICE_(MODFACTORY1, type_1, "Type 1", k_choices_mod_factory1_filter_type),
    H35K_CHOICE_(MODFACTORY1, type_2, "Type 2", k_choices_mod_factory1_filter_type),
    H35K_NUM_(MODFACTORY1, mod_amount_1, "Mod Amount 1", 0, "Hz"),
    H35K_NUM_(MODFACTORY1, mod_amount_2, "Mod Amount 2", 0, "Hz"),
    H35K_NUM_HELD_(MODFACTORY1, delay_1, "Delay 1", 0, "ms", k_modfactory1_delay_max),
    H35K_NUM_HELD_(MODFACTORY1, delay_2, "Delay 2", 0, "ms", k_modfactory1_delay_max),
    H35K_NUM_LABEL_(MODFACTORY1, delay_1_bpm, "Delay 1 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_LABEL_(MODFACTORY1, delay_2_bpm, "Delay 2 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_(MODFACTORY1, delay_1_feedback, "Delay 1 Feedback", 0, "%"),
    H35K_NUM_(MODFACTORY1, delay_2_feedback, "Delay 2 Feedback", 0, "%"),
    H35K_CHOICE_(MODFACTORY1, loop_1, "Loop 1", k_choices_off_on),
    H35K_CHOICE_(MODFACTORY1, loop_2, "Loop 2", k_choices_off_on),
    H35K_NUM_(MODFACTORY1, delay_1_mod, "Delay 1 Mod", 1, "ms"),
    H35K_NUM_(MODFACTORY1, delay_2_mod, "Delay 2 Mod", 1, "ms"),
    H35K_NUM_(MODFACTORY1, lfo_1_freq, "LFO 1 Frequency", 2, "Hz"),
    H35K_NUM_(MODFACTORY1, lfo_2_freq, "LFO 2 Frequency", 2, "Hz"),
    H35K_NUM_LABEL_(MODFACTORY1, lfo_1_bpm, "LFO 1 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_LABEL_(MODFACTORY1, lfo_2_bpm, "LFO 2 BPM", 0, "/24", "Ignore", 0),
    H35K_CHOICE_(MODFACTORY1, lfo_1_wave, "LFO 1 Waveform", k_choices_mod_factory1_wave),
    H35K_CHOICE_(MODFACTORY1, lfo_2_wave, "LFO 2 Waveform", k_choices_mod_factory1_wave),
    H35K_NUM_(MODFACTORY1, lfo_1_threshold, "LFO 1 Threshold", 0, "dB"),
    H35K_NUM_(MODFACTORY1, lfo_2_threshold, "LFO 2 Threshold", 0, "dB"),
    H35K_NUM_(MODFACTORY1, lfo_1_mod, "LFO 1 Mod", 2, "Hz"),
    H35K_NUM_(MODFACTORY1, lfo_2_mod, "LFO 2 Mod", 2, "Hz"),
    H35K_NUM_(MODFACTORY1, env_1_attack, "Env 1 Attack", 0, ""),
    H35K_NUM_(MODFACTORY1, env_2_attack, "Env 2 Attack", 0, ""),
    H35K_NUM_(MODFACTORY1, env_1_decay, "Env 1 Decay", 0, ""),
    H35K_NUM_(MODFACTORY1, env_2_decay, "Env 2 Decay", 0, ""),
    H35K_NUM_(MODFACTORY1, env_1_threshold, "Threshold 1", 0, "dB"),
    H35K_NUM_(MODFACTORY1, env_2_threshold, "Threshold 2", 0, "dB"),
    H35K_NUM_(MODFACTORY1, env_1_ratio, "Ratio 1", 1, ":1"),
    H35K_NUM_(MODFACTORY1, env_2_ratio, "Ratio 2", 1, ":1"),
    H35K_NUM_(MODFACTORY1, am_1_amount, "AM 1 Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, am_2_amount, "AM 2 Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, am_1_offset, "AM 1 Offset", 0, "%"),
    H35K_NUM_(MODFACTORY1, am_2_offset, "AM 2 Offset", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_1a, "Mix 1 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_1b, "Mix 1 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_2a, "Mix 2 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_2b, "Mix 2 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_3a, "Mix 3 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_3b, "Mix 3 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_4a, "Mix 4 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mix_4b, "Mix 4 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY1, mod_scale_1, "Mod Scale 1", 1, "%"),
    H35K_NUM_(MODFACTORY1, mod_scale_2, "Mod Scale 2", 1, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const rr_param k_knobs_modfactory2[] = {
    H35K_CHOICE_(MODFACTORY2, left_out, "Left Output", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, right_out, "Right Output", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_1a_in, "Mix 1a In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_1b_in, "Mix 1b In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_2a_in, "Mix 2a In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_2b_in, "Mix 2b In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_3a_in, "Mix 3a In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_3b_in, "Mix 3b In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_4a_in, "Mix 4a In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mix_4b_in, "Mix 4b In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, am_1_in, "AM 1 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, am_1_mod, "AM 1 Mod", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, am_2_in, "AM 2 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, am_2_mod, "AM 2 Mod", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_1_in, "Delay 1 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_1_mod_in, "Delay 1 Mod In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_1_cut_in, "Delay 1 Cut", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_2_in, "Delay 2 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_2_mod_in, "Delay 2 Mod In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, delay_2_cut_in, "Delay 2 Cut", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, detune_1_in, "Detune 1 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, detune_1_mod_in, "Detune 1 Mod", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, detune_2_in, "Detune 2 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, detune_2_mod_in, "Detune 2 Mod", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, env_in, "Env In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, lfo_in, "LFO In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mod_scale_1_in, "Mod Scale 1 In", k_choices_mod_factory2_source),
    H35K_CHOICE_(MODFACTORY2, mod_scale_2_in, "Mod Scale 2 In", k_choices_mod_factory2_source),
    H35K_NUM_(MODFACTORY2, mod_knob, "Mod Knob", 1, "%"),
    H35K_NUM_FIXED_(MODFACTORY2, mix, "Mix", 0, "%"),
    H35K_NUM_(MODFACTORY2, bpm, "BPM", 0, "BPM"),
    H35K_NUM_(MODFACTORY2, detune_1, "Detune 1", 0, "cents"),
    H35K_NUM_(MODFACTORY2, detune_2, "Detune 2", 0, "cents"),
    H35K_NUM_(MODFACTORY2, detune_1_delay, "Detune 1 Delay", 0, "ms"),
    H35K_NUM_(MODFACTORY2, detune_2_delay, "Detune 2 Delay", 0, "ms"),
    H35K_NUM_LABEL_(MODFACTORY2, detune_1_bpm, "Detune 1 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_LABEL_(MODFACTORY2, detune_2_bpm, "Detune 2 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_(MODFACTORY2, mod_amount_1, "Mod Amount 1", 0, "cents"),
    H35K_NUM_(MODFACTORY2, mod_amount_2, "Mod Amount 2", 0, "cents"),
    H35K_NUM_(MODFACTORY2, fade_length_1, "Fadelength 1", 0, "ms"),
    H35K_NUM_(MODFACTORY2, fade_length_2, "Fadelength 2", 0, "ms"),
    H35K_NUM_(MODFACTORY2, splice_1, "Splice Length 1", 0, "ms"),
    H35K_NUM_(MODFACTORY2, splice_2, "Splice Length 2", 0, "ms"),
    H35K_NUM_HELD_(MODFACTORY2, delay_1, "Delay 1", 0, "ms", k_modfactory2_delay_max),
    H35K_NUM_HELD_(MODFACTORY2, delay_2, "Delay 2", 0, "ms", k_modfactory2_delay_max),
    H35K_NUM_LABEL_(MODFACTORY2, delay_1_bpm, "Delay 1 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_LABEL_(MODFACTORY2, delay_2_bpm, "Delay 2 BPM", 0, "/24", "Ignore", 0),
    H35K_NUM_(MODFACTORY2, feedback_1, "Delay 1 Fdback", 0, "%"),
    H35K_NUM_(MODFACTORY2, feedback_2, "Delay 2 Fdback", 0, "%"),
    H35K_NUM_(MODFACTORY2, highcut_1, "Highcut 1", 0, "Hz"),
    H35K_NUM_(MODFACTORY2, highcut_2, "Highcut 2", 0, "Hz"),
    H35K_CHOICE_(MODFACTORY2, loop_1, "Loop 1", k_choices_off_on),
    H35K_CHOICE_(MODFACTORY2, loop_2, "Loop 2", k_choices_off_on),
    H35K_NUM_(MODFACTORY2, delay_mod_1, "Delay 1 Mod", 1, "ms"),
    H35K_NUM_(MODFACTORY2, delay_mod_2, "Delay 2 Mod", 1, "ms"),
    H35K_NUM_(MODFACTORY2, cut_mod_1, "Cut Mod 1", 0, "Hz"),
    H35K_NUM_(MODFACTORY2, cut_mod_2, "Cut Mod 2", 0, "Hz"),
    H35K_NUM_(MODFACTORY2, lfo_freq, "LFO Frequency", 2, "Hz"),
    H35K_NUM_LABEL_(MODFACTORY2, lfo_bpm, "LFO BPM", 0, "/24", "Ignore", 0),
    H35K_CHOICE_(MODFACTORY2, lfo_wave, "LFO Waveform", k_choices_mod_factory1_wave),
    H35K_NUM_(MODFACTORY2, lfo_threshold, "LFO Threshold", 0, "dB"),
    H35K_NUM_(MODFACTORY2, lfo_mod, "LFO Mod", 2, "Hz"),
    H35K_NUM_(MODFACTORY2, env_attack, "Env Attack Time", 0, ""),
    H35K_NUM_(MODFACTORY2, env_decay, "Env Decay Time", 0, ""),
    H35K_NUM_(MODFACTORY2, env_threshold, "Threshold", 0, "dB"),
    H35K_NUM_(MODFACTORY2, env_ratio, "Ratio", 1, ":1"),
    H35K_NUM_(MODFACTORY2, am_1_amount, "AM 1 Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, am_2_amount, "AM 2 Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, am_1_offset, "AM 1 Offset", 0, "%"),
    H35K_NUM_(MODFACTORY2, am_2_offset, "AM 2 Offset", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_1a, "Mix 1 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_1b, "Mix 1 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_2a, "Mix 2 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_2b, "Mix 2 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_3a, "Mix 3 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_3b, "Mix 3 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_4a, "Mix 4 A Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mix_4b, "Mix 4 B Amount", 0, "%"),
    H35K_NUM_(MODFACTORY2, mod_scale_1, "Mod Scale 1", 1, "%"),
    H35K_NUM_(MODFACTORY2, mod_scale_2, "Mod Scale 2", 1, "%"),
    H35K_LEVEL_("left_in_level", "Left In"),
    H35K_LEVEL_("right_in_level", "Right In"),
    H35K_LEVEL_("left_out_level", "Left Out"),
    H35K_LEVEL_("right_out_level", "Right Out"),
};

static const int k_page_knobs[] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
    22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43,
    44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65,
    66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85,
};

static const rr_page k_pages_diatonicshift[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12},
    {"Page 4", k_page_knobs + 36, 4},
};

static const rr_page k_pages_layeredshift[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 4},
};

static const rr_page k_pages_dualshift[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 4},
};

static const rr_page k_pages_reverseshift[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 1},
};

static const rr_page k_pages_sweptcombs[] = {
    {"Page 1", k_page_knobs + 0, 12},  {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12}, {"Page 4", k_page_knobs + 36, 12},
    {"Page 5", k_page_knobs + 48, 2},
};

static const rr_page k_pages_sweptreverb[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 6},
};

static const rr_page k_pages_reverbfactory[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 2},
};

static const rr_page k_pages_ultratap[] = {
    {"Page 1", k_page_knobs + 0, 12},  {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12}, {"Page 4", k_page_knobs + 36, 12},
    {"Page 5", k_page_knobs + 48, 7},
};

static const rr_page k_pages_dualdigiplex[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 2},
};

static const rr_page k_pages_patchfactory[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 8},
};

static const rr_page k_pages_stutter[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12},
    {"Page 4", k_page_knobs + 36, 8},
};

static const rr_page k_pages_denseroom[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12},
    {"Page 4", k_page_knobs + 36, 1},
};

static const rr_page k_pages_vocoder[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 1},
};

static const rr_page k_pages_multishift[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12},
    {"Page 4", k_page_knobs + 36, 1},
};

static const rr_page k_pages_banddelay[] = {
    {"Page 1", k_page_knobs + 0, 12},  {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12}, {"Page 4", k_page_knobs + 36, 12},
    {"Page 5", k_page_knobs + 48, 12},
};

static const rr_page k_pages_stringmodeller[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12},
    {"Page 4", k_page_knobs + 36, 8},
};

static const rr_page k_pages_phaser[] = {
    {"Page 1", k_page_knobs + 0, 12},
    {"Page 2", k_page_knobs + 12, 8},
};

static const rr_page k_pages_modfactory1[] = {
    {"Page 1", k_page_knobs + 0, 12},  {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12}, {"Page 4", k_page_knobs + 36, 12},
    {"Page 5", k_page_knobs + 48, 12}, {"Page 6", k_page_knobs + 60, 12},
    {"Page 7", k_page_knobs + 72, 12}, {"Page 8", k_page_knobs + 84, 2},
};

static const rr_page k_pages_modfactory2[] = {
    {"Page 1", k_page_knobs + 0, 12},  {"Page 2", k_page_knobs + 12, 12},
    {"Page 3", k_page_knobs + 24, 12}, {"Page 4", k_page_knobs + 36, 12},
    {"Page 5", k_page_knobs + 48, 12}, {"Page 6", k_page_knobs + 60, 12},
    {"Page 7", k_page_knobs + 72, 12},
};

static double device_rate(double host_rate) {
  (void)host_rate;
  return H35K_DEVICE_RATE;
}

#define RR_BEAT_CLOCK 0
#include "rr_engine.inc"

#define CONFIGURE(module, hz, controls, cfg)                                                       \
  (void)hz;                                                                                        \
  if (module##_setup_config(&controls, &cfg) != 0)                                                 \
  return 0

RR_ENGINE(h35k_diatonicshift, h35k_diatonicshift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_layeredshift, h35k_layeredshift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_dualshift, h35k_dualshift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_stereoshift, h35k_stereoshift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_reverseshift, h35k_reverseshift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_sweptcombs, h35k_sweptcombs_setup_raw, CONFIGURE, 0, 1, 0.0, 0.3);
RR_ENGINE(h35k_sweptreverb, h35k_sweptreverb_setup_raw, CONFIGURE, 0, 1, 0.0, 0.5);
RR_ENGINE(h35k_reverbfactory, h35k_reverbfactory_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_ultratap, h35k_ultratap_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_longdigiplex, h35k_longdigiplex_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_dualdigiplex, h35k_dualdigiplex_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_patchfactory, h35k_patchfactory_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(h35k_stutter, h35k_stutter_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_denseroom, h35k_denseroom_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_vocoder, h35k_vocoder_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_multishift, h35k_multishift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_banddelay, h35k_banddelay_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(h35k_stringmodeller, h35k_stringmodeller_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(h35k_phaser, h35k_phaser_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(h35k_modfactory1, h35k_modfactory1_setup_raw, CONFIGURE, 1, 1, 0.0, 2.0);
RR_ENGINE(h35k_modfactory2, h35k_modfactory2_setup_raw, CONFIGURE, 1, 1, 0.0, 2.0);

static const rr_effect k_effects[] = {
    {
        .engine = &rr_h35k_diatonicshift_engine,
        .key = "h35k_diatonicshift",
        .name = "Diatonic Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_diatonicshift,
        .knobCount = (int)(sizeof k_knobs_diatonicshift / sizeof k_knobs_diatonicshift[0]),
        .pages = k_pages_diatonicshift,
        .pageCount = (int)(sizeof k_pages_diatonicshift / sizeof k_pages_diatonicshift[0]),
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_layeredshift_engine,
        .key = "h35k_layeredshift",
        .name = "Layered Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_layeredshift,
        .knobCount = (int)(sizeof k_knobs_layeredshift / sizeof k_knobs_layeredshift[0]),
        .pages = k_pages_layeredshift,
        .pageCount = (int)(sizeof k_pages_layeredshift / sizeof k_pages_layeredshift[0]),
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_dualshift_engine,
        .key = "h35k_dualshift",
        .name = "Dual Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_dualshift,
        .knobCount = (int)(sizeof k_knobs_dualshift / sizeof k_knobs_dualshift[0]),
        .pages = k_pages_dualshift,
        .pageCount = (int)(sizeof k_pages_dualshift / sizeof k_pages_dualshift[0]),
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_stereoshift_engine,
        .key = "h35k_stereoshift",
        .name = "Stereo Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_stereoshift,
        .knobCount = (int)(sizeof k_knobs_stereoshift / sizeof k_knobs_stereoshift[0]),
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_reverseshift_engine,
        .key = "h35k_reverseshift",
        .name = "Reverse Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_reverseshift,
        .knobCount = (int)(sizeof k_knobs_reverseshift / sizeof k_knobs_reverseshift[0]),
        .pages = k_pages_reverseshift,
        .pageCount = (int)(sizeof k_pages_reverseshift / sizeof k_pages_reverseshift[0]),
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_sweptcombs_engine,
        .key = "h35k_sweptcombs",
        .name = "Swept Combs",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_knobs_sweptcombs,
        .knobCount = (int)(sizeof k_knobs_sweptcombs / sizeof k_knobs_sweptcombs[0]),
        .pages = k_pages_sweptcombs,
        .pageCount = (int)(sizeof k_pages_sweptcombs / sizeof k_pages_sweptcombs[0]),
        .deviceLatency = {4, 4},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_sweptreverb_engine,
        .key = "h35k_sweptreverb",
        .name = "Swept Reverb",
        .family = RR_FAMILY_REVERB,
        .knobs = k_knobs_sweptreverb,
        .knobCount = (int)(sizeof k_knobs_sweptreverb / sizeof k_knobs_sweptreverb[0]),
        .pages = k_pages_sweptreverb,
        .pageCount = (int)(sizeof k_pages_sweptreverb / sizeof k_pages_sweptreverb[0]),
        .deviceLatency = {0, 0},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_reverbfactory_engine,
        .key = "h35k_reverbfactory",
        .name = "Reverb Factory",
        .family = RR_FAMILY_REVERB,
        .knobs = k_knobs_reverbfactory,
        .knobCount = (int)(sizeof k_knobs_reverbfactory / sizeof k_knobs_reverbfactory[0]),
        .pages = k_pages_reverbfactory,
        .pageCount = (int)(sizeof k_pages_reverbfactory / sizeof k_pages_reverbfactory[0]),
        .deviceLatency = {3, 4},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_ultratap_engine,
        .key = "h35k_ultratap",
        .name = "Ultra-Tap",
        .family = RR_FAMILY_DELAY,
        .knobs = k_knobs_ultratap,
        .knobCount = (int)(sizeof k_knobs_ultratap / sizeof k_knobs_ultratap[0]),
        .pages = k_pages_ultratap,
        .pageCount = (int)(sizeof k_pages_ultratap / sizeof k_pages_ultratap[0]),
        .deviceLatency = {2, 2},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_longdigiplex_engine,
        .key = "h35k_longdigiplex",
        .name = "Long Digiplex",
        .family = RR_FAMILY_DELAY,
        .knobs = k_knobs_longdigiplex,
        .knobCount = (int)(sizeof k_knobs_longdigiplex / sizeof k_knobs_longdigiplex[0]),
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {51, 51},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_dualdigiplex_engine,
        .key = "h35k_dualdigiplex",
        .name = "Dual Digiplex",
        .family = RR_FAMILY_DELAY,
        .knobs = k_knobs_dualdigiplex,
        .knobCount = (int)(sizeof k_knobs_dualdigiplex / sizeof k_knobs_dualdigiplex[0]),
        .pages = k_pages_dualdigiplex,
        .pageCount = (int)(sizeof k_pages_dualdigiplex / sizeof k_pages_dualdigiplex[0]),
        .deviceLatency = {5, 5},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_patchfactory_engine,
        .key = "h35k_patchfactory",
        .name = "Patch Factory",
        .family = RR_FAMILY_MULTI_FX,
        .knobs = k_knobs_patchfactory,
        .knobCount = (int)(sizeof k_knobs_patchfactory / sizeof k_knobs_patchfactory[0]),
        .pages = k_pages_patchfactory,
        .pageCount = (int)(sizeof k_pages_patchfactory / sizeof k_pages_patchfactory[0]),
        .deviceLatency = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_stutter_engine,
        .key = "h35k_stutter",
        .name = "Stutter",
        .family = RR_FAMILY_DELAY,
        .knobs = k_knobs_stutter,
        .knobCount = (int)(sizeof k_knobs_stutter / sizeof k_knobs_stutter[0]),
        .pages = k_pages_stutter,
        .pageCount = (int)(sizeof k_pages_stutter / sizeof k_pages_stutter[0]),
        .deviceLatency = {16, 16},
        .nativeDryDelay = {16, 16},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_denseroom_engine,
        .key = "h35k_denseroom",
        .name = "Dense Room",
        .family = RR_FAMILY_REVERB,
        .knobs = k_knobs_denseroom,
        .knobCount = (int)(sizeof k_knobs_denseroom / sizeof k_knobs_denseroom[0]),
        .pages = k_pages_denseroom,
        .pageCount = (int)(sizeof k_pages_denseroom / sizeof k_pages_denseroom[0]),
        .deviceLatency = {0, 0},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_vocoder_engine,
        .key = "h35k_vocoder",
        .name = "Vocoder",
        .family = RR_FAMILY_SYNTH,
        .knobs = k_knobs_vocoder,
        .knobCount = (int)(sizeof k_knobs_vocoder / sizeof k_knobs_vocoder[0]),
        .pages = k_pages_vocoder,
        .pageCount = (int)(sizeof k_pages_vocoder / sizeof k_pages_vocoder[0]),
        .deviceLatency = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_multishift_engine,
        .key = "h35k_multishift",
        .name = "Multi-Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_knobs_multishift,
        .knobCount = (int)(sizeof k_knobs_multishift / sizeof k_knobs_multishift[0]),
        .pages = k_pages_multishift,
        .pageCount = (int)(sizeof k_pages_multishift / sizeof k_pages_multishift[0]),
        .deviceLatency = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_banddelay_engine,
        .key = "h35k_banddelay",
        .name = "Band Delay",
        .family = RR_FAMILY_DELAY,
        .knobs = k_knobs_banddelay,
        .knobCount = (int)(sizeof k_knobs_banddelay / sizeof k_knobs_banddelay[0]),
        .pages = k_pages_banddelay,
        .pageCount = (int)(sizeof k_pages_banddelay / sizeof k_pages_banddelay[0]),
        .deviceLatency = {5, 5},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_stringmodeller_engine,
        .key = "h35k_stringmodeller",
        .name = "String Modeller",
        .family = RR_FAMILY_SYNTH,
        .knobs = k_knobs_stringmodeller,
        .knobCount = (int)(sizeof k_knobs_stringmodeller / sizeof k_knobs_stringmodeller[0]),
        .pages = k_pages_stringmodeller,
        .pageCount = (int)(sizeof k_pages_stringmodeller / sizeof k_pages_stringmodeller[0]),
        .deviceLatency = {0, 0},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_phaser_engine,
        .key = "h35k_phaser",
        .name = "Phaser",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_knobs_phaser,
        .knobCount = (int)(sizeof k_knobs_phaser / sizeof k_knobs_phaser[0]),
        .pages = k_pages_phaser,
        .pageCount = (int)(sizeof k_pages_phaser / sizeof k_pages_phaser[0]),
        .deviceLatency = {2, 2},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_h35k_modfactory1_engine,
        .key = "h35k_modfactory1",
        .name = "mod factory|one",
        .family = RR_FAMILY_MULTI_FX,
        .knobs = k_knobs_modfactory1,
        .knobCount = (int)(sizeof k_knobs_modfactory1 / sizeof k_knobs_modfactory1[0]),
        .pages = k_pages_modfactory1,
        .pageCount = (int)(sizeof k_pages_modfactory1 / sizeof k_pages_modfactory1[0]),
        .deviceLatency = {0, 0},
        .bpmKnob = 31,
    },
    {
        .engine = &rr_h35k_modfactory2_engine,
        .key = "h35k_modfactory2",
        .name = "mod factory|two",
        .family = RR_FAMILY_MULTI_FX,
        .knobs = k_knobs_modfactory2,
        .knobCount = (int)(sizeof k_knobs_modfactory2 / sizeof k_knobs_modfactory2[0]),
        .pages = k_pages_modfactory2,
        .pageCount = (int)(sizeof k_pages_modfactory2 / sizeof k_pages_modfactory2[0]),
        .deviceLatency = {0, 0},
        .bpmKnob = 30,
    },
};

static enum rr_role param_role(const rr_param *p) {
  if (strcmp(p->field, "lfo_freq") == 0 || strcmp(p->field, "lfo_1_freq") == 0 ||
      strcmp(p->field, "lfo_2_freq") == 0)
    return RR_LFO;
  if (p->suffix && strcmp(p->suffix, "/24") == 0)
    return RR_DIVISION;
  return RR_NORMAL;
}

static int device_tempo(int effect, int knob, const int *values, unsigned sample_rate,
                        double beat_ms, rr_tempo *result) {
  (void)sample_rate;
  if (!values || !result || effect < 0 || effect >= device.effectCount)
    return 0;
  const rr_effect *e = &device.effects[effect];
  if (knob < 0 || knob >= e->knobCount)
    return 0;
  static const char *const first[] = {"delay_1_bpm", "delay_2_bpm", "lfo_1_bpm", "lfo_2_bpm"};
  static const char *const second[] = {"delay_1_bpm", "delay_2_bpm", "detune_1_bpm", "detune_2_bpm",
                                       "lfo_bpm"};
  int one = strcmp(e->key, "h35k_modfactory1") == 0;
  if (!one && strcmp(e->key, "h35k_modfactory2") != 0)
    return 0;
  const char *const *fields = one ? first : second;
  int n = one ? 4 : 5;
  int i = 0;
  while (i < n && strcmp(e->knobs[knob].field, fields[i]) != 0)
    ++i;
  if (i == n)
    return 0;
  h35k_tempo_result entries[5] = {0};
  int count;
  if (one) {
    h35k_modfactory1_setup_raw raw = {0};
    rr_fill(e, values, &raw, sizeof raw);
    raw.beat_ms = beat_ms;
    count = h35k_modfactory1_tempo(&raw, entries);
  } else {
    h35k_modfactory2_setup_raw raw = {0};
    rr_fill(e, values, &raw, sizeof raw);
    raw.beat_ms = beat_ms;
    count = h35k_modfactory2_tempo(&raw, entries);
  }
  if (i >= count)
    return 0;
  *result = (rr_tempo){entries[i].value, entries[i].limited != 0, i >= (one ? 2 : 4)};
  return 1;
}

static double channel_gain(int db) { return db <= -48 ? 0.0 : pow(10.0, db / 20.0); }

static double trim_db(int left, int right) {
  double mean = 0.5 * (channel_gain(left) + channel_gain(right));
  return mean > 0.0 ? 20.0 * log10(mean) : -HUGE_VAL;
}

static int device_blend(int effect, const int *values, rr_blend *out) {
  if (!rr_blend_init(&device, effect, values, out))
    return 0;
  const rr_effect *e = &device.effects[effect];
  int mix = rr_fixed(e, values, "mix", 100);
  const int channels[] = {rr_fixed(e, values, "left_mix", mix),
                          rr_fixed(e, values, "right_mix", mix)};
  int16_t unity_dry, unity_wet;
  h35k_mix_codes(100, &unity_dry, &unity_wet);
  const int input[] = {rr_fixed(e, values, "left_in_level", 0),
                       rr_fixed(e, values, "right_in_level", 0)};
  const int output[] = {rr_fixed(e, values, "left_out_level", 0),
                        rr_fixed(e, values, "right_out_level", 0)};
  out->wet = 0.0;
  for (int i = 0; i < 2; ++i) {
    int16_t dry, wet;
    h35k_mix_codes(channels[i], &dry, &wet);
    out->channels[i] = (rr_channel_blend){(double)wet / unity_wet, dry / 256.0,
                                          input[i] <= -48 ? -HUGE_VAL : input[i],
                                          output[i] <= -48 ? -HUGE_VAL : output[i]};
    out->wet += 0.5 * out->channels[i].wet;
    out->dry += 0.5 * out->channels[i].dry;
  }
  out->inputDb = trim_db(input[0], input[1]);
  out->outputDb = trim_db(output[0], output[1]);
  rr_split(out, e, values, RR_SPLIT_CHANNELS, "left_in_level", "right_in_level");
  rr_split(out, e, values, RR_SPLIT_CHANNELS, "left_out_level", "right_out_level");
  rr_split(out, e, values, RR_SPLIT_CHANNELS, "left_mix", "right_mix");
  return 1;
}

static const rr_channels *device_channels(int effect, const int *values, unsigned rate) {
  static const rr_channels left = {
      RR_IN_LEFT,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_UNUSED,
      "Only L feeds the wet effect. R remains available to the dry path.",
      RR_MONO_INPUT(RR_MODE_LEFT)};
  static const rr_channels single = {RR_IN_LEFT,
                                     RR_OUT_MONO,
                                     RR_CH_AUDIO,
                                     RR_CH_UNUSED,
                                     "Only L feeds the delay. Both outputs carry its signal.",
                                     RR_MONO_INPUT(RR_MODE_LEFT)};
  static const rr_channels taps = {
      RR_IN_FOLD,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The taps average the previous L sample with the current R sample.",
      RR_STEREO_INPUT};
  static const rr_channels voice = {
      RR_IN_ROLES,
      RR_OUT_STEREO,
      RR_CH_CARRIER,
      RR_CH_MODULATOR,
      "L is the carrier. R shapes it as the modulator. Depth adds stereo width.",
      RR_SPECIALIZED_INPUT};
  static const rr_channels voice_mono = {
      RR_IN_ROLES,
      RR_OUT_MONO,
      RR_CH_CARRIER,
      RR_CH_MODULATOR,
      "R modulates the L carrier. At zero Depth both wet outputs are identical.",
      RR_SPECIALIZED_INPUT};
  static const rr_channels patch = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "L and R are separate patch sources. The patch controls how they combine.",
      RR_STEREO_INPUT};
  static const rr_channels stereo = {RR_IN_STEREO,
                                     RR_OUT_STEREO,
                                     RR_CH_AUDIO,
                                     RR_CH_AUDIO,
                                     "L and R enter the effect separately.",
                                     RR_STEREO_INPUT};
  if (effect < 0 || effect >= device.effectCount)
    return NULL;
  const rr_effect *e = &device.effects[effect];
  const char *key = e->key;
  (void)rate;
  if (strcmp(key, "h35k_vocoder") == 0) {
    for (int i = 0; i < e->knobCount; ++i)
      if (strcmp(e->knobs[i].field, "depth") == 0)
        return (values ? values[i] : e->knobs[i].def) ? &voice : &voice_mono;
  }
  if (strcmp(key, "h35k_sweptcombs") == 0 || strcmp(key, "h35k_dualdigiplex") == 0 ||
      strcmp(key, "h35k_ultratap") == 0) {
    for (int i = 0; i < e->knobCount; ++i) {
      const char *field = e->knobs[i].field;
      if (strcmp(field, "stereo") == 0 || strcmp(field, "input_mode") == 0) {
        if (values ? values[i] : e->knobs[i].def)
          return &left;
        return strcmp(key, "h35k_ultratap") == 0 ? &taps : &stereo;
      }
    }
  }
  if (strcmp(key, "h35k_diatonicshift") == 0 || strcmp(key, "h35k_layeredshift") == 0 ||
      strcmp(key, "h35k_reverseshift") == 0 || strcmp(key, "h35k_sweptreverb") == 0 ||
      strcmp(key, "h35k_reverbfactory") == 0 || strcmp(key, "h35k_patchfactory") == 0 ||
      strcmp(key, "h35k_stutter") == 0 || strcmp(key, "h35k_denseroom") == 0 ||
      strcmp(key, "h35k_banddelay") == 0 || strcmp(key, "h35k_stringmodeller") == 0 ||
      strcmp(key, "h35k_phaser") == 0)
    return &left;
  if (strcmp(key, "h35k_longdigiplex") == 0)
    return &single;
  if (strcmp(key, "h35k_modfactory1") == 0 || strcmp(key, "h35k_modfactory2") == 0)
    return &patch;
  return &stereo;
}

static const rr_device device = {
    .resolutionBits = 16,
    .deviceRate = device_rate,

    .name = "H3500",
    .effects = k_effects,
    .effectCount = (int)(sizeof k_effects / sizeof k_effects[0]),
    .value = rr_value,
    .format = rr_format,
    .formatShort = rr_format_short,
    .syncKind = rr_sync_kind,
    .role = param_role,
    .tempo = device_tempo,
    .milliseconds = rr_milliseconds,
    .channels = device_channels,
    .blend = device_blend,
    .parse = rr_parse,
};

const rr_device *h35k_device(void) { return &device; }
