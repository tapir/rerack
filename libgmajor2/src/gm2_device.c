/* The G Major 2's effects and knobs: the metadata a host reads through
 * gm2_device(). The knob windows and presets, the raw offsets and the reverb banks
 * come from the setup headers' knob lists; the display names, units, choices and
 * the fixed level knobs are the device's. */
#include "gm2.h"
#include "gm2_pitch_design.h"

#include "rr_device.h"

#include <stddef.h>

#define RR_CUSTOM_UNITS
#include "rr_value.h"

static const rr_device device;

static const char *const kTempoItems[] = {
    "Ignore", "1",    "1/2D",  "1/2",  "1/2T",  "1/4D",  "1/4",  "1/4T",  "1/8D",
    "1/8",    "1/8T", "1/16D", "1/16", "1/16T", "1/32D", "1/32", "1/32T",
};
static const rr_choices kTempo = {kTempoItems, 17};
static const char *const kOffOnItems[] = {
    "Off",
    "On",
};
static const rr_choices kOffOn = {kOffOnItems, 2};
static const char *const kTriangleSineItems[] = {
    "Triangle",
    "Sine",
};
static const rr_choices kTriangleSine = {kTriangleSineItems, 2};
static const char *const kLowHighItems[] = {
    "Low",
    "High",
};
static const rr_choices kLowHigh = {kLowHighItems, 2};
static const char *const kSoftHardItems[] = {
    "Soft",
    "Hard",
};
static const rr_choices kSoftHard = {kSoftHardItems, 2};
static const char *const kDownUpItems[] = {
    "Down",
    "Up",
};
static const rr_choices kDownUp = {kDownUpItems, 2};
static const char *const kResponseItems[] = {
    "Slow",
    "Medium",
    "Fast",
};
static const rr_choices kResponse = {kResponseItems, 3};
static const char *const kStyleItems[] = {
    "2nd Order",
    "4th Order",
};
static const rr_choices kStyle = {kStyleItems, 2};
static const char *const kUnivibeSelectItems[] = {
    "Speed 1",
    "Speed 2",
};
static const rr_choices kUnivibeSelect = {kUnivibeSelectItems, 2};
static const char *const kOctaveRangeItems[] = {
    "1 Oct",
    "2 Oct",
};
static const rr_choices kOctaveRange = {kOctaveRangeItems, 2};
static const char *const kCompRatioItems[] = {
    "Off",   "1.12:1", "1.25:1", "1.4:1", "1.6:1", "1.8:1", "2.0:1", "2.5:1",
    "3.2:1", "4.0:1",  "5.6:1",  "8.0:1", "16:1",  "32:1",  "64:1",  "Infinite",
};
static const rr_choices kCompRatio = {kCompRatioItems, 16};
static const char *const kCompAttackItems[] = {
    "1 ms",  "1.4 ms", "2 ms",  "3 ms",  "5 ms",  "7 ms",
    "10 ms", "14 ms",  "20 ms", "30 ms", "50 ms", "70 ms",
};
static const rr_choices kCompAttack = {kCompAttackItems, 12};
static const char *const kCompReleaseItems[] = {
    "50 ms",  "70 ms",  "100 ms",  "140 ms",  "200 ms",  "300 ms",
    "500 ms", "700 ms", "1000 ms", "1400 ms", "2000 ms",
};
static const rr_choices kCompRelease = {kCompReleaseItems, 11};
static const char *const kDynReleaseItems[] = {
    "20 ms",  "30 ms",  "50 ms",  "70 ms",  "100 ms",  "140 ms",
    "200 ms", "300 ms", "500 ms", "700 ms", "1000 ms",
};
static const rr_choices kDynRelease = {kDynReleaseItems, 11};
static const char *const kKeyItems[] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
};
static const rr_choices kKey = {kKeyItems, 12};
static const char *const kScaleItems[] = {
    "Ionian",          "Dorian",           "Phrygian",         "Lydian",           "Mixolydian",
    "Aeolian",         "Locrian",          "Pentatonic Minor", "Pentatonic Major", "Blues",
    "Diminished Half", "Diminished Whole", "Whole Tone",       "Melodic Minor",    "Harmonic Minor",
    "Super Locrian",   "Lydian b7",        "Phrygian Major",
};
static const rr_choices kScale = {kScaleItems, 18};
static const char *const kReverbShapeItems[] = {
    "Round",
    "Curved",
    "Square",
};
static const rr_choices kReverbShape = {kReverbShapeItems, 3};
static const char *const kReverbSizeItems[] = {
    "Box", "Tiny", "Small", "Medium", "Large", "XL", "Grand", "Huge",
};
static const rr_choices kReverbSize = {kReverbSizeItems, 8};
static const char *const kHiColorItems[] = {
    "Wool", "Warm", "Real", "Clear", "Bright", "Crisp", "Glass",
};
static const rr_choices kHiColor = {kHiColorItems, 7};
static const char *const kLoColorItems[] = {
    "Thick", "Round", "Real", "Light", "Tight", "Thin", "NoBass",
};
static const rr_choices kLoColor = {kLoColorItems, 7};

#define GM2_KNOB_ENUM(prefix, rawType, key, member, name, min, max, def)                           \
  prefix##_##key##_MIN = (min), prefix##_##key##_MAX = (max), prefix##_##key##_DEF = (def),        \
  prefix##_##key##_OFF = (int)offsetof(rawType, member),

#define GM2_COUNT_ROW(key, member, name, min, max, def) +1

