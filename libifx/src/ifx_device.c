/* The Intellifex LTD configurations: knob metadata, choices, pages and rate
 * conversions. Every window, default and raw offset comes from the setup headers. */
#include "ifx_device.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "ifx_base.h"
#include "ifx_chorus8_setup.h"
#include "ifx_chorus_design.h"
#include "ifx_chorus_reverb_setup.h"
#include "ifx_delay_setup.h"
#include "ifx_pitch_reverb_setup.h"
#include "ifx_pitch_setup.h"
#include "ifx_reverb_setup.h"

#define RR_CUSTOM_UNITS
#include "ifx_tables.h"
#include "rr_value.h"

static const rr_device device;

enum {
#define REVERB_KNOB_ENUM(key, member, name, minimum, maximum, def)                                 \
  REVERB_##key##_MIN = (minimum), REVERB_##key##_MAX = (maximum), REVERB_##key##_DEF = (def),      \
  REVERB_##key##_OFFSET = (int)offsetof(ifx_reverb_setup_raw, member),
  IFX_REVERB_SETUP_KNOBS(REVERB_KNOB_ENUM)
#undef REVERB_KNOB_ENUM
};

enum {
#define REVERB_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  REVERB_RAW_COUNT = 0 IFX_REVERB_SETUP_KNOBS(REVERB_KNOB_ONE)
#undef REVERB_KNOB_ONE
};

enum {
#define DELAY_KNOB_ENUM(key, member, name, minimum, maximum, def)                                  \
  DELAY_##key##_MIN = (minimum), DELAY_##key##_MAX = (maximum), DELAY_##key##_DEF = (def),         \
  DELAY_##key##_OFFSET = (int)offsetof(ifx_delay_setup_raw, member),
  IFX_DELAY_SETUP_KNOBS(DELAY_KNOB_ENUM)
#undef DELAY_KNOB_ENUM
};

enum {
#define DELAY_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  DELAY_RAW_COUNT = 0 IFX_DELAY_SETUP_KNOBS(DELAY_KNOB_ONE)
#undef DELAY_KNOB_ONE
};

enum {
#define CHORUS8_KNOB_ENUM(key, member, name, minimum, maximum, def)                                \
  CHORUS8_##key##_MIN = (minimum), CHORUS8_##key##_MAX = (maximum), CHORUS8_##key##_DEF = (def),   \
  CHORUS8_##key##_OFFSET = (int)offsetof(ifx_chorus8_setup_raw, member),
  IFX_CHORUS8_SETUP_KNOBS(CHORUS8_KNOB_ENUM)
#undef CHORUS8_KNOB_ENUM
};

enum {
#define CHORUS8_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  CHORUS8_RAW_COUNT = 0 IFX_CHORUS8_SETUP_KNOBS(CHORUS8_KNOB_ONE)
#undef CHORUS8_KNOB_ONE
};

enum {
#define PITCH_KNOB_ENUM(key, member, name, minimum, maximum, def)                                  \
  PITCH_##key##_MIN = (minimum), PITCH_##key##_MAX = (maximum), PITCH_##key##_DEF = (def),         \
  PITCH_##key##_OFFSET = (int)offsetof(ifx_pitch_setup_raw, member),
  IFX_PITCH_SETUP_KNOBS(PITCH_KNOB_ENUM)
#undef PITCH_KNOB_ENUM
};

enum {
#define PITCH_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  PITCH_RAW_COUNT = 0 IFX_PITCH_SETUP_KNOBS(PITCH_KNOB_ONE)
#undef PITCH_KNOB_ONE
};

enum {
#define CHORUS_REVERB_KNOB_ENUM(key, member, name, minimum, maximum, def)                          \
  CHORUS_REVERB_##key##_MIN = (minimum), CHORUS_REVERB_##key##_MAX = (maximum),                    \
  CHORUS_REVERB_##key##_DEF = (def),                                                               \
  CHORUS_REVERB_##key##_OFFSET = (int)offsetof(ifx_chorus_reverb_setup_raw, member),
  IFX_CHORUS_REVERB_SETUP_KNOBS(CHORUS_REVERB_KNOB_ENUM)
#undef CHORUS_REVERB_KNOB_ENUM
};

enum {
#define CHORUS_REVERB_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  CHORUS_REVERB_RAW_COUNT = 0 IFX_CHORUS_REVERB_SETUP_KNOBS(CHORUS_REVERB_KNOB_ONE)
#undef CHORUS_REVERB_KNOB_ONE
};

enum {
#define PITCH_REVERB_KNOB_ENUM(key, member, name, minimum, maximum, def)                           \
  PITCH_REVERB_##key##_MIN = (minimum), PITCH_REVERB_##key##_MAX = (maximum),                      \
  PITCH_REVERB_##key##_DEF = (def),                                                                \
  PITCH_REVERB_##key##_OFFSET = (int)offsetof(ifx_pitch_reverb_setup_raw, member),
  IFX_PITCH_REVERB_SETUP_KNOBS(PITCH_REVERB_KNOB_ENUM)
#undef PITCH_REVERB_KNOB_ENUM
};

enum {
#define PITCH_REVERB_KNOB_ONE(key, member, name, minimum, maximum, def) +1
  PITCH_REVERB_RAW_COUNT = 0 IFX_PITCH_REVERB_SETUP_KNOBS(PITCH_REVERB_KNOB_ONE)
#undef PITCH_REVERB_KNOB_ONE
};

static const char *const k_direct_hush_items[] = {"Pre Hush", "Post Hush"};
static const char *const k_out_in_items[] = {"Out", "In"};
static const char *const k_off_on_items[] = {"Off", "On"};
static const char *const k_muted_active_items[] = {"Muted", "Active"};
static const char *const k_mute_type_items[] = {"Pre", "Post", "Both"};
static const char *const k_delay_type_items[] = {"Stereo", "Ping-Pong", "2-Tap"};
static const char *const k_reverb_type_items[] = {"Plate A", "Plate B", "Room A",  "Room B",
                                                  "Hall A",  "Hall B",  "Stadium", "Dual"};
