/* The TC Electronic Reverb 4000's seven effects: their knob metadata, choices,
 * pages and rate conversions. Every window, default and raw offset comes from
 * the setup headers' knob lists; the display names, units, choices and fixed
 * levels are the device's. */
#include "r4k_device.h"

#include <stddef.h>
#include <stdint.h>

#include "r4k.h"
#include "rr_device.h"

#include "r4k_dsp_math.h"
#include "r4k_swf.h"
#include "r4k_tables.h"
#include "rr_value.h"

static const rr_device device;

#define KNOB_ENUM_NAME_(prefix, key, part) prefix##_##key##_##part
#define KNOB_ENUM_NAME(prefix, key, part) KNOB_ENUM_NAME_(prefix, key, part)

#define KNOB_ENUM_ROW(prefix, rawType, key, member, minimum, maximum, def)                         \
  KNOB_ENUM_NAME(prefix, key, MIN) = (minimum), KNOB_ENUM_NAME(prefix, key, MAX) = (maximum),      \
                              KNOB_ENUM_NAME(prefix, key, DEF) = (def),                            \
                              KNOB_ENUM_NAME(prefix, key, OFFSET) =                                \
                                  (int)offsetof(rawType, member),

enum {
#define AMBIATOR_KNOB(key, member, name, minimum, maximum, def)                                    \
  KNOB_ENUM_ROW(AMBIATOR, r4k_ambiator_setup_raw, key, member, minimum, maximum, def)
  R4K_AMBIATOR_SETUP_KNOBS(AMBIATOR_KNOB)
#undef AMBIATOR_KNOB
};

enum {
#define DVR2_KNOB(key, member, name, minimum, maximum, def)                                        \
  KNOB_ENUM_ROW(DVR2, r4k_dvr2_setup_raw, key, member, minimum, maximum, def)
  R4K_DVR2_SETUP_KNOBS(DVR2_KNOB)
#undef DVR2_KNOB
};

enum {
#define NONLIN2_KNOB(key, member, name, minimum, maximum, def)                                     \
  KNOB_ENUM_ROW(NONLIN2, r4k_nonlin2_setup_raw, key, member, minimum, maximum, def)
  R4K_NONLIN2_SETUP_KNOBS(NONLIN2_KNOB)
#undef NONLIN2_KNOB
};

enum {
#define REVERB4_KNOB(key, member, name, minimum, maximum, def)                                     \
  KNOB_ENUM_ROW(REVERB4, r4k_reverb4_setup_raw, key, member, minimum, maximum, def)
  R4K_REVERB4_SETUP_KNOBS(REVERB4_KNOB)
#undef REVERB4_KNOB
};

enum {
#define VSS3_KNOB(key, member, name, minimum, maximum, def)                                        \
  KNOB_ENUM_ROW(VSS3, r4k_vss3_setup_raw, key, member, minimum, maximum, def)
  R4K_VSS3_SETUP_KNOBS(VSS3_KNOB)
#undef VSS3_KNOB
};

enum {
#define VSS4_KNOB(key, member, name, minimum, maximum, def)                                        \
  KNOB_ENUM_ROW(VSS4, r4k_vss4_setup_raw, key, member, minimum, maximum, def)
  R4K_VSS4_SETUP_KNOBS(VSS4_KNOB)
#undef VSS4_KNOB
};

enum {
#define VSS4TS_KNOB(key, member, name, minimum, maximum, def)                                      \
  KNOB_ENUM_ROW(VSS4TS, r4k_vss4ts_setup_raw, key, member, minimum, maximum, def)
  R4K_VSS4TS_SETUP_KNOBS(VSS4TS_KNOB)
#undef VSS4TS_KNOB
};

#define KNOB_COUNT_ROW(key, member, name, minimum, maximum, def) +1
enum {
  AMBIATOR_RAW_COUNT = 0 R4K_AMBIATOR_SETUP_KNOBS(KNOB_COUNT_ROW),
  DVR2_RAW_COUNT = 0 R4K_DVR2_SETUP_KNOBS(KNOB_COUNT_ROW),
  NONLIN2_RAW_COUNT = 0 R4K_NONLIN2_SETUP_KNOBS(KNOB_COUNT_ROW),
  REVERB4_RAW_COUNT = 0 R4K_REVERB4_SETUP_KNOBS(KNOB_COUNT_ROW),
  VSS3_RAW_COUNT = 0 R4K_VSS3_SETUP_KNOBS(KNOB_COUNT_ROW),
  VSS4_RAW_COUNT = 0 R4K_VSS4_SETUP_KNOBS(KNOB_COUNT_ROW),
  VSS4TS_RAW_COUNT = 0 R4K_VSS4TS_SETUP_KNOBS(KNOB_COUNT_ROW),
};
#undef KNOB_COUNT_ROW

static const char *const k_diffusion_items[] = {"Off", "Normal", "Metal", "Smooth"};
static const rr_choices k_diffusion = {.items = k_diffusion_items, .count = 4};
static const char *const k_mod_type_items[] = {"Off", "Smooth 1", "Smooth 2", "Perc",
                                               "Wow", "Vintage",  "Wild"};