#define GM2_ACHORUS_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_ACHORUS, gm2_achorus_setup_raw, key, member, name, min, max, def)
enum {
  GM2_ACHORUS_SETUP_KNOBS(GM2_ACHORUS_ENUM) GM2_ACHORUS_KNOB_COUNT =
      0 GM2_ACHORUS_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_ACHORUS_ENUM

#define GM2_AFLANGER_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_AFLANGER, gm2_aflanger_setup_raw, key, member, name, min, max, def)
enum {
  GM2_AFLANGER_SETUP_KNOBS(GM2_AFLANGER_ENUM) GM2_AFLANGER_KNOB_COUNT =
      0 GM2_AFLANGER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_AFLANGER_ENUM

#define GM2_AUTOWAH_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_AUTOWAH, gm2_autowah_setup_raw, key, member, name, min, max, def)
enum {
  GM2_AUTOWAH_SETUP_KNOBS(GM2_AUTOWAH_ENUM) GM2_AUTOWAH_KNOB_COUNT =
      0 GM2_AUTOWAH_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_AUTOWAH_ENUM

#define GM2_CCHORUS_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_CCHORUS, gm2_cchorus_setup_raw, key, member, name, min, max, def)
enum {
  GM2_CCHORUS_SETUP_KNOBS(GM2_CCHORUS_ENUM) GM2_CCHORUS_KNOB_COUNT =
      0 GM2_CCHORUS_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_CCHORUS_ENUM

#define GM2_CFLANGER_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_CFLANGER, gm2_cflanger_setup_raw, key, member, name, min, max, def)
enum {
  GM2_CFLANGER_SETUP_KNOBS(GM2_CFLANGER_ENUM) GM2_CFLANGER_KNOB_COUNT =
      0 GM2_CFLANGER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_CFLANGER_ENUM

#define GM2_COMP_ENUM(key, member, name, min, max, def)                                            \
  GM2_KNOB_ENUM(GM2_COMP, gm2_comp_setup_raw, key, member, name, min, max, def)
enum {
  GM2_COMP_SETUP_KNOBS(GM2_COMP_ENUM) GM2_COMP_KNOB_COUNT = 0 GM2_COMP_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_COMP_ENUM

#define GM2_DETUNE_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_DETUNE, gm2_detune_setup_raw, key, member, name, min, max, def)
enum {
  GM2_DETUNE_SETUP_KNOBS(GM2_DETUNE_ENUM) GM2_DETUNE_KNOB_COUNT =
      0 GM2_DETUNE_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_DETUNE_ENUM

#define GM2_DUALDELAY_ENUM(key, member, name, min, max, def)                                       \
  GM2_KNOB_ENUM(GM2_DUALDELAY, gm2_dualdelay_setup_raw, key, member, name, min, max, def)
enum {
  GM2_DUALDELAY_SETUP_KNOBS(GM2_DUALDELAY_ENUM) GM2_DUALDELAY_KNOB_COUNT =
      0 GM2_DUALDELAY_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_DUALDELAY_ENUM

#define GM2_DYNDELAY_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_DYNDELAY, gm2_dyndelay_setup_raw, key, member, name, min, max, def)
enum {
  GM2_DYNDELAY_SETUP_KNOBS(GM2_DYNDELAY_ENUM) GM2_DYNDELAY_KNOB_COUNT =
      0 GM2_DYNDELAY_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_DYNDELAY_ENUM

#define GM2_EQ_ENUM(key, member, name, min, max, def)                                              \
  GM2_KNOB_ENUM(GM2_EQ, gm2_eq_setup_raw, key, member, name, min, max, def)
enum { GM2_EQ_SETUP_KNOBS(GM2_EQ_ENUM) GM2_EQ_KNOB_COUNT = 0 GM2_EQ_SETUP_KNOBS(GM2_COUNT_ROW) };
#undef GM2_EQ_ENUM

#define GM2_GATE_ENUM(key, member, name, min, max, def)                                            \
  GM2_KNOB_ENUM(GM2_GATE, gm2_gate_setup_raw, key, member, name, min, max, def)
enum {
  GM2_GATE_SETUP_KNOBS(GM2_GATE_ENUM) GM2_GATE_KNOB_COUNT = 0 GM2_GATE_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_GATE_ENUM

#define GM2_IPITCH_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_IPITCH, gm2_ipitch_setup_raw, key, member, name, min, max, def)
enum {
  GM2_IPITCH_SETUP_KNOBS(GM2_IPITCH_ENUM) GM2_IPITCH_KNOB_COUNT =
      0 GM2_IPITCH_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_IPITCH_ENUM

#define GM2_MODUNIVIBE_ENUM(key, member, name, min, max, def)                                      \
  GM2_KNOB_ENUM(GM2_MODUNIVIBE, gm2_modunivibe_setup_raw, key, member, name, min, max, def)
enum {
  GM2_MODUNIVIBE_SETUP_KNOBS(GM2_MODUNIVIBE_ENUM) GM2_MODUNIVIBE_KNOB_COUNT =
      0 GM2_MODUNIVIBE_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_MODUNIVIBE_ENUM

#define GM2_OCTAVER_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_OCTAVER, gm2_octaver_setup_raw, key, member, name, min, max, def)
enum {
  GM2_OCTAVER_SETUP_KNOBS(GM2_OCTAVER_ENUM) GM2_OCTAVER_KNOB_COUNT =
      0 GM2_OCTAVER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_OCTAVER_ENUM

#define GM2_PANNER_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_PANNER, gm2_panner_setup_raw, key, member, name, min, max, def)
enum {
  GM2_PANNER_SETUP_KNOBS(GM2_PANNER_ENUM) GM2_PANNER_KNOB_COUNT =
      0 GM2_PANNER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_PANNER_ENUM

#define GM2_PINGPONG_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_PINGPONG, gm2_pingpong_setup_raw, key, member, name, min, max, def)
enum {
  GM2_PINGPONG_SETUP_KNOBS(GM2_PINGPONG_ENUM) GM2_PINGPONG_KNOB_COUNT =
      0 GM2_PINGPONG_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_PINGPONG_ENUM

#define GM2_PITCH_ENUM(key, member, name, min, max, def)                                           \
  GM2_KNOB_ENUM(GM2_PITCH, gm2_pitch_setup_raw, key, member, name, min, max, def)
enum {
  GM2_PITCH_SETUP_KNOBS(GM2_PITCH_ENUM) GM2_PITCH_KNOB_COUNT =
      0 GM2_PITCH_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_PITCH_ENUM

#define GM2_RESFILTER_ENUM(key, member, name, min, max, def)                                       \
  GM2_KNOB_ENUM(GM2_RESFILTER, gm2_resfilter_setup_raw, key, member, name, min, max, def)
enum {
  GM2_RESFILTER_SETUP_KNOBS(GM2_RESFILTER_ENUM) GM2_RESFILTER_KNOB_COUNT =
      0 GM2_RESFILTER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_RESFILTER_ENUM

#define GM2_REVDELAY_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_REVDELAY, gm2_revdelay_setup_raw, key, member, name, min, max, def)
enum {
  GM2_REVDELAY_SETUP_KNOBS(GM2_REVDELAY_ENUM) GM2_REVDELAY_KNOB_COUNT =
      0 GM2_REVDELAY_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_REVDELAY_ENUM

#define GM2_REVERB_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_REVERB, gm2_reverb_setup_raw, key, member, name, min, max, def)
enum {
  GM2_REVERB_SETUP_KNOBS(GM2_REVERB_ENUM) GM2_REVERB_KNOB_COUNT =
      0 GM2_REVERB_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_REVERB_ENUM

#define GM2_SMOOTHPHASER_ENUM(key, member, name, min, max, def)                                    \
  GM2_KNOB_ENUM(GM2_SMOOTHPHASER, gm2_smoothphaser_setup_raw, key, member, name, min, max, def)
enum {
  GM2_SMOOTHPHASER_SETUP_KNOBS(GM2_SMOOTHPHASER_ENUM) GM2_SMOOTHPHASER_KNOB_COUNT =
      0 GM2_SMOOTHPHASER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_SMOOTHPHASER_ENUM

#define GM2_TOUCHRES_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_TOUCHRES, gm2_touchres_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TOUCHRES_SETUP_KNOBS(GM2_TOUCHRES_ENUM) GM2_TOUCHRES_KNOB_COUNT =
      0 GM2_TOUCHRES_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TOUCHRES_ENUM

#define GM2_TOUCHWAH_ENUM(key, member, name, min, max, def)                                        \
  GM2_KNOB_ENUM(GM2_TOUCHWAH, gm2_touchwah_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TOUCHWAH_SETUP_KNOBS(GM2_TOUCHWAH_ENUM) GM2_TOUCHWAH_KNOB_COUNT =
      0 GM2_TOUCHWAH_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TOUCHWAH_ENUM

#define GM2_TREMOLO_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_TREMOLO, gm2_tremolo_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TREMOLO_SETUP_KNOBS(GM2_TREMOLO_ENUM) GM2_TREMOLO_KNOB_COUNT =
      0 GM2_TREMOLO_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TREMOLO_ENUM

#define GM2_TRICHORUS_ENUM(key, member, name, min, max, def)                                       \
  GM2_KNOB_ENUM(GM2_TRICHORUS, gm2_trichorus_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TRICHORUS_SETUP_KNOBS(GM2_TRICHORUS_ENUM) GM2_TRICHORUS_KNOB_COUNT =
      0 GM2_TRICHORUS_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TRICHORUS_ENUM

#define GM2_TRICHORUS_ASYM_ENUM(key, member, name, min, max, def)                                  \
  GM2_KNOB_ENUM(GM2_TRICHORUS_ASYM, gm2_trichorus_asym_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TRICHORUS_ASYM_SETUP_KNOBS(GM2_TRICHORUS_ASYM_ENUM) GM2_TRICHORUS_ASYM_KNOB_COUNT =
      0 GM2_TRICHORUS_ASYM_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TRICHORUS_ASYM_ENUM

#define GM2_TZFLANGER_NEG_ENUM(key, member, name, min, max, def)                                   \
  GM2_KNOB_ENUM(GM2_TZFLANGER_NEG, gm2_tzflanger_neg_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TZFLANGER_NEG_SETUP_KNOBS(GM2_TZFLANGER_NEG_ENUM) GM2_TZFLANGER_NEG_KNOB_COUNT =
      0 GM2_TZFLANGER_NEG_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TZFLANGER_NEG_ENUM

#define GM2_TZFLANGER_POS_ENUM(key, member, name, min, max, def)                                   \
  GM2_KNOB_ENUM(GM2_TZFLANGER_POS, gm2_tzflanger_pos_setup_raw, key, member, name, min, max, def)
enum {
  GM2_TZFLANGER_POS_SETUP_KNOBS(GM2_TZFLANGER_POS_ENUM) GM2_TZFLANGER_POS_KNOB_COUNT =
      0 GM2_TZFLANGER_POS_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_TZFLANGER_POS_ENUM

#define GM2_VIBRATO_ENUM(key, member, name, min, max, def)                                         \
  GM2_KNOB_ENUM(GM2_VIBRATO, gm2_vibrato_setup_raw, key, member, name, min, max, def)
enum {
  GM2_VIBRATO_SETUP_KNOBS(GM2_VIBRATO_ENUM) GM2_VIBRATO_KNOB_COUNT =
      0 GM2_VIBRATO_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_VIBRATO_ENUM

#define GM2_VINTPHASER_ENUM(key, member, name, min, max, def)                                      \
  GM2_KNOB_ENUM(GM2_VINTPHASER, gm2_vintphaser_setup_raw, key, member, name, min, max, def)
enum {
  GM2_VINTPHASER_SETUP_KNOBS(GM2_VINTPHASER_ENUM) GM2_VINTPHASER_KNOB_COUNT =
      0 GM2_VINTPHASER_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_VINTPHASER_ENUM

#define GM2_VINTUNIVIBE_ENUM(key, member, name, min, max, def)                                     \
  GM2_KNOB_ENUM(GM2_VINTUNIVIBE, gm2_vintunivibe_setup_raw, key, member, name, min, max, def)
enum {
  GM2_VINTUNIVIBE_SETUP_KNOBS(GM2_VINTUNIVIBE_ENUM) GM2_VINTUNIVIBE_KNOB_COUNT =
      0 GM2_VINTUNIVIBE_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_VINTUNIVIBE_ENUM

#define GM2_WAHWAH_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_WAHWAH, gm2_wahwah_setup_raw, key, member, name, min, max, def)
enum {
  GM2_WAHWAH_SETUP_KNOBS(GM2_WAHWAH_ENUM) GM2_WAHWAH_KNOB_COUNT =
      0 GM2_WAHWAH_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_WAHWAH_ENUM

#define GM2_WHAMMY_ENUM(key, member, name, min, max, def)                                          \
  GM2_KNOB_ENUM(GM2_WHAMMY, gm2_whammy_setup_raw, key, member, name, min, max, def)
enum {
  GM2_WHAMMY_SETUP_KNOBS(GM2_WHAMMY_ENUM) GM2_WHAMMY_KNOB_COUNT =
      0 GM2_WHAMMY_SETUP_KNOBS(GM2_COUNT_ROW)
};
#undef GM2_WHAMMY_ENUM

#define GM2_REVERB_BANK_ROW(bank, decay, pre_delay, shape, size, hi_color, hi_factor, lo_color,    \
                            lo_factor, room_level, reverb_level, diffuse, mix, out_level)          \
  GM2_REVERB_##bank##_decay_DEF = (decay), GM2_REVERB_##bank##_pre_delay_DEF = (pre_delay),        \
  GM2_REVERB_##bank##_shape_DEF = (shape), GM2_REVERB_##bank##_size_DEF = (size),                  \
  GM2_REVERB_##bank##_hi_color_DEF = (hi_color), GM2_REVERB_##bank##_hi_factor_DEF = (hi_factor),  \
  GM2_REVERB_##bank##_lo_color_DEF = (lo_color), GM2_REVERB_##bank##_lo_factor_DEF = (lo_factor),  \
  GM2_REVERB_##bank##_room_level_DEF = (room_level),                                               \
  GM2_REVERB_##bank##_reverb_level_DEF = (reverb_level),                                           \
  GM2_REVERB_##bank##_diffuse_DEF = (diffuse), GM2_REVERB_##bank##_mix_DEF = (mix),                \
  GM2_REVERB_##bank##_out_level_DEF = (out_level),

enum { GM2_REVERB_SETUP_BANKS(GM2_REVERB_BANK_ROW) };

#undef GM2_REVERB_BANK_ROW

#define GM2_PARAM_FIELDS(fieldName, displayName, minValue, maxValue, defValue, kindValue,          \
                         unitValue, choicesPtr, offsetValue, fixedFlag, fixedRawValue)             \
  {                                                                                                \
      .field = #fieldName,                                                                         \
      .name = (displayName),                                                                       \
      .min = (minValue),                                                                           \
      .max = (maxValue),                                                                           \
      .def = (defValue),                                                                           \
      .kind = (kindValue),                                                                         \
      .unit = (unitValue),                                                                         \
      .choices = (choicesPtr),                                                                     \
      .rawOffset = (uint32_t)(offsetValue),                                                        \
      .link = -1,                                                                                  \
      .decimals = 0,                                                                               \
      .suffix = NULL,                                                                              \
      .label = NULL,                                                                               \
      .labelRaw = 0,                                                                               \
      .fixed = (fixedFlag),                                                                        \
      .fixedRaw = (fixedRawValue),                                                                 \
      .rateHz = NULL,                                                                              \
      .device = &device,                                                                           \
  }

#define GM2_KNOB(prefix, fieldName, displayName, kindValue, unitValue, choicesPtr)                 \
  GM2_PARAM_FIELDS(fieldName, displayName, prefix##_##fieldName##_MIN, prefix##_##fieldName##_MAX, \
                   prefix##_##fieldName##_DEF, kindValue, unitValue, choicesPtr,                   \
                   prefix##_##fieldName##_OFF, 0, 0)

#define GM2_FIXED_KNOB(prefix, fieldName, displayName, kindValue, unitValue, choicesPtr, rawValue) \
  GM2_PARAM_FIELDS(fieldName, displayName, prefix##_##fieldName##_MIN, prefix##_##fieldName##_MAX, \
                   prefix##_##fieldName##_DEF, kindValue, unitValue, choicesPtr,                   \
                   prefix##_##fieldName##_OFF, 1, rawValue)

#define GM2_REVERB_PARAM(fieldName, displayName, minValue, maxValue, defPrefix, kindValue,         \
                         unitValue, choicesPtr, fixedFlag, fixedRawValue)                          \
  GM2_PARAM_FIELDS(fieldName, displayName, minValue, maxValue, defPrefix##_##fieldName##_DEF,      \
                   kindValue, unitValue, choicesPtr, GM2_REVERB_##fieldName##_OFF, fixedFlag,      \
                   fixedRawValue)

static const rr_param kEq[] = {
    GM2_KNOB(GM2_EQ, freq_1, "Freq 1", RR_INT, RR_EQ_FREQ, NULL),
    GM2_KNOB(GM2_EQ, gain_1, "Gain 1", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_EQ, width_1, "Width 1", RR_INT, RR_EQ_WIDTH, NULL),
    GM2_KNOB(GM2_EQ, freq_2, "Freq 2", RR_INT, RR_EQ_FREQ, NULL),
    GM2_KNOB(GM2_EQ, gain_2, "Gain 2", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_EQ, width_2, "Width 2", RR_INT, RR_EQ_WIDTH, NULL),
    GM2_KNOB(GM2_EQ, freq_3, "Freq 3", RR_INT, RR_EQ_FREQ, NULL),
    GM2_KNOB(GM2_EQ, gain_3, "Gain 3", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_EQ, width_3, "Width 3", RR_INT, RR_EQ_WIDTH, NULL),
};
_Static_assert(sizeof kEq / sizeof kEq[0] == GM2_EQ_KNOB_COUNT,
               "every eq setup knob is one catalog knob");

static const rr_param kGate[] = {
    GM2_KNOB(GM2_GATE, mode, "Mode", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_GATE, threshold, "Threshold", RR_INT, RR_GATE_THRESHOLD, NULL),
    GM2_KNOB(GM2_GATE, damping, "Damping", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_GATE, release, "Release", RR_INT, RR_DECIBELS_PER_SECOND, NULL),
};
_Static_assert(sizeof kGate / sizeof kGate[0] == GM2_GATE_KNOB_COUNT,
               "every gate setup knob is one catalog knob");

static const rr_param kWahWah[] = {
    GM2_KNOB(GM2_WAHWAH, sweep, "Sweep", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_WAHWAH, range, "Range", RR_CHOICE, RR_PLAIN, &kLowHigh),
    GM2_FIXED_KNOB(GM2_WAHWAH, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_WAHWAH, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kWahWah / sizeof kWahWah[0] == GM2_WAHWAH_KNOB_COUNT,
               "every wahwah setup knob is one catalog knob");

static const rr_param kTouchWah[] = {
    GM2_KNOB(GM2_TOUCHWAH, sense, "Sense", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_TOUCHWAH, response, "Response", RR_CHOICE, RR_PLAIN, &kResponse),
    GM2_KNOB(GM2_TOUCHWAH, range, "Range", RR_CHOICE, RR_PLAIN, &kLowHigh),
    GM2_FIXED_KNOB(GM2_TOUCHWAH, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_TOUCHWAH, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTouchWah / sizeof kTouchWah[0] == GM2_TOUCHWAH_KNOB_COUNT,
               "every touchwah setup knob is one catalog knob");

static const rr_param kAutoWah[] = {
    GM2_KNOB(GM2_AUTOWAH, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_AUTOWAH, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_AUTOWAH, shape, "Shape", RR_CHOICE, RR_PLAIN, &kTriangleSine),
    GM2_KNOB(GM2_AUTOWAH, range, "Range", RR_CHOICE, RR_PLAIN, &kLowHigh),
    GM2_FIXED_KNOB(GM2_AUTOWAH, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_AUTOWAH, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kAutoWah / sizeof kAutoWah[0] == GM2_AUTOWAH_KNOB_COUNT,
               "every autowah setup knob is one catalog knob");

static const rr_param kResFilter[] = {
    GM2_KNOB(GM2_RESFILTER, style, "Style", RR_CHOICE, RR_PLAIN, &kStyle),
    GM2_KNOB(GM2_RESFILTER, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_RESFILTER, resonance, "Resonance", RR_INT, RR_PERCENT, NULL),
    GM2_FIXED_KNOB(GM2_RESFILTER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_RESFILTER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kResFilter / sizeof kResFilter[0] == GM2_RESFILTER_KNOB_COUNT,
               "every resfilter setup knob is one catalog knob");

static const rr_param kTouchRes[] = {
    GM2_KNOB(GM2_TOUCHRES, style, "Style", RR_CHOICE, RR_PLAIN, &kStyle),
    GM2_KNOB(GM2_TOUCHRES, sense, "Sense", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_TOUCHRES, response, "Response", RR_CHOICE, RR_PLAIN, &kResponse),
    GM2_KNOB(GM2_TOUCHRES, freq_max, "Freq Max", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_TOUCHRES, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_TOUCHRES, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTouchRes / sizeof kTouchRes[0] == GM2_TOUCHRES_KNOB_COUNT,
               "every touchres setup knob is one catalog knob");

static const rr_param kTremolo[] = {
    GM2_KNOB(GM2_TREMOLO, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_TREMOLO, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TREMOLO, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_TREMOLO, type, "Type", RR_CHOICE, RR_PLAIN, &kSoftHard),
    GM2_KNOB(GM2_TREMOLO, pulse_width, "Pulse Width", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TREMOLO, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_TREMOLO, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTremolo / sizeof kTremolo[0] == GM2_TREMOLO_KNOB_COUNT,
               "every tremolo setup knob is one catalog knob");

static const rr_param kPanner[] = {
    GM2_KNOB(GM2_PANNER, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_PANNER, width, "Width", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_PANNER, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_FIXED_KNOB(GM2_PANNER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kPanner / sizeof kPanner[0] == GM2_PANNER_KNOB_COUNT,
               "every panner setup knob is one catalog knob");

static const rr_param kComp[] = {
    GM2_KNOB(GM2_COMP, threshold, "Threshold", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_COMP, ratio, "Ratio", RR_CHOICE, RR_PLAIN, &kCompRatio),
    GM2_KNOB(GM2_COMP, attack, "Attack", RR_CHOICE, RR_PLAIN, &kCompAttack),
    GM2_KNOB(GM2_COMP, release, "Release", RR_CHOICE, RR_PLAIN, &kCompRelease),
    GM2_KNOB(GM2_COMP, gain, "Gain", RR_INT, RR_DECIBELS, NULL),
};
_Static_assert(sizeof kComp / sizeof kComp[0] == GM2_COMP_KNOB_COUNT,
               "every comp setup knob is one catalog knob");

static const rr_param kDetune[] = {
    GM2_KNOB(GM2_DETUNE, voice_l, "Voice L", RR_INT, RR_CENTS, NULL),
    GM2_KNOB(GM2_DETUNE, voice_r, "Voice R", RR_INT, RR_CENTS, NULL),
    GM2_KNOB(GM2_DETUNE, delay_l, "Delay L", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_DETUNE, delay_r, "Delay R", RR_INT, RR_MILLISECONDS, NULL),
    GM2_FIXED_KNOB(GM2_DETUNE, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_DETUNE, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kDetune / sizeof kDetune[0] == GM2_DETUNE_KNOB_COUNT,
               "every detune setup knob is one catalog knob");

static const rr_param kWhammy[] = {
    GM2_KNOB(GM2_WHAMMY, pitch, "Pitch", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_WHAMMY, direction, "Direction", RR_CHOICE, RR_PLAIN, &kDownUp),
    GM2_KNOB(GM2_WHAMMY, range, "Range", RR_CHOICE, RR_PLAIN, &kOctaveRange),
    GM2_FIXED_KNOB(GM2_WHAMMY, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kWhammy / sizeof kWhammy[0] == GM2_WHAMMY_KNOB_COUNT,
               "every whammy setup knob is one catalog knob");

static const rr_param kOctaver[] = {
    GM2_KNOB(GM2_OCTAVER, direction, "Direction", RR_CHOICE, RR_PLAIN, &kDownUp),
    GM2_KNOB(GM2_OCTAVER, range, "Range", RR_CHOICE, RR_PLAIN, &kOctaveRange),
    GM2_FIXED_KNOB(GM2_OCTAVER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_OCTAVER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kOctaver / sizeof kOctaver[0] == GM2_OCTAVER_KNOB_COUNT,
               "every octaver setup knob is one catalog knob");

static const rr_param kPitch[] = {
    GM2_KNOB(GM2_PITCH, voice_1, "Voice 1", RR_INT, RR_CENTS, NULL),
    GM2_KNOB(GM2_PITCH, voice_2, "Voice 2", RR_INT, RR_CENTS, NULL),
    GM2_KNOB(GM2_PITCH, pan_1, "Pan 1", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_PITCH, pan_2, "Pan 2", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_PITCH, delay_1, "Delay 1", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_PITCH, delay_2, "Delay 2", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_PITCH, feedback_1, "Feedback 1", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_PITCH, feedback_2, "Feedback 2", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_PITCH, level_1, "Level 1", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_PITCH, level_2, "Level 2", RR_INT, RR_DECIBELS, NULL),
    GM2_FIXED_KNOB(GM2_PITCH, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_PITCH, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kPitch / sizeof kPitch[0] == GM2_PITCH_KNOB_COUNT,
               "every pitch setup knob is one catalog knob");

static const rr_param kIPitch[] = {
    GM2_KNOB(GM2_IPITCH, voice_1, "Voice 1", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_IPITCH, voice_2, "Voice 2", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_IPITCH, pan_1, "Pan 1", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_IPITCH, pan_2, "Pan 2", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_IPITCH, delay_1, "Delay 1", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_IPITCH, delay_2, "Delay 2", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_IPITCH, key, "Key", RR_CHOICE, RR_PLAIN, &kKey),
    GM2_KNOB(GM2_IPITCH, scale, "Scale", RR_CHOICE, RR_PLAIN, &kScale),
    GM2_KNOB(GM2_IPITCH, level_1, "Level 1", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_IPITCH, level_2, "Level 2", RR_INT, RR_DECIBELS, NULL),
    GM2_FIXED_KNOB(GM2_IPITCH, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_IPITCH, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kIPitch / sizeof kIPitch[0] == GM2_IPITCH_KNOB_COUNT,
               "every ipitch setup knob is one catalog knob");

static const rr_param kCChorus[] = {
    GM2_KNOB(GM2_CCHORUS, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_CCHORUS, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_CCHORUS, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_CCHORUS, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_CCHORUS, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_CCHORUS, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kCChorus / sizeof kCChorus[0] == GM2_CCHORUS_KNOB_COUNT,
               "every cchorus setup knob is one catalog knob");

static const rr_param kAChorus[] = {
    GM2_KNOB(GM2_ACHORUS, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_ACHORUS, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_ACHORUS, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_ACHORUS, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_ACHORUS, delay, "Delay", RR_INT, RR_ADV_DELAY_MS, NULL),
    GM2_KNOB(GM2_ACHORUS, golden_ratio, "Golden Ratio", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_KNOB(GM2_ACHORUS, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_ACHORUS, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_ACHORUS, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kAChorus / sizeof kAChorus[0] == GM2_ACHORUS_KNOB_COUNT,
               "every achorus setup knob is one catalog knob");

static const rr_param kTriChorus[] = {
    GM2_KNOB(GM2_TRICHORUS, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_TRICHORUS, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TRICHORUS, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_TRICHORUS, width, "Width", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TRICHORUS, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_TRICHORUS, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_TRICHORUS, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTriChorus / sizeof kTriChorus[0] == GM2_TRICHORUS_KNOB_COUNT,
               "every trichorus setup knob is one catalog knob");

static const rr_param kTriChorusAsym[] = {
    GM2_KNOB(GM2_TRICHORUS_ASYM, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_TRICHORUS_ASYM, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TRICHORUS_ASYM, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_TRICHORUS_ASYM, width, "Width", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TRICHORUS_ASYM, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_TRICHORUS_ASYM, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_TRICHORUS_ASYM, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTriChorusAsym / sizeof kTriChorusAsym[0] == GM2_TRICHORUS_ASYM_KNOB_COUNT,
               "every trichorus_asym setup knob is one catalog knob");

static const rr_param kCFlanger[] = {
    GM2_KNOB(GM2_CFLANGER, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_CFLANGER, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_CFLANGER, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_CFLANGER, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_CFLANGER, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_CFLANGER, fb_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_CFLANGER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_CFLANGER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kCFlanger / sizeof kCFlanger[0] == GM2_CFLANGER_KNOB_COUNT,
               "every cflanger setup knob is one catalog knob");

static const rr_param kAFlanger[] = {
    GM2_KNOB(GM2_AFLANGER, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_AFLANGER, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_AFLANGER, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_AFLANGER, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_AFLANGER, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_AFLANGER, fb_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_AFLANGER, delay, "Delay", RR_INT, RR_ADV_DELAY_MS, NULL),
    GM2_KNOB(GM2_AFLANGER, golden_ratio, "Golden Ratio", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_KNOB(GM2_AFLANGER, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_AFLANGER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_AFLANGER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kAFlanger / sizeof kAFlanger[0] == GM2_AFLANGER_KNOB_COUNT,
               "every aflanger setup knob is one catalog knob");

static const rr_param kTzFlangerNeg[] = {
    GM2_KNOB(GM2_TZFLANGER_NEG, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_TZFLANGER_NEG, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TZFLANGER_NEG, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_TZFLANGER_NEG, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TZFLANGER_NEG, fb_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_TZFLANGER_NEG, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTzFlangerNeg / sizeof kTzFlangerNeg[0] == GM2_TZFLANGER_NEG_KNOB_COUNT,
               "every tzflanger_neg setup knob is one catalog knob");

static const rr_param kTzFlangerPos[] = {
    GM2_KNOB(GM2_TZFLANGER_POS, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_TZFLANGER_POS, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TZFLANGER_POS, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_TZFLANGER_POS, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_TZFLANGER_POS, fb_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_TZFLANGER_POS, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kTzFlangerPos / sizeof kTzFlangerPos[0] == GM2_TZFLANGER_POS_KNOB_COUNT,
               "every tzflanger_pos setup knob is one catalog knob");

static const rr_param kVibrato[] = {
    GM2_KNOB(GM2_VIBRATO, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_VIBRATO, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_VIBRATO, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_VIBRATO, hi_cut, "Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_VIBRATO, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kVibrato / sizeof kVibrato[0] == GM2_VIBRATO_KNOB_COUNT,
               "every vibrato setup knob is one catalog knob");

static const rr_param kVintPhaser[] = {
    GM2_KNOB(GM2_VINTPHASER, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_VINTPHASER, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_VINTPHASER, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_VINTPHASER, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_VINTPHASER, range, "Range", RR_CHOICE, RR_PLAIN, &kLowHigh),
    GM2_KNOB(GM2_VINTPHASER, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_VINTPHASER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_VINTPHASER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kVintPhaser / sizeof kVintPhaser[0] == GM2_VINTPHASER_KNOB_COUNT,
               "every vintphaser setup knob is one catalog knob");

static const rr_param kSmoothPhaser[] = {
    GM2_KNOB(GM2_SMOOTHPHASER, speed, "Speed", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_SMOOTHPHASER, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_SMOOTHPHASER, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_SMOOTHPHASER, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_SMOOTHPHASER, range, "Range", RR_CHOICE, RR_PLAIN, &kLowHigh),
    GM2_KNOB(GM2_SMOOTHPHASER, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_FIXED_KNOB(GM2_SMOOTHPHASER, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_SMOOTHPHASER, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kSmoothPhaser / sizeof kSmoothPhaser[0] == GM2_SMOOTHPHASER_KNOB_COUNT,
               "every smoothphaser setup knob is one catalog knob");

static const rr_param kVintUnivibe[] = {
    GM2_KNOB(GM2_VINTUNIVIBE, speed_1, "Speed 1", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_VINTUNIVIBE, speed_2, "Speed 2", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_VINTUNIVIBE, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_VINTUNIVIBE, tempo_1, "Tempo 1", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_VINTUNIVIBE, tempo_2, "Tempo 2", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_VINTUNIVIBE, attack, "Attack", RR_INT, RR_UNIVIBE_SECONDS, NULL),
    GM2_KNOB(GM2_VINTUNIVIBE, release, "Release", RR_INT, RR_UNIVIBE_SECONDS, NULL),
    GM2_KNOB(GM2_VINTUNIVIBE, select, "Select", RR_CHOICE, RR_PLAIN, &kUnivibeSelect),
    GM2_KNOB(GM2_VINTUNIVIBE, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_KNOB(GM2_VINTUNIVIBE, mix, "Phase Mix", RR_INT, RR_PERCENT, NULL),
    GM2_FIXED_KNOB(GM2_VINTUNIVIBE, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kVintUnivibe / sizeof kVintUnivibe[0] == GM2_VINTUNIVIBE_KNOB_COUNT,
               "every vintunivibe setup knob is one catalog knob");

static const rr_param kModUnivibe[] = {
    GM2_KNOB(GM2_MODUNIVIBE, speed_1, "Speed 1", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_MODUNIVIBE, speed_2, "Speed 2", RR_INT, RR_SPEED, NULL),
    GM2_KNOB(GM2_MODUNIVIBE, depth, "Depth", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_MODUNIVIBE, tempo_1, "Tempo 1", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_MODUNIVIBE, tempo_2, "Tempo 2", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_MODUNIVIBE, attack, "Attack", RR_INT, RR_UNIVIBE_SECONDS, NULL),
    GM2_KNOB(GM2_MODUNIVIBE, release, "Release", RR_INT, RR_UNIVIBE_SECONDS, NULL),
    GM2_KNOB(GM2_MODUNIVIBE, select, "Select", RR_CHOICE, RR_PLAIN, &kUnivibeSelect),
    GM2_KNOB(GM2_MODUNIVIBE, phase_reverse, "Phase Reverse", RR_CHOICE, RR_PLAIN, &kOffOn),
    GM2_KNOB(GM2_MODUNIVIBE, mix, "Phase Mix", RR_INT, RR_PERCENT, NULL),
    GM2_FIXED_KNOB(GM2_MODUNIVIBE, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kModUnivibe / sizeof kModUnivibe[0] == GM2_MODUNIVIBE_KNOB_COUNT,
               "every modunivibe setup knob is one catalog knob");

static const rr_param kPingPong[] = {
    GM2_KNOB(GM2_PINGPONG, delay, "Delay", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_PINGPONG, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_PINGPONG, width, "Width", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_PINGPONG, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_PINGPONG, fb_hi_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_PINGPONG, fb_lo_cut, "Feedback Lo-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_PINGPONG, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_PINGPONG, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kPingPong / sizeof kPingPong[0] == GM2_PINGPONG_KNOB_COUNT,
               "every pingpong setup knob is one catalog knob");

static const rr_param kDynDelay[] = {
    GM2_KNOB(GM2_DYNDELAY, delay, "Delay", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_DYNDELAY, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_DYNDELAY, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_DYNDELAY, fb_hi_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_DYNDELAY, fb_lo_cut, "Feedback Lo-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_DYNDELAY, offset, "Offset", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_DYNDELAY, sense, "Sense", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_DYNDELAY, damp, "Damp", RR_INT, RR_DECIBELS, NULL),
    GM2_KNOB(GM2_DYNDELAY, release, "Release", RR_CHOICE, RR_PLAIN, &kDynRelease),
    GM2_FIXED_KNOB(GM2_DYNDELAY, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_DYNDELAY, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kDynDelay / sizeof kDynDelay[0] == GM2_DYNDELAY_KNOB_COUNT,
               "every dyndelay setup knob is one catalog knob");

static const rr_param kDualDelay[] = {
    GM2_KNOB(GM2_DUALDELAY, delay_1, "Delay 1", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_DUALDELAY, delay_2, "Delay 2", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_DUALDELAY, tempo_1, "Tempo 1", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_DUALDELAY, tempo_2, "Tempo 2", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_DUALDELAY, feedback_1, "Feedback 1", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_DUALDELAY, feedback_2, "Feedback 2", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_DUALDELAY, fb_hi_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_DUALDELAY, fb_lo_cut, "Feedback Lo-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_DUALDELAY, pan_1, "Pan 1", RR_INT, RR_PLAIN, NULL),
    GM2_KNOB(GM2_DUALDELAY, pan_2, "Pan 2", RR_INT, RR_PLAIN, NULL),
    GM2_FIXED_KNOB(GM2_DUALDELAY, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_DUALDELAY, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kDualDelay / sizeof kDualDelay[0] == GM2_DUALDELAY_KNOB_COUNT,
               "every dualdelay setup knob is one catalog knob");

static const rr_param kRevDelay[] = {
    GM2_KNOB(GM2_REVDELAY, delay, "Delay", RR_INT, RR_MILLISECONDS, NULL),
    GM2_KNOB(GM2_REVDELAY, tempo, "Tempo", RR_CHOICE, RR_PLAIN, &kTempo),
    GM2_KNOB(GM2_REVDELAY, feedback, "Feedback", RR_INT, RR_PERCENT, NULL),
    GM2_KNOB(GM2_REVDELAY, fb_hi_cut, "Feedback Hi-Cut", RR_INT, RR_CUT, NULL),
    GM2_KNOB(GM2_REVDELAY, fb_lo_cut, "Feedback Lo-Cut", RR_INT, RR_CUT, NULL),
    GM2_FIXED_KNOB(GM2_REVDELAY, mix, "Mix", RR_INT, RR_PERCENT, NULL, 100),
    GM2_FIXED_KNOB(GM2_REVDELAY, out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 0),
};
_Static_assert(sizeof kRevDelay / sizeof kRevDelay[0] == GM2_REVDELAY_KNOB_COUNT,
               "every revdelay setup knob is one catalog knob");

#define GM2_REVERB_KNOBS(P)                                                                        \
  P(decay, "Decay", RR_INT, RR_REVERB_DECAY, NULL, 0, 0),                                          \
      P(pre_delay, "Pre-Delay", RR_INT, RR_MILLISECONDS, NULL, 0, 0),                              \
      P(shape, "Shape", RR_CHOICE, RR_PLAIN, &kReverbShape, 0, 0),                                 \
      P(size, "Size", RR_CHOICE, RR_PLAIN, &kReverbSize, 0, 0),                                    \
      P(hi_color, "Hi Color", RR_CHOICE, RR_PLAIN, &kHiColor, 0, 0),                               \
      P(hi_factor, "Hi Factor", RR_INT, RR_PLAIN, NULL, 0, 0),                                     \
      P(lo_color, "Lo Color", RR_CHOICE, RR_PLAIN, &kLoColor, 0, 0),                               \
      P(lo_factor, "Lo Factor", RR_INT, RR_PLAIN, NULL, 0, 0),                                     \
      P(room_level, "Room Level", RR_INT, RR_DECIBELS, NULL, 0, 0),                                \
      P(reverb_level, "Reverb Level", RR_INT, RR_DECIBELS, NULL, 0, 0),                            \
      P(diffuse, "Diffuse", RR_INT, RR_PLAIN, NULL, 0, 0),                                         \
      P(mix, "Mix", RR_INT, RR_PERCENT, NULL, 1, 100),                                             \
      P(out_level, "Out Level", RR_INT, RR_DECIBELS, NULL, 1, 0),

#define GM2_REV_SPRING(fieldName, displayName, kindValue, unitValue, choicesPtr, fixedFlag,        \
                       fixedRawValue)                                                              \
  GM2_REVERB_PARAM(fieldName, displayName, GM2_REVERB_##fieldName##_MIN,                           \
                   GM2_REVERB_##fieldName##_MAX, GM2_REVERB, kindValue, unitValue, choicesPtr,     \
                   fixedFlag, fixedRawValue)
static const rr_param kReverbSpring[] = {GM2_REVERB_KNOBS(GM2_REV_SPRING)};
_Static_assert(sizeof kReverbSpring / sizeof kReverbSpring[0] == GM2_REVERB_KNOB_COUNT,
               "every reverb setup knob is one catalog knob");
#undef GM2_REV_SPRING

#define GM2_REV_HALL(fieldName, displayName, kindValue, unitValue, choicesPtr, fixedFlag,          \
                     fixedRawValue)                                                                \
  GM2_REVERB_PARAM(fieldName, displayName, GM2_REVERB_##fieldName##_MIN,                           \
                   GM2_REVERB_##fieldName##_MAX, GM2_REVERB_hall, kindValue, unitValue,            \
                   choicesPtr, fixedFlag, fixedRawValue)
static const rr_param kReverbHall[] = {GM2_REVERB_KNOBS(GM2_REV_HALL)};
_Static_assert(sizeof kReverbHall / sizeof kReverbHall[0] == GM2_REVERB_KNOB_COUNT,
               "every reverb setup knob is one catalog knob");
#undef GM2_REV_HALL

#define GM2_REV_ROOM(fieldName, displayName, kindValue, unitValue, choicesPtr, fixedFlag,          \
                     fixedRawValue)                                                                \
  GM2_REVERB_PARAM(fieldName, displayName, GM2_REVERB_##fieldName##_MIN,                           \
                   GM2_REVERB_##fieldName##_MAX, GM2_REVERB_room, kindValue, unitValue,            \
                   choicesPtr, fixedFlag, fixedRawValue)
static const rr_param kReverbRoom[] = {GM2_REVERB_KNOBS(GM2_REV_ROOM)};
_Static_assert(sizeof kReverbRoom / sizeof kReverbRoom[0] == GM2_REVERB_KNOB_COUNT,
               "every reverb setup knob is one catalog knob");
#undef GM2_REV_ROOM

#define GM2_REV_PLATE(fieldName, displayName, kindValue, unitValue, choicesPtr, fixedFlag,         \
                      fixedRawValue)                                                               \
  GM2_REVERB_PARAM(fieldName, displayName, GM2_REVERB_##fieldName##_MIN,                           \
                   GM2_REVERB_##fieldName##_MAX, GM2_REVERB_plate, kindValue, unitValue,           \
                   choicesPtr, fixedFlag, fixedRawValue)
static const rr_param kReverbPlate[] = {GM2_REVERB_KNOBS(GM2_REV_PLATE)};
_Static_assert(sizeof kReverbPlate / sizeof kReverbPlate[0] == GM2_REVERB_KNOB_COUNT,
               "every reverb setup knob is one catalog knob");
#undef GM2_REV_PLATE

static unsigned rate_cost(unsigned host, unsigned rate) {
  unsigned a = host, b = rate;
  while (b) {
    unsigned r = a % b;
    a = b;
    b = r;
  }
  return (host + rate) / a;
}

static double device_rate(double host_rate) {
  if (!(host_rate > 0 && host_rate <= 100000000))
    return 48000;
  unsigned host = (unsigned)llround(host_rate);
  for (unsigned factor = 1; factor <= 64; factor *= 2) {
    if (host == 44100 * factor)
      return 44100;
    if (host == 48000 * factor)
      return 48000;
  }
  return rate_cost(host, 44100) < rate_cost(host, 48000) ? 44100 : 48000;
}

#define RR_BEAT_CLOCK 1
#include "rr_engine.inc"

#define CONFIGURE(module, hz, controls, cfg)                                                       \
  gm2_context context;                                                                             \
  if (gm2_context_init(&context, hz) != 0)                                                         \
    return 0;                                                                                      \
  if (module##_setup_config(&context, &controls, &cfg) != 0)                                       \
  return 0

RR_ENGINE(gm2_eq, gm2_eq_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_gate, gm2_gate_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_wahwah, gm2_wahwah_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_touchwah, gm2_touchwah_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_autowah, gm2_autowah_setup_raw, CONFIGURE, 1, 1, 0.0, 1.0);
RR_ENGINE(gm2_resfilter, gm2_resfilter_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_touchres, gm2_touchres_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_tremolo, gm2_tremolo_setup_raw, CONFIGURE, 1, 1, 1.5, 0.015);
RR_ENGINE(gm2_panner, gm2_panner_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_comp, gm2_comp_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_detune, gm2_detune_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_whammy, gm2_whammy_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_octaver, gm2_octaver_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_pitch, gm2_pitch_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_ipitch, gm2_ipitch_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(gm2_cchorus, gm2_cchorus_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_achorus, gm2_achorus_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_trichorus, gm2_trichorus_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_trichorus_asym, gm2_trichorus_asym_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_cflanger, gm2_cflanger_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_aflanger, gm2_aflanger_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_tzflanger_neg, gm2_tzflanger_neg_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_tzflanger_pos, gm2_tzflanger_pos_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_vibrato, gm2_vibrato_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_vintphaser, gm2_vintphaser_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_smoothphaser, gm2_smoothphaser_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_vintunivibe, gm2_vintunivibe_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_modunivibe, gm2_modunivibe_setup_raw, CONFIGURE, 1, 1, 0.0, 0.1);
RR_ENGINE(gm2_pingpong, gm2_pingpong_setup_raw, CONFIGURE, 1, 0, 0.0, 0.1);
RR_ENGINE(gm2_dyndelay, gm2_dyndelay_setup_raw, CONFIGURE, 1, 0, 0.0, 0.1);
RR_ENGINE(gm2_dualdelay, gm2_dualdelay_setup_raw, CONFIGURE, 1, 0, 0.0, 0.1);
RR_ENGINE(gm2_revdelay, gm2_revdelay_setup_raw, CONFIGURE, 1, 0, 0.0, 0.1);
RR_ENGINE(gm2_reverb, gm2_reverb_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);

#define GM2_EFFECT(...) GM2_TIMED_EFFECT(0, __VA_ARGS__)
#define GM2_TIMED_EFFECT(frames, module, effectKey, effectName, effectFamily, tablePtr,            \
                         knobsCount)                                                               \
  {                                                                                                \
      .engine = &rr_gm2_##module##_engine,                                                         \
      .key = (effectKey),                                                                          \
      .name = (effectName),                                                                        \
      .family = (effectFamily),                                                                    \
      .knobs = (tablePtr),                                                                         \
      .knobCount = (knobsCount),                                                                   \
      .pages = NULL,                                                                               \
      .pageCount = 0,                                                                              \
      .deviceLatency = {frames, frames},                                                           \
      .bpmKnob = -1,                                                                               \
  }

static const rr_effect kEffects[] = {
    GM2_EFFECT(eq, "eq", "Three-Band EQ", RR_FAMILY_EQ, kEq, GM2_EQ_KNOB_COUNT),
    GM2_EFFECT(gate, "gate", "Noise Gate", RR_FAMILY_DYNAMICS, kGate, GM2_GATE_KNOB_COUNT),
    GM2_EFFECT(wahwah, "wahwah", "Wah-Wah", RR_FAMILY_EQ, kWahWah, GM2_WAHWAH_KNOB_COUNT),
    GM2_EFFECT(touchwah, "touchwah", "Touch Wah", RR_FAMILY_EQ, kTouchWah, GM2_TOUCHWAH_KNOB_COUNT),
    GM2_EFFECT(autowah, "autowah", "Auto Wah", RR_FAMILY_EQ, kAutoWah, GM2_AUTOWAH_KNOB_COUNT),
    GM2_EFFECT(resfilter, "resfilter", "Resonance Filter", RR_FAMILY_EQ, kResFilter,
               GM2_RESFILTER_KNOB_COUNT),
    GM2_EFFECT(touchres, "touchres", "Touch Resonance Filter", RR_FAMILY_EQ, kTouchRes,
               GM2_TOUCHRES_KNOB_COUNT),
    GM2_EFFECT(tremolo, "tremolo", "Tremolo", RR_FAMILY_MODULATION, kTremolo,
               GM2_TREMOLO_KNOB_COUNT),
    GM2_EFFECT(panner, "panner", "Panner", RR_FAMILY_MODULATION, kPanner, GM2_PANNER_KNOB_COUNT),
    GM2_EFFECT(comp, "comp", "Compressor", RR_FAMILY_DYNAMICS, kComp, GM2_COMP_KNOB_COUNT),
    GM2_EFFECT(detune, "detune", "Detune", RR_FAMILY_PITCH, kDetune, GM2_DETUNE_KNOB_COUNT),
    GM2_TIMED_EFFECT(GM2_PITCH_FIXED_FRAMES, whammy, "whammy", "Whammy", RR_FAMILY_PITCH, kWhammy,
                     GM2_WHAMMY_KNOB_COUNT),
    GM2_TIMED_EFFECT(GM2_PITCH_FIXED_FRAMES, octaver, "octaver", "Octaver", RR_FAMILY_PITCH,
                     kOctaver, GM2_OCTAVER_KNOB_COUNT),
    GM2_EFFECT(pitch, "pitch", "Pitch Shifter", RR_FAMILY_PITCH, kPitch, GM2_PITCH_KNOB_COUNT),
    GM2_EFFECT(ipitch, "ipitch", "Intelligent Pitch Shifter", RR_FAMILY_PITCH, kIPitch,
               GM2_IPITCH_KNOB_COUNT),
    GM2_EFFECT(cchorus, "cchorus", "Classic Chorus", RR_FAMILY_MODULATION, kCChorus,
               GM2_CCHORUS_KNOB_COUNT),
    GM2_EFFECT(achorus, "achorus", "Advanced Chorus", RR_FAMILY_MODULATION, kAChorus,
               GM2_ACHORUS_KNOB_COUNT),
    GM2_EFFECT(trichorus, "trichorus", "Tri-Chorus", RR_FAMILY_MODULATION, kTriChorus,
               GM2_TRICHORUS_KNOB_COUNT),
    GM2_EFFECT(trichorus_asym, "trichorus_asym", "Tri-Chorus Asymmetric", RR_FAMILY_MODULATION,
               kTriChorusAsym, GM2_TRICHORUS_ASYM_KNOB_COUNT),
    GM2_EFFECT(cflanger, "cflanger", "Classic Flanger", RR_FAMILY_MODULATION, kCFlanger,
               GM2_CFLANGER_KNOB_COUNT),
    GM2_EFFECT(aflanger, "aflanger", "Advanced Flanger", RR_FAMILY_MODULATION, kAFlanger,
               GM2_AFLANGER_KNOB_COUNT),
    GM2_EFFECT(tzflanger_neg, "tzflanger_neg", "Through-Zero Flanger Negative",
               RR_FAMILY_MODULATION, kTzFlangerNeg, GM2_TZFLANGER_NEG_KNOB_COUNT),
    GM2_EFFECT(tzflanger_pos, "tzflanger_pos", "Through-Zero Flanger Positive",
               RR_FAMILY_MODULATION, kTzFlangerPos, GM2_TZFLANGER_POS_KNOB_COUNT),
    GM2_EFFECT(vibrato, "vibrato", "Vibrato", RR_FAMILY_MODULATION, kVibrato,
               GM2_VIBRATO_KNOB_COUNT),
    GM2_EFFECT(vintphaser, "vintphaser", "Vintage Phaser", RR_FAMILY_MODULATION, kVintPhaser,
               GM2_VINTPHASER_KNOB_COUNT),
    GM2_EFFECT(smoothphaser, "smoothphaser", "Smooth Phaser", RR_FAMILY_MODULATION, kSmoothPhaser,
               GM2_SMOOTHPHASER_KNOB_COUNT),
    GM2_EFFECT(vintunivibe, "vintunivibe", "Vintage Univibe", RR_FAMILY_MODULATION, kVintUnivibe,
               GM2_VINTUNIVIBE_KNOB_COUNT),
    GM2_EFFECT(modunivibe, "modunivibe", "Modern Univibe", RR_FAMILY_MODULATION, kModUnivibe,
               GM2_MODUNIVIBE_KNOB_COUNT),
    GM2_EFFECT(pingpong, "pingpong", "Ping Pong Delay", RR_FAMILY_DELAY, kPingPong,
               GM2_PINGPONG_KNOB_COUNT),
    GM2_EFFECT(dyndelay, "dyndelay", "Dynamic Delay", RR_FAMILY_DELAY, kDynDelay,
               GM2_DYNDELAY_KNOB_COUNT),
    GM2_EFFECT(dualdelay, "dualdelay", "Dual Delay", RR_FAMILY_DELAY, kDualDelay,
               GM2_DUALDELAY_KNOB_COUNT),
    GM2_EFFECT(revdelay, "revdelay", "Reverse Delay", RR_FAMILY_DELAY, kRevDelay,
               GM2_REVDELAY_KNOB_COUNT),
    GM2_EFFECT(reverb, "reverb_spring", "Spring Reverb", RR_FAMILY_REVERB, kReverbSpring,
               GM2_REVERB_KNOB_COUNT),
    GM2_EFFECT(reverb, "reverb_hall", "Hall Reverb", RR_FAMILY_REVERB, kReverbHall,
               GM2_REVERB_KNOB_COUNT),
    GM2_EFFECT(reverb, "reverb_room", "Room Reverb", RR_FAMILY_REVERB, kReverbRoom,
               GM2_REVERB_KNOB_COUNT),
    GM2_EFFECT(reverb, "reverb_plate", "Plate Reverb", RR_FAMILY_REVERB, kReverbPlate,
               GM2_REVERB_KNOB_COUNT),
};

#undef GM2_EFFECT
#undef GM2_TIMED_EFFECT

enum { GM2_EFFECT_COUNT = (int)(sizeof kEffects / sizeof kEffects[0]) };

static enum rr_role param_role(const rr_param *p) {
  if (p->choices == &kCompAttack || p->choices == &kCompRelease || p->choices == &kDynRelease)
    return RR_TIME_CHOICE;
  if (p->choices == &kTempo)
    return RR_DIVISION;
  if (p->unit == RR_SPEED || p == kPingPong || p == kDynDelay || p == kRevDelay ||
      p == kDualDelay || p == kDualDelay + 1)
    return RR_TEMPO_TARGET;
  return RR_NORMAL;
}

static int device_tempo(int effect, int knob, const int *values, unsigned sample_rate,
                        double beat_ms, rr_tempo *result) {
  if (!values || !result || effect < 0 || effect >= device.effectCount)
    return 0;
  const rr_effect *e = &device.effects[effect];
  if (knob < 0 || knob >= e->knobCount || param_role(&e->knobs[knob]) != RR_DIVISION)
    return 0;
  gm2_context context = {sample_rate};
  gm2_tempo_result entries[2] = {0};
  unsigned count = 0;
  unsigned entry = strcmp(e->knobs[knob].field, "tempo_2") == 0 ? 1u : 0u;
  int rate = 1;
#define REPORT(module, is_rate, selected)                                                          \
  if (strcmp(e->key, #module) == 0) {                                                              \
    gm2_##module##_setup_raw raw = {0};                                                            \
    rr_fill(e, values, &raw, sizeof raw);                                                          \
    raw.beat_ms = beat_ms;                                                                         \
    if (!(selected))                                                                               \
      return 0;                                                                                    \
    rate = (is_rate);                                                                              \
    count = gm2_##module##_tempo(&context, &raw, entries);                                         \
  }
  REPORT(pingpong, 0, 1)
  REPORT(dualdelay, 0, 1)
  REPORT(dyndelay, 0, 1)
  REPORT(revdelay, 0, 1)
  REPORT(tremolo, 1, 1)
  REPORT(panner, 1, 1)
  REPORT(autowah, 1, 1)
  REPORT(cchorus, 1, 1)
  REPORT(achorus, 1, 1)
  REPORT(trichorus, 1, 1)
  REPORT(trichorus_asym, 1, 1)
  REPORT(cflanger, 1, 1)
  REPORT(aflanger, 1, 1)
  REPORT(tzflanger_neg, 1, 1)
  REPORT(tzflanger_pos, 1, 1)
  REPORT(vibrato, 1, 1)
  REPORT(vintphaser, 1, 1)
  REPORT(smoothphaser, 1, 1)
  REPORT(vintunivibe, 1, (raw.select != 0) == (entry != 0))
  REPORT(modunivibe, 1, (raw.select != 0) == (entry != 0))
#undef REPORT
  if (count == 1)
    entry = 0;
  if (entry >= count)
    return 0;
  *result = (rr_tempo){entries[entry].value, entries[entry].limited != 0, rate};
  return 1;
}

static int device_blend(int effect, const int *values, rr_blend *out) {
  if (!rr_blend_init(&device, effect, values, out))
    return 0;
  const rr_effect *e = &device.effects[effect];
  const double angle = rr_fixed(e, values, "mix", 100) * 3.14159265358979323846 / 200.0;
  const double gain = pow(10.0, rr_fixed(e, values, "out_level", 0) / 20.0);
  out->dry = gain * cos(angle);
  out->wet = gain * sin(angle);
  /* Delays apply the wet word in both the output matrix and the level stage. */
  if (e->knobs == kPingPong || e->knobs == kDynDelay || e->knobs == kDualDelay ||
      e->knobs == kRevDelay)
    out->wet *= out->wet;
  return 1;
}

static const rr_channels *device_channels(int effect, const int *values, unsigned rate) {
  static const rr_channels mono = {RR_IN_AVERAGE,
                                   RR_OUT_STEREO,
                                   RR_CH_AUDIO,
                                   RR_CH_AUDIO,
                                   "L and R are averaged before the wet voices.",
                                   RR_STEREO_INPUT};
  static const rr_channels one = {RR_IN_AVERAGE,
                                  RR_OUT_MONO,
                                  RR_CH_AUDIO,
                                  RR_CH_AUDIO,
                                  "L and R are averaged. The same wet signal goes to both outputs.",
                                  RR_STEREO_INPUT};
  static const rr_channels tank = {RR_IN_FOLD,
                                   RR_OUT_STEREO,
                                   RR_CH_AUDIO,
                                   RR_CH_AUDIO,
                                   "A scaled sum of L and R feeds one reverb tank.",
                                   RR_STEREO_INPUT};
  static const rr_channels vibe = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The shared all-pass path uses (L + R) / 8 alongside separate L and R signals.",
      RR_STEREO_INPUT};
  static const rr_channels dynamic = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The delay averages L and R. Ducking also follows the louder input.",
      RR_STEREO_INPUT};
  static const rr_channels linked = {RR_IN_STEREO,
                                     RR_OUT_STEREO,
                                     RR_CH_AUDIO,
                                     RR_CH_AUDIO,
                                     "L and R keep their audio paths but share a level detector.",
                                     RR_STEREO_INPUT};
  static const rr_channels dual = {RR_IN_DUAL,
                                   RR_OUT_STEREO,
                                   RR_CH_AUDIO,
                                   RR_CH_AUDIO,
                                   "Each channel processes its own input.",
                                   RR_STEREO_INPUT};
  static const rr_channels stereo = {
      RR_IN_STEREO,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "L and R feed separate delay inputs. The output depends on the delay routing.",
      RR_STEREO_INPUT};
  if (effect < 0 || effect >= device.effectCount)
    return NULL;
  const rr_effect *e = &device.effects[effect];
  const char *key = e->key;
  (void)values;
  (void)rate;
  if (strcmp(key, "pitch") == 0 || strcmp(key, "ipitch") == 0 || strcmp(key, "detune") == 0 ||
      strcmp(key, "vintphaser") == 0 || strcmp(key, "smoothphaser") == 0 ||
      strcmp(key, "pingpong") == 0)
    return &mono;
  if (strcmp(key, "whammy") == 0 || strcmp(key, "octaver") == 0)
    return &one;
  if (strcmp(key, "reverb_spring") == 0 || strcmp(key, "reverb_hall") == 0 ||
      strcmp(key, "reverb_room") == 0 || strcmp(key, "reverb_plate") == 0)
    return &tank;
  if (strcmp(key, "vintunivibe") == 0 || strcmp(key, "modunivibe") == 0)
    return &vibe;
  if (strcmp(key, "dyndelay") == 0)
    return &dynamic;
  if (strcmp(key, "gate") == 0 || strcmp(key, "comp") == 0 || strcmp(key, "touchwah") == 0 ||
      strcmp(key, "touchres") == 0)
    return &linked;
  if (strcmp(key, "eq") == 0 || strcmp(key, "wahwah") == 0 || strcmp(key, "autowah") == 0 ||
      strcmp(key, "resfilter") == 0 || strcmp(key, "tremolo") == 0 || strcmp(key, "panner") == 0 ||
      strcmp(key, "vibrato") == 0 || strcmp(key, "cchorus") == 0 || strcmp(key, "achorus") == 0 ||
      strcmp(key, "trichorus") == 0 || strcmp(key, "trichorus_asym") == 0 ||
      strcmp(key, "cflanger") == 0 || strcmp(key, "aflanger") == 0 ||
      strcmp(key, "tzflanger_neg") == 0 || strcmp(key, "tzflanger_pos") == 0)
    return &dual;
  return &stereo;
}

static const rr_device device = {
    .resolutionBits = 24,
    .deviceRate = device_rate,

    .name = "G Major 2",
    .effects = kEffects,
    .effectCount = GM2_EFFECT_COUNT,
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

const rr_device *gm2_device(void) { return &device; }