static const char *const k_ducker_mode_items[] = {"Off", "Dly", "Rev", "Both"};

static const rr_choices k_direct_hush = {
    .items = k_direct_hush_items,
    .count = 2,
};

static const rr_choices k_out_in = {
    .items = k_out_in_items,
    .count = 2,
};

static const rr_choices k_off_on = {
    .items = k_off_on_items,
    .count = 2,
};

static const rr_choices k_muted_active = {
    .items = k_muted_active_items,
    .count = 2,
};

static const rr_choices k_mute_type = {
    .items = k_mute_type_items,
    .count = 3,
};

static const rr_choices k_delay_type = {
    .items = k_delay_type_items,
    .count = 3,
};

static const rr_choices k_reverb_type = {
    .items = k_reverb_type_items,
    .count = 8,
};

static const rr_choices k_ducker_mode = {
    .items = k_ducker_mode_items,
    .count = 4,
};

/* A chorus voice's LFO is a 32 entry table, one cycle, that the voice's rate
 * word steps through each block of 32 frames. */
static double chorus_rate_hz(int raw, int linked) {
  (void)linked;
  if (raw < 0 || raw > 254) {
    return (double)NAN;
  }

  int32_t words[8];
  ifx_chorus_design_voice(0, 0, 0, 0, raw, words);
  return (double)words[0] / 16777216.0 / 32.0 * (IFX_DEVICE_RATE / (double)IFX_BLOCK_FRAMES);
}

#define KNOB_INIT(PREFIX, member, displayName, kindValue, unitValue, choicesPtr, linkIndex,        \
                  fixedValue, fixedRawValue, rateFn)                                               \
  {.field = #member,                                                                               \
   .name = displayName,                                                                            \
   .min = PREFIX##_##member##_MIN,                                                                 \
   .max = PREFIX##_##member##_MAX,                                                                 \
   .def = PREFIX##_##member##_DEF,                                                                 \
   .kind = kindValue,                                                                              \
   .unit = unitValue,                                                                              \
   .choices = choicesPtr,                                                                          \
   .rawOffset = (uint32_t)PREFIX##_##member##_OFFSET,                                              \
   .link = linkIndex,                                                                              \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = fixedValue,                                                                            \
   .fixedRaw = fixedRawValue,                                                                      \
   .rateHz = rateFn,                                                                               \
   .device = &device}

#define KNOB(PREFIX, member, displayName, unit)                                                    \
  KNOB_INIT(PREFIX, member, displayName, RR_INT, unit, NULL, -1, 0, 0, NULL)
#define LINKED(PREFIX, member, displayName, unit, linkIndex)                                       \
  KNOB_INIT(PREFIX, member, displayName, RR_INT, unit, NULL, linkIndex, 0, 0, NULL)
#define CHOICE(PREFIX, member, displayName, list)                                                  \
  KNOB_INIT(PREFIX, member, displayName, RR_CHOICE, RR_PLAIN, &(list), -1, 0, 0, NULL)
#define FIXED_KNOB(PREFIX, member, displayName, unit, rawValue)                                    \
  KNOB_INIT(PREFIX, member, displayName, RR_INT, unit, NULL, -1, 1, rawValue, NULL)
#define FIXED_CHOICE(PREFIX, member, displayName, list, rawValue)                                  \
  KNOB_INIT(PREFIX, member, displayName, RR_CHOICE, RR_PLAIN, &(list), -1, 1, rawValue, NULL)
#define RATE_KNOB(PREFIX, member, displayName, unit, rateFn)                                       \
  KNOB_INIT(PREFIX, member, displayName, RR_INT, unit, NULL, -1, 0, 0, rateFn)

#define DIRECT(PREFIX)                                                                             \
  FIXED_KNOB(PREFIX, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),                                \
      FIXED_KNOB(PREFIX, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),                           \
      FIXED_CHOICE(PREFIX, direct_hush, "Direct Hush", k_direct_hush, 0)

#define REGEN(PREFIX)                                                                              \
  KNOB(PREFIX, regen_left, "Regen L", RR_IFX_LEVEL0),                                              \
      KNOB(PREFIX, regen_right, "Regen R", RR_IFX_LEVEL0)

#define HUSH(PREFIX)                                                                               \
  CHOICE(PREFIX, hush, "Hush I/O", k_out_in),                                                      \
      KNOB(PREFIX, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),                                \
      KNOB(PREFIX, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE)