static const rr_choices k_mod_type = {.items = k_mod_type_items, .count = 7};
static const char *const k_vss3_reverb_type_items[] = {"Smooth", "Natural", "Alive",
                                                       "Fast",   "Fast Wd", "Alive Wd"};
static const rr_choices k_vss3_reverb_type = {.items = k_vss3_reverb_type_items, .count = 6};
static const char *const k_early_size_items[] = {"Small", "Medium", "Large"};
static const rr_choices k_early_size = {.items = k_early_size_items, .count = 3};
static const char *const k_vss4_reverb_type_items[] = {"Natural", "Colored"};
static const rr_choices k_vss4_reverb_type = {.items = k_vss4_reverb_type_items, .count = 2};
static const char *const k_build_items[] = {"Fast", "Soft"};
static const rr_choices k_build = {.items = k_build_items, .count = 2};
static const char *const k_vss4ts_reverb_type_items[] = {
    "Natural A", "Color A", "Natural B", "Color B", "Natural C", "Color C", "Natural D", "Color D"};
static const rr_choices k_vss4ts_reverb_type = {.items = k_vss4ts_reverb_type_items, .count = 8};
static const char *const k_toggle_items[] = {"Off", "On"};
static const rr_choices k_toggle = {.items = k_toggle_items, .count = 2};
static const char *const k_dvr2_mode_items[] = {"Legacy", "Modern"};
static const rr_choices k_dvr2_mode = {.items = k_dvr2_mode_items, .count = 2};

#define KNOB_STRING_(text) #text
#define KNOB_STRING(text) KNOB_STRING_(text)

#define KNOB_INIT(prefix, key, fieldText, displayName, defValue, kindValue, unitValue, choicesPtr, \
                  decimalValue, suffixText, labelText, labelRawValue, fixedValue, fixedRawValue)   \
  {.field = (fieldText),                                                                           \
   .name = displayName,                                                                            \
   .min = KNOB_ENUM_NAME(prefix, key, MIN),                                                        \
   .max = KNOB_ENUM_NAME(prefix, key, MAX),                                                        \
   .def = (defValue),                                                                              \
   .kind = (kindValue),                                                                            \
   .unit = (unitValue),                                                                            \
   .choices = (choicesPtr),                                                                        \
   .rawOffset = (uint32_t)KNOB_ENUM_NAME(prefix, key, OFFSET),                                     \
   .link = -1,                                                                                     \
   .decimals = (decimalValue),                                                                     \
   .suffix = (suffixText),                                                                         \
   .label = (labelText),                                                                           \
   .labelRaw = (labelRawValue),                                                                    \
   .fixed = (fixedValue),                                                                          \
   .fixedRaw = (fixedRawValue),                                                                    \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define KNOB(prefix, key, displayName, unitValue)                                                  \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            unitValue, NULL, 0, NULL, NULL, 0, 0, 0)
#define KNOB_F(prefix, key, fieldText, displayName, unitValue)                                     \
  KNOB_INIT(prefix, key, fieldText, displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,         \
            unitValue, NULL, 0, NULL, NULL, 0, 0, 0)
#define CHOICE(prefix, key, displayName, list)                                                     \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF),          \
            RR_CHOICE, RR_PLAIN, &(list), 0, NULL, NULL, 0, 0, 0)
#define CHOICE_F(prefix, key, fieldText, displayName, list)                                        \
  KNOB_INIT(prefix, key, fieldText, displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_CHOICE,      \
            RR_PLAIN, &(list), 0, NULL, NULL, 0, 0, 0)
#define FIXED(prefix, key, displayName, places, unitText)                                          \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            RR_FIXED, NULL, (places), (unitText), NULL, 0, 0, 0)
#define FIXED_LABEL(prefix, key, displayName, places, unitText, labelText, labelRawValue)          \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            RR_FIXED, NULL, (places), (unitText), (labelText), (labelRawValue), 0, 0)
#define FIXED_KNOB(prefix, key, displayName, unitValue, fixedRawValue)                             \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            unitValue, NULL, 0, NULL, NULL, 0, 1, (fixedRawValue))
#define LEVEL(prefix, key, displayName)                                                            \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            RR_PLAIN, NULL, 0, NULL, "Off", -100, 0, 0)
#define LEVEL_F(prefix, key, fieldText, displayName)                                               \
  KNOB_INIT(prefix, key, fieldText, displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,         \
            RR_PLAIN, NULL, 0, NULL, "Off", -100, 0, 0)
#define FIXED_LEVEL(prefix, key, displayName, fixedRawValue)                                       \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, KNOB_ENUM_NAME(prefix, key, DEF), RR_INT,  \
            RR_PLAIN, NULL, 0, NULL, "Off", -100, 1, (fixedRawValue))
#define DRY_LEVEL(prefix, key, displayName)                                                        \
  KNOB_INIT(prefix, key, KNOB_STRING(key), displayName, -100, RR_INT, RR_PLAIN, NULL, 0, NULL,     \
            "Off", -100, 1, -100)
#define DRY_LEVEL_F(prefix, key, fieldText, displayName)                                           \
  KNOB_INIT(prefix, key, fieldText, displayName, -100, RR_INT, RR_PLAIN, NULL, 0, NULL, "Off",     \
            -100, 1, -100)

#define CUSTOM_KNOB(fieldText, displayName, minimum, maximum, defValue, kindValue, unitValue,      \
                    choicesPtr, offsetValue, fixedValue, fixedRawValue)                            \
  {.field = fieldText,                                                                             \
   .name = displayName,                                                                            \
   .min = (minimum),                                                                               \
   .max = (maximum),                                                                               \
   .def = (defValue),                                                                              \
   .kind = (kindValue),                                                                            \
   .unit = (unitValue),                                                                            \
   .choices = (choicesPtr),                                                                        \
   .rawOffset = (uint32_t)(offsetValue),                                                           \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = (fixedValue),                                                                          \
   .fixedRaw = (fixedRawValue),                                                                    \
   .rateHz = NULL,                                                                                 \
   .device = &device}

/* Reverb 4000 tables */
static const rr_param k_ambiator[] = {
    KNOB(AMBIATOR, size, "Size", RR_PERCENT),
    KNOB(AMBIATOR, shade, "Shade", RR_PLAIN),
    CHOICE(AMBIATOR, diffusion, "Diff Type", k_diffusion),
    KNOB(AMBIATOR, location, "Type", RR_PLAIN),
    KNOB(AMBIATOR, material, "Material", RR_PLAIN),
    FIXED_LEVEL(AMBIATOR, wet_level, "Wet Level", 0),
    DRY_LEVEL(AMBIATOR, dry_level, "Dry Level"),
    /* Position pans the direct tap alone, which the strip's dry stands in for. */
    FIXED_KNOB(AMBIATOR, position, "Position", RR_PLAIN, 0),
};

static const rr_param k_dvr2[] = {
    KNOB(DVR2, pre_delay, "Pre Delay", RR_MILLISECONDS),
    FIXED(DVR2, decay, "Decay", 1, "s"),
    FIXED(DVR2, lo_decay, "Lo Decay", 1, NULL),
    FIXED_LABEL(DVR2, hi_decay, "Hi Decay", 2, NULL, "Max", 67),
    FIXED(DVR2, q_scale, "Q Scale", 1, NULL),
    KNOB(DVR2, hi_cut, "Hi Cut", RR_PLAIN),
    CHOICE(DVR2, input_trans, "Input Trans", k_toggle),
    CHOICE(DVR2, trim_lo, "Trim Lo", k_toggle),
    KNOB(DVR2, mod_depth, "Mod Depth", RR_PERCENT),
    CHOICE(DVR2, lo_res, "Lo Res", k_toggle),
    CUSTOM_KNOB("mode", "Mode", 0, 1, 1, RR_CHOICE, RR_PLAIN, &k_dvr2_mode,
                offsetof(r4k_dvr2_setup_raw_int, mode), 0, 0),
    FIXED_LEVEL(DVR2, wet_level, "Wet Level", 0),
    DRY_LEVEL(DVR2, dry_level, "Dry Level"),
};

static const rr_param k_nonlin2[] = {
    KNOB(NONLIN2, attack, "Attack", RR_MILLISECONDS),
    KNOB(NONLIN2, hold, "Hold", RR_MILLISECONDS),
    KNOB(NONLIN2, release, "Release", RR_MILLISECONDS),
    KNOB(NONLIN2, pre_delay, "Pre Delay", RR_MILLISECONDS),
    KNOB(NONLIN2, style, "Style", RR_PLAIN),
    KNOB(NONLIN2, diffuse, "Diffuse", RR_PERCENT),
    KNOB(NONLIN2, width, "Width", RR_PERCENT),
    KNOB(NONLIN2, lo_cut, "Lo Cut", RR_PLAIN),
    KNOB(NONLIN2, hi_cut, "Hi Cut", RR_PLAIN),
    KNOB(NONLIN2, twist_type, "Twist Type", RR_PLAIN),
    KNOB(NONLIN2, twist_ratio, "Twist Ratio", RR_PERCENT),
    FIXED_LEVEL(NONLIN2, wet_level, "Wet Level", 0),
    DRY_LEVEL(NONLIN2, dry_level, "Dry Level"),
};

static const rr_param k_reverb4[] = {
    KNOB(REVERB4, decay, "Decay", RR_PLAIN),
    KNOB(REVERB4, pre_delay, "Pre Delay", RR_MILLISECONDS),
    KNOB(REVERB4, diffuse, "Diffuse", RR_PLAIN),
    KNOB(REVERB4, lo_color, "Lo Color", RR_PLAIN),
    KNOB(REVERB4, hi_color, "Hi Color", RR_PLAIN),
    KNOB(REVERB4, hi_factor, "Hi Factor", RR_PLAIN),
    KNOB(REVERB4, tweak, "Tweak", RR_PLAIN),
    KNOB(REVERB4, mod_type, "Mod Type", RR_PLAIN),
    KNOB(REVERB4, mod_rate, "Mod Rate", RR_PLAIN),
    KNOB(REVERB4, mod_depth, "Mod Depth", RR_PLAIN),
    KNOB(REVERB4, early_level, "Early Level", RR_DECIBELS),
    KNOB(REVERB4, reverb_level, "Reverb Level", RR_DECIBELS),
    DRY_LEVEL(REVERB4, dry_level, "Dry Level"),
    KNOB(REVERB4, reverb_type, "Reverb Type", RR_PLAIN),
};