#define CHORUS_VOICE(PREFIX, n)                                                                    \
  KNOB(PREFIX, level##n, "Level " #n, RR_IFX_LEVEL0), KNOB(PREFIX, pan##n, "Pan " #n, RR_IFX_PAN), \
      KNOB(PREFIX, delay##n, "Delay " #n, RR_IFX_VOICE_DELAY),                                     \
      KNOB(PREFIX, depth##n, "Depth " #n, RR_PLAIN),                                               \
      RATE_KNOB(PREFIX, rate##n, "Rate " #n, RR_PLAIN, chorus_rate_hz)

#define PITCH_VOICE(PREFIX, n)                                                                     \
  KNOB(PREFIX, pitch##n, "Pitch " #n, RR_IFX_PITCH),                                               \
      KNOB(PREFIX, fine##n, "Fine " #n, RR_IFX_FINE),                                              \
      KNOB(PREFIX, level##n, "Level " #n, RR_IFX_LEVEL0),                                          \
      KNOB(PREFIX, pan##n, "Pan " #n, RR_IFX_PAN),                                                 \
      KNOB(PREFIX, delay##n, "Delay " #n, RR_IFX_VOICE_DELAY)

#define DUCKER(PREFIX)                                                                             \
  KNOB(PREFIX, ducker_sensitivity, "Sensitivity", RR_IFX_THRESHOLD),                               \
      KNOB(PREFIX, ducker_attenuation, "Attenuation", RR_IFX_LEVEL0),                              \
      KNOB(PREFIX, ducker_release, "Release Rate", RR_IFX_DUCKER_RELEASE)

#define REVERB_NET(PREFIX)                                                                         \
  CHOICE(PREFIX, rev_input, "Rev Input", k_muted_active),                                          \
      KNOB(PREFIX, dir_in_pan, "Dir In Pan", RR_IFX_PAN),                                          \
      KNOB(PREFIX, mix_dir_dly, "Mix Dir/Dly", RR_IFX_PAN),                                        \
      KNOB(PREFIX, reverb_decay, "Reverb Decay", RR_PLAIN),                                        \
      KNOB(PREFIX, hf_damp, "RV HF Damp", RR_PLAIN)

#define ANALOG(PREFIX)                                                                             \
  FIXED_CHOICE(PREFIX, analog_direct, "Analog Direct", k_off_on, 0),                               \
      FIXED_KNOB(PREFIX, output_level, "Output Level", RR_PERCENT, 100)

static const rr_param k_reverb[] = {
    FIXED_KNOB(REVERB, reverb_level, "Reverb Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(REVERB, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(REVERB, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(REVERB, direct_hush, "Direct Hush", k_direct_hush, 0),
    CHOICE(REVERB, hush, "Hush I/O", k_out_in),
    KNOB(REVERB, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(REVERB, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    KNOB(REVERB, reverb_decay, "Reverb Decay", RR_PLAIN),
    KNOB(REVERB, hf_damp, "RV HF Damp", RR_PLAIN),
    KNOB(REVERB, low_freq, "Low Freq", RR_PLAIN),
    CHOICE(REVERB, reverb_type, "Rev Type", k_reverb_type),
    KNOB(REVERB, dir_in_pan, "DirIn Pan", RR_IFX_PAN),
    KNOB(REVERB, predelay_left, "Predelay L", RR_MILLISECONDS),
    KNOB(REVERB, predelay_right, "Predelay R", RR_MILLISECONDS),
    CHOICE(REVERB, gate, "Gate", k_off_on),
    KNOB(REVERB, gate_decay, "Gate Decay", RR_PLAIN),
    KNOB(REVERB, gate_threshold, "Gate Thresh", RR_IFX_THRESHOLD),
    KNOB(REVERB, gate_hold, "Hold Time", RR_PLAIN),
    FIXED_CHOICE(REVERB, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(REVERB, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_reverb) / sizeof(k_reverb[0]) == REVERB_RAW_COUNT,
               "every advertised reverb knob is one setup row");

static const rr_param k_delay[] = {
    FIXED_KNOB(DELAY, delay_level, "Delay Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(DELAY, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(DELAY, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(DELAY, direct_hush, "Direct Hush", k_direct_hush, 0),
    CHOICE(DELAY, hush, "Hush I/O", k_out_in),
    KNOB(DELAY, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(DELAY, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    CHOICE(DELAY, delay, "Delay", k_muted_active),
    CHOICE(DELAY, mute_type, "Mute Type", k_mute_type),
    KNOB(DELAY, level1, "Level 1", RR_IFX_LEVEL0),
    KNOB(DELAY, pan1, "Pan 1", RR_IFX_PAN),
    LINKED(DELAY, time1, "Dly Time 1", RR_IFX_DELAY_TIME, 17),
    KNOB(DELAY, regen1, "Regen 1", RR_IFX_LEVEL0),
    KNOB(DELAY, level2, "Level 2", RR_IFX_LEVEL0),
    KNOB(DELAY, pan2, "Pan 2", RR_IFX_PAN),
    LINKED(DELAY, time2, "Dly Time 2", RR_IFX_DELAY_TIME, 17),
    KNOB(DELAY, regen2, "Regen 2", RR_IFX_LEVEL0),
    CHOICE(DELAY, delay_type, "D Type", k_delay_type),
    KNOB(DELAY, hf_damp, "DL HF Damp", RR_PLAIN),
    CHOICE(DELAY, ducker, "Ducker", k_off_on),
    KNOB(DELAY, ducker_sensitivity, "Sensitivity", RR_IFX_THRESHOLD),
    KNOB(DELAY, ducker_attenuation, "Attenuation", RR_IFX_LEVEL0),
    KNOB(DELAY, ducker_release, "Release Rate", RR_IFX_DUCKER_RELEASE),
    FIXED_CHOICE(DELAY, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(DELAY, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_delay) / sizeof(k_delay[0]) == DELAY_RAW_COUNT,
               "every advertised delay knob is one setup row");

static const rr_param k_chorus8[] = {
    FIXED_KNOB(CHORUS8, chorus_level, "Chorus Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(CHORUS8, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(CHORUS8, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(CHORUS8, direct_hush, "Direct Hush", k_direct_hush, 0),
    KNOB(CHORUS8, regen_left, "Regen L", RR_IFX_LEVEL0),
    KNOB(CHORUS8, regen_right, "Regen R", RR_IFX_LEVEL0),
    CHOICE(CHORUS8, hush, "Hush I/O", k_out_in),
    KNOB(CHORUS8, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(CHORUS8, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    KNOB(CHORUS8, level1, "Level 1", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan1, "Pan 1", RR_IFX_PAN),
    KNOB(CHORUS8, delay1, "Delay 1", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth1, "Depth 1", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate1, "Rate 1", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level2, "Level 2", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan2, "Pan 2", RR_IFX_PAN),
    KNOB(CHORUS8, delay2, "Delay 2", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth2, "Depth 2", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate2, "Rate 2", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level3, "Level 3", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan3, "Pan 3", RR_IFX_PAN),
    KNOB(CHORUS8, delay3, "Delay 3", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth3, "Depth 3", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate3, "Rate 3", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level4, "Level 4", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan4, "Pan 4", RR_IFX_PAN),
    KNOB(CHORUS8, delay4, "Delay 4", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth4, "Depth 4", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate4, "Rate 4", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level5, "Level 5", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan5, "Pan 5", RR_IFX_PAN),
    KNOB(CHORUS8, delay5, "Delay 5", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth5, "Depth 5", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate5, "Rate 5", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level6, "Level 6", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan6, "Pan 6", RR_IFX_PAN),
    KNOB(CHORUS8, delay6, "Delay 6", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth6, "Depth 6", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate6, "Rate 6", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level7, "Level 7", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan7, "Pan 7", RR_IFX_PAN),
    KNOB(CHORUS8, delay7, "Delay 7", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth7, "Depth 7", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate7, "Rate 7", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS8, level8, "Level 8", RR_IFX_LEVEL0),
    KNOB(CHORUS8, pan8, "Pan 8", RR_IFX_PAN),
    KNOB(CHORUS8, delay8, "Delay 8", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS8, depth8, "Depth 8", RR_PLAIN),
    RATE_KNOB(CHORUS8, rate8, "Rate 8", RR_PLAIN, chorus_rate_hz),
    FIXED_CHOICE(CHORUS8, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(CHORUS8, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_chorus8) / sizeof(k_chorus8[0]) == CHORUS8_RAW_COUNT,
               "every advertised chorus8 knob is one setup row");

static const rr_param k_pitch[] = {
    FIXED_KNOB(PITCH, pitch_level, "PShift Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(PITCH, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(PITCH, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(PITCH, direct_hush, "Direct Hush", k_direct_hush, 0),
    KNOB(PITCH, regen_left, "Regen L", RR_IFX_LEVEL0),
    KNOB(PITCH, regen_right, "Regen R", RR_IFX_LEVEL0),
    CHOICE(PITCH, hush, "Hush I/O", k_out_in),
    KNOB(PITCH, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(PITCH, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    KNOB(PITCH, pitch1, "Pitch 1", RR_IFX_PITCH),
    KNOB(PITCH, fine1, "Fine 1", RR_IFX_FINE),
    KNOB(PITCH, level1, "Level 1", RR_IFX_LEVEL0),
    KNOB(PITCH, pan1, "Pan 1", RR_IFX_PAN),
    KNOB(PITCH, delay1, "Delay 1", RR_IFX_VOICE_DELAY),
    KNOB(PITCH, pitch2, "Pitch 2", RR_IFX_PITCH),
    KNOB(PITCH, fine2, "Fine 2", RR_IFX_FINE),
    KNOB(PITCH, level2, "Level 2", RR_IFX_LEVEL0),
    KNOB(PITCH, pan2, "Pan 2", RR_IFX_PAN),
    KNOB(PITCH, delay2, "Delay 2", RR_IFX_VOICE_DELAY),
    KNOB(PITCH, pitch3, "Pitch 3", RR_IFX_PITCH),
    KNOB(PITCH, fine3, "Fine 3", RR_IFX_FINE),
    KNOB(PITCH, level3, "Level 3", RR_IFX_LEVEL0),
    KNOB(PITCH, pan3, "Pan 3", RR_IFX_PAN),
    KNOB(PITCH, delay3, "Delay 3", RR_IFX_VOICE_DELAY),
    KNOB(PITCH, pitch4, "Pitch 4", RR_IFX_PITCH),
    KNOB(PITCH, fine4, "Fine 4", RR_IFX_FINE),
    KNOB(PITCH, level4, "Level 4", RR_IFX_LEVEL0),
    KNOB(PITCH, pan4, "Pan 4", RR_IFX_PAN),
    KNOB(PITCH, delay4, "Delay 4", RR_IFX_VOICE_DELAY),
    FIXED_CHOICE(PITCH, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(PITCH, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_pitch) / sizeof(k_pitch[0]) == PITCH_RAW_COUNT,
               "every advertised pitch knob is one setup row");

static const rr_param k_chorus_reverb[] = {
    FIXED_KNOB(CHORUS_REVERB, effects_level, "Effect Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(CHORUS_REVERB, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(CHORUS_REVERB, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(CHORUS_REVERB, direct_hush, "Direct Hush", k_direct_hush, 0),
    KNOB(CHORUS_REVERB, chorus_level, "Chorus Level", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, delay_level, "Delay Level", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, reverb_level, "Reverb Level", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, regen_left, "Regen L", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, regen_right, "Regen R", RR_IFX_LEVEL0),
    CHOICE(CHORUS_REVERB, hush, "Hush I/O", k_out_in),
    KNOB(CHORUS_REVERB, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(CHORUS_REVERB, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    KNOB(CHORUS_REVERB, level1, "Level 1", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, pan1, "Pan 1", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, delay1, "Delay 1", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS_REVERB, depth1, "Depth 1", RR_PLAIN),
    RATE_KNOB(CHORUS_REVERB, rate1, "Rate 1", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS_REVERB, level2, "Level 2", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, pan2, "Pan 2", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, delay2, "Delay 2", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS_REVERB, depth2, "Depth 2", RR_PLAIN),
    RATE_KNOB(CHORUS_REVERB, rate2, "Rate 2", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS_REVERB, level3, "Level 3", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, pan3, "Pan 3", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, delay3, "Delay 3", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS_REVERB, depth3, "Depth 3", RR_PLAIN),
    RATE_KNOB(CHORUS_REVERB, rate3, "Rate 3", RR_PLAIN, chorus_rate_hz),
    KNOB(CHORUS_REVERB, level4, "Level 4", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, pan4, "Pan 4", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, delay4, "Delay 4", RR_IFX_VOICE_DELAY),
    KNOB(CHORUS_REVERB, depth4, "Depth 4", RR_PLAIN),
    RATE_KNOB(CHORUS_REVERB, rate4, "Rate 4", RR_PLAIN, chorus_rate_hz),
    CHOICE(CHORUS_REVERB, ducker, "Ducker", k_ducker_mode),
    KNOB(CHORUS_REVERB, ducker_sensitivity, "Sensitivity", RR_IFX_THRESHOLD),
    KNOB(CHORUS_REVERB, ducker_attenuation, "Attenuation", RR_IFX_LEVEL0),
    KNOB(CHORUS_REVERB, ducker_release, "Release Rate", RR_IFX_DUCKER_RELEASE),
    CHOICE(CHORUS_REVERB, rev_input, "Rev Input", k_muted_active),
    KNOB(CHORUS_REVERB, dir_in_pan, "Dir In Pan", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, mix_dir_dly, "Mix Dir/Dly", RR_IFX_PAN),
    KNOB(CHORUS_REVERB, reverb_decay, "Reverb Decay", RR_PLAIN),
    KNOB(CHORUS_REVERB, hf_damp, "RV HF Damp", RR_PLAIN),
    FIXED_CHOICE(CHORUS_REVERB, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(CHORUS_REVERB, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_chorus_reverb) / sizeof(k_chorus_reverb[0]) == CHORUS_REVERB_RAW_COUNT,
               "every advertised chorus_reverb knob is one setup row");

static const rr_param k_pitch_reverb[] = {
    FIXED_KNOB(PITCH_REVERB, effects_level, "Effect Level", RR_IFX_LEVEL6, IFX_UNITY_LEVEL),
    FIXED_KNOB(PITCH_REVERB, direct_left, "L Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_KNOB(PITCH_REVERB, direct_right, "R Dir Level", RR_IFX_LEVEL6, 0),
    FIXED_CHOICE(PITCH_REVERB, direct_hush, "Direct Hush", k_direct_hush, 0),
    KNOB(PITCH_REVERB, pitch_level, "PShift Level", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, delay_level, "Delay Level", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, reverb_level, "Reverb Level", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, regen_left, "Regen L", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, regen_right, "Regen R", RR_IFX_LEVEL0),
    CHOICE(PITCH_REVERB, hush, "Hush I/O", k_out_in),
    KNOB(PITCH_REVERB, hush_threshold, "Exp Thresh", RR_IFX_THRESHOLD),
    KNOB(PITCH_REVERB, hush_release, "Rel Rate", RR_IFX_HUSH_RELEASE),
    KNOB(PITCH_REVERB, pitch1, "Pitch 1", RR_IFX_PITCH),
    KNOB(PITCH_REVERB, fine1, "Fine 1", RR_IFX_FINE),
    KNOB(PITCH_REVERB, level1, "Level 1", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, pan1, "Pan 1", RR_IFX_PAN),
    KNOB(PITCH_REVERB, delay1, "Delay 1", RR_IFX_VOICE_DELAY),
    KNOB(PITCH_REVERB, pitch2, "Pitch 2", RR_IFX_PITCH),
    KNOB(PITCH_REVERB, fine2, "Fine 2", RR_IFX_FINE),
    KNOB(PITCH_REVERB, level2, "Level 2", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, pan2, "Pan 2", RR_IFX_PAN),
    KNOB(PITCH_REVERB, delay2, "Delay 2", RR_IFX_VOICE_DELAY),
    KNOB(PITCH_REVERB, level3, "Level 3", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, pan3, "Pan 3", RR_IFX_PAN),
    KNOB(PITCH_REVERB, delay3, "Delay 3", RR_IFX_VOICE_DELAY),
    CHOICE(PITCH_REVERB, ducker, "Ducker", k_ducker_mode),
    KNOB(PITCH_REVERB, ducker_sensitivity, "Sensitivity", RR_IFX_THRESHOLD),
    KNOB(PITCH_REVERB, ducker_attenuation, "Attenuation", RR_IFX_LEVEL0),
    KNOB(PITCH_REVERB, ducker_release, "Release Rate", RR_IFX_DUCKER_RELEASE),
    CHOICE(PITCH_REVERB, rev_input, "Rev Input", k_muted_active),
    KNOB(PITCH_REVERB, dir_in_pan, "Dir In Pan", RR_IFX_PAN),
    KNOB(PITCH_REVERB, mix_dir_dly, "Mix Dir/Dly", RR_IFX_PAN),
    KNOB(PITCH_REVERB, reverb_decay, "Reverb Decay", RR_PLAIN),
    KNOB(PITCH_REVERB, hf_damp, "RV HF Damp", RR_PLAIN),
    FIXED_CHOICE(PITCH_REVERB, analog_direct, "Analog Direct", k_off_on, 0),
    FIXED_KNOB(PITCH_REVERB, output_level, "Output Level", RR_PERCENT, 100),
};

_Static_assert(sizeof(k_pitch_reverb) / sizeof(k_pitch_reverb[0]) == PITCH_REVERB_RAW_COUNT,
               "every advertised pitch_reverb knob is one setup row");

static const int k_reverb_mixer[] = {0, 1, 2, 3, 18, 19};
static const int k_reverb_hush[] = {4, 5, 6};
static const int k_reverb_reverb[] = {0, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17};
static const rr_page k_reverb_pages[] = {
    {.name = "Mixer",
     .knobs = k_reverb_mixer,
     .knobCount = (int)(sizeof(k_reverb_mixer) / sizeof(k_reverb_mixer[0]))},
    {.name = "Hush",
     .knobs = k_reverb_hush,
     .knobCount = (int)(sizeof(k_reverb_hush) / sizeof(k_reverb_hush[0]))},
    {.name = "Reverb",
     .knobs = k_reverb_reverb,
     .knobCount = (int)(sizeof(k_reverb_reverb) / sizeof(k_reverb_reverb[0]))},
};

static const int k_delay_mixer[] = {0, 1, 2, 3, 23, 24};
static const int k_delay_hush[] = {4, 5, 6};
static const int k_delay_delay[] = {7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18};
static const int k_delay_ducker[] = {19, 20, 21, 22};
static const rr_page k_delay_pages[] = {
    {.name = "Mixer",
     .knobs = k_delay_mixer,
     .knobCount = (int)(sizeof(k_delay_mixer) / sizeof(k_delay_mixer[0]))},
    {.name = "Hush",
     .knobs = k_delay_hush,
     .knobCount = (int)(sizeof(k_delay_hush) / sizeof(k_delay_hush[0]))},
    {.name = "Delay",
     .knobs = k_delay_delay,
     .knobCount = (int)(sizeof(k_delay_delay) / sizeof(k_delay_delay[0]))},
    {.name = "Ducker",
     .knobs = k_delay_ducker,
     .knobCount = (int)(sizeof(k_delay_ducker) / sizeof(k_delay_ducker[0]))},
};

static const int k_chorus8_mixer[] = {0, 1, 2, 3, 4, 5, 49, 50};
static const int k_chorus8_hush[] = {6, 7, 8};
static const int k_chorus8_voice_dly_1[] = {9, 10, 11, 12, 13};
static const int k_chorus8_voice_dly_2[] = {14, 15, 16, 17, 18};
static const int k_chorus8_voice_dly_3[] = {19, 20, 21, 22, 23};
static const int k_chorus8_voice_dly_4[] = {24, 25, 26, 27, 28};
static const int k_chorus8_voice_dly_5[] = {29, 30, 31, 32, 33};
static const int k_chorus8_voice_dly_6[] = {34, 35, 36, 37, 38};
static const int k_chorus8_voice_dly_7[] = {39, 40, 41, 42, 43};
static const int k_chorus8_voice_dly_8[] = {44, 45, 46, 47, 48};
static const rr_page k_chorus8_pages[] = {
    {.name = "Mixer",
     .knobs = k_chorus8_mixer,
     .knobCount = (int)(sizeof(k_chorus8_mixer) / sizeof(k_chorus8_mixer[0]))},
    {.name = "Hush",
     .knobs = k_chorus8_hush,
     .knobCount = (int)(sizeof(k_chorus8_hush) / sizeof(k_chorus8_hush[0]))},
    {.name = "Voice/Dly 1",
     .knobs = k_chorus8_voice_dly_1,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_1) / sizeof(k_chorus8_voice_dly_1[0]))},
    {.name = "Voice/Dly 2",
     .knobs = k_chorus8_voice_dly_2,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_2) / sizeof(k_chorus8_voice_dly_2[0]))},
    {.name = "Voice/Dly 3",
     .knobs = k_chorus8_voice_dly_3,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_3) / sizeof(k_chorus8_voice_dly_3[0]))},
    {.name = "Voice/Dly 4",
     .knobs = k_chorus8_voice_dly_4,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_4) / sizeof(k_chorus8_voice_dly_4[0]))},
    {.name = "Voice/Dly 5",
     .knobs = k_chorus8_voice_dly_5,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_5) / sizeof(k_chorus8_voice_dly_5[0]))},
    {.name = "Voice/Dly 6",
     .knobs = k_chorus8_voice_dly_6,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_6) / sizeof(k_chorus8_voice_dly_6[0]))},
    {.name = "Voice/Dly 7",
     .knobs = k_chorus8_voice_dly_7,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_7) / sizeof(k_chorus8_voice_dly_7[0]))},
    {.name = "Voice/Dly 8",
     .knobs = k_chorus8_voice_dly_8,
     .knobCount = (int)(sizeof(k_chorus8_voice_dly_8) / sizeof(k_chorus8_voice_dly_8[0]))},
};

static const int k_pitch_mixer[] = {0, 1, 2, 3, 4, 5, 29, 30};
static const int k_pitch_hush[] = {6, 7, 8};
static const int k_pitch_voice_dly_1[] = {9, 10, 11, 12, 13};
static const int k_pitch_voice_dly_2[] = {14, 15, 16, 17, 18};
static const int k_pitch_voice_dly_3[] = {19, 20, 21, 22, 23};
static const int k_pitch_voice_dly_4[] = {24, 25, 26, 27, 28};
static const rr_page k_pitch_pages[] = {
    {.name = "Mixer",
     .knobs = k_pitch_mixer,
     .knobCount = (int)(sizeof(k_pitch_mixer) / sizeof(k_pitch_mixer[0]))},
    {.name = "Hush",
     .knobs = k_pitch_hush,
     .knobCount = (int)(sizeof(k_pitch_hush) / sizeof(k_pitch_hush[0]))},
    {.name = "Voice/Dly 1",
     .knobs = k_pitch_voice_dly_1,
     .knobCount = (int)(sizeof(k_pitch_voice_dly_1) / sizeof(k_pitch_voice_dly_1[0]))},
    {.name = "Voice/Dly 2",
     .knobs = k_pitch_voice_dly_2,
     .knobCount = (int)(sizeof(k_pitch_voice_dly_2) / sizeof(k_pitch_voice_dly_2[0]))},
    {.name = "Voice/Dly 3",
     .knobs = k_pitch_voice_dly_3,
     .knobCount = (int)(sizeof(k_pitch_voice_dly_3) / sizeof(k_pitch_voice_dly_3[0]))},
    {.name = "Voice/Dly 4",
     .knobs = k_pitch_voice_dly_4,
     .knobCount = (int)(sizeof(k_pitch_voice_dly_4) / sizeof(k_pitch_voice_dly_4[0]))},
};

static const int k_chorus_reverb_mixer[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 41, 42};
static const int k_chorus_reverb_hush[] = {9, 10, 11};
static const int k_chorus_reverb_voice_dly_1[] = {12, 13, 14, 15, 16};
static const int k_chorus_reverb_voice_dly_2[] = {17, 18, 19, 20, 21};
static const int k_chorus_reverb_voice_dly_3[] = {22, 23, 24, 25, 26};
static const int k_chorus_reverb_voice_dly_4[] = {27, 28, 29, 30, 31};
static const int k_chorus_reverb_ducker[] = {32, 33, 34, 35};
static const int k_chorus_reverb_reverb[] = {36, 37, 38, 6, 39, 40};
static const rr_page k_chorus_reverb_pages[] = {
    {.name = "Mixer",
     .knobs = k_chorus_reverb_mixer,
     .knobCount = (int)(sizeof(k_chorus_reverb_mixer) / sizeof(k_chorus_reverb_mixer[0]))},
    {.name = "Hush",
     .knobs = k_chorus_reverb_hush,
     .knobCount = (int)(sizeof(k_chorus_reverb_hush) / sizeof(k_chorus_reverb_hush[0]))},
    {.name = "Voice/Dly 1",
     .knobs = k_chorus_reverb_voice_dly_1,
     .knobCount =
         (int)(sizeof(k_chorus_reverb_voice_dly_1) / sizeof(k_chorus_reverb_voice_dly_1[0]))},
    {.name = "Voice/Dly 2",
     .knobs = k_chorus_reverb_voice_dly_2,
     .knobCount =
         (int)(sizeof(k_chorus_reverb_voice_dly_2) / sizeof(k_chorus_reverb_voice_dly_2[0]))},
    {.name = "Voice/Dly 3",
     .knobs = k_chorus_reverb_voice_dly_3,
     .knobCount =
         (int)(sizeof(k_chorus_reverb_voice_dly_3) / sizeof(k_chorus_reverb_voice_dly_3[0]))},
    {.name = "Voice/Dly 4",
     .knobs = k_chorus_reverb_voice_dly_4,
     .knobCount =
         (int)(sizeof(k_chorus_reverb_voice_dly_4) / sizeof(k_chorus_reverb_voice_dly_4[0]))},
    {.name = "Ducker",
     .knobs = k_chorus_reverb_ducker,
     .knobCount = (int)(sizeof(k_chorus_reverb_ducker) / sizeof(k_chorus_reverb_ducker[0]))},
    {.name = "Reverb",
     .knobs = k_chorus_reverb_reverb,
     .knobCount = (int)(sizeof(k_chorus_reverb_reverb) / sizeof(k_chorus_reverb_reverb[0]))},
};

static const int k_pitch_reverb_mixer[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 34, 35};
static const int k_pitch_reverb_hush[] = {9, 10, 11};
static const int k_pitch_reverb_voice_dly_1[] = {12, 13, 14, 15, 16};
static const int k_pitch_reverb_voice_dly_2[] = {17, 18, 19, 20, 21};
static const int k_pitch_reverb_delay_3[] = {22, 23, 24};
static const int k_pitch_reverb_ducker[] = {25, 26, 27, 28};
static const int k_pitch_reverb_reverb[] = {29, 30, 31, 6, 32, 33};
static const rr_page k_pitch_reverb_pages[] = {
    {.name = "Mixer",
     .knobs = k_pitch_reverb_mixer,
     .knobCount = (int)(sizeof(k_pitch_reverb_mixer) / sizeof(k_pitch_reverb_mixer[0]))},
    {.name = "Hush",
     .knobs = k_pitch_reverb_hush,
     .knobCount = (int)(sizeof(k_pitch_reverb_hush) / sizeof(k_pitch_reverb_hush[0]))},
    {.name = "Voice/Dly 1",
     .knobs = k_pitch_reverb_voice_dly_1,
     .knobCount =
         (int)(sizeof(k_pitch_reverb_voice_dly_1) / sizeof(k_pitch_reverb_voice_dly_1[0]))},
    {.name = "Voice/Dly 2",
     .knobs = k_pitch_reverb_voice_dly_2,
     .knobCount =
         (int)(sizeof(k_pitch_reverb_voice_dly_2) / sizeof(k_pitch_reverb_voice_dly_2[0]))},
    {.name = "Delay 3",
     .knobs = k_pitch_reverb_delay_3,
     .knobCount = (int)(sizeof(k_pitch_reverb_delay_3) / sizeof(k_pitch_reverb_delay_3[0]))},
    {.name = "Ducker",
     .knobs = k_pitch_reverb_ducker,
     .knobCount = (int)(sizeof(k_pitch_reverb_ducker) / sizeof(k_pitch_reverb_ducker[0]))},
    {.name = "Reverb",
     .knobs = k_pitch_reverb_reverb,
     .knobCount = (int)(sizeof(k_pitch_reverb_reverb) / sizeof(k_pitch_reverb_reverb[0]))},
};

static double device_rate(double host_rate) {
  (void)host_rate;
  return IFX_DEVICE_RATE;
}

#define RR_BEAT_CLOCK 0
#define RR_PROCESS_F32(module, state, config, l, r, out_l, out_r, frames)                          \
  ((void)(r), module##_process_f32(state, config, l, out_l, out_r, frames))
#include "rr_engine.inc"

#define CONFIGURE(module, hz, controls, cfg)                                                       \
  (void)hz;                                                                                        \
  if (module##_setup_config(&controls, &cfg) != 0)                                                 \
  return 0

RR_ENGINE(ifx_reverb, ifx_reverb_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(ifx_delay, ifx_delay_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(ifx_chorus8, ifx_chorus8_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(ifx_pitch, ifx_pitch_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(ifx_chorus_reverb, ifx_chorus_reverb_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(ifx_pitch_reverb, ifx_pitch_reverb_setup_raw, CONFIGURE, 0, 1, 0.0, 2.0);

static const rr_effect k_effects[] = {
    {
        .engine = &rr_ifx_reverb_engine,
        .key = "ifx_reverb",
        .name = "Reverb",
        .family = RR_FAMILY_REVERB,
        .knobs = k_reverb,
        .knobCount = (int)(sizeof(k_reverb) / sizeof(k_reverb[0])),
        .pages = k_reverb_pages,
        .pageCount = (int)(sizeof(k_reverb_pages) / sizeof(k_reverb_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_ifx_delay_engine,
        .key = "ifx_delay",
        .name = "Delay & Ducker",
        .family = RR_FAMILY_DELAY,
        .knobs = k_delay,
        .knobCount = (int)(sizeof(k_delay) / sizeof(k_delay[0])),
        .pages = k_delay_pages,
        .pageCount = (int)(sizeof(k_delay_pages) / sizeof(k_delay_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_ifx_chorus8_engine,
        .key = "ifx_chorus8",
        .name = "8 Voice Chorus",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_chorus8,
        .knobCount = (int)(sizeof(k_chorus8) / sizeof(k_chorus8[0])),
        .pages = k_chorus8_pages,
        .pageCount = (int)(sizeof(k_chorus8_pages) / sizeof(k_chorus8_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_ifx_pitch_engine,
        .key = "ifx_pitch",
        .name = "Pitch Shift & Delay",
        .family = RR_FAMILY_PITCH,
        .knobs = k_pitch,
        .knobCount = (int)(sizeof(k_pitch) / sizeof(k_pitch[0])),
        .pages = k_pitch_pages,
        .pageCount = (int)(sizeof(k_pitch_pages) / sizeof(k_pitch_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_ifx_chorus_reverb_engine,
        .key = "ifx_chorus_reverb",
        .name = "Chorus, Delay & Reverb",
        .family = RR_FAMILY_MULTI_FX,
        .knobs = k_chorus_reverb,
        .knobCount = (int)(sizeof(k_chorus_reverb) / sizeof(k_chorus_reverb[0])),
        .pages = k_chorus_reverb_pages,
        .pageCount = (int)(sizeof(k_chorus_reverb_pages) / sizeof(k_chorus_reverb_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_ifx_pitch_reverb_engine,
        .key = "ifx_pitch_reverb",
        .name = "Pitch Shift, Delay & Reverb",
        .family = RR_FAMILY_MULTI_FX,
        .knobs = k_pitch_reverb,
        .knobCount = (int)(sizeof(k_pitch_reverb) / sizeof(k_pitch_reverb[0])),
        .pages = k_pitch_reverb_pages,
        .pageCount = (int)(sizeof(k_pitch_reverb_pages) / sizeof(k_pitch_reverb_pages[0])),
        .deviceLatency = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .nativeDryDelay = {IFX_BLOCK_FRAMES, IFX_BLOCK_FRAMES},
        .bpmKnob = -1,
    },
};

static int device_blend(int effect, const int *values, rr_blend *out) {
  if (!rr_blend_init(&device, effect, values, out))
    return 0;
  const rr_effect *e = &device.effects[effect];
  int level = IFX_UNITY_LEVEL;
  for (int i = 0; i < e->knobCount; ++i) {
    const rr_param *p = &e->knobs[i];
    if (p->fixed && p->unit == RR_IFX_LEVEL6 && strncmp(p->field, "direct_", 7) != 0)
      level = rr_bound(p, values[i]);
  }
  double output = rr_fixed(e, values, "output_level", 100) / 100.0;
  out->wet = output * ifx_level_table[level] / ifx_level_table[IFX_UNITY_LEVEL];
  int post = rr_fixed(e, values, "direct_hush", 0);
  if (!post && !rr_fixed(e, values, "analog_direct", 0))
    return 1;
  const int32_t *direct = post ? ifx_level_table : ifx_direct_table;
  int left = rr_fixed(e, values, "direct_left", 0);
  int right = rr_fixed(e, values, "direct_right", 0);
  /* Each direct path passes half the summed input at unity. */
  out->dry = output * 0.5 * 0.5 * (direct[left] + direct[right]) / direct[IFX_UNITY_LEVEL];
  if (out->dry > 0.0) {
    rr_split(out, e, values, RR_SPLIT_CHANNELS, "direct_left", "direct_right");
    const double scale = output * 0.5 / direct[IFX_UNITY_LEVEL];
    out->channels[0] = (rr_channel_blend){out->wet, scale * direct[left], 0.0, 0.0};
    out->channels[1] = (rr_channel_blend){out->wet, scale * direct[right], 0.0, 0.0};
    if (post)
      out->routes[out->routeCount++] =
          (rr_route){RR_GATED_DRY, rr_fixed_index(e, "direct_hush"), -1, "Hush"};
  }
  return 1;
}

static const rr_channels *device_channels(int effect, const int *values, unsigned device_rate_hz) {
  (void)values;
  (void)device_rate_hz;
  static const rr_channels channels = {
      RR_IN_MONO,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_UNUSED,
      "The wet effects take one mono input; the host averages L and R by default.",
      RR_MONO_INPUT(RR_MODE_AVERAGE)};
  return effect >= 0 && effect < device.effectCount ? &channels : NULL;
}

static const rr_device device = {
    .resolutionBits = 24,
    .deviceRate = device_rate,

    .name = "Intellifex LTD",
    .effects = k_effects,
    .effectCount = (int)(sizeof(k_effects) / sizeof(k_effects[0])),
    .value = rr_value,
    .format = rr_format,
    .formatShort = rr_format_short,
    .syncKind = rr_sync_kind,
    .milliseconds = rr_milliseconds,
    .blend = device_blend,
    .channels = device_channels,
    .invertDry = 1,
    .parse = rr_parse,
};

const rr_device *ifx_device(void) { return &device; }