static const rr_param k_vss3[] = {
    KNOB(VSS3, decay, "Decay", RR_PLAIN),
    KNOB(VSS3, rev_delay, "Rev Delay", RR_MILLISECONDS),
    KNOB(VSS3, lo_cut, "Lo Cut", RR_PLAIN),
    KNOB(VSS3, lo_damp, "Lo Damp", RR_PLAIN),
    KNOB(VSS3, hi_cut, "Hi Cut", RR_PLAIN),
    KNOB(VSS3, hi_soften, "Hi Soften", RR_PLAIN),
    KNOB(VSS3, lo_decay, "Lo Decay", RR_PERCENT),
    KNOB(VSS3, lo_mid_decay, "Lo Mid Decay", RR_PERCENT),
    KNOB(VSS3, hi_mid_decay, "Hi Mid Decay", RR_PERCENT),
    KNOB(VSS3, hi_decay, "Hi Decay", RR_PERCENT),
    KNOB(VSS3, lo_xover, "Lo Xover", RR_PLAIN),
    KNOB(VSS3, mid_xover, "Mid Xover", RR_PLAIN),
    KNOB(VSS3, hi_xover, "Hi Xover", RR_PLAIN),
    KNOB(VSS3, diffuse, "Diffuse", RR_PLAIN),
    KNOB(VSS3, space_mod_type, "Space Mod Type", RR_PLAIN),
    KNOB(VSS3, space_mod_depth, "Space Mod Depth", RR_PLAIN),
    KNOB(VSS3, space_mod_rate, "Space Mod Rate", RR_PLAIN),
    KNOB(VSS3, space_mod_width, "Space Mod Width", RR_PERCENT),
    CHOICE(VSS3, mod_type, "Mod Type", k_mod_type),
    KNOB(VSS3, mod_rate, "Mod Rate", RR_PLAIN),
    KNOB(VSS3, mod_width, "Mod Width", RR_PERCENT),
    KNOB(VSS3, hi_color, "Hi Color", RR_PLAIN),
    KNOB(VSS3, early_level, "Early Level", RR_DECIBELS),
    KNOB(VSS3, reverb_level, "Reverb Level", RR_DECIBELS),
    KNOB(VSS3, early_balance, "Early Balance", RR_PLAIN),
    KNOB(VSS3, balance, "Balance", RR_PLAIN),
    KNOB(VSS3, early_type, "Early Type", RR_PLAIN),
    KNOB(VSS3, pre_delay, "Pre Delay", RR_MILLISECONDS),
    CHOICE(VSS3, reverb_type, "Reverb Type", k_vss3_reverb_type),
    CHOICE(VSS3, early_size, "Early Size", k_early_size),
    KNOB(VSS3, early_position, "Early Position", RR_PLAIN),
    KNOB(VSS3, width, "Width", RR_PLAIN),
    DRY_LEVEL(VSS3, dry_level, "Dry Level"),
};

static const rr_param k_vss4[] = {
    KNOB(VSS4, decay, "Decay", RR_MILLISECONDS),
    KNOB(VSS4, df_size, "DF Size", RR_PLAIN),
    KNOB(VSS4, early_start, "Early Start", RR_PERCENT),
    KNOB(VSS4, pre_delay, "Pre Delay", RR_MILLISECONDS),
    KNOB(VSS4, early_level, "Early Level", RR_DECIBELS),
    KNOB(VSS4, df_level, "DF Level", RR_DECIBELS),
    KNOB(VSS4, location, "Location", RR_PLAIN),
    KNOB(VSS4, position_a, "Position A", RR_PLAIN),
    KNOB(VSS4, position_b, "Position B", RR_PLAIN),
    KNOB(VSS4, early_stop, "Early Stop", RR_PERCENT),
    KNOB(VSS4, diffuse, "Diffuse", RR_PLAIN),
    KNOB(VSS4, mod_type, "Mod Type", RR_PLAIN),
    KNOB(VSS4, mod_depth, "Mod Depth", RR_PERCENT),
    KNOB(VSS4, mod_rate, "Mod Rate", RR_PLAIN),
    KNOB(VSS4, early_lo_color, "Early Lo Color", RR_PLAIN),
    KNOB(VSS4, early_hi_color, "Early Hi Color", RR_PLAIN),
    KNOB(VSS4, early_reduction, "Early Reduction", RR_PERCENT),
    CHOICE(VSS4, reverb_type, "Reverb Type", k_vss4_reverb_type),
    KNOB(VSS4, lo_cut, "Lo Cut", RR_PLAIN),
    KNOB(VSS4, lo_damp, "Lo Damp", RR_PLAIN),
    KNOB(VSS4, hi_cut, "Hi Cut", RR_PLAIN),
    KNOB(VSS4, hi_soften, "Hi Soften", RR_PLAIN),
    KNOB(VSS4, lo_decay, "Lo Decay", RR_PERCENT),
    KNOB(VSS4, lo_mid_decay, "Lo Mid Decay", RR_PERCENT),
    KNOB(VSS4, hi_mid_decay, "Hi Mid Decay", RR_PERCENT),
    KNOB(VSS4, hi_decay, "Hi Decay", RR_PERCENT),
    KNOB(VSS4, lo_xover, "Lo Xover", RR_PLAIN),
    KNOB(VSS4, mid_xover, "Mid Xover", RR_PLAIN),
    KNOB(VSS4, hi_xover, "Hi Xover", RR_PLAIN),
    DRY_LEVEL(VSS4, dry_level, "Dry Level"),
    CUSTOM_KNOB("dry_pan", "Dry Pan", 0, 1, 0, RR_CHOICE, RR_PLAIN, &k_toggle,
                offsetof(r4k_vss4_setup_raw_int, dry_pan), 1, 0),
};

#define VSS4TS_KEY_(idx, suffix) engine_##idx##_##suffix
#define VSS4TS_KEY(e, suffix) VSS4TS_KEY_(e, suffix)
#define VSS4TS_FIELD(e, member) "engine[" #e "]." #member

/* The same eighteen knobs once per engine, Reverb 1 and Reverb 2. */
#define VSS4TS_ENGINE(e, n)                                                                        \
  CHOICE_F(VSS4TS, VSS4TS_KEY(e, reverb_type), VSS4TS_FIELD(e, reverb_type), "Reverb Type " n,     \
           k_vss4ts_reverb_type),                                                                  \
      CHOICE_F(VSS4TS, VSS4TS_KEY(e, build), VSS4TS_FIELD(e, build), "Build " n, k_build),         \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, decay), VSS4TS_FIELD(e, decay), "Decay " n, RR_MILLISECONDS),   \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, pre_delay), VSS4TS_FIELD(e, pre_delay), "Pre Delay " n,         \
             RR_MILLISECONDS),                                                                     \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, diffuse), VSS4TS_FIELD(e, diffuse), "Diffuse " n, RR_PLAIN),    \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, lo_cut), VSS4TS_FIELD(e, lo_cut), "Lo Cut " n, RR_PLAIN),       \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, lo_damp), VSS4TS_FIELD(e, lo_damp), "Lo Damp " n, RR_PLAIN),    \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, hi_cut), VSS4TS_FIELD(e, hi_cut), "Hi Cut " n, RR_PLAIN),       \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, hi_soften), VSS4TS_FIELD(e, hi_soften), "Hi Soften " n,         \
             RR_PLAIN),                                                                            \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, lo_decay), VSS4TS_FIELD(e, lo_decay), "Lo Decay " n,            \
             RR_PERCENT),                                                                          \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, lo_mid_decay), VSS4TS_FIELD(e, lo_mid_decay),                   \
             "Lo Mid Decay " n, RR_PERCENT),                                                       \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, hi_mid_decay), VSS4TS_FIELD(e, hi_mid_decay),                   \
             "Hi Mid Decay " n, RR_PERCENT),                                                       \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, hi_decay), VSS4TS_FIELD(e, hi_decay), "Hi Decay " n,            \
             RR_PERCENT),                                                                          \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, lo_xover), VSS4TS_FIELD(e, lo_xover), "Lo Xover " n, RR_PLAIN), \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, mid_xover), VSS4TS_FIELD(e, mid_xover), "Mid Xover " n,         \
             RR_PLAIN),                                                                            \
      KNOB_F(VSS4TS, VSS4TS_KEY(e, hi_xover), VSS4TS_FIELD(e, hi_xover), "Hi Xover " n, RR_PLAIN), \
      LEVEL_F(VSS4TS, VSS4TS_KEY(e, wet_level), VSS4TS_FIELD(e, wet_level), "Reverb Level " n),    \
      DRY_LEVEL_F(VSS4TS, VSS4TS_KEY(e, dry_level), VSS4TS_FIELD(e, dry_level), "Dry Level " n)

static const rr_param k_vss4ts[] = {
    VSS4TS_ENGINE(0, "1"),
    VSS4TS_ENGINE(1, "2"),
};

#undef VSS4TS_ENGINE
#undef VSS4TS_KEY
#undef VSS4TS_FIELD
#undef VSS4TS_KEY_

#define KNOB_TOTAL(table) ((int)(sizeof(table) / sizeof((table)[0])))

_Static_assert(offsetof(r4k_dvr2_setup_raw_int, controls) == 0,
               "DVR-2 host layout starts with the setup struct");
_Static_assert(offsetof(r4k_vss4_setup_raw_int, controls) == 0,
               "VSS-4 host layout starts with the setup struct");
_Static_assert(offsetof(r4k_dvr2_setup_raw_int, mode) >= sizeof(r4k_dvr2_setup_raw),
               "DVR-2 Mode int sits past the setup struct");
_Static_assert(offsetof(r4k_vss4_setup_raw_int, dry_pan) >= sizeof(r4k_vss4_setup_raw),
               "VSS-4 Dry Pan int sits past the setup struct");

_Static_assert(KNOB_TOTAL(k_ambiator) == AMBIATOR_RAW_COUNT,
               "every advertised Ambiator knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_dvr2) == DVR2_RAW_COUNT + 1,
               "every advertised DVR-2 knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_nonlin2) == NONLIN2_RAW_COUNT,
               "every advertised NonLin-2 knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_reverb4) == REVERB4_RAW_COUNT,
               "every advertised Reverb-4 knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_vss3) == VSS3_RAW_COUNT,
               "every advertised VSS-3 knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_vss4) == VSS4_RAW_COUNT + 1,
               "every advertised VSS-4 knob is one catalog knob");
_Static_assert(KNOB_TOTAL(k_vss4ts) == VSS4TS_RAW_COUNT,
               "every advertised VSS-4 TS knob is one catalog knob");

_Static_assert(AMBIATOR_diffusion_MAX - AMBIATOR_diffusion_MIN + 1 == 4, "diffusion choice window");
_Static_assert(DVR2_input_trans_MAX - DVR2_input_trans_MIN + 1 == 2, "input_trans choice window");
_Static_assert(DVR2_trim_lo_MAX - DVR2_trim_lo_MIN + 1 == 2, "trim_lo choice window");
_Static_assert(DVR2_lo_res_MAX - DVR2_lo_res_MIN + 1 == 2, "lo_res choice window");
_Static_assert(VSS3_mod_type_MAX - VSS3_mod_type_MIN + 1 == 7, "mod_type choice window");
_Static_assert(VSS3_reverb_type_MAX - VSS3_reverb_type_MIN + 1 == 6, "vss3 reverb_type window");
_Static_assert(VSS3_early_size_MAX - VSS3_early_size_MIN + 1 == 3, "early_size choice window");
_Static_assert(VSS4_reverb_type_MAX - VSS4_reverb_type_MIN + 1 == 2, "vss4 reverb_type window");
_Static_assert(VSS4TS_engine_0_reverb_type_MAX - VSS4TS_engine_0_reverb_type_MIN + 1 == 8,
               "vss4ts reverb_type window");
_Static_assert(VSS4TS_engine_1_reverb_type_MAX - VSS4TS_engine_1_reverb_type_MIN + 1 == 8,
               "vss4ts reverb_type window");
_Static_assert(VSS4TS_engine_0_build_MAX - VSS4TS_engine_0_build_MIN + 1 == 2,
               "vss4ts build choice window");
_Static_assert(VSS4TS_engine_1_build_MAX - VSS4TS_engine_1_build_MIN + 1 == 2,
               "vss4ts build choice window");

/* The editor's window holds twelve knob rows, so a longer effect shows them a
 * page at a time. */
static const int k_page_indices[] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16,
    17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32,
};

static const rr_page k_dvr2_pages[] = {
    {.name = "Page 1", .knobs = k_page_indices, .knobCount = 12},
    {.name = "Page 2", .knobs = k_page_indices + 12, .knobCount = KNOB_TOTAL(k_dvr2) - 12},
};

static const rr_page k_nonlin2_pages[] = {
    {.name = "Page 1", .knobs = k_page_indices, .knobCount = 12},
    {.name = "Page 2", .knobs = k_page_indices + 12, .knobCount = KNOB_TOTAL(k_nonlin2) - 12},
};

static const rr_page k_reverb4_pages[] = {
    {.name = "Page 1", .knobs = k_page_indices, .knobCount = 12},
    {.name = "Page 2", .knobs = k_page_indices + 12, .knobCount = KNOB_TOTAL(k_reverb4) - 12},
};

static const rr_page k_vss3_pages[] = {
    {.name = "Page 1", .knobs = k_page_indices, .knobCount = 12},
    {.name = "Page 2", .knobs = k_page_indices + 12, .knobCount = 12},
    {.name = "Page 3", .knobs = k_page_indices + 24, .knobCount = KNOB_TOTAL(k_vss3) - 24},
};

static const rr_page k_vss4_pages[] = {
    {.name = "Page 1", .knobs = k_page_indices, .knobCount = 12},
    {.name = "Page 2", .knobs = k_page_indices + 12, .knobCount = 12},
    {.name = "Page 3", .knobs = k_page_indices + 24, .knobCount = KNOB_TOTAL(k_vss4) - 24},
};

/* Eighteen knobs do not fit one page, so each engine's knobs take two. */
static const int k_vss4ts_page_knobs[] = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17,
    18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35,
};

static const rr_page k_vss4ts_pages[] = {
    {.name = "Reverb 1 A", .knobs = k_vss4ts_page_knobs + 0, .knobCount = 9},
    {.name = "Reverb 1 B", .knobs = k_vss4ts_page_knobs + 9, .knobCount = 9},
    {.name = "Reverb 2 A", .knobs = k_vss4ts_page_knobs + 18, .knobCount = 9},
    {.name = "Reverb 2 B", .knobs = k_vss4ts_page_knobs + 27, .knobCount = 9},
};

_Static_assert(KNOB_TOTAL(k_page_indices) >= KNOB_TOTAL(k_vss3),
               "the shared page indices cover every auto-paged effect");
_Static_assert(KNOB_TOTAL(k_dvr2_pages) == (KNOB_TOTAL(k_dvr2) + 11) / 12,
               "DVR-2 pages cover every knob");
_Static_assert(KNOB_TOTAL(k_nonlin2_pages) == (KNOB_TOTAL(k_nonlin2) + 11) / 12,
               "NonLin-2 pages cover every knob");
_Static_assert(KNOB_TOTAL(k_reverb4_pages) == (KNOB_TOTAL(k_reverb4) + 11) / 12,
               "Reverb-4 pages cover every knob");
_Static_assert(KNOB_TOTAL(k_vss3_pages) == (KNOB_TOTAL(k_vss3) + 11) / 12,
               "VSS-3 pages cover every knob");
_Static_assert(KNOB_TOTAL(k_vss4_pages) == (KNOB_TOTAL(k_vss4) + 11) / 12,
               "VSS-4 pages cover every knob");
_Static_assert(KNOB_TOTAL(k_vss4ts_page_knobs) == KNOB_TOTAL(k_vss4ts),
               "VSS-4 TS pages cover every knob once");
_Static_assert(KNOB_TOTAL(k_vss4ts_pages) * 9 == KNOB_TOTAL(k_vss4ts),
               "VSS-4 TS pages hold nine knobs each");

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
    if (host == 88200 * factor)
      return 88200;
    if (host == 96000 * factor)
      return 96000;
  }
  for (unsigned factor = 1; factor <= 64; factor *= 2) {
    if (host == 44100 * factor)
      return 44100;
    if (host == 48000 * factor)
      return 48000;
  }
  return rate_cost(host, 44100) < rate_cost(host, 48000) ? 44100 : 48000;
}

#define RR_BEAT_CLOCK 0
#include "rr_engine.inc"

#define CONFIGURE(module, hz, controls, cfg)                                                       \
  r4k_context context;                                                                             \
  if (r4k_context_init(&context, hz) != 0)                                                         \
    return 0;                                                                                      \
  if (module##_setup_config(&context, &controls, &cfg) != 0)                                       \
  return 0
#define WITH_DRY(module, hz, controls, cfg)                                                        \
  r4k_context context;                                                                             \
  if (r4k_context_init(&context, hz) != 0)                                                         \
    return 0;                                                                                      \
  controls.dry_enabled = true;                                                                     \
  if (module##_setup_config(&context, &controls, &cfg) != 0)                                       \
  return 0
#define CONVERT(module, hz, controls, cfg)                                                         \
  r4k_context context;                                                                             \
  if (r4k_context_init(&context, hz) != 0)                                                         \
    return 0;                                                                                      \
  module##_setup_raw converted = module##_setup_raw_int_convert(&controls);                        \
  converted.dry_enabled = true;                                                                    \
  if (module##_setup_config(&context, &converted, &cfg) != 0)                                      \
  return 0

RR_ENGINE(r4k_ambiator, r4k_ambiator_setup_raw, WITH_DRY, 0, 0, 0.0, 0.1);
RR_ENGINE(r4k_dvr2, r4k_dvr2_setup_raw_int, CONVERT, 0, 0, 0.0, 0.1);
RR_ENGINE(r4k_nonlin2, r4k_nonlin2_setup_raw, WITH_DRY, 0, 0, 0.0, 0.1);
RR_ENGINE(r4k_reverb4, r4k_reverb4_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(r4k_vss3, r4k_vss3_setup_raw, WITH_DRY, 0, 1, 0.0, 0.1);
RR_ENGINE(r4k_vss4, r4k_vss4_setup_raw_int, CONVERT, 0, 1, 0.0, 0.1);
RR_ENGINE(r4k_vss4ts, r4k_vss4ts_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);

#define R4K_EFFECT(module, table, displayName, pagesPtr, pagesCount)                               \
  {                                                                                                \
      .engine = &rr_r4k_##module##_engine,                                                         \
      .key = "r4k_" #module,                                                                       \
      .name = displayName,                                                                         \
      .family = RR_FAMILY_REVERB,                                                                  \
      .knobs = table,                                                                              \
      .knobCount = KNOB_TOTAL(table),                                                              \
      .pages = pagesPtr,                                                                           \
      .pageCount = pagesCount,                                                                     \
      .deviceLatency = {R4K_LATENCY_FRAMES, R4K_LATENCY_FRAMES},                                   \
      .nativeDryDelay = {R4K_LATENCY_FRAMES, R4K_LATENCY_FRAMES},                                  \
      .bpmKnob = -1,                                                                               \
  }

static const rr_effect k_effects[] = {
    R4K_EFFECT(ambiator, k_ambiator, "Ambiator", NULL, 0),
    R4K_EFFECT(dvr2, k_dvr2, "DVR-2", k_dvr2_pages, KNOB_TOTAL(k_dvr2_pages)),
    R4K_EFFECT(nonlin2, k_nonlin2, "NonLin-2", k_nonlin2_pages, KNOB_TOTAL(k_nonlin2_pages)),
    R4K_EFFECT(reverb4, k_reverb4, "Reverb-4", k_reverb4_pages, KNOB_TOTAL(k_reverb4_pages)),
    R4K_EFFECT(vss3, k_vss3, "VSS-3", k_vss3_pages, KNOB_TOTAL(k_vss3_pages)),
    R4K_EFFECT(vss4, k_vss4, "VSS-4", k_vss4_pages, KNOB_TOTAL(k_vss4_pages)),
    R4K_EFFECT(vss4ts, k_vss4ts, "VSS-4 TS", k_vss4ts_pages, KNOB_TOTAL(k_vss4ts_pages)),
};

#undef R4K_EFFECT

static double mixer_gain(int level) {
  return level <= -100 ? 0.0 : pow(10.0, (double)r4k_swf_mixer_db(level) / 20.0);
}

static int device_blend(int effect, const int *values, rr_blend *out) {
  if (!rr_blend_init(&device, effect, values, out))
    return 0;
  const rr_effect *e = &device.effects[effect];
  double unity = mixer_gain(0);
  out->wet = mixer_gain(rr_fixed(e, values, "wet_level", 0)) / unity;
  static const char *const fields[] = {"dry_level", "engine[0].dry_level", "engine[1].dry_level"};
  double dry = 0.0;
  int count = 0;
  for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i) {
    int k = rr_fixed_index(e, fields[i]);
    if (k >= 0) {
      dry += mixer_gain(rr_bound(&e->knobs[k], values[k])) / unity;
      ++count;
    }
  }
  /* Ambiator sums and centre-pans the dry input instead of keeping the channels separate. */
  double scale = e->knobs == k_ambiator ? 0.55566 : 0.93291;
  out->dry = count ? scale * dry / count : 0.0;
  rr_split(out, e, values, RR_SPLIT_ENGINES, fields[1], fields[2]);
  if (out->dry > 0.0) {
    int pan = rr_fixed_index(e, "position");
    if (pan < 0)
      pan = rr_fixed_index(e, "dry_pan");
    if (pan >= 0 && rr_bound(&e->knobs[pan], values[pan]) != 0)
      out->routes[out->routeCount++] = (rr_route){RR_PANNED_DRY, pan, -1, NULL};
  }
  return 1;
}

static const rr_channels *device_channels(int effect, const int *values, unsigned rate) {
  static const rr_channels mid = {
      RR_IN_FOLD,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "L and R are averaged at the device precision before the wet network.",
      RR_STEREO_INPUT};
  static const rr_channels dynamic = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The wet network averages L and R. An internal return also uses L.",
      RR_STEREO_INPUT};
  static const rr_channels partial = {RR_IN_HYBRID,
                                      RR_OUT_STEREO,
                                      RR_CH_AUDIO,
                                      RR_CH_AUDIO,
                                      "One tank input averages L and R. The other receives R.",
                                      RR_STEREO_INPUT};
  static const rr_channels stereo = {RR_IN_STEREO,
                                     RR_OUT_STEREO,
                                     RR_CH_AUDIO,
                                     RR_CH_AUDIO,
                                     "L and R feed separate inputs to the stereo reverb.",
                                     RR_STEREO_INPUT};
  if (effect < 0 || effect >= device.effectCount)
    return NULL;
  const rr_effect *e = &device.effects[effect];
  const char *key = e->key;
  (void)values;
  if (strcmp(key, "r4k_dvr2") == 0 || strcmp(key, "r4k_nonlin2") == 0)
    return rate > 48000u ? &mid : &dynamic;
  if (strcmp(key, "r4k_ambiator") == 0)
    return &mid;
  if (strcmp(key, "r4k_vss3") == 0)
    return &partial;
  return &stereo;
}

static double conversion_delay(int effect, unsigned rate) {
  if ((unsigned)effect >= KNOB_TOTAL(k_effects) || (rate != 88200 && rate != 96000))
    return 0;
  const rr_engine *engine = k_effects[effect].engine;
  if (engine == &rr_r4k_vss4_engine)
    return 48; /* Two symmetric 50-tap filters, minus the decimator phase. */

  /* TS uses the 48 kHz kernel at both rates. */
  const int use48 = rate == 96000 || engine == &rr_r4k_vss4ts_engine;
  const int32_t *taps = use48 ? r4k_tables_nonlin2_halfband_48 : r4k_tables_nonlin2_halfband_44;
  const int count = use48 ? KNOB_TOTAL(r4k_tables_nonlin2_halfband_48)
                          : KNOB_TOTAL(r4k_tables_nonlin2_halfband_44);
  double sum = 0, moment = 0;
  for (int i = 0; i < count; ++i) {
    const double tap = r4k_s24((uint32_t)taps[i]);
    sum += tap;
    moment += i * tap;
  }
  /* The decimator consumes both phases before emitting the first filtered sample. */
  return 2 * moment / sum - 1;
}

static const rr_device device = {.resolutionBits = 24,
                                 .conversionDelay = conversion_delay,
                                 .deviceRate = device_rate,
                                 .name = "Reverb 4000",
                                 .effects = k_effects,
                                 .effectCount = KNOB_TOTAL(k_effects),
                                 .value = rr_value,
                                 .format = rr_format,
                                 .formatShort = rr_format_short,
                                 .syncKind = rr_sync_kind,
                                 .parse = rr_parse,
                                 .milliseconds = rr_milliseconds,
                                 .channels = device_channels,
                                 .blend = device_blend,
                                 .role = NULL,
                                 .tempo = NULL};

const rr_device *r4k_device(void) { return &device; }
