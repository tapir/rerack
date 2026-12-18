/* The Ensoniq DP/4's 49 effects: their knob metadata, rate functions and the device
 * descriptor the host reads. Built from the setup headers' own knob rows. */
#include "dp4_device.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "dp4.h"
#include "dp4_esp_math.h"
#include "dp4_param.h"
#include "dp4_param_ops1.h"
#include "dp4_param_ops3.h"
#include "rr_device.h"
#include "rr_value.h"

static const rr_device device;

/* The effects run an LFO as two registers that step each other by the rate word k, which
 * turns the pair 2 asin(k / 2) a frame; the sine, the delay sweeps and the pan follow it. */
static double lfo_word_hz(uint32_t word) {
  const double k = (double)dp4_esp_sext24(word) / 8388608.0;
  return k >= 0.0 && k < 2.0
             ? 2.0 * asin(k / 2.0) * ((double)DP4_DEVICE_RATE_MHZ / 1000.0) / 6.283185307179586
             : (double)NAN;
}

static double lfo_rate_hz(int raw, int linked) {
  (void)linked;
  return raw >= 0 && raw <= 255 ? lfo_word_hz(dp4_param_ops1_table_2366((uint8_t)raw).word[0])
                                : (double)NAN;
}

/* The tremolo's LFO is a different recurrence that only follows that rule below 100, where it
 * matches the library to four digits; at 200 it is 8 % slower. */
static double tremolo_rate_hz(int raw, int linked) {
  (void)linked;
  return raw <= 99 ? lfo_rate_hz(raw, 0) : (double)NAN;
}

/* The first of the 8V Chorus's eight LFOs; the others run at fixed ratios of it. */
static double voice_chorus_rate_hz(int raw, int linked) {
  (void)linked;
  return raw >= 0 && raw <= 255
             ? lfo_word_hz(dp4_param_ops1_scaled_gain((uint8_t)raw, (uint16_t)0x07f7u).word[0])
             : (double)NAN;
}

/* The rotor's turns a second at each Slow and Fast Speed setting, from 1 to 55, measured from
 * the library once its acceleration has settled; the two speeds agree. The rotor's stream
 * words make the steps uneven (the jump between 4 and 5 is 0.144 Hz, the others 0.1735) and no
 * formula of the speed word reproduces them. rate_knob_test measures every entry again, and
 * prints the value to put here when the library changes. */
static const double k_rotor_hz[55] = {
    0.172807, 0.346310, 0.519810, 0.692630, 0.836986, 1.010483, 1.183979, 1.356798,
    1.530292, 1.703789, 1.876607, 2.050101, 2.223597, 2.396415, 2.569913, 2.743408,
    2.916227, 3.089721, 3.263217, 3.436029, 3.609530, 3.783023, 3.955840, 4.129333,
    4.302826, 4.475643, 4.649138, 4.822630, 4.995445, 5.168939, 5.342431, 5.515247,
    5.688736, 5.862229, 6.035042, 6.208534, 6.382023, 6.554837, 6.728326, 6.901819,
    7.074629, 7.248120, 7.421608, 7.594420, 7.767909, 7.941395, 8.114205, 8.287694,
    8.461182, 8.633991, 8.807477, 8.980961, 9.153774, 9.327260, 9.500745,
};

static double rotor_rate_hz(int raw, int linked) {
  (void)linked;
  return raw >= 1 && raw <= 55 ? k_rotor_hz[raw - 1] : (double)NAN;
}

/* A ramp of 2 in k steps a frame draws a new random value each time it passes a bound. Raw 0 is
 * Off: its word is full scale, which never draws. */
static double sample_hold_rate_hz(int raw, int linked) {
  (void)linked;
  if (raw == 0)
    return 0.0;

  if (raw < 0 || raw > 255)
    return (double)NAN;

  const double k = (double)dp4_esp_sext24(
                       dp4_param_ops3_table16_or_full(dp4_param_ops3_tab_2364, (uint8_t)raw)) /
                   8388608.0;
  return k >= 0.0 ? 0.5 * k * ((double)DP4_DEVICE_RATE_MHZ / 1000.0) : (double)NAN;
}

/* A firmware text table becomes a choice only where its items are words; a numeric table stays
 * an RR_INT, so the knob shows the raw value the library takes. An LFO or sample and hold rate
 * also shows its Hz, from the library's own table. */
static const char *const k_dp4_delay_mode_items[] = {
    "Continuous",
    "Loop/Muted",
    "Loop/Record",
};
static const rr_choices k_dp4_delay_mode = {.items = k_dp4_delay_mode_items, .count = 3};

static const char *const k_dp4_note_items[] = {
    "1/32 note",  "1/16 triplet", "1/16 note", "1/16 dotted", "1/8 triplet", "1/8 note",
    "1/8 dotted", "1/4 triplet",  "1/4 note",  "1/4 dotted",  "1/2 triplet", "1/2 note",
};
static const rr_choices k_dp4_note = {.items = k_dp4_note_items, .count = 12};

static const char *const k_dp4_lfo_phase_items[] = {
    "Out-of-Phase",
    "In-Phase",
};
static const rr_choices k_dp4_lfo_phase = {.items = k_dp4_lfo_phase_items, .count = 2};

static const char *const k_dp4_off_on_items[] = {
    "Off",
    "On",
};
static const rr_choices k_dp4_off_on = {.items = k_dp4_off_on_items, .count = 2};

static const char *const k_dp4_slow_fast_items[] = {
    "Slow",
    "Fast",
};
static const rr_choices k_dp4_slow_fast = {.items = k_dp4_slow_fast_items, .count = 2};

static const char *const k_dp4_pitch_quality_items[] = {
    "Long/Smoother",
    "Short/Coarser",
};
static const rr_choices k_dp4_pitch_quality = {.items = k_dp4_pitch_quality_items, .count = 2};

static const char *const k_dp4_vocoder_response_items[] = {
    "Slow",
    "Normal",
    "Fast",
};
static const rr_choices k_dp4_vocoder_response = {.items = k_dp4_vocoder_response_items,
                                                  .count = 3};

#define D4_INT(mod, key, disp, u)                                                                  \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = D4_##mod##_##key##_MIN,                                                                  \
   .max = D4_##mod##_##key##_MAX,                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_INT,                                                                                 \
   .unit = (u),                                                                                    \
   .choices = NULL,                                                                                \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define D4_NUM(mod, key, disp) D4_INT(mod, key, disp, RR_PLAIN)
#define D4_DB(mod, key, disp) D4_INT(mod, key, disp, RR_DECIBELS)
#define D4_MS(mod, key, disp) D4_INT(mod, key, disp, RR_MILLISECONDS)

#define D4_HZ(mod, key, disp)                                                                      \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = D4_##mod##_##key##_MIN,                                                                  \
   .max = D4_##mod##_##key##_MAX,                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_INT,                                                                                 \
   .unit = RR_FIXED,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = "Hz",                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define D4_CHOICE(mod, key, disp, list)                                                            \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = D4_##mod##_##key##_MIN,                                                                  \
   .max = D4_##mod##_##key##_MAX,                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_CHOICE,                                                                              \
   .unit = RR_PLAIN,                                                                               \
   .choices = &(list),                                                                             \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define D4_STORED(mod, key, disp, low, high)                                                       \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = (low),                                                                                   \
   .max = (high),                                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_INT,                                                                                 \
   .unit = RR_PLAIN,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define D4_FIXED(mod, key, disp, raw)                                                              \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = D4_##mod##_##key##_MIN,                                                                  \
   .max = D4_##mod##_##key##_MAX,                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_INT,                                                                                 \
   .unit = RR_PLAIN,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 1,                                                                                     \
   .fixedRaw = (raw),                                                                              \
   .rateHz = NULL,                                                                                 \
   .device = &device}

#define D4_RATE(mod, key, disp, fn)                                                                \
  {.field = #key,                                                                                  \
   .name = (disp),                                                                                 \
   .min = D4_##mod##_##key##_MIN,                                                                  \
   .max = D4_##mod##_##key##_MAX,                                                                  \
   .def = D4_##mod##_##key##_DEF,                                                                  \
   .kind = RR_INT,                                                                                 \
   .unit = RR_PLAIN,                                                                               \
   .choices = NULL,                                                                                \
   .rawOffset = (uint32_t)D4_##mod##_##key##_OFF,                                                  \
   .link = -1,                                                                                     \
   .decimals = 0,                                                                                  \
   .suffix = NULL,                                                                                 \
   .label = NULL,                                                                                  \
   .labelRaw = 0,                                                                                  \
   .fixed = 0,                                                                                     \
   .fixedRaw = 0,                                                                                  \
   .rateHz = (fn),                                                                                 \
   .device = &device}

#define D4_ENUM_ROW(mod, key, member, name, minimum, maximum, def)                                 \
  D4_##mod##_##key##_MIN = (minimum), D4_##mod##_##key##_MAX = (maximum),                          \
  D4_##mod##_##key##_DEF = (def),                                                                  \
  D4_##mod##_##key##_OFF = (int)offsetof(dp4_##mod##_setup_raw, member),
#define D4_COUNT_ROW(key, member, name, minimum, maximum, def) +1

/* Hall Reverb */
#define D4_HALL_REVERB_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(hall_reverb, key, member, name, minimum, maximum, def)
enum {
  DP4_HALL_REVERB_SETUP_KNOBS(D4_HALL_REVERB_KNOB) D4_hall_reverb_KNOB_COUNT =
      0 DP4_HALL_REVERB_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_HALL_REVERB_KNOB
static const rr_param k_hall_reverb_knobs[] = {
    D4_NUM(hall_reverb, hall_decay_sec, "Decay"),
    D4_MS(hall_reverb, hall_predelay_time, "Predelay"),
    D4_NUM(hall_reverb, hall_lf_decay_time, "LF Decay"),
    D4_NUM(hall_reverb, hall_hf_damping, "HF Damping"),
    D4_NUM(hall_reverb, hall_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(hall_reverb, hall_diffusn1, "Diffusion 1"),
    D4_NUM(hall_reverb, diffusion2, "Diffusion 2"),
    D4_NUM(hall_reverb, hall_decay_definition, "Decay Def"),
    D4_RATE(hall_reverb, hall_detune_rate, "Detune Rate", lfo_rate_hz),
    D4_NUM(hall_reverb, depth, "Detune Depth"),
    D4_NUM(hall_reverb, hall_primary_send, "Primary Send"),
    D4_MS(hall_reverb, ref1_time, "Ref 1 Time"),
    D4_NUM(hall_reverb, ms_level, "Ref 1 Level"),
    D4_STORED(hall_reverb, send, "Ref 1 Send", 0, 255),
    D4_MS(hall_reverb, ref2_time, "Ref 2 Time"),
    D4_NUM(hall_reverb, ms_level_2, "Ref 2 Level"),
    D4_NUM(hall_reverb, send_2, "Ref 2 Send"),
    D4_NUM(hall_reverb, position_balance, "Pos Balance 1"),
    D4_NUM(hall_reverb, position_balance_2, "Pos Balance 2"),
    D4_NUM(hall_reverb, position_balance_3, "Pos Balance 3"),
    D4_FIXED(hall_reverb, volume, "Volume", 127),
    D4_FIXED(hall_reverb, mix, "Mix", 127),
};
_Static_assert(D4_hall_reverb_KNOB_COUNT ==
                   (int)(sizeof(k_hall_reverb_knobs) / sizeof(k_hall_reverb_knobs[0])),
               "hall_reverb knobs cover its setup rows");
static const int k_hall_reverb_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_hall_reverb_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
};
static const rr_page k_hall_reverb_pages[] = {
    {.name = "Page 1", .knobs = k_hall_reverb_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_hall_reverb_page_2, .knobCount = 10},
};

/* Large Room Rev */
#define D4_LARGE_ROOM_REV_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(large_room_rev, key, member, name, minimum, maximum, def)
enum {
  DP4_LARGE_ROOM_REV_SETUP_KNOBS(D4_LARGE_ROOM_REV_KNOB) D4_large_room_rev_KNOB_COUNT =
      0 DP4_LARGE_ROOM_REV_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_LARGE_ROOM_REV_KNOB
static const rr_param k_large_room_rev_knobs[] = {
    D4_NUM(large_room_rev, room_decay_sec, "Decay"),
    D4_MS(large_room_rev, room_predelay_time, "Predelay"),
    D4_NUM(large_room_rev, room_lf_decay_time, "LF Decay"),
    D4_NUM(large_room_rev, room_hf_damping, "HF Damping"),
    D4_NUM(large_room_rev, room_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(large_room_rev, room_diffusn1, "Diffusion 1"),
    D4_NUM(large_room_rev, diffusion2, "Diffusion 2"),
    D4_NUM(large_room_rev, room_decay_definition, "Decay Def"),
    D4_RATE(large_room_rev, room_detune_rate, "Detune Rate", lfo_rate_hz),
    D4_NUM(large_room_rev, depth, "Detune Depth"),
    D4_NUM(large_room_rev, room_primary_send, "Primary Send"),
    D4_MS(large_room_rev, ref1_time, "Ref 1 Time"),
    D4_NUM(large_room_rev, ms_level, "Ref 1 Level"),
    D4_NUM(large_room_rev, send, "Ref 1 Send"),
    D4_MS(large_room_rev, ref2_time, "Ref 2 Time"),
    D4_NUM(large_room_rev, ms_level_2, "Ref 2 Level"),
    D4_NUM(large_room_rev, send_2, "Ref 2 Send"),
    D4_NUM(large_room_rev, position_balance, "Pos Balance 1"),
    D4_NUM(large_room_rev, position_balance_2, "Pos Balance 2"),
    D4_NUM(large_room_rev, position_balance_3, "Pos Balance 3"),
    D4_FIXED(large_room_rev, volume, "Volume", 127),
    D4_FIXED(large_room_rev, mix, "Mix", 127),
};
_Static_assert(D4_large_room_rev_KNOB_COUNT ==
                   (int)(sizeof(k_large_room_rev_knobs) / sizeof(k_large_room_rev_knobs[0])),
               "large_room_rev knobs cover its setup rows");
static const int k_large_room_rev_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_large_room_rev_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
};
static const rr_page k_large_room_rev_pages[] = {
    {.name = "Page 1", .knobs = k_large_room_rev_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_large_room_rev_page_2, .knobCount = 10},
};

/* Small Room Rev */
#define D4_SMALL_ROOM_REV_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(small_room_rev, key, member, name, minimum, maximum, def)
enum {
  DP4_SMALL_ROOM_REV_SETUP_KNOBS(D4_SMALL_ROOM_REV_KNOB) D4_small_room_rev_KNOB_COUNT =
      0 DP4_SMALL_ROOM_REV_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_SMALL_ROOM_REV_KNOB
static const rr_param k_small_room_rev_knobs[] = {
    D4_NUM(small_room_rev, room_decay_sec, "Decay"),
    D4_MS(small_room_rev, room_predelay_time, "Predelay"),
    D4_NUM(small_room_rev, room_lf_decay_time, "LF Decay"),
    D4_NUM(small_room_rev, room_hf_damping, "HF Damping"),
    D4_NUM(small_room_rev, room_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(small_room_rev, room_diffusn1, "Diffusion 1"),
    D4_NUM(small_room_rev, diffusion2, "Diffusion 2"),
    D4_NUM(small_room_rev, room_decay_definition, "Decay Def"),
    D4_RATE(small_room_rev, room_detune_rate, "Detune Rate", lfo_rate_hz),
    D4_NUM(small_room_rev, depth, "Detune Depth"),
    D4_NUM(small_room_rev, room_primary_send, "Primary Send"),
    D4_MS(small_room_rev, ref1_time, "Ref 1 Time"),
    D4_NUM(small_room_rev, ms_level, "Ref 1 Level"),
    D4_NUM(small_room_rev, send, "Ref 1 Send"),
    D4_MS(small_room_rev, ref2_time, "Ref 2 Time"),
    D4_NUM(small_room_rev, ms_level_2, "Ref 2 Level"),
    D4_NUM(small_room_rev, send_2, "Ref 2 Send"),
    D4_NUM(small_room_rev, position_balance, "Pos Balance 1"),
    D4_NUM(small_room_rev, position_balance_2, "Pos Balance 2"),
    D4_NUM(small_room_rev, position_balance_3, "Pos Balance 3"),
    D4_FIXED(small_room_rev, volume, "Volume", 127),
    D4_FIXED(small_room_rev, mix, "Mix", 127),
};
_Static_assert(D4_small_room_rev_KNOB_COUNT ==
                   (int)(sizeof(k_small_room_rev_knobs) / sizeof(k_small_room_rev_knobs[0])),
               "small_room_rev knobs cover its setup rows");
static const int k_small_room_rev_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_small_room_rev_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
};
static const rr_page k_small_room_rev_pages[] = {
    {.name = "Page 1", .knobs = k_small_room_rev_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_small_room_rev_page_2, .knobCount = 10},
};

/* Large Plate */
#define D4_LARGE_PLATE_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(large_plate, key, member, name, minimum, maximum, def)
enum {
  DP4_LARGE_PLATE_SETUP_KNOBS(D4_LARGE_PLATE_KNOB) D4_large_plate_KNOB_COUNT =
      0 DP4_LARGE_PLATE_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_LARGE_PLATE_KNOB
static const rr_param k_large_plate_knobs[] = {
    D4_NUM(large_plate, large_plate_decay_sec, "Decay"),
    D4_MS(large_plate, plate_predelay_time, "Predelay"),
    D4_NUM(large_plate, large_plate_hf_damping, "HF Damping"),
    D4_NUM(large_plate, large_plate_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(large_plate, plate_diffsn1, "Diffusion 1"),
    D4_NUM(large_plate, diffusion2, "Diffusion 2"),
    D4_NUM(large_plate, plate_decay_definition, "Decay Def"),
    D4_NUM(large_plate, early_ref_levels, "Early Ref 1"),
    D4_NUM(large_plate, early_ref_levels_2, "Early Ref 2"),
    D4_NUM(large_plate, early_ref_levels_3, "Early Ref 3"),
    D4_NUM(large_plate, early_ref_levels_4, "Early Ref 4"),
    D4_NUM(large_plate, left_right_balance, "L/R Balance"),
    D4_FIXED(large_plate, volume, "Volume", 127),
    D4_FIXED(large_plate, mix, "Mix", 127),
};
_Static_assert(D4_large_plate_KNOB_COUNT ==
                   (int)(sizeof(k_large_plate_knobs) / sizeof(k_large_plate_knobs[0])),
               "large_plate knobs cover its setup rows");
static const int k_large_plate_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_large_plate_page_2[] = {
    12,
    13,
};
static const rr_page k_large_plate_pages[] = {
    {.name = "Page 1", .knobs = k_large_plate_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_large_plate_page_2, .knobCount = 2},
};

/* Small Plate */
#define D4_SMALL_PLATE_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(small_plate, key, member, name, minimum, maximum, def)
enum {
  DP4_SMALL_PLATE_SETUP_KNOBS(D4_SMALL_PLATE_KNOB) D4_small_plate_KNOB_COUNT =
      0 DP4_SMALL_PLATE_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_SMALL_PLATE_KNOB
static const rr_param k_small_plate_knobs[] = {
    D4_NUM(small_plate, small_plate_decay_sec, "Decay"),
    D4_MS(small_plate, plate_predelay_time, "Predelay"),
    D4_NUM(small_plate, small_plate_hf_damping, "HF Damping"),
    D4_NUM(small_plate, small_plate_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(small_plate, plate_diffsn1, "Diffusion 1"),
    D4_NUM(small_plate, diffusion2, "Diffusion 2"),
    D4_NUM(small_plate, plate_decay_definition, "Decay Def"),
    D4_NUM(small_plate, early_ref_levels, "Early Ref 1"),
    D4_NUM(small_plate, early_ref_levels_2, "Early Ref 2"),
    D4_NUM(small_plate, early_ref_levels_3, "Early Ref 3"),
    D4_NUM(small_plate, early_ref_levels_4, "Early Ref 4"),
    D4_NUM(small_plate, left_right_balance, "L/R Balance"),
    D4_FIXED(small_plate, volume, "Volume", 127),
    D4_FIXED(small_plate, mix, "Mix", 127),
};
_Static_assert(D4_small_plate_KNOB_COUNT ==
                   (int)(sizeof(k_small_plate_knobs) / sizeof(k_small_plate_knobs[0])),
               "small_plate knobs cover its setup rows");
static const int k_small_plate_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_small_plate_page_2[] = {
    12,
    13,
};
static const rr_page k_small_plate_pages[] = {
    {.name = "Page 1", .knobs = k_small_plate_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_small_plate_page_2, .knobCount = 2},
};

/* NonLin Reverb 1 */
#define D4_NONLIN_REVERB1_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(nonlin_reverb1, key, member, name, minimum, maximum, def)
enum {
  DP4_NONLIN_REVERB1_SETUP_KNOBS(D4_NONLIN_REVERB1_KNOB) D4_nonlin_reverb1_KNOB_COUNT =
      0 DP4_NONLIN_REVERB1_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_NONLIN_REVERB1_KNOB
static const rr_param k_nonlin_reverb1_knobs[] = {
    D4_NUM(nonlin_reverb1, env_levels_1_5, "Env Level 1"),
    D4_NUM(nonlin_reverb1, env_levels_1_5_2, "Env Level 2"),
    D4_NUM(nonlin_reverb1, env_levels_1_5_3, "Env Level 3"),
    D4_NUM(nonlin_reverb1, env_levels_1_5_4, "Env Level 4"),
    D4_NUM(nonlin_reverb1, env_levels_1_5_5, "Env Level 5"),
    D4_NUM(nonlin_reverb1, env_levels_6_9, "Env Level 6"),
    D4_NUM(nonlin_reverb1, env_levels_6_9_2, "Env Level 7"),
    D4_NUM(nonlin_reverb1, env_levels_6_9_3, "Env Level 8"),
    D4_NUM(nonlin_reverb1, env_levels_6_9_4, "Env Level 9"),
    D4_NUM(nonlin_reverb1, non_lin_hf_damping, "HF Damping"),
    D4_NUM(nonlin_reverb1, non_lin_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(nonlin_reverb1, nlin_diffusn1, "Diffusion 1"),
    D4_NUM(nonlin_reverb1, diffusion2, "Diffusion 2"),
    D4_NUM(nonlin_reverb1, nlin_density1, "Density 1"),
    D4_NUM(nonlin_reverb1, density2, "Density 2"),
    D4_NUM(nonlin_reverb1, non_lin_primary_send, "Primary Send"),
    D4_MS(nonlin_reverb1, ref1_time, "Ref 1 Time"),
    D4_NUM(nonlin_reverb1, ms_send, "Ref 1 Send"),
    D4_MS(nonlin_reverb1, ref2_time, "Ref 2 Time"),
    D4_NUM(nonlin_reverb1, ms_send_2, "Ref 2 Send"),
    D4_NUM(nonlin_reverb1, left_right_balance, "L/R Balance"),
    D4_FIXED(nonlin_reverb1, volume, "Volume", 127),
    D4_FIXED(nonlin_reverb1, mix, "Mix", 127),
};
_Static_assert(D4_nonlin_reverb1_KNOB_COUNT ==
                   (int)(sizeof(k_nonlin_reverb1_knobs) / sizeof(k_nonlin_reverb1_knobs[0])),
               "nonlin_reverb1 knobs cover its setup rows");
static const int k_nonlin_reverb1_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_nonlin_reverb1_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
};
static const rr_page k_nonlin_reverb1_pages[] = {
    {.name = "Page 1", .knobs = k_nonlin_reverb1_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_nonlin_reverb1_page_2, .knobCount = 11},
};

/* NonLin Reverb 2 */
#define D4_NONLIN_REVERB2_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(nonlin_reverb2, key, member, name, minimum, maximum, def)
enum {
  DP4_NONLIN_REVERB2_SETUP_KNOBS(D4_NONLIN_REVERB2_KNOB) D4_nonlin_reverb2_KNOB_COUNT =
      0 DP4_NONLIN_REVERB2_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_NONLIN_REVERB2_KNOB
static const rr_param k_nonlin_reverb2_knobs[] = {
    D4_NUM(nonlin_reverb2, env_levels_1_5, "Env Level 1"),
    D4_NUM(nonlin_reverb2, env_levels_1_5_2, "Env Level 2"),
    D4_NUM(nonlin_reverb2, env_levels_1_5_3, "Env Level 3"),
    D4_NUM(nonlin_reverb2, env_levels_1_5_4, "Env Level 4"),
    D4_NUM(nonlin_reverb2, env_levels_1_5_5, "Env Level 5"),
    D4_NUM(nonlin_reverb2, env_levels_6_9, "Env Level 6"),
    D4_NUM(nonlin_reverb2, env_levels_6_9_2, "Env Level 7"),
    D4_NUM(nonlin_reverb2, env_levels_6_9_3, "Env Level 8"),
    D4_NUM(nonlin_reverb2, env_levels_6_9_4, "Env Level 9"),
    D4_NUM(nonlin_reverb2, non_lin_hf_damping, "HF Damping"),
    D4_NUM(nonlin_reverb2, non_lin_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(nonlin_reverb2, nlin_diffusn1, "Diffusion 1"),
    D4_NUM(nonlin_reverb2, diffusion2, "Diffusion 2"),
    D4_NUM(nonlin_reverb2, nlin_density1, "Density 1"),
    D4_NUM(nonlin_reverb2, density2, "Density 2"),
    D4_NUM(nonlin_reverb2, non_lin_primary_send, "Primary Send"),
    D4_MS(nonlin_reverb2, ref1_time, "Ref 1 Time"),
    D4_NUM(nonlin_reverb2, ms_send, "Ref 1 Send"),
    D4_MS(nonlin_reverb2, ref2_time, "Ref 2 Time"),
    D4_NUM(nonlin_reverb2, ms_send_2, "Ref 2 Send"),
    D4_NUM(nonlin_reverb2, left_right_balance, "L/R Balance"),
    D4_FIXED(nonlin_reverb2, volume, "Volume", 127),
    D4_FIXED(nonlin_reverb2, mix, "Mix", 127),
};
_Static_assert(D4_nonlin_reverb2_KNOB_COUNT ==
                   (int)(sizeof(k_nonlin_reverb2_knobs) / sizeof(k_nonlin_reverb2_knobs[0])),
               "nonlin_reverb2 knobs cover its setup rows");
static const int k_nonlin_reverb2_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_nonlin_reverb2_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
};
static const rr_page k_nonlin_reverb2_pages[] = {
    {.name = "Page 1", .knobs = k_nonlin_reverb2_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_nonlin_reverb2_page_2, .knobCount = 11},
};

/* NonLin Reverb 3 */
#define D4_NONLIN_REVERB3_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(nonlin_reverb3, key, member, name, minimum, maximum, def)
enum {
  DP4_NONLIN_REVERB3_SETUP_KNOBS(D4_NONLIN_REVERB3_KNOB) D4_nonlin_reverb3_KNOB_COUNT =
      0 DP4_NONLIN_REVERB3_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_NONLIN_REVERB3_KNOB
static const rr_param k_nonlin_reverb3_knobs[] = {
    D4_NUM(nonlin_reverb3, env_levels_1_5, "Env Level 1"),
    D4_NUM(nonlin_reverb3, env_levels_1_5_2, "Env Level 2"),
    D4_NUM(nonlin_reverb3, env_levels_1_5_3, "Env Level 3"),
    D4_NUM(nonlin_reverb3, env_levels_1_5_4, "Env Level 4"),
    D4_NUM(nonlin_reverb3, env_levels_1_5_5, "Env Level 5"),
    D4_NUM(nonlin_reverb3, env_levels_6_9, "Env Level 6"),
    D4_NUM(nonlin_reverb3, env_levels_6_9_2, "Env Level 7"),
    D4_NUM(nonlin_reverb3, env_levels_6_9_3, "Env Level 8"),
    D4_NUM(nonlin_reverb3, env_levels_6_9_4, "Env Level 9"),
    D4_NUM(nonlin_reverb3, non_lin_hf_damping, "HF Damping"),
    D4_NUM(nonlin_reverb3, non_lin_hf_bandwidth, "HF Bandwidth"),
    D4_NUM(nonlin_reverb3, nlin_diffusn1, "Diffusion 1"),
    D4_NUM(nonlin_reverb3, diffusion2, "Diffusion 2"),
    D4_NUM(nonlin_reverb3, nlin_density1, "Density 1"),
    D4_NUM(nonlin_reverb3, density2, "Density 2"),
    D4_NUM(nonlin_reverb3, non_lin_primary_send, "Primary Send"),
    D4_MS(nonlin_reverb3, ref1_time, "Ref 1 Time"),
    D4_NUM(nonlin_reverb3, ms_send, "Ref 1 Send"),
    D4_MS(nonlin_reverb3, ref2_time, "Ref 2 Time"),
    D4_NUM(nonlin_reverb3, ms_send_2, "Ref 2 Send"),
    D4_NUM(nonlin_reverb3, left_right_balance, "L/R Balance"),
    D4_FIXED(nonlin_reverb3, volume, "Volume", 127),
    D4_FIXED(nonlin_reverb3, mix, "Mix", 127),
};
_Static_assert(D4_nonlin_reverb3_KNOB_COUNT ==
                   (int)(sizeof(k_nonlin_reverb3_knobs) / sizeof(k_nonlin_reverb3_knobs[0])),
               "nonlin_reverb3 knobs cover its setup rows");
static const int k_nonlin_reverb3_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_nonlin_reverb3_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
};
static const rr_page k_nonlin_reverb3_pages[] = {
    {.name = "Page 1", .knobs = k_nonlin_reverb3_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_nonlin_reverb3_page_2, .knobCount = 11},
};

/* Gated Reverb */
#define D4_GATED_REVERB_KNOB(key, member, name, minimum, maximum, def)                             \
  D4_ENUM_ROW(gated_reverb, key, member, name, minimum, maximum, def)
enum {
  DP4_GATED_REVERB_SETUP_KNOBS(D4_GATED_REVERB_KNOB) D4_gated_reverb_KNOB_COUNT =
      0 DP4_GATED_REVERB_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_GATED_REVERB_KNOB
static const rr_param k_gated_reverb_knobs[] = {
    D4_NUM(gated_reverb, gate_attack, "Gate Attack"),
    D4_NUM(gated_reverb, hold_time, "Hold Time"),
    D4_NUM(gated_reverb, gate_decay, "Gate Decay"),
    D4_NUM(gated_reverb, s_releas_time, "Release Time"),
    D4_DB(gated_reverb, gated_trigger_thresholdd_b, "Trig Threshold"),
    D4_DB(gated_reverb, gated_retrigger_thresholdd_b, "Retrig Thresh"),
    D4_NUM(gated_reverb, gated_hf_damping, "HF Damping"),
    D4_NUM(gated_reverb, gated_diffus1, "Diffusion 1"),
    D4_NUM(gated_reverb, diffusion2, "Diffusion 2"),
    D4_NUM(gated_reverb, gated_decay_definition, "Decay Def"),
    D4_MS(gated_reverb, gated_slapback, "Slapback"),
    D4_NUM(gated_reverb, ms_level, "Slap Level"),
    D4_NUM(gated_reverb, early_refs, "Early Ref 1"),
    D4_NUM(gated_reverb, early_refs_2, "Early Ref 2"),
    D4_NUM(gated_reverb, early_refs_3, "Early Ref 3"),
    D4_NUM(gated_reverb, early_refs_4, "Early Ref 4"),
    D4_NUM(gated_reverb, left_right_balance, "L/R Balance"),
    D4_FIXED(gated_reverb, volume, "Volume", 127),
    D4_FIXED(gated_reverb, mix, "Mix", 127),
};
_Static_assert(D4_gated_reverb_KNOB_COUNT ==
                   (int)(sizeof(k_gated_reverb_knobs) / sizeof(k_gated_reverb_knobs[0])),
               "gated_reverb knobs cover its setup rows");
static const int k_gated_reverb_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_gated_reverb_page_2[] = {
    12, 13, 14, 15, 16, 17, 18,
};
static const rr_page k_gated_reverb_pages[] = {
    {.name = "Page 1", .knobs = k_gated_reverb_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_gated_reverb_page_2, .knobCount = 7},
};

/* Reverse Reverb */
#define D4_REVERSE_REVERB_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(reverse_reverb, key, member, name, minimum, maximum, def)
enum {
  DP4_REVERSE_REVERB_SETUP_KNOBS(D4_REVERSE_REVERB_KNOB) D4_reverse_reverb_KNOB_COUNT =
      0 DP4_REVERSE_REVERB_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_REVERSE_REVERB_KNOB
static const rr_param k_reverse_reverb_knobs[] = {
    D4_NUM(reverse_reverb, reverse_envelope_hold_time, "Env Hold"),
    D4_NUM(reverse_reverb, rev_attack, "Rev Attack"),
    D4_NUM(reverse_reverb, release, "Release"),
    D4_DB(reverse_reverb, reverse_trigger_threshold_db, "Trig Threshold"),
    D4_NUM(reverse_reverb, reverse_hf_damping, "HF Damping"),
    D4_NUM(reverse_reverb, rev_difusion1, "Diffusion 1"),
    D4_NUM(reverse_reverb, diffusion2, "Diffusion 2"),
    D4_NUM(reverse_reverb, reverse_decay_definition, "Decay Def"),
    D4_MS(reverse_reverb, reverse_slapback, "Slapback"),
    D4_NUM(reverse_reverb, ms_level, "Slap Level"),
    D4_FIXED(reverse_reverb, volume, "Volume", 127),
    D4_FIXED(reverse_reverb, mix, "Mix", 127),
};
_Static_assert(D4_reverse_reverb_KNOB_COUNT ==
                   (int)(sizeof(k_reverse_reverb_knobs) / sizeof(k_reverse_reverb_knobs[0])),
               "reverse_reverb knobs cover its setup rows");

/* Reverse Reverb 2 */
#define D4_REVERSE_REVERB2_KNOB(key, member, name, minimum, maximum, def)                          \
  D4_ENUM_ROW(reverse_reverb2, key, member, name, minimum, maximum, def)
enum {
  DP4_REVERSE_REVERB2_SETUP_KNOBS(D4_REVERSE_REVERB2_KNOB) D4_reverse_reverb2_KNOB_COUNT =
      0 DP4_REVERSE_REVERB2_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_REVERSE_REVERB2_KNOB
static const rr_param k_reverse_reverb2_knobs[] = {
    D4_NUM(reverse_reverb2, reverse_envelope_hold_time, "Env Hold"),
    D4_NUM(reverse_reverb2, rev_attack, "Rev Attack"),
    D4_NUM(reverse_reverb2, release, "Release"),
    D4_DB(reverse_reverb2, reverse_trigger_threshold_db, "Trig Threshold"),
    D4_MS(reverse_reverb2, pre_trigger_memory_1000_ms, "Pre-Trig Mem"),
    D4_NUM(reverse_reverb2, reverse_hf_damping, "HF Damping"),
    D4_NUM(reverse_reverb2, rev_difusion1, "Diffusion 1"),
    D4_NUM(reverse_reverb2, diffusion2, "Diffusion 2"),
    D4_NUM(reverse_reverb2, reverse_decay_definition, "Decay Def"),
    D4_FIXED(reverse_reverb2, volume, "Volume", 127),
    D4_FIXED(reverse_reverb2, mix, "Mix", 127),
};
_Static_assert(D4_reverse_reverb2_KNOB_COUNT ==
                   (int)(sizeof(k_reverse_reverb2_knobs) / sizeof(k_reverse_reverb2_knobs[0])),
               "reverse_reverb2 knobs cover its setup rows");

/* MultiTap Delay */
#define D4_MULTITAP_DELAY_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(multitap_delay, key, member, name, minimum, maximum, def)
enum {
  DP4_MULTITAP_DELAY_SETUP_KNOBS(D4_MULTITAP_DELAY_KNOB) D4_multitap_delay_KNOB_COUNT =
      0 DP4_MULTITAP_DELAY_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_MULTITAP_DELAY_KNOB
static const rr_param k_multitap_delay_knobs[] = {
    D4_MS(multitap_delay, multi_tap1_time, "Tap 1 Time"),
    D4_NUM(multitap_delay, ms_level, "Tap 1 Level"),
    D4_NUM(multitap_delay, multi_tap1_regen, "Tap 1 Regen"),
    D4_NUM(multitap_delay, pan, "Tap 1 Pan"),
    D4_MS(multitap_delay, multi_tap2_time, "Tap 2 Time"),
    D4_NUM(multitap_delay, ms_level_2, "Tap 2 Level"),
    D4_NUM(multitap_delay, multi_tap2_regen, "Tap 2 Regen"),
    D4_NUM(multitap_delay, pan_2, "Tap 2 Pan"),
    D4_MS(multitap_delay, multi_tap3_time, "Tap 3 Time"),
    D4_NUM(multitap_delay, ms_level_3, "Tap 3 Level"),
    D4_NUM(multitap_delay, multi_tap3_regen, "Tap 3 Regen"),
    D4_NUM(multitap_delay, pan_3, "Tap 3 Pan"),
    D4_MS(multitap_delay, multi_tap4_time, "Tap 4 Time"),
    D4_NUM(multitap_delay, ms_level_4, "Tap 4 Level"),
    D4_NUM(multitap_delay, multi_tap4_regen, "Tap 4 Regen"),
    D4_NUM(multitap_delay, pan_4, "Tap 4 Pan"),
    D4_NUM(multitap_delay, multi_tap_regen_damping, "Regen Damping"),
    D4_FIXED(multitap_delay, volume, "Volume", 127),
    D4_FIXED(multitap_delay, mix, "Mix", 127),
};
_Static_assert(D4_multitap_delay_KNOB_COUNT ==
                   (int)(sizeof(k_multitap_delay_knobs) / sizeof(k_multitap_delay_knobs[0])),
               "multitap_delay knobs cover its setup rows");
static const int k_multitap_delay_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_multitap_delay_page_2[] = {
    12, 13, 14, 15, 16, 17, 18,
};
static const rr_page k_multitap_delay_pages[] = {
    {.name = "Page 1", .knobs = k_multitap_delay_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_multitap_delay_page_2, .knobCount = 7},
};

/* 3.3 sec DDL 2U */
#define D4_DDL_2U_KNOB(key, member, name, minimum, maximum, def)                                   \
  D4_ENUM_ROW(ddl_2u, key, member, name, minimum, maximum, def)
enum {
  DP4_DDL_2U_SETUP_KNOBS(D4_DDL_2U_KNOB) D4_ddl_2u_KNOB_COUNT =
      0 DP4_DDL_2U_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_DDL_2U_KNOB
static const rr_param k_ddl_2u_knobs[] = {
    D4_MS(ddl_2u, delay_time_ms, "Delay Time"),
    D4_NUM(ddl_2u, regen, "Regen"),
    D4_NUM(ddl_2u, pan, "Pan"),
    D4_NUM(ddl_2u, damping, "Regen Damping"),
    D4_CHOICE(ddl_2u, mode, "Delay Mode", k_dp4_delay_mode),
    D4_FIXED(ddl_2u, volume, "Volume", 127),
    D4_FIXED(ddl_2u, mix, "Mix", 127),
};
_Static_assert(D4_ddl_2u_KNOB_COUNT == (int)(sizeof(k_ddl_2u_knobs) / sizeof(k_ddl_2u_knobs[0])),
               "ddl_2u knobs cover its setup rows");

/* Dual Delay */
#define D4_DUAL_DELAY_KNOB(key, member, name, minimum, maximum, def)                               \
  D4_ENUM_ROW(dual_delay, key, member, name, minimum, maximum, def)
enum {
  DP4_DUAL_DELAY_SETUP_KNOBS(D4_DUAL_DELAY_KNOB) D4_dual_delay_KNOB_COUNT =
      0 DP4_DUAL_DELAY_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_DUAL_DELAY_KNOB
static const rr_param k_dual_delay_knobs[] = {
    D4_MS(dual_delay, left_input_delay_time_ms, "L Delay"),
    D4_NUM(dual_delay, knob_3, "L Fine"),
    D4_NUM(dual_delay, left_input_delay_regen, "L Regen"),
    D4_NUM(dual_delay, pan, "L Pan"),
    D4_MS(dual_delay, right_input_delay_time_ms, "R Delay"),
    D4_NUM(dual_delay, knob_8, "R Fine"),
    D4_NUM(dual_delay, right_input_delay_regen, "R Regen"),
    D4_NUM(dual_delay, pan_2, "R Pan"),
    D4_NUM(dual_delay, dual_delay_cross_regen, "Cross Regen"),
    D4_NUM(dual_delay, dual_delay_regen_damping, "Regen Damping"),
    D4_FIXED(dual_delay, volume, "Volume", 127),
    D4_FIXED(dual_delay, mix, "Mix", 127),
};
_Static_assert(D4_dual_delay_KNOB_COUNT ==
                   (int)(sizeof(k_dual_delay_knobs) / sizeof(k_dual_delay_knobs[0])),
               "dual_delay knobs cover its setup rows");

/* Tempo Delay */
#define D4_TEMPO_DELAY_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(tempo_delay, key, member, name, minimum, maximum, def)
enum {
  DP4_TEMPO_DELAY_SETUP_KNOBS(D4_TEMPO_DELAY_KNOB) D4_tempo_delay_KNOB_COUNT =
      0 DP4_TEMPO_DELAY_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_TEMPO_DELAY_KNOB
static const rr_param k_tempo_delay_knobs[] = {
    D4_CHOICE(tempo_delay, tempo_delay_time, "Note", k_dp4_note),
    D4_NUM(tempo_delay, internal_clock_tempo_120_bpm, "Clock BPM"),
    D4_NUM(tempo_delay, tempo_delay_fine_tune, "Fine Tune"),
    D4_NUM(tempo_delay, tempo_delay_regen, "Regen"),
    D4_NUM(tempo_delay, pan, "Pan"),
    D4_NUM(tempo_delay, tempo_delay_regen_damping, "Regen Damping"),
    D4_FIXED(tempo_delay, volume, "Volume", 127),
    D4_FIXED(tempo_delay, mix, "Mix", 127),
};
_Static_assert(D4_tempo_delay_KNOB_COUNT ==
                   (int)(sizeof(k_tempo_delay_knobs) / sizeof(k_tempo_delay_knobs[0])),
               "tempo_delay knobs cover its setup rows");

/* EQ-DDL with LFO */
#define D4_EQ_DDL_WITH_LFO_KNOB(key, member, name, minimum, maximum, def)                          \
  D4_ENUM_ROW(eq_ddl_with_lfo, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_DDL_WITH_LFO_SETUP_KNOBS(D4_EQ_DDL_WITH_LFO_KNOB) D4_eq_ddl_with_lfo_KNOB_COUNT =
      0 DP4_EQ_DDL_WITH_LFO_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_DDL_WITH_LFO_KNOB
static const rr_param k_eq_ddl_with_lfo_knobs[] = {
    D4_MS(eq_ddl_with_lfo, ddl_lfoleft_delay_time_ms, "L Delay"),
    D4_MS(eq_ddl_with_lfo, ddl_lforight_delay_time_ms, "R Delay"),
    D4_RATE(eq_ddl_with_lfo, ddl_lfolforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(eq_ddl_with_lfo, width, "LFO Width"),
    D4_CHOICE(eq_ddl_with_lfo, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_NUM(eq_ddl_with_lfo, ddl_lfodelay_regen, "Delay Regen"),
    D4_NUM(eq_ddl_with_lfo, ddl_lfocross_regen, "Cross Regen"),
    D4_NUM(eq_ddl_with_lfo, ddl_lforegen_damping, "Regen Damping"),
    D4_CHOICE(eq_ddl_with_lfo, ddl_lforight_delay_input, "R Delay In", k_dp4_off_on),
    D4_NUM(eq_ddl_with_lfo, ddl_lforight_output_level, "R Output"),
    D4_HZ(eq_ddl_with_lfo, bass_fc, "Bass Fc"),
    D4_DB(eq_ddl_with_lfo, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_ddl_with_lfo, treble_fc, "Treble Fc"),
    D4_DB(eq_ddl_with_lfo, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_ddl_with_lfo, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_ddl_with_lfo, volume, "Volume", 127),
    D4_FIXED(eq_ddl_with_lfo, mix, "Mix", 127),
};
_Static_assert(D4_eq_ddl_with_lfo_KNOB_COUNT ==
                   (int)(sizeof(k_eq_ddl_with_lfo_knobs) / sizeof(k_eq_ddl_with_lfo_knobs[0])),
               "eq_ddl_with_lfo knobs cover its setup rows");
static const int k_eq_ddl_with_lfo_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_ddl_with_lfo_page_2[] = {
    12, 13, 14, 15, 16,
};
static const rr_page k_eq_ddl_with_lfo_pages[] = {
    {.name = "Page 1", .knobs = k_eq_ddl_with_lfo_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_ddl_with_lfo_page_2, .knobCount = 5},
};

/* Pitch Shifter */
#define D4_PITCH_SHIFTER_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(pitch_shifter, key, member, name, minimum, maximum, def)
enum {
  DP4_PITCH_SHIFTER_SETUP_KNOBS(D4_PITCH_SHIFTER_KNOB) D4_pitch_shifter_KNOB_COUNT =
      0 DP4_PITCH_SHIFTER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_PITCH_SHIFTER_KNOB
static const rr_param k_pitch_shifter_knobs[] = {
    D4_NUM(pitch_shifter, pitch_shifter_vc1_semi, "Vc1 Semi"),
    D4_NUM(pitch_shifter, fine, "Vc1 Fine"),
    D4_NUM(pitch_shifter, pitch_shifter_vc1_level, "Vc1 Level"),
    D4_NUM(pitch_shifter, pan, "Vc1 Pan"),
    D4_NUM(pitch_shifter, pitch_shifter_vc2_semi, "Vc2 Semi"),
    D4_NUM(pitch_shifter, fine_2, "Vc2 Fine"),
    D4_NUM(pitch_shifter, pitch_shifter_vc2_level, "Vc2 Level"),
    D4_NUM(pitch_shifter, pan_2, "Vc2 Pan"),
    D4_CHOICE(pitch_shifter, delay_vs_quality, "Delay/Quality", k_dp4_pitch_quality),
    D4_RATE(pitch_shifter, pitch_shifter_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(pitch_shifter, width, "LFO Width"),
    D4_FIXED(pitch_shifter, volume, "Volume", 127),
    D4_FIXED(pitch_shifter, mix, "Mix", 127),
};
_Static_assert(D4_pitch_shifter_KNOB_COUNT ==
                   (int)(sizeof(k_pitch_shifter_knobs) / sizeof(k_pitch_shifter_knobs[0])),
               "pitch_shifter knobs cover its setup rows");
static const int k_pitch_shifter_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_pitch_shifter_page_2[] = {
    12,
};
static const rr_page k_pitch_shifter_pages[] = {
    {.name = "Page 1", .knobs = k_pitch_shifter_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_pitch_shifter_page_2, .knobCount = 1},
};

/* Pitch Shift 2U */
#define D4_PITCH_SHIFT_2U_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(pitch_shift_2u, key, member, name, minimum, maximum, def)
enum {
  DP4_PITCH_SHIFT_2U_SETUP_KNOBS(D4_PITCH_SHIFT_2U_KNOB) D4_pitch_shift_2u_KNOB_COUNT =
      0 DP4_PITCH_SHIFT_2U_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_PITCH_SHIFT_2U_KNOB
static const rr_param k_pitch_shift_2u_knobs[] = {
    D4_NUM(pitch_shift_2u, pitch_shifter_vc1_semi, "Vc1 Semi"),
    D4_NUM(pitch_shift_2u, fine, "Vc1 Fine"),
    D4_NUM(pitch_shift_2u, pitch_shifter_vc1_level, "Vc1 Level"),
    D4_NUM(pitch_shift_2u, pan, "Vc1 Pan"),
    D4_NUM(pitch_shift_2u, pitch_shifter_vc2_semi, "Vc2 Semi"),
    D4_NUM(pitch_shift_2u, fine_2, "Vc2 Fine"),
    D4_NUM(pitch_shift_2u, pitch_shifter_vc2_level, "Vc2 Level"),
    D4_NUM(pitch_shift_2u, pan_2, "Vc2 Pan"),
    D4_RATE(pitch_shift_2u, pitch_shifter_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(pitch_shift_2u, width, "LFO Width"),
    D4_FIXED(pitch_shift_2u, volume, "Volume", 127),
    D4_FIXED(pitch_shift_2u, mix, "Mix", 127),
};
_Static_assert(D4_pitch_shift_2u_KNOB_COUNT ==
                   (int)(sizeof(k_pitch_shift_2u_knobs) / sizeof(k_pitch_shift_2u_knobs[0])),
               "pitch_shift_2u knobs cover its setup rows");

/* Pitch Shift-DDL */
#define D4_PITCHSHIFT_DDL_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(pitchshift_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_PITCHSHIFT_DDL_SETUP_KNOBS(D4_PITCHSHIFT_DDL_KNOB) D4_pitchshift_ddl_KNOB_COUNT =
      0 DP4_PITCHSHIFT_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_PITCHSHIFT_DDL_KNOB
static const rr_param k_pitchshift_ddl_knobs[] = {
    D4_NUM(pitchshift_ddl, pitch_shift_vc1_semi, "Vc1 Semi"),
    D4_NUM(pitchshift_ddl, fine, "Vc1 Fine"),
    D4_NUM(pitchshift_ddl, pitch_shift_vc1_level, "Vc1 Level"),
    D4_NUM(pitchshift_ddl, pan, "Vc1 Pan"),
    D4_NUM(pitchshift_ddl, pitch_shift_vc2_semi, "Vc2 Semi"),
    D4_NUM(pitchshift_ddl, fine_2, "Vc2 Fine"),
    D4_NUM(pitchshift_ddl, pitch_shift_vc2_level, "Vc2 Level"),
    D4_NUM(pitchshift_ddl, pan_2, "Vc2 Pan"),
    D4_NUM(pitchshift_ddl, pitch_shift_dry_level_to_ddl, "Dry to Delay"),
    D4_MS(pitchshift_ddl, pitch_shift_left_delay_time_ms, "L Delay"),
    D4_MS(pitchshift_ddl, pitch_shift_right_delay_time_ms, "R Delay"),
    D4_NUM(pitchshift_ddl, pitch_shift_delay_mix, "Delay Mix"),
    D4_NUM(pitchshift_ddl, regen, "Regen"),
    D4_FIXED(pitchshift_ddl, volume, "Volume", 127),
    D4_FIXED(pitchshift_ddl, mix, "Mix", 127),
};
_Static_assert(D4_pitchshift_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_pitchshift_ddl_knobs) / sizeof(k_pitchshift_ddl_knobs[0])),
               "pitchshift_ddl knobs cover its setup rows");
static const int k_pitchshift_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_pitchshift_ddl_page_2[] = {
    12,
    13,
    14,
};
static const rr_page k_pitchshift_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_pitchshift_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_pitchshift_ddl_page_2, .knobCount = 3},
};

/* Fast Pitch Shift */
#define D4_FAST_PITCH_SHIFT_KNOB(key, member, name, minimum, maximum, def)                         \
  D4_ENUM_ROW(fast_pitch_shift, key, member, name, minimum, maximum, def)
enum {
  DP4_FAST_PITCH_SHIFT_SETUP_KNOBS(D4_FAST_PITCH_SHIFT_KNOB) D4_fast_pitch_shift_KNOB_COUNT =
      0 DP4_FAST_PITCH_SHIFT_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_FAST_PITCH_SHIFT_KNOB
static const rr_param k_fast_pitch_shift_knobs[] = {
    D4_NUM(fast_pitch_shift, pitch_shifter_vc1_fine, "Vc1 Fine"),
    D4_NUM(fast_pitch_shift, pitch_shifter_vc1_level, "Vc1 Level"),
    D4_NUM(fast_pitch_shift, pan, "Vc1 Pan"),
    D4_NUM(fast_pitch_shift, pitch_shifter_vc2_fine, "Vc2 Fine"),
    D4_NUM(fast_pitch_shift, pitch_shifter_vc2_level, "Vc2 Level"),
    D4_NUM(fast_pitch_shift, pan_2, "Vc2 Pan"),
    D4_RATE(fast_pitch_shift, pitch_shifter_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(fast_pitch_shift, width, "LFO Width"),
    D4_FIXED(fast_pitch_shift, volume, "Volume", 127),
    D4_FIXED(fast_pitch_shift, mix, "Mix", 127),
};
_Static_assert(D4_fast_pitch_shift_KNOB_COUNT ==
                   (int)(sizeof(k_fast_pitch_shift_knobs) / sizeof(k_fast_pitch_shift_knobs[0])),
               "fast_pitch_shift knobs cover its setup rows");

/* 8 Voice Chorus */
#define D4_VOICE_CHORUS8_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(voice_chorus8, key, member, name, minimum, maximum, def)
enum {
  DP4_VOICE_CHORUS8_SETUP_KNOBS(D4_VOICE_CHORUS8_KNOB) D4_voice_chorus8_KNOB_COUNT =
      0 DP4_VOICE_CHORUS8_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_VOICE_CHORUS8_KNOB
static const rr_param k_voice_chorus8_knobs[] = {
    D4_RATE(voice_chorus8, k_8_v_chorus_lforate, "LFO Rate", voice_chorus_rate_hz),
    D4_NUM(voice_chorus8, width, "LFO Width"),
    D4_NUM(voice_chorus8, k_8_v_chorus_stereo_spread, "Stereo Spread"),
    D4_NUM(voice_chorus8, k_8_v_chorus_regen, "Regen"),
    D4_MS(voice_chorus8, k_8_v_chorus_left_regen_time_ms, "L Regen Time"),
    D4_MS(voice_chorus8, k_8_v_chorus_right_regen_time_ms, "R Regen Time"),
    D4_NUM(voice_chorus8, k_8_v_chorus_delay_regen, "Delay Regen"),
    D4_FIXED(voice_chorus8, volume, "Volume", 127),
    D4_FIXED(voice_chorus8, mix, "Mix", 127),
};
_Static_assert(D4_voice_chorus8_KNOB_COUNT ==
                   (int)(sizeof(k_voice_chorus8_knobs) / sizeof(k_voice_chorus8_knobs[0])),
               "voice_chorus8 knobs cover its setup rows");

/* Flanger */
#define D4_FLANGER_KNOB(key, member, name, minimum, maximum, def)                                  \
  D4_ENUM_ROW(flanger, key, member, name, minimum, maximum, def)
enum {
  DP4_FLANGER_SETUP_KNOBS(D4_FLANGER_KNOB) D4_flanger_KNOB_COUNT =
      0 DP4_FLANGER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_FLANGER_KNOB
static const rr_param k_flanger_knobs[] = {
    D4_RATE(flanger, flanger_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(flanger, width, "LFO Width"),
    D4_NUM(flanger, flanger_center, "Center"),
    D4_NUM(flanger, flanger_regen, "Regen"),
    D4_FIXED(flanger, volume, "Volume", 127),
    D4_FIXED(flanger, mix, "Mix", 127),
};
_Static_assert(D4_flanger_KNOB_COUNT == (int)(sizeof(k_flanger_knobs) / sizeof(k_flanger_knobs[0])),
               "flanger knobs cover its setup rows");

/* Phaser-DDL */
#define D4_PHASER_DDL_KNOB(key, member, name, minimum, maximum, def)                               \
  D4_ENUM_ROW(phaser_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_PHASER_DDL_SETUP_KNOBS(D4_PHASER_DDL_KNOB) D4_phaser_ddl_KNOB_COUNT =
      0 DP4_PHASER_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_PHASER_DDL_KNOB
static const rr_param k_phaser_ddl_knobs[] = {
    D4_RATE(phaser_ddl, phaser_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(phaser_ddl, width, "LFO Width"),
    D4_NUM(phaser_ddl, phaser_center, "Center"),
    D4_NUM(phaser_ddl, phaser_feedback, "Feedback"),
    D4_NUM(phaser_ddl, phaser_notch_depth, "Notch Depth"),
    D4_CHOICE(phaser_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_RATE(phaser_ddl, phaser_sample_hold_rate, "S&H Rate", sample_hold_rate_hz),
    D4_MS(phaser_ddl, phaser_left_delay_time_ms, "L Delay"),
    D4_MS(phaser_ddl, phaser_right_delay_time_ms, "R Delay"),
    D4_NUM(phaser_ddl, phaser_delay_feedback, "Delay Feedback"),
    D4_FIXED(phaser_ddl, volume, "Volume", 127),
    D4_FIXED(phaser_ddl, mix, "Mix", 127),
};
_Static_assert(D4_phaser_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_phaser_ddl_knobs) / sizeof(k_phaser_ddl_knobs[0])),
               "phaser_ddl knobs cover its setup rows");

/* EQ-Chorus-DDL */
#define D4_EQ_CHORUS_DDL_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(eq_chorus_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_CHORUS_DDL_SETUP_KNOBS(D4_EQ_CHORUS_DDL_KNOB) D4_eq_chorus_ddl_KNOB_COUNT =
      0 DP4_EQ_CHORUS_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_CHORUS_DDL_KNOB
static const rr_param k_eq_chorus_ddl_knobs[] = {
    D4_RATE(eq_chorus_ddl, chorus_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(eq_chorus_ddl, width, "LFO Width"),
    D4_NUM(eq_chorus_ddl, chorus_center, "Center"),
    D4_CHOICE(eq_chorus_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_MS(eq_chorus_ddl, chorus_left_delay_time_ms, "L Delay"),
    D4_MS(eq_chorus_ddl, chorus_right_delay_time_ms, "R Delay"),
    D4_NUM(eq_chorus_ddl, chorus_delay_regen, "Delay Regen"),
    D4_MS(eq_chorus_ddl, chorus_left_echo_time_ms, "L Echo"),
    D4_MS(eq_chorus_ddl, chorus_right_echo_time_ms, "R Echo"),
    D4_NUM(eq_chorus_ddl, chorus_echo_level, "Echo Level"),
    D4_HZ(eq_chorus_ddl, bass_fc, "Bass Fc"),
    D4_DB(eq_chorus_ddl, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_chorus_ddl, treble_fc, "Treble Fc"),
    D4_DB(eq_chorus_ddl, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_chorus_ddl, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_chorus_ddl, volume, "Volume", 127),
    D4_FIXED(eq_chorus_ddl, mix, "Mix", 127),
};
_Static_assert(D4_eq_chorus_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_eq_chorus_ddl_knobs) / sizeof(k_eq_chorus_ddl_knobs[0])),
               "eq_chorus_ddl knobs cover its setup rows");
static const int k_eq_chorus_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_chorus_ddl_page_2[] = {
    12, 13, 14, 15, 16,
};
static const rr_page k_eq_chorus_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_eq_chorus_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_chorus_ddl_page_2, .knobCount = 5},
};

/* EQ-Flanger-DDL */
#define D4_EQ_FLANGER_DDL_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(eq_flanger_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_FLANGER_DDL_SETUP_KNOBS(D4_EQ_FLANGER_DDL_KNOB) D4_eq_flanger_ddl_KNOB_COUNT =
      0 DP4_EQ_FLANGER_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_FLANGER_DDL_KNOB
static const rr_param k_eq_flanger_ddl_knobs[] = {
    D4_RATE(eq_flanger_ddl, flanger_lforate, "LFO Rate", lfo_rate_hz),
    D4_NUM(eq_flanger_ddl, width, "LFO Width"),
    D4_NUM(eq_flanger_ddl, flanger_center, "Center"),
    D4_NUM(eq_flanger_ddl, flanger_feedback, "Feedback"),
    D4_NUM(eq_flanger_ddl, flanger_notch_depth, "Notch Depth"),
    D4_CHOICE(eq_flanger_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_RATE(eq_flanger_ddl, flanger_sample_hold_rate, "S&H Rate", sample_hold_rate_hz),
    D4_MS(eq_flanger_ddl, flanger_left_delay_time_ms, "L Delay"),
    D4_MS(eq_flanger_ddl, flanger_right_delay_time_ms, "R Delay"),
    D4_NUM(eq_flanger_ddl, flanger_delay_feedback, "Delay Feedback"),
    D4_MS(eq_flanger_ddl, flanger_left_echo_time_ms, "L Echo"),
    D4_MS(eq_flanger_ddl, flanger_right_echo_time_ms, "R Echo"),
    D4_NUM(eq_flanger_ddl, flanger_echo_level, "Echo Level"),
    D4_HZ(eq_flanger_ddl, bass_fc, "Bass Fc"),
    D4_DB(eq_flanger_ddl, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_flanger_ddl, treble_fc, "Treble Fc"),
    D4_DB(eq_flanger_ddl, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_flanger_ddl, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_flanger_ddl, volume, "Volume", 127),
    D4_FIXED(eq_flanger_ddl, mix, "Mix", 127),
};
_Static_assert(D4_eq_flanger_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_eq_flanger_ddl_knobs) / sizeof(k_eq_flanger_ddl_knobs[0])),
               "eq_flanger_ddl knobs cover its setup rows");
static const int k_eq_flanger_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_flanger_ddl_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19,
};
static const rr_page k_eq_flanger_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_eq_flanger_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_flanger_ddl_page_2, .knobCount = 8},
};

/* EQ-Vibrato-DDL */
#define D4_EQ_VIBRATO_DDL_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(eq_vibrato_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_VIBRATO_DDL_SETUP_KNOBS(D4_EQ_VIBRATO_DDL_KNOB) D4_eq_vibrato_ddl_KNOB_COUNT =
      0 DP4_EQ_VIBRATO_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_VIBRATO_DDL_KNOB
static const rr_param k_eq_vibrato_ddl_knobs[] = {
    D4_RATE(eq_vibrato_ddl, vibrato_rate, "Rate", lfo_rate_hz),
    D4_NUM(eq_vibrato_ddl, width, "Width"),
    D4_CHOICE(eq_vibrato_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_RATE(eq_vibrato_ddl, vibrato_sample_hold_rate, "S&H Rate", sample_hold_rate_hz),
    D4_MS(eq_vibrato_ddl, vibrato_left_delay_time_ms, "L Delay"),
    D4_MS(eq_vibrato_ddl, vibrato_right_delay_time_ms, "R Delay"),
    D4_NUM(eq_vibrato_ddl, vibrato_delay_regen, "Delay Regen"),
    D4_MS(eq_vibrato_ddl, vibrato_left_echo_time_ms, "L Echo"),
    D4_MS(eq_vibrato_ddl, vibrato_right_echo_time_ms, "R Echo"),
    D4_NUM(eq_vibrato_ddl, vibrato_echo_level, "Echo Level"),
    D4_HZ(eq_vibrato_ddl, bass_fc, "Bass Fc"),
    D4_DB(eq_vibrato_ddl, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_vibrato_ddl, treble_fc, "Treble Fc"),
    D4_DB(eq_vibrato_ddl, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_vibrato_ddl, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_vibrato_ddl, volume, "Volume", 127),
    D4_FIXED(eq_vibrato_ddl, mix, "Mix", 127),
};
_Static_assert(D4_eq_vibrato_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_eq_vibrato_ddl_knobs) / sizeof(k_eq_vibrato_ddl_knobs[0])),
               "eq_vibrato_ddl knobs cover its setup rows");
static const int k_eq_vibrato_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_vibrato_ddl_page_2[] = {
    12, 13, 14, 15, 16,
};
static const rr_page k_eq_vibrato_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_eq_vibrato_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_vibrato_ddl_page_2, .knobCount = 5},
};

/* EQ-Tremolo-DDL */
#define D4_EQ_TREMOLO_DDL_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(eq_tremolo_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_TREMOLO_DDL_SETUP_KNOBS(D4_EQ_TREMOLO_DDL_KNOB) D4_eq_tremolo_ddl_KNOB_COUNT =
      0 DP4_EQ_TREMOLO_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_TREMOLO_DDL_KNOB
static const rr_param k_eq_tremolo_ddl_knobs[] = {
    D4_RATE(eq_tremolo_ddl, tremolo_rate, "Rate", tremolo_rate_hz),
    D4_NUM(eq_tremolo_ddl, depth, "Depth"),
    D4_CHOICE(eq_tremolo_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_RATE(eq_tremolo_ddl, tremolo_sample_hold_rate, "S&H Rate", sample_hold_rate_hz),
    D4_MS(eq_tremolo_ddl, tremolo_left_delay_time_ms, "L Delay"),
    D4_MS(eq_tremolo_ddl, tremolo_right_delay_time_ms, "R Delay"),
    D4_NUM(eq_tremolo_ddl, tremolo_delay_regen, "Delay Regen"),
    D4_MS(eq_tremolo_ddl, tremolo_left_echo_time_ms, "L Echo"),
    D4_MS(eq_tremolo_ddl, tremolo_right_echo_time_ms, "R Echo"),
    D4_NUM(eq_tremolo_ddl, tremolo_echo_level, "Echo Level"),
    D4_HZ(eq_tremolo_ddl, bass_fc, "Bass Fc"),
    D4_DB(eq_tremolo_ddl, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_tremolo_ddl, treble_fc, "Treble Fc"),
    D4_DB(eq_tremolo_ddl, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_tremolo_ddl, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_tremolo_ddl, volume, "Volume", 127),
    D4_FIXED(eq_tremolo_ddl, mix, "Mix", 127),
};
_Static_assert(D4_eq_tremolo_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_eq_tremolo_ddl_knobs) / sizeof(k_eq_tremolo_ddl_knobs[0])),
               "eq_tremolo_ddl knobs cover its setup rows");
static const int k_eq_tremolo_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_tremolo_ddl_page_2[] = {
    12, 13, 14, 15, 16,
};
static const rr_page k_eq_tremolo_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_eq_tremolo_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_tremolo_ddl_page_2, .knobCount = 5},
};

/* EQ-Panner-DDL */
#define D4_EQ_PANNER_DDL_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(eq_panner_ddl, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_PANNER_DDL_SETUP_KNOBS(D4_EQ_PANNER_DDL_KNOB) D4_eq_panner_ddl_KNOB_COUNT =
      0 DP4_EQ_PANNER_DDL_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_PANNER_DDL_KNOB
static const rr_param k_eq_panner_ddl_knobs[] = {
    D4_RATE(eq_panner_ddl, panner_rate, "Rate", lfo_rate_hz),
    D4_NUM(eq_panner_ddl, width, "Width"),
    D4_CHOICE(eq_panner_ddl, left_right_lfo, "LFO Phase", k_dp4_lfo_phase),
    D4_RATE(eq_panner_ddl, panner_sample_hold_rate, "S&H Rate", sample_hold_rate_hz),
    D4_MS(eq_panner_ddl, panner_left_delay_time_ms, "L Delay"),
    D4_MS(eq_panner_ddl, panner_right_delay_time_ms, "R Delay"),
    D4_NUM(eq_panner_ddl, panner_delay_regen, "Delay Regen"),
    D4_MS(eq_panner_ddl, panner_left_echo_time_ms, "L Echo"),
    D4_MS(eq_panner_ddl, panner_right_echo_time_ms, "R Echo"),
    D4_NUM(eq_panner_ddl, panner_echo_level, "Echo Level"),
    D4_HZ(eq_panner_ddl, bass_fc, "Bass Fc"),
    D4_DB(eq_panner_ddl, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_panner_ddl, treble_fc, "Treble Fc"),
    D4_DB(eq_panner_ddl, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_panner_ddl, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_panner_ddl, volume, "Volume", 127),
    D4_FIXED(eq_panner_ddl, mix, "Mix", 127),
};
_Static_assert(D4_eq_panner_ddl_KNOB_COUNT ==
                   (int)(sizeof(k_eq_panner_ddl_knobs) / sizeof(k_eq_panner_ddl_knobs[0])),
               "eq_panner_ddl knobs cover its setup rows");
static const int k_eq_panner_ddl_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_panner_ddl_page_2[] = {
    12, 13, 14, 15, 16,
};
static const rr_page k_eq_panner_ddl_pages[] = {
    {.name = "Page 1", .knobs = k_eq_panner_ddl_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_panner_ddl_page_2, .knobCount = 5},
};

/* VCF-Distortion */
#define D4_VCF_DISTORTION_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(vcf_distortion, key, member, name, minimum, maximum, def)
enum {
  DP4_VCF_DISTORTION_SETUP_KNOBS(D4_VCF_DISTORTION_KNOB) D4_vcf_distortion_KNOB_COUNT =
      0 DP4_VCF_DISTORTION_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_VCF_DISTORTION_KNOB
static const rr_param k_vcf_distortion_knobs[] = {
    D4_NUM(vcf_distortion, distortion_level_in, "Dist Level"),
    D4_NUM(vcf_distortion, out, "Output"),
    D4_NUM(vcf_distortion, pre_distortion_vcf_fc, "Pre VCF Fc"),
    D4_NUM(vcf_distortion, q, "Pre VCF Q"),
    D4_NUM(vcf_distortion, envelope_follower_to_pre_vcf, "Env to Pre"),
    D4_NUM(vcf_distortion, post_distortion_vcf_fc, "Post VCF Fc"),
    D4_NUM(vcf_distortion, q_2, "Post VCF Q"),
    D4_NUM(vcf_distortion, envelope_follower_to_post_vcf, "Env to Post"),
    D4_NUM(vcf_distortion, envelope_follower_attack, "Env Attack"),
    D4_NUM(vcf_distortion, envelope_follower_release, "Env Release"),
    D4_CHOICE(vcf_distortion, distortion_bypass, "Bypass", k_dp4_off_on),
    D4_HZ(vcf_distortion, pre_eq_high_pass_cutoff_hz, "Pre EQ HP"),
    D4_FIXED(vcf_distortion, volume, "Volume", 127),
    D4_FIXED(vcf_distortion, mix, "Mix", 127),
};
_Static_assert(D4_vcf_distortion_KNOB_COUNT ==
                   (int)(sizeof(k_vcf_distortion_knobs) / sizeof(k_vcf_distortion_knobs[0])),
               "vcf_distortion knobs cover its setup rows");
static const int k_vcf_distortion_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_vcf_distortion_page_2[] = {
    12,
    13,
};
static const rr_page k_vcf_distortion_pages[] = {
    {.name = "Page 1", .knobs = k_vcf_distortion_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_vcf_distortion_page_2, .knobCount = 2},
};

/* Guitar Amp 1 */
#define D4_GUITAR_AMP1_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(guitar_amp1, key, member, name, minimum, maximum, def)
enum {
  DP4_GUITAR_AMP1_SETUP_KNOBS(D4_GUITAR_AMP1_KNOB) D4_guitar_amp1_KNOB_COUNT =
      0 DP4_GUITAR_AMP1_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_GUITAR_AMP1_KNOB
static const rr_param k_guitar_amp1_knobs[] = {
    D4_DB(guitar_amp1, amp_preamp_gain_db, "Preamp Gain"),
    D4_NUM(guitar_amp1, amp_output_level, "Output Level"),
    D4_NUM(guitar_amp1, amp_tube_bias, "Tube Bias"),
    D4_DB(guitar_amp1, pre_eq_input_level_trim_db, "Pre EQ Trim"),
    D4_NUM(guitar_amp1, pre_eq_high_pass_cutoff_hz, "Pre EQ HP"),
    D4_HZ(guitar_amp1, pre_eq_fc, "Pre EQ Fc"),
    D4_DB(guitar_amp1, hz_gain, "Pre EQ Gain"),
    D4_NUM(guitar_amp1, db_q, "Pre EQ Q"),
    D4_DB(guitar_amp1, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(guitar_amp1, noise_gate_on_aboved_b, "Gate On"),
    D4_NUM(guitar_amp1, gate_release_time, "Gate Release"),
    D4_NUM(guitar_amp1, speaker_high_pass_cutoff_hz, "Spkr HP"),
    D4_HZ(guitar_amp1, out_eq1_fc, "Out EQ1 Fc"),
    D4_DB(guitar_amp1, hz_gain_2, "Out EQ1 Gain"),
    D4_NUM(guitar_amp1, db_q_2, "Out EQ1 Q"),
    D4_HZ(guitar_amp1, out_eq2_fc, "Out EQ2 Fc"),
    D4_DB(guitar_amp1, hz_gain_3, "Out EQ2 Gain"),
    D4_NUM(guitar_amp1, db_q_3, "Out EQ2 Q"),
    D4_NUM(guitar_amp1, speaker_low_pass_cutoff_khz, "Spkr LP"),
    D4_FIXED(guitar_amp1, volume, "Volume", 127),
    D4_FIXED(guitar_amp1, mix, "Mix", 127),
};
_Static_assert(D4_guitar_amp1_KNOB_COUNT ==
                   (int)(sizeof(k_guitar_amp1_knobs) / sizeof(k_guitar_amp1_knobs[0])),
               "guitar_amp1 knobs cover its setup rows");
static const int k_guitar_amp1_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_guitar_amp1_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20,
};
static const rr_page k_guitar_amp1_pages[] = {
    {.name = "Page 1", .knobs = k_guitar_amp1_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_guitar_amp1_page_2, .knobCount = 9},
};

/* Guitar Amp 2 */
#define D4_GUITAR_AMP2_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(guitar_amp2, key, member, name, minimum, maximum, def)
enum {
  DP4_GUITAR_AMP2_SETUP_KNOBS(D4_GUITAR_AMP2_KNOB) D4_guitar_amp2_KNOB_COUNT =
      0 DP4_GUITAR_AMP2_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_GUITAR_AMP2_KNOB
static const rr_param k_guitar_amp2_knobs[] = {
    D4_DB(guitar_amp2, amp_preamp_gain_db, "Preamp Gain"),
    D4_NUM(guitar_amp2, amp_output_level, "Output Level"),
    D4_NUM(guitar_amp2, amp_tube_bias, "Tube Bias"),
    D4_DB(guitar_amp2, pre_eq_input_level_trim_db, "Pre EQ Trim"),
    D4_NUM(guitar_amp2, pre_eq_high_pass_cutoff_hz, "Pre EQ HP"),
    D4_HZ(guitar_amp2, pre_eq_fc, "Pre EQ Fc"),
    D4_DB(guitar_amp2, hz_gain, "Pre EQ Gain"),
    D4_NUM(guitar_amp2, db_q, "Pre EQ Q"),
    D4_DB(guitar_amp2, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(guitar_amp2, noise_gate_on_aboved_b, "Gate On"),
    D4_NUM(guitar_amp2, gate_release_time, "Gate Release"),
    D4_NUM(guitar_amp2, speaker_high_pass_cutoff_hz, "Spkr HP"),
    D4_HZ(guitar_amp2, out_eq1_fc, "Out EQ1 Fc"),
    D4_DB(guitar_amp2, hz_gain_2, "Out EQ1 Gain"),
    D4_NUM(guitar_amp2, db_q_2, "Out EQ1 Q"),
    D4_HZ(guitar_amp2, out_eq2_fc, "Out EQ2 Fc"),
    D4_DB(guitar_amp2, hz_gain_3, "Out EQ2 Gain"),
    D4_NUM(guitar_amp2, db_q_3, "Out EQ2 Q"),
    D4_NUM(guitar_amp2, speaker_low_pass_cutoff_khz, "Spkr LP"),
    D4_FIXED(guitar_amp2, volume, "Volume", 127),
    D4_FIXED(guitar_amp2, mix, "Mix", 127),
};
_Static_assert(D4_guitar_amp2_KNOB_COUNT ==
                   (int)(sizeof(k_guitar_amp2_knobs) / sizeof(k_guitar_amp2_knobs[0])),
               "guitar_amp2 knobs cover its setup rows");
static const int k_guitar_amp2_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_guitar_amp2_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20,
};
static const rr_page k_guitar_amp2_pages[] = {
    {.name = "Page 1", .knobs = k_guitar_amp2_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_guitar_amp2_page_2, .knobCount = 9},
};

/* Guitar Amp 3 */
#define D4_GUITAR_AMP3_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(guitar_amp3, key, member, name, minimum, maximum, def)
enum {
  DP4_GUITAR_AMP3_SETUP_KNOBS(D4_GUITAR_AMP3_KNOB) D4_guitar_amp3_KNOB_COUNT =
      0 DP4_GUITAR_AMP3_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_GUITAR_AMP3_KNOB
static const rr_param k_guitar_amp3_knobs[] = {
    D4_DB(guitar_amp3, amp_preamp_gain_db, "Preamp Gain"),
    D4_NUM(guitar_amp3, amp_output_level, "Output Level"),
    D4_DB(guitar_amp3, pre_eq_input_level_trim_db, "Pre EQ Trim"),
    D4_HZ(guitar_amp3, pre_eq_fc, "Pre EQ Fc"),
    D4_DB(guitar_amp3, hz_gain, "Pre EQ Gain"),
    D4_NUM(guitar_amp3, d_b_q, "Pre EQ Q"),
    D4_NUM(guitar_amp3, expnd_ratio_1, "Exp Ratio"),
    D4_DB(guitar_amp3, thresholdd_b, "Threshold"),
    D4_DB(guitar_amp3, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(guitar_amp3, noise_gate_on_aboved_b, "Gate On"),
    D4_NUM(guitar_amp3, gate_release_time, "Gate Release"),
    D4_NUM(guitar_amp3, speaker_high_pass_cutoff_hz, "Spkr HP"),
    D4_HZ(guitar_amp3, out_eq1_fc, "Out EQ1 Fc"),
    D4_DB(guitar_amp3, hz_gain_2, "Out EQ1 Gain"),
    D4_NUM(guitar_amp3, d_b_q_2, "Out EQ1 Q"),
    D4_HZ(guitar_amp3, out_eq2_fc, "Out EQ2 Fc"),
    D4_DB(guitar_amp3, hz_gain_3, "Out EQ2 Gain"),
    D4_NUM(guitar_amp3, d_b_q_3, "Out EQ2 Q"),
    D4_NUM(guitar_amp3, speaker_low_pass_cutoff_khz, "Spkr LP"),
    D4_FIXED(guitar_amp3, volume, "Volume", 127),
    D4_FIXED(guitar_amp3, mix, "Mix", 127),
};
_Static_assert(D4_guitar_amp3_KNOB_COUNT ==
                   (int)(sizeof(k_guitar_amp3_knobs) / sizeof(k_guitar_amp3_knobs[0])),
               "guitar_amp3 knobs cover its setup rows");
static const int k_guitar_amp3_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_guitar_amp3_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20,
};
static const rr_page k_guitar_amp3_pages[] = {
    {.name = "Page 1", .knobs = k_guitar_amp3_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_guitar_amp3_page_2, .knobCount = 9},
};

/* Speaker Cabinet */
#define D4_SPEAKER_CABINET_KNOB(key, member, name, minimum, maximum, def)                          \
  D4_ENUM_ROW(speaker_cabinet, key, member, name, minimum, maximum, def)
enum {
  DP4_SPEAKER_CABINET_SETUP_KNOBS(D4_SPEAKER_CABINET_KNOB) D4_speaker_cabinet_KNOB_COUNT =
      0 DP4_SPEAKER_CABINET_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_SPEAKER_CABINET_KNOB
static const rr_param k_speaker_cabinet_knobs[] = {
    D4_DB(speaker_cabinet, speaker_output_gain, "Output Gain"),
    D4_FIXED(speaker_cabinet, volume, "Volume", 127),
    D4_FIXED(speaker_cabinet, mix, "Mix", 127),
};
_Static_assert(D4_speaker_cabinet_KNOB_COUNT ==
                   (int)(sizeof(k_speaker_cabinet_knobs) / sizeof(k_speaker_cabinet_knobs[0])),
               "speaker_cabinet knobs cover its setup rows");

/* Tunable Speaker */
#define D4_TUNABLE_SPEAKER_KNOB(key, member, name, minimum, maximum, def)                          \
  D4_ENUM_ROW(tunable_speaker, key, member, name, minimum, maximum, def)
enum {
  DP4_TUNABLE_SPEAKER_SETUP_KNOBS(D4_TUNABLE_SPEAKER_KNOB) D4_tunable_speaker_KNOB_COUNT =
      0 DP4_TUNABLE_SPEAKER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_TUNABLE_SPEAKER_KNOB
static const rr_param k_tunable_speaker_knobs[] = {
    D4_HZ(tunable_speaker, mid1_fc, "Mid1 Fc"),
    D4_DB(tunable_speaker, hz_gain, "Mid1 Gain"),
    D4_NUM(tunable_speaker, d_b_q, "Mid1 Q"),
    D4_HZ(tunable_speaker, mid2_fc, "Mid2 Fc"),
    D4_DB(tunable_speaker, hz_gain_2, "Mid2 Gain"),
    D4_NUM(tunable_speaker, d_b_q_2, "Mid2 Q"),
    D4_HZ(tunable_speaker, mid3_fc, "Mid3 Fc"),
    D4_DB(tunable_speaker, hz_gain_3, "Mid3 Gain"),
    D4_NUM(tunable_speaker, d_b_q_3, "Mid3 Q"),
    D4_DB(tunable_speaker, speaker_input_attenuation, "Input Trim"),
    D4_DB(tunable_speaker, speaker_output_gain, "Output Gain"),
    D4_FIXED(tunable_speaker, volume, "Volume", 127),
    D4_FIXED(tunable_speaker, mix, "Mix", 127),
};
_Static_assert(D4_tunable_speaker_KNOB_COUNT ==
                   (int)(sizeof(k_tunable_speaker_knobs) / sizeof(k_tunable_speaker_knobs[0])),
               "tunable_speaker knobs cover its setup rows");
static const int k_tunable_speaker_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_tunable_speaker_page_2[] = {
    12,
};
static const rr_page k_tunable_speaker_pages[] = {
    {.name = "Page 1", .knobs = k_tunable_speaker_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_tunable_speaker_page_2, .knobCount = 1},
};

/* Rotating Speaker */
#define D4_ROTATING_SPEAKER_KNOB(key, member, name, minimum, maximum, def)                         \
  D4_ENUM_ROW(rotating_speaker, key, member, name, minimum, maximum, def)
enum {
  DP4_ROTATING_SPEAKER_SETUP_KNOBS(D4_ROTATING_SPEAKER_KNOB) D4_rotating_speaker_KNOB_COUNT =
      0 DP4_ROTATING_SPEAKER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_ROTATING_SPEAKER_KNOB
static const rr_param k_rotating_speaker_knobs[] = {
    D4_RATE(rotating_speaker, rotating_speaker_slow_speed, "Slow Speed", rotor_rate_hz),
    D4_RATE(rotating_speaker, rotating_speaker_fast_speed, "Fast Speed", rotor_rate_hz),
    D4_CHOICE(rotating_speaker, rotating_speaker_speed, "Speed", k_dp4_slow_fast),
    D4_NUM(rotating_speaker, rotating_speaker_inertia, "Inertia"),
    D4_DB(rotating_speaker, distortion_level_in, "Distortion"),
    D4_NUM(rotating_speaker, d_b_out, "Out Level"),
    D4_NUM(rotating_speaker, rotating_speaker_distort_tone, "Dist Tone"),
    D4_NUM(rotating_speaker, rotating_speaker_stereo_spread, "Stereo Spread"),
    D4_FIXED(rotating_speaker, volume, "Volume", 127),
    D4_FIXED(rotating_speaker, mix, "Mix", 127),
};
_Static_assert(D4_rotating_speaker_KNOB_COUNT ==
                   (int)(sizeof(k_rotating_speaker_knobs) / sizeof(k_rotating_speaker_knobs[0])),
               "rotating_speaker knobs cover its setup rows");

/* EQ-Compressor */
#define D4_EQ_COMPRESSOR_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(eq_compressor, key, member, name, minimum, maximum, def)
enum {
  DP4_EQ_COMPRESSOR_SETUP_KNOBS(D4_EQ_COMPRESSOR_KNOB) D4_eq_compressor_KNOB_COUNT =
      0 DP4_EQ_COMPRESSOR_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EQ_COMPRESSOR_KNOB
static const rr_param k_eq_compressor_knobs[] = {
    D4_DB(eq_compressor, compressor_gaind_b, "Comp Gain"),
    D4_NUM(eq_compressor, comp_ratio_1, "Ratio"),
    D4_DB(eq_compressor, thresholdd_b, "Threshold"),
    D4_NUM(eq_compressor, comp_attack, "Attack"),
    D4_NUM(eq_compressor, release, "Release"),
    D4_DB(eq_compressor, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(eq_compressor, noise_gate_on_aboved_b, "Gate On"),
    D4_NUM(eq_compressor, gate_release_time, "Gate Release"),
    D4_HZ(eq_compressor, bass_fc, "Bass Fc"),
    D4_DB(eq_compressor, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(eq_compressor, treble_fc, "Treble Fc"),
    D4_DB(eq_compressor, khz_eq_gain_db, "Treble Gain"),
    D4_DB(eq_compressor, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(eq_compressor, volume, "Volume", 127),
    D4_FIXED(eq_compressor, mix, "Mix", 127),
};
_Static_assert(D4_eq_compressor_KNOB_COUNT ==
                   (int)(sizeof(k_eq_compressor_knobs) / sizeof(k_eq_compressor_knobs[0])),
               "eq_compressor knobs cover its setup rows");
static const int k_eq_compressor_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_eq_compressor_page_2[] = {
    12,
    13,
    14,
};
static const rr_page k_eq_compressor_pages[] = {
    {.name = "Page 1", .knobs = k_eq_compressor_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_eq_compressor_page_2, .knobCount = 3},
};

/* Expander */
#define D4_EXPANDER_KNOB(key, member, name, minimum, maximum, def)                                 \
  D4_ENUM_ROW(expander, key, member, name, minimum, maximum, def)
enum {
  DP4_EXPANDER_SETUP_KNOBS(D4_EXPANDER_KNOB) D4_expander_KNOB_COUNT =
      0 DP4_EXPANDER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_EXPANDER_KNOB
static const rr_param k_expander_knobs[] = {
    D4_NUM(expander, exp_ratio_1, "Ratio"),
    D4_DB(expander, thresholdd_b, "Threshold"),
    D4_NUM(expander, exp_attack, "Attack"),
    D4_NUM(expander, release, "Release"),
    D4_NUM(expander, expander_gate_hold_time, "Gate Hold"),
    D4_DB(expander, sidechain_eqgaind_b, "Sidechain EQ"),
    D4_NUM(expander, high_pass_fc, "HighPass Fc"),
    D4_NUM(expander, low_pass_fc, "LowPass Fc"),
    D4_CHOICE(expander, trigger_mask, "Trig Mask", k_dp4_off_on),
    D4_NUM(expander, trigger_mask_time, "Mask Time"),
    D4_DB(expander, trig_mask_lower_thresholdd_b, "Mask Thresh"),
    D4_DB(expander, expander_output_gaind_b, "Output Gain"),
    D4_FIXED(expander, volume, "Volume", 127),
    D4_FIXED(expander, mix, "Mix", 127),
};
_Static_assert(D4_expander_KNOB_COUNT ==
                   (int)(sizeof(k_expander_knobs) / sizeof(k_expander_knobs[0])),
               "expander knobs cover its setup rows");
static const int k_expander_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_expander_page_2[] = {
    12,
    13,
};
static const rr_page k_expander_pages[] = {
    {.name = "Page 1", .knobs = k_expander_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_expander_page_2, .knobCount = 2},
};

/* Inverse Expander */
#define D4_INVERSE_EXPANDER_KNOB(key, member, name, minimum, maximum, def)                         \
  D4_ENUM_ROW(inverse_expander, key, member, name, minimum, maximum, def)
enum {
  DP4_INVERSE_EXPANDER_SETUP_KNOBS(D4_INVERSE_EXPANDER_KNOB) D4_inverse_expander_KNOB_COUNT =
      0 DP4_INVERSE_EXPANDER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_INVERSE_EXPANDER_KNOB
static const rr_param k_inverse_expander_knobs[] = {
    D4_NUM(inverse_expander, expnd_ratio_1, "Ratio"),
    D4_DB(inverse_expander, thresholdd_b, "Threshold"),
    D4_NUM(inverse_expander, exp_attack, "Attack"),
    D4_NUM(inverse_expander, release, "Release"),
    D4_DB(inverse_expander, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(inverse_expander, noise_gate_on_aboved_b, "Gate On"),
    D4_HZ(inverse_expander, bass_fc, "Bass Fc"),
    D4_DB(inverse_expander, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(inverse_expander, treble_fc, "Treble Fc"),
    D4_DB(inverse_expander, khz_eq_gain_db, "Treble Gain"),
    D4_DB(inverse_expander, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(inverse_expander, volume, "Volume", 127),
    D4_FIXED(inverse_expander, mix, "Mix", 127),
};
_Static_assert(D4_inverse_expander_KNOB_COUNT ==
                   (int)(sizeof(k_inverse_expander_knobs) / sizeof(k_inverse_expander_knobs[0])),
               "inverse_expander knobs cover its setup rows");
static const int k_inverse_expander_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_inverse_expander_page_2[] = {
    12,
};
static const rr_page k_inverse_expander_pages[] = {
    {.name = "Page 1", .knobs = k_inverse_expander_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_inverse_expander_page_2, .knobCount = 1},
};

/* Keyed Expander */
#define D4_KEYED_EXPANDER_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(keyed_expander, key, member, name, minimum, maximum, def)
enum {
  DP4_KEYED_EXPANDER_SETUP_KNOBS(D4_KEYED_EXPANDER_KNOB) D4_keyed_expander_KNOB_COUNT =
      0 DP4_KEYED_EXPANDER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_KEYED_EXPANDER_KNOB
static const rr_param k_keyed_expander_knobs[] = {
    D4_NUM(keyed_expander, exp_ratio_1, "Ratio"),
    D4_DB(keyed_expander, thresholdd_b, "Threshold"),
    D4_NUM(keyed_expander, exp_attack, "Attack"),
    D4_NUM(keyed_expander, release, "Release"),
    D4_NUM(keyed_expander, expander_gate_hold_time, "Gate Hold"),
    D4_DB(keyed_expander, sidechain_eqgaind_b, "Sidechain EQ"),
    D4_NUM(keyed_expander, high_pass_fc, "HighPass Fc"),
    D4_STORED(keyed_expander, low_pass_fc, "LowPass Fc", 0, 255),
    D4_CHOICE(keyed_expander, trigger_mask, "Trig Mask", k_dp4_off_on),
    D4_NUM(keyed_expander, trigger_mask_time, "Mask Time"),
    D4_DB(keyed_expander, trig_mask_lower_thresholdd_b, "Mask Thresh"),
    D4_NUM(keyed_expander, expander_output_mix, "Output Mix"),
    D4_DB(keyed_expander, expander_output_gaind_b, "Output Gain"),
    D4_FIXED(keyed_expander, volume, "Volume", 127),
    D4_FIXED(keyed_expander, mix, "Mix", 127),
};
_Static_assert(D4_keyed_expander_KNOB_COUNT ==
                   (int)(sizeof(k_keyed_expander_knobs) / sizeof(k_keyed_expander_knobs[0])),
               "keyed_expander knobs cover its setup rows");
static const int k_keyed_expander_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_keyed_expander_page_2[] = {
    12,
    13,
    14,
};
static const rr_page k_keyed_expander_pages[] = {
    {.name = "Page 1", .knobs = k_keyed_expander_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_keyed_expander_page_2, .knobCount = 3},
};

/* De-esser */
#define D4_DEESSER_KNOB(key, member, name, minimum, maximum, def)                                  \
  D4_ENUM_ROW(deesser, key, member, name, minimum, maximum, def)
enum {
  DP4_DEESSER_SETUP_KNOBS(D4_DEESSER_KNOB) D4_deesser_KNOB_COUNT =
      0 DP4_DEESSER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_DEESSER_KNOB
static const rr_param k_deesser_knobs[] = {
    D4_DB(deesser, de_esser_output_gaind_b, "Output Gain"),
    D4_NUM(deesser, comp_ratio_1, "Ratio"),
    D4_DB(deesser, thresholdd_b, "Threshold"),
    D4_NUM(deesser, comp_attack, "Attack"),
    D4_NUM(deesser, release, "Release"),
    D4_DB(deesser, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(deesser, noise_gate_on_aboved_b, "Gate On"),
    D4_NUM(deesser, sidechain_eqhigh_pass_fc, "Sidechain HP"),
    D4_HZ(deesser, bass_fc, "Bass Fc"),
    D4_DB(deesser, hz_gain_db_lo_shv, "Bass Gain"),
    D4_HZ(deesser, mid1_fc, "Mid1 Fc"),
    D4_DB(deesser, hz_gain, "Mid1 Gain"),
    D4_NUM(deesser, d_b_q, "Mid1 Q"),
    D4_HZ(deesser, mid2_fc, "Mid2 Fc"),
    D4_DB(deesser, hz_gain_2, "Mid2 Gain"),
    D4_NUM(deesser, d_b_q_2, "Mid2 Q"),
    D4_NUM(deesser, treble_fc, "Treble Fc"),
    D4_DB(deesser, khz_gain_db_hi_shv, "Treble Gain"),
    D4_DB(deesser, sidechain_eq_input_trim, "Sidechain Trim"),
    D4_FIXED(deesser, volume, "Volume", 127),
    D4_FIXED(deesser, mix, "Mix", 127),
};
_Static_assert(D4_deesser_KNOB_COUNT == (int)(sizeof(k_deesser_knobs) / sizeof(k_deesser_knobs[0])),
               "deesser knobs cover its setup rows");
static const int k_deesser_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_deesser_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20,
};
static const rr_page k_deesser_pages[] = {
    {.name = "Page 1", .knobs = k_deesser_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_deesser_page_2, .knobCount = 9},
};

/* Ducker / Gate */
#define D4_DUCKER_GATE_KNOB(key, member, name, minimum, maximum, def)                              \
  D4_ENUM_ROW(ducker_gate, key, member, name, minimum, maximum, def)
enum {
  DP4_DUCKER_GATE_SETUP_KNOBS(D4_DUCKER_GATE_KNOB) D4_ducker_gate_KNOB_COUNT =
      0 DP4_DUCKER_GATE_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_DUCKER_GATE_KNOB
static const rr_param k_ducker_gate_knobs[] = {
    D4_DB(ducker_gate, ducker_output_gaind_b, "Output Gain"),
    D4_NUM(ducker_gate, ducker_output_mix, "Output Mix"),
    D4_NUM(ducker_gate, comp_ratio_1, "Ratio"),
    D4_DB(ducker_gate, thresholdd_b, "Threshold"),
    D4_NUM(ducker_gate, comp_attack, "Attack"),
    D4_NUM(ducker_gate, release, "Release"),
    D4_DB(ducker_gate, noise_gate_off_belowd_b, "Gate Off"),
    D4_DB(ducker_gate, noise_gate_on_aboved_b, "Gate On"),
    D4_HZ(ducker_gate, bass_fc, "Bass Fc"),
    D4_DB(ducker_gate, hz_gain_db_lo_shv, "Bass Gain"),
    D4_HZ(ducker_gate, mid1_fc, "Mid1 Fc"),
    D4_DB(ducker_gate, hz_gain, "Mid1 Gain"),
    D4_NUM(ducker_gate, d_b_q, "Mid1 Q"),
    D4_HZ(ducker_gate, mid2_fc, "Mid2 Fc"),
    D4_DB(ducker_gate, hz_gain_2, "Mid2 Gain"),
    D4_NUM(ducker_gate, d_b_q_2, "Mid2 Q"),
    D4_NUM(ducker_gate, treble_fc, "Treble Fc"),
    D4_DB(ducker_gate, khz_gain_db_hi_shv, "Treble Gain"),
    D4_DB(ducker_gate, sidechain_eq_input_trim, "Sidechain Trim"),
    D4_FIXED(ducker_gate, volume, "Volume", 127),
    D4_FIXED(ducker_gate, mix, "Mix", 127),
};
_Static_assert(D4_ducker_gate_KNOB_COUNT ==
                   (int)(sizeof(k_ducker_gate_knobs) / sizeof(k_ducker_gate_knobs[0])),
               "ducker_gate knobs cover its setup rows");
static const int k_ducker_gate_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_ducker_gate_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20,
};
static const rr_page k_ducker_gate_pages[] = {
    {.name = "Page 1", .knobs = k_ducker_gate_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_ducker_gate_page_2, .knobCount = 9},
};

/* Rumble Filter */
#define D4_RUMBLE_KNOB(key, member, name, minimum, maximum, def)                                   \
  D4_ENUM_ROW(rumble, key, member, name, minimum, maximum, def)
enum {
  DP4_RUMBLE_SETUP_KNOBS(D4_RUMBLE_KNOB) D4_rumble_KNOB_COUNT =
      0 DP4_RUMBLE_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_RUMBLE_KNOB
static const rr_param k_rumble_knobs[] = {
    D4_NUM(rumble, high_pass_fc, "HighPass Fc"), D4_NUM(rumble, low_pass_fc, "LowPass Fc"),
    D4_DB(rumble, filter_gain_db, "Gain"),       D4_FIXED(rumble, volume, "Volume", 127),
    D4_FIXED(rumble, mix, "Mix", 127),
};
_Static_assert(D4_rumble_KNOB_COUNT == (int)(sizeof(k_rumble_knobs) / sizeof(k_rumble_knobs[0])),
               "rumble knobs cover its setup rows");

/* Parametric EQ */
#define D4_PARAMETRIC_EQ_KNOB(key, member, name, minimum, maximum, def)                            \
  D4_ENUM_ROW(parametric_eq, key, member, name, minimum, maximum, def)
enum {
  DP4_PARAMETRIC_EQ_SETUP_KNOBS(D4_PARAMETRIC_EQ_KNOB) D4_parametric_eq_KNOB_COUNT =
      0 DP4_PARAMETRIC_EQ_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_PARAMETRIC_EQ_KNOB
static const rr_param k_parametric_eq_knobs[] = {
    D4_HZ(parametric_eq, bass_fc, "Bass Fc"),
    D4_DB(parametric_eq, hz_gain_db_lo_shv, "Bass Gain"),
    D4_HZ(parametric_eq, mid1_fc, "Mid1 Fc"),
    D4_DB(parametric_eq, hz_gain, "Mid1 Gain"),
    D4_NUM(parametric_eq, d_b_q, "Mid1 Q"),
    D4_HZ(parametric_eq, mid2_fc, "Mid2 Fc"),
    D4_DB(parametric_eq, hz_gain_2, "Mid2 Gain"),
    D4_NUM(parametric_eq, d_b_q_2, "Mid2 Q"),
    D4_NUM(parametric_eq, treble_fc, "Treble Fc"),
    D4_DB(parametric_eq, khz_gain_db_hi_shv, "Treble Gain"),
    D4_DB(parametric_eq, eq_input_level_attenuation, "Input Trim"),
    D4_FIXED(parametric_eq, volume, "Volume", 127),
    D4_FIXED(parametric_eq, mix, "Mix", 127),
};
_Static_assert(D4_parametric_eq_KNOB_COUNT ==
                   (int)(sizeof(k_parametric_eq_knobs) / sizeof(k_parametric_eq_knobs[0])),
               "parametric_eq knobs cover its setup rows");
static const int k_parametric_eq_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_parametric_eq_page_2[] = {
    12,
};
static const rr_page k_parametric_eq_pages[] = {
    {.name = "Page 1", .knobs = k_parametric_eq_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_parametric_eq_page_2, .knobCount = 1},
};

/* Van der Pol Filter */
#define D4_VANDERPOL_FILTER_KNOB(key, member, name, minimum, maximum, def)                         \
  D4_ENUM_ROW(vanderpol_filter, key, member, name, minimum, maximum, def)
enum {
  DP4_VANDERPOL_FILTER_SETUP_KNOBS(D4_VANDERPOL_FILTER_KNOB) D4_vanderpol_filter_KNOB_COUNT =
      0 DP4_VANDERPOL_FILTER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_VANDERPOL_FILTER_KNOB
static const rr_param k_vanderpol_filter_knobs[] = {
    D4_NUM(vanderpol_filter, high_pass_fc, "HighPass Fc"),
    D4_NUM(vanderpol_filter, low_pass_fc, "LowPass Fc"),
    D4_DB(vanderpol_filter, filter_gain_db, "Gain"),
    D4_FIXED(vanderpol_filter, volume, "Volume", 127),
    D4_FIXED(vanderpol_filter, mix, "Mix", 127),
};
_Static_assert(D4_vanderpol_filter_KNOB_COUNT ==
                   (int)(sizeof(k_vanderpol_filter_knobs) / sizeof(k_vanderpol_filter_knobs[0])),
               "vanderpol_filter knobs cover its setup rows");

/* Sine/Noise Gen */
#define D4_SINE_NOISE_GEN_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(sine_noise_gen, key, member, name, minimum, maximum, def)
enum {
  DP4_SINE_NOISE_GEN_SETUP_KNOBS(D4_SINE_NOISE_GEN_KNOB) D4_sine_noise_gen_KNOB_COUNT =
      0 DP4_SINE_NOISE_GEN_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_SINE_NOISE_GEN_KNOB
static const rr_param k_sine_noise_gen_knobs[] = {
    D4_HZ(sine_noise_gen, sine_noise_gen_sine_freq_hz, "Sine Freq"),
    D4_NUM(sine_noise_gen, sine_noise_gen_balance, "Balance"),
    D4_STORED(sine_noise_gen, noise_filter_low_pass_fc, "Noise LP", 0, 255),
    D4_HZ(sine_noise_gen, bass_fc, "Bass Fc"),
    D4_DB(sine_noise_gen, hz_eq_gain_db, "Bass Gain"),
    D4_NUM(sine_noise_gen, treble_fc, "Treble Fc"),
    D4_DB(sine_noise_gen, khz_eq_gain_db, "Treble Gain"),
    D4_DB(sine_noise_gen, eq_input_level_trim_db, "EQ In Trim"),
    D4_FIXED(sine_noise_gen, volume, "Volume", 127),
    D4_FIXED(sine_noise_gen, mix, "Mix", 127),
};
_Static_assert(D4_sine_noise_gen_KNOB_COUNT ==
                   (int)(sizeof(k_sine_noise_gen_knobs) / sizeof(k_sine_noise_gen_knobs[0])),
               "sine_noise_gen knobs cover its setup rows");

/* Vocoder */
#define D4_VOCODER_KNOB(key, member, name, minimum, maximum, def)                                  \
  D4_ENUM_ROW(vocoder, key, member, name, minimum, maximum, def)
enum {
  DP4_VOCODER_SETUP_KNOBS(D4_VOCODER_KNOB) D4_vocoder_KNOB_COUNT =
      0 DP4_VOCODER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_VOCODER_KNOB
static const rr_param k_vocoder_knobs[] = {
    D4_DB(vocoder, low_speech_gain, "Low Speech"),
    D4_NUM(vocoder, low_sibilance_lev, "Low Sibilance"),
    D4_CHOICE(vocoder, low_response_time, "Low Response", k_dp4_vocoder_response),
    D4_NUM(vocoder, low_pre_emphasis, "Low Pre-Emph"),
    D4_NUM(vocoder, low_volume, "Low Volume"),
    D4_NUM(vocoder, low_mix, "Low Mix"),
    D4_DB(vocoder, mid1_speech_gain, "Mid1 Speech"),
    D4_NUM(vocoder, mid1_sibilance_lev, "Mid1 Sibilance"),
    D4_CHOICE(vocoder, mid1_response_time, "Mid1 Response", k_dp4_vocoder_response),
    D4_NUM(vocoder, mid1_pre_emphasis, "Mid1 Pre-Emph"),
    D4_NUM(vocoder, mid1_volume, "Mid1 Volume"),
    D4_NUM(vocoder, mid1_mix, "Mid1 Mix"),
    D4_DB(vocoder, mid2_speech_gain, "Mid2 Speech"),
    D4_NUM(vocoder, mid2_sibilance_lev, "Mid2 Sibilance"),
    D4_CHOICE(vocoder, mid2_response_time, "Mid2 Response", k_dp4_vocoder_response),
    D4_NUM(vocoder, mid2_pre_emphasis, "Mid2 Pre-Emph"),
    D4_NUM(vocoder, mid2_volume, "Mid2 Volume"),
    D4_NUM(vocoder, mid2_mix, "Mid2 Mix"),
    D4_DB(vocoder, high_speech_gain, "High Speech"),
    D4_NUM(vocoder, high_sibilance_lev, "High Sibilance"),
    D4_CHOICE(vocoder, high_response_time, "High Response", k_dp4_vocoder_response),
    D4_NUM(vocoder, high_pre_emphasis, "High Pre-Emph"),
    D4_NUM(vocoder, high_volume, "High Volume"),
    D4_NUM(vocoder, high_mix, "High Mix"),
};
_Static_assert(D4_vocoder_KNOB_COUNT == (int)(sizeof(k_vocoder_knobs) / sizeof(k_vocoder_knobs[0])),
               "vocoder knobs cover its setup rows");
static const int k_vocoder_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_vocoder_page_2[] = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23,
};
static const rr_page k_vocoder_pages[] = {
    {.name = "Page 1", .knobs = k_vocoder_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_vocoder_page_2, .knobCount = 12},
};

/* Ring Modulator */
#define D4_RING_MODULATOR_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(ring_modulator, key, member, name, minimum, maximum, def)
enum {
  DP4_RING_MODULATOR_SETUP_KNOBS(D4_RING_MODULATOR_KNOB) D4_ring_modulator_KNOB_COUNT =
      0 DP4_RING_MODULATOR_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_RING_MODULATOR_KNOB
static const rr_param k_ring_modulator_knobs[] = {
    D4_NUM(ring_modulator, high_pass_fc, "HighPass Fc"),
    D4_NUM(ring_modulator, low_pass_fc, "LowPass Fc"),
    D4_DB(ring_modulator, filter_gain_db, "Gain"),
    D4_FIXED(ring_modulator, volume, "Volume", 127),
    D4_FIXED(ring_modulator, mix, "Mix", 127),
};
_Static_assert(D4_ring_modulator_KNOB_COUNT ==
                   (int)(sizeof(k_ring_modulator_knobs) / sizeof(k_ring_modulator_knobs[0])),
               "ring_modulator knobs cover its setup rows");

/* Octave Divider */
#define D4_OCTAVE_DIVIDER_KNOB(key, member, name, minimum, maximum, def)                           \
  D4_ENUM_ROW(octave_divider, key, member, name, minimum, maximum, def)
enum {
  DP4_OCTAVE_DIVIDER_SETUP_KNOBS(D4_OCTAVE_DIVIDER_KNOB) D4_octave_divider_KNOB_COUNT =
      0 DP4_OCTAVE_DIVIDER_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_OCTAVE_DIVIDER_KNOB
static const rr_param k_octave_divider_knobs[] = {
    D4_NUM(octave_divider, distortion_level_in, "Dist Level"),
    D4_NUM(octave_divider, out, "Output"),
    D4_NUM(octave_divider, pre_distortion_vcf_fc, "Pre VCF Fc"),
    D4_NUM(octave_divider, q, "Pre VCF Q"),
    D4_NUM(octave_divider, envelope_follower_to_pre_vcf, "Env to Pre"),
    D4_NUM(octave_divider, post_distortion_vcf_fc, "Post VCF Fc"),
    D4_NUM(octave_divider, q_2, "Post VCF Q"),
    D4_NUM(octave_divider, envelope_follower_to_post_vcf, "Env to Post"),
    D4_NUM(octave_divider, envelope_follower_attack, "Env Attack"),
    D4_NUM(octave_divider, envelope_follower_release, "Env Release"),
    D4_CHOICE(octave_divider, distortion_bypass, "Bypass", k_dp4_off_on),
    D4_HZ(octave_divider, pre_eq_high_pass_cutoff_hz, "Pre EQ HP"),
    D4_FIXED(octave_divider, volume, "Volume", 127),
    D4_FIXED(octave_divider, mix, "Mix", 127),
};
_Static_assert(D4_octave_divider_KNOB_COUNT ==
                   (int)(sizeof(k_octave_divider_knobs) / sizeof(k_octave_divider_knobs[0])),
               "octave_divider knobs cover its setup rows");
static const int k_octave_divider_page_1[] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
};
static const int k_octave_divider_page_2[] = {
    12,
    13,
};
static const rr_page k_octave_divider_pages[] = {
    {.name = "Page 1", .knobs = k_octave_divider_page_1, .knobCount = 12},
    {.name = "Page 2", .knobs = k_octave_divider_page_2, .knobCount = 2},
};

/* No Effect */
#define D4_NO_EFFECT_KNOB(key, member, name, minimum, maximum, def)                                \
  D4_ENUM_ROW(no_effect, key, member, name, minimum, maximum, def)
enum {
  DP4_NO_EFFECT_SETUP_KNOBS(D4_NO_EFFECT_KNOB) D4_no_effect_KNOB_COUNT =
      0 DP4_NO_EFFECT_SETUP_KNOBS(D4_COUNT_ROW)
};
#undef D4_NO_EFFECT_KNOB
static const rr_param k_no_effect_knobs[] = {
    D4_FIXED(no_effect, volume, "Volume", 127),
    D4_FIXED(no_effect, mix, "Mix", 127),
};
_Static_assert(D4_no_effect_KNOB_COUNT ==
                   (int)(sizeof(k_no_effect_knobs) / sizeof(k_no_effect_knobs[0])),
               "no_effect knobs cover its setup rows");

static double device_rate(double host_rate) {
  (void)host_rate;
  return DP4_DEVICE_RATE_MHZ / 1000.0;
}

#define RR_BEAT_CLOCK 0
#include "rr_engine.inc"

#define CONFIGURE(module, hz, controls, cfg)                                                       \
  (void)hz;                                                                                        \
  dp4_context context;                                                                             \
  if (dp4_context_init(&context) != 0)                                                             \
    return 0;                                                                                      \
  if (module##_setup_config(&context, &controls, &cfg) != 0)                                       \
  return 0

RR_ENGINE(dp4_hall_reverb, dp4_hall_reverb_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(dp4_large_room_rev, dp4_large_room_rev_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(dp4_small_room_rev, dp4_small_room_rev_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_large_plate, dp4_large_plate_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_small_plate, dp4_small_plate_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_nonlin_reverb1, dp4_nonlin_reverb1_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_nonlin_reverb2, dp4_nonlin_reverb2_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_nonlin_reverb3, dp4_nonlin_reverb3_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_gated_reverb, dp4_gated_reverb_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_reverse_reverb, dp4_reverse_reverb_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_reverse_reverb2, dp4_reverse_reverb2_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_multitap_delay, dp4_multitap_delay_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_ddl_2u, dp4_ddl_2u_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_dual_delay, dp4_dual_delay_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_tempo_delay, dp4_tempo_delay_setup_raw, CONFIGURE, 1, 0, 0.0, 0.1);
RR_ENGINE(dp4_eq_ddl_with_lfo, dp4_eq_ddl_with_lfo_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(dp4_pitch_shifter, dp4_pitch_shifter_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_pitch_shift_2u, dp4_pitch_shift_2u_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_pitchshift_ddl, dp4_pitchshift_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 2.0);
RR_ENGINE(dp4_fast_pitch_shift, dp4_fast_pitch_shift_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_voice_chorus8, dp4_voice_chorus8_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_flanger, dp4_flanger_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(dp4_phaser_ddl, dp4_phaser_ddl_setup_raw, CONFIGURE, 0, 1, 1.5, 0.015);
RR_ENGINE(dp4_eq_chorus_ddl, dp4_eq_chorus_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_eq_flanger_ddl, dp4_eq_flanger_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_eq_vibrato_ddl, dp4_eq_vibrato_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_eq_tremolo_ddl, dp4_eq_tremolo_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_eq_panner_ddl, dp4_eq_panner_ddl_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_vcf_distortion, dp4_vcf_distortion_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_guitar_amp1, dp4_guitar_amp1_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_guitar_amp2, dp4_guitar_amp2_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_guitar_amp3, dp4_guitar_amp3_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_speaker_cabinet, dp4_speaker_cabinet_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_tunable_speaker, dp4_tunable_speaker_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_rotating_speaker, dp4_rotating_speaker_setup_raw, CONFIGURE, 0, 1, 0.0, 0.1);
RR_ENGINE(dp4_eq_compressor, dp4_eq_compressor_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_expander, dp4_expander_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_inverse_expander, dp4_inverse_expander_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_keyed_expander, dp4_keyed_expander_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_deesser, dp4_deesser_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_ducker_gate, dp4_ducker_gate_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_rumble, dp4_rumble_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_parametric_eq, dp4_parametric_eq_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_vanderpol_filter, dp4_vanderpol_filter_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_sine_noise_gen, dp4_sine_noise_gen_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_vocoder, dp4_vocoder_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_ring_modulator, dp4_ring_modulator_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_octave_divider, dp4_octave_divider_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);
RR_ENGINE(dp4_no_effect, dp4_no_effect_setup_raw, CONFIGURE, 0, 0, 0.0, 0.1);

static const rr_effect k_effects[] = {
    {
        .engine = &rr_dp4_hall_reverb_engine,
        .key = "dp4_hall_reverb",
        .name = "Hall Reverb",
        .family = RR_FAMILY_REVERB,
        .knobs = k_hall_reverb_knobs,
        .knobCount = 22,
        .pages = k_hall_reverb_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_large_room_rev_engine,
        .key = "dp4_large_room_rev",
        .name = "Large Room Rev",
        .family = RR_FAMILY_REVERB,
        .knobs = k_large_room_rev_knobs,
        .knobCount = 22,
        .pages = k_large_room_rev_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_small_room_rev_engine,
        .key = "dp4_small_room_rev",
        .name = "Small Room Rev",
        .family = RR_FAMILY_REVERB,
        .knobs = k_small_room_rev_knobs,
        .knobCount = 22,
        .pages = k_small_room_rev_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_large_plate_engine,
        .key = "dp4_large_plate",
        .name = "Large Plate",
        .family = RR_FAMILY_REVERB,
        .knobs = k_large_plate_knobs,
        .knobCount = 14,
        .pages = k_large_plate_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_small_plate_engine,
        .key = "dp4_small_plate",
        .name = "Small Plate",
        .family = RR_FAMILY_REVERB,
        .knobs = k_small_plate_knobs,
        .knobCount = 14,
        .pages = k_small_plate_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_nonlin_reverb1_engine,
        .key = "dp4_nonlin_reverb1",
        .name = "NonLin Reverb 1",
        .family = RR_FAMILY_REVERB,
        .knobs = k_nonlin_reverb1_knobs,
        .knobCount = 23,
        .pages = k_nonlin_reverb1_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_nonlin_reverb2_engine,
        .key = "dp4_nonlin_reverb2",
        .name = "NonLin Reverb 2",
        .family = RR_FAMILY_REVERB,
        .knobs = k_nonlin_reverb2_knobs,
        .knobCount = 23,
        .pages = k_nonlin_reverb2_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_nonlin_reverb3_engine,
        .key = "dp4_nonlin_reverb3",
        .name = "NonLin Reverb 3",
        .family = RR_FAMILY_REVERB,
        .knobs = k_nonlin_reverb3_knobs,
        .knobCount = 23,
        .pages = k_nonlin_reverb3_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_gated_reverb_engine,
        .key = "dp4_gated_reverb",
        .name = "Gated Reverb",
        .family = RR_FAMILY_REVERB,
        .knobs = k_gated_reverb_knobs,
        .knobCount = 19,
        .pages = k_gated_reverb_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_reverse_reverb_engine,
        .key = "dp4_reverse_reverb",
        .name = "Reverse Reverb",
        .family = RR_FAMILY_REVERB,
        .knobs = k_reverse_reverb_knobs,
        .knobCount = 12,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_reverse_reverb2_engine,
        .key = "dp4_reverse_reverb2",
        .name = "Reverse Reverb 2",
        .family = RR_FAMILY_REVERB,
        .knobs = k_reverse_reverb2_knobs,
        .knobCount = 11,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_multitap_delay_engine,
        .key = "dp4_multitap_delay",
        .name = "MultiTap Delay",
        .family = RR_FAMILY_DELAY,
        .knobs = k_multitap_delay_knobs,
        .knobCount = 19,
        .pages = k_multitap_delay_pages,
        .pageCount = 2,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_ddl_2u_engine,
        .key = "dp4_ddl_2u",
        .name = "3.3 sec DDL 2U",
        .family = RR_FAMILY_DELAY,
        .knobs = k_ddl_2u_knobs,
        .knobCount = 7,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {5, 5},
        .nativeDryDelay = {2, 2},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_dual_delay_engine,
        .key = "dp4_dual_delay",
        .name = "Dual Delay",
        .family = RR_FAMILY_DELAY,
        .knobs = k_dual_delay_knobs,
        .knobCount = 12,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_tempo_delay_engine,
        .key = "dp4_tempo_delay",
        .name = "Tempo Delay",
        .family = RR_FAMILY_DELAY,
        .knobs = k_tempo_delay_knobs,
        .knobCount = 8,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = 1,
    },
    {
        .engine = &rr_dp4_eq_ddl_with_lfo_engine,
        .key = "dp4_eq_ddl_with_lfo",
        .name = "EQ-DDL with LFO",
        .family = RR_FAMILY_DELAY,
        .knobs = k_eq_ddl_with_lfo_knobs,
        .knobCount = 17,
        .pages = k_eq_ddl_with_lfo_pages,
        .pageCount = 2,
        .deviceLatency = {4, 4},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_pitch_shifter_engine,
        .key = "dp4_pitch_shifter",
        .name = "Pitch Shifter",
        .family = RR_FAMILY_PITCH,
        .knobs = k_pitch_shifter_knobs,
        .knobCount = 13,
        .pages = k_pitch_shifter_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_pitch_shift_2u_engine,
        .key = "dp4_pitch_shift_2u",
        .name = "Pitch Shift 2U",
        .family = RR_FAMILY_PITCH,
        .knobs = k_pitch_shift_2u_knobs,
        .knobCount = 12,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 2},
        .nativeDryDelay = {1, 2},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_pitchshift_ddl_engine,
        .key = "dp4_pitchshift_ddl",
        .name = "Pitch Shift-DDL",
        .family = RR_FAMILY_PITCH,
        .knobs = k_pitchshift_ddl_knobs,
        .knobCount = 15,
        .pages = k_pitchshift_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_fast_pitch_shift_engine,
        .key = "dp4_fast_pitch_shift",
        .name = "Fast Pitch Shift",
        .family = RR_FAMILY_PITCH,
        .knobs = k_fast_pitch_shift_knobs,
        .knobCount = 10,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_voice_chorus8_engine,
        .key = "dp4_voice_chorus8",
        .name = "8 Voice Chorus",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_voice_chorus8_knobs,
        .knobCount = 9,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_flanger_engine,
        .key = "dp4_flanger",
        .name = "Flanger",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_flanger_knobs,
        .knobCount = 6,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_phaser_ddl_engine,
        .key = "dp4_phaser_ddl",
        .name = "Phaser-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_phaser_ddl_knobs,
        .knobCount = 12,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_chorus_ddl_engine,
        .key = "dp4_eq_chorus_ddl",
        .name = "EQ-Chorus-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_eq_chorus_ddl_knobs,
        .knobCount = 17,
        .pages = k_eq_chorus_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_flanger_ddl_engine,
        .key = "dp4_eq_flanger_ddl",
        .name = "EQ-Flanger-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_eq_flanger_ddl_knobs,
        .knobCount = 20,
        .pages = k_eq_flanger_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {3, 3},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_vibrato_ddl_engine,
        .key = "dp4_eq_vibrato_ddl",
        .name = "EQ-Vibrato-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_eq_vibrato_ddl_knobs,
        .knobCount = 17,
        .pages = k_eq_vibrato_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {4, 4},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_tremolo_ddl_engine,
        .key = "dp4_eq_tremolo_ddl",
        .name = "EQ-Tremolo-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_eq_tremolo_ddl_knobs,
        .knobCount = 17,
        .pages = k_eq_tremolo_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {3, 3},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_panner_ddl_engine,
        .key = "dp4_eq_panner_ddl",
        .name = "EQ-Panner-DDL",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_eq_panner_ddl_knobs,
        .knobCount = 17,
        .pages = k_eq_panner_ddl_pages,
        .pageCount = 2,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_vcf_distortion_engine,
        .key = "dp4_vcf_distortion",
        .name = "VCF-Distortion",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_vcf_distortion_knobs,
        .knobCount = 14,
        .pages = k_vcf_distortion_pages,
        .pageCount = 2,
        .deviceLatency = {4, 4},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_guitar_amp1_engine,
        .key = "dp4_guitar_amp1",
        .name = "Guitar Amp 1",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_guitar_amp1_knobs,
        .knobCount = 21,
        .pages = k_guitar_amp1_pages,
        .pageCount = 2,
        .deviceLatency = {5, 5},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_guitar_amp2_engine,
        .key = "dp4_guitar_amp2",
        .name = "Guitar Amp 2",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_guitar_amp2_knobs,
        .knobCount = 21,
        .pages = k_guitar_amp2_pages,
        .pageCount = 2,
        .deviceLatency = {5, 5},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_guitar_amp3_engine,
        .key = "dp4_guitar_amp3",
        .name = "Guitar Amp 3",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_guitar_amp3_knobs,
        .knobCount = 21,
        .pages = k_guitar_amp3_pages,
        .pageCount = 2,
        .deviceLatency = {41, 41},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_speaker_cabinet_engine,
        .key = "dp4_speaker_cabinet",
        .name = "Speaker Cabinet",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_speaker_cabinet_knobs,
        .knobCount = 3,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_tunable_speaker_engine,
        .key = "dp4_tunable_speaker",
        .name = "Tunable Speaker",
        .family = RR_FAMILY_DRIVE,
        .knobs = k_tunable_speaker_knobs,
        .knobCount = 13,
        .pages = k_tunable_speaker_pages,
        .pageCount = 2,
        .deviceLatency = {4, 4},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_rotating_speaker_engine,
        .key = "dp4_rotating_speaker",
        .name = "Rotating Speaker",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_rotating_speaker_knobs,
        .knobCount = 10,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_eq_compressor_engine,
        .key = "dp4_eq_compressor",
        .name = "EQ-Compressor",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_eq_compressor_knobs,
        .knobCount = 15,
        .pages = k_eq_compressor_pages,
        .pageCount = 2,
        .deviceLatency = {73, 73},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_expander_engine,
        .key = "dp4_expander",
        .name = "Expander",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_expander_knobs,
        .knobCount = 14,
        .pages = k_expander_pages,
        .pageCount = 2,
        .deviceLatency = {72, 72},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_inverse_expander_engine,
        .key = "dp4_inverse_expander",
        .name = "Inverse Expander",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_inverse_expander_knobs,
        .knobCount = 13,
        .pages = k_inverse_expander_pages,
        .pageCount = 2,
        .deviceLatency = {73, 73},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_keyed_expander_engine,
        .key = "dp4_keyed_expander",
        .name = "Keyed Expander",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_keyed_expander_knobs,
        .knobCount = 15,
        .pages = k_keyed_expander_pages,
        .pageCount = 2,
        .deviceLatency = {73, 73},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_deesser_engine,
        .key = "dp4_deesser",
        .name = "De-esser",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_deesser_knobs,
        .knobCount = 21,
        .pages = k_deesser_pages,
        .pageCount = 2,
        .deviceLatency = {72, 72},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_ducker_gate_engine,
        .key = "dp4_ducker_gate",
        .name = "Ducker / Gate",
        .family = RR_FAMILY_DYNAMICS,
        .knobs = k_ducker_gate_knobs,
        .knobCount = 21,
        .pages = k_ducker_gate_pages,
        .pageCount = 2,
        .deviceLatency = {72, 72},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_rumble_engine,
        .key = "dp4_rumble",
        .name = "Rumble Filter",
        .family = RR_FAMILY_EQ,
        .knobs = k_rumble_knobs,
        .knobCount = 5,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_parametric_eq_engine,
        .key = "dp4_parametric_eq",
        .name = "Parametric EQ",
        .family = RR_FAMILY_EQ,
        .knobs = k_parametric_eq_knobs,
        .knobCount = 13,
        .pages = k_parametric_eq_pages,
        .pageCount = 2,
        .deviceLatency = {3, 3},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_vanderpol_filter_engine,
        .key = "dp4_vanderpol_filter",
        .name = "Van der Pol Filter",
        .family = RR_FAMILY_EQ,
        .knobs = k_vanderpol_filter_knobs,
        .knobCount = 5,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {1, 1},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_sine_noise_gen_engine,
        .key = "dp4_sine_noise_gen",
        .name = "Sine/Noise Gen",
        .family = RR_FAMILY_UTILITY,
        .knobs = k_sine_noise_gen_knobs,
        .knobCount = 10,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {0, 0},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_vocoder_engine,
        .key = "dp4_vocoder",
        .name = "Vocoder",
        .family = RR_FAMILY_SYNTH,
        .knobs = k_vocoder_knobs,
        .knobCount = 24,
        .pages = k_vocoder_pages,
        .pageCount = 2,
        .deviceLatency = {2, 3},
        .nativeDryDelay = {1, 2},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_ring_modulator_engine,
        .key = "dp4_ring_modulator",
        .name = "Ring Modulator",
        .family = RR_FAMILY_MODULATION,
        .knobs = k_ring_modulator_knobs,
        .knobCount = 5,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {2, 2},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_octave_divider_engine,
        .key = "dp4_octave_divider",
        .name = "Octave Divider",
        .family = RR_FAMILY_PITCH,
        .knobs = k_octave_divider_knobs,
        .knobCount = 14,
        .pages = k_octave_divider_pages,
        .pageCount = 2,
        .deviceLatency = {7, 7},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
    {
        .engine = &rr_dp4_no_effect_engine,
        .key = "dp4_no_effect",
        .name = "No Effect",
        .family = RR_FAMILY_UTILITY,
        .knobs = k_no_effect_knobs,
        .knobCount = 2,
        .pages = NULL,
        .pageCount = 0,
        .deviceLatency = {0, 0},
        .nativeDryDelay = {1, 1},
        .bpmKnob = -1,
    },
};

_Static_assert(0 <= D4_hall_reverb_send_MIN && 255 >= D4_hall_reverb_send_MAX,
               "hall_reverb stored window");
_Static_assert(D4_ddl_2u_mode_MAX - D4_ddl_2u_mode_MIN + 1 == 3, "ddl_2u choice window");
_Static_assert(D4_tempo_delay_tempo_delay_time_MAX - D4_tempo_delay_tempo_delay_time_MIN + 1 == 12,
               "tempo_delay choice window");
_Static_assert(D4_eq_ddl_with_lfo_left_right_lfo_MAX - D4_eq_ddl_with_lfo_left_right_lfo_MIN + 1 ==
                   2,
               "eq_ddl_with_lfo choice window");
_Static_assert(D4_eq_ddl_with_lfo_ddl_lforight_delay_input_MAX -
                       D4_eq_ddl_with_lfo_ddl_lforight_delay_input_MIN + 1 ==
                   2,
               "eq_ddl_with_lfo choice window");
_Static_assert(D4_pitch_shifter_delay_vs_quality_MAX - D4_pitch_shifter_delay_vs_quality_MIN + 1 ==
                   2,
               "pitch_shifter choice window");
_Static_assert(D4_phaser_ddl_left_right_lfo_MAX - D4_phaser_ddl_left_right_lfo_MIN + 1 == 2,
               "phaser_ddl choice window");
_Static_assert(D4_eq_chorus_ddl_left_right_lfo_MAX - D4_eq_chorus_ddl_left_right_lfo_MIN + 1 == 2,
               "eq_chorus_ddl choice window");
_Static_assert(D4_eq_flanger_ddl_left_right_lfo_MAX - D4_eq_flanger_ddl_left_right_lfo_MIN + 1 == 2,
               "eq_flanger_ddl choice window");
_Static_assert(D4_eq_vibrato_ddl_left_right_lfo_MAX - D4_eq_vibrato_ddl_left_right_lfo_MIN + 1 == 2,
               "eq_vibrato_ddl choice window");
_Static_assert(D4_eq_tremolo_ddl_left_right_lfo_MAX - D4_eq_tremolo_ddl_left_right_lfo_MIN + 1 == 2,
               "eq_tremolo_ddl choice window");
_Static_assert(D4_eq_panner_ddl_left_right_lfo_MAX - D4_eq_panner_ddl_left_right_lfo_MIN + 1 == 2,
               "eq_panner_ddl choice window");
_Static_assert(D4_vcf_distortion_distortion_bypass_MAX - D4_vcf_distortion_distortion_bypass_MIN +
                       1 ==
                   2,
               "vcf_distortion choice window");
_Static_assert(D4_rotating_speaker_rotating_speaker_speed_MAX -
                       D4_rotating_speaker_rotating_speaker_speed_MIN + 1 ==
                   2,
               "rotating_speaker choice window");
_Static_assert(D4_expander_trigger_mask_MAX - D4_expander_trigger_mask_MIN + 1 == 2,
               "expander choice window");
_Static_assert(0 <= D4_keyed_expander_low_pass_fc_MIN && 255 >= D4_keyed_expander_low_pass_fc_MAX,
               "keyed_expander stored window");
_Static_assert(D4_keyed_expander_trigger_mask_MAX - D4_keyed_expander_trigger_mask_MIN + 1 == 2,
               "keyed_expander choice window");
_Static_assert(0 <= D4_sine_noise_gen_noise_filter_low_pass_fc_MIN &&
                   255 >= D4_sine_noise_gen_noise_filter_low_pass_fc_MAX,
               "sine_noise_gen stored window");
_Static_assert(D4_vocoder_low_response_time_MAX - D4_vocoder_low_response_time_MIN + 1 == 3,
               "vocoder choice window");
_Static_assert(D4_vocoder_mid1_response_time_MAX - D4_vocoder_mid1_response_time_MIN + 1 == 3,
               "vocoder choice window");
_Static_assert(D4_vocoder_mid2_response_time_MAX - D4_vocoder_mid2_response_time_MIN + 1 == 3,
               "vocoder choice window");
_Static_assert(D4_vocoder_high_response_time_MAX - D4_vocoder_high_response_time_MIN + 1 == 3,
               "vocoder choice window");
_Static_assert(D4_octave_divider_distortion_bypass_MAX - D4_octave_divider_distortion_bypass_MIN +
                       1 ==
                   2,
               "octave_divider choice window");

static enum rr_role param_role(const rr_param *p) {
  return strcmp(p->field, "tempo_delay_time") == 0 ? RR_DIVISION : RR_NORMAL;
}

static int device_tempo(int effect, int knob, const int *values, unsigned sample_rate,
                        double beat_ms, rr_tempo *result) {
  (void)sample_rate;
  if (!values || !result || effect < 0 || effect >= device.effectCount)
    return 0;
  const rr_effect *e = &device.effects[effect];
  if (knob < 0 || knob >= e->knobCount || param_role(&e->knobs[knob]) != RR_DIVISION)
    return 0;
  const dp4_context context = {DP4_DEVICE_RATE_MHZ};
  dp4_tempo_delay_setup_raw raw = {0};
  rr_fill(e, values, &raw, sizeof raw);
  raw.beat_ms = beat_ms;
  dp4_tempo_result entry = {0};
  if (!dp4_tempo_delay_tempo(&context, &raw, &entry))
    return 0;
  *result = (rr_tempo){entry.value, entry.limited != 0, 0};
  return 1;
}

static int device_blend(int effect, const int *values, rr_blend *out) {
  if (!rr_blend_init(&device, effect, values, out))
    return 0;
  const rr_effect *e = &device.effects[effect];
  int volume = rr_fixed_index(e, "volume");
  int mix = rr_fixed_index(e, "mix");
  if (volume < 0 || mix < 0)
    return 1;

  /* The final Volume write overwrites Mix with curve $2803 except on the two reverse reverbs. */
  int reverse = e->knobs == k_reverse_reverb_knobs || e->knobs == k_reverse_reverb2_knobs;
  const uint8_t *curve = reverse ? dp4_param_tab_2883 : dp4_param_tab_2803;
  const dp4_param_mix_record record = {0, 127};
  const rr_param *v = &e->knobs[volume], *m = &e->knobs[mix];
  dp4_param_mix native = dp4_param_mix_step(curve, record, (uint8_t)rr_bound(v, values[volume]),
                                            (uint8_t)rr_bound(m, values[mix]));
  dp4_param_mix pinned =
      dp4_param_mix_step(curve, record, (uint8_t)v->fixedRaw, (uint8_t)m->fixedRaw);
  int32_t unity = dp4_esp_sext24(pinned.word[0]);
  if (!unity)
    return 1;
  double share = (double)dp4_esp_sext24(native.word[0]) / (double)unity;
  /* The first unit of the 3.3 s delay passes half its wet signal regardless of Mix. */
  out->wet = e->knobs == k_ddl_2u_knobs ? 0.5 + 0.5 * share : share;
  out->dry = fabs((double)dp4_esp_sext24(native.word[1])) / 8388608.0;
  return 1;
}

static const rr_channels *device_channels(int effect, const int *values, unsigned rate) {
  static const rr_channels amp = {
      RR_IN_AVERAGE,
      RR_OUT_MONO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The two half-level inputs feed one processor. Both wet outputs are identical.",
      RR_STEREO_INPUT};
  static const rr_channels cab = {RR_IN_FOLD,
                                  RR_OUT_MONO,
                                  RR_CH_AUDIO,
                                  RR_CH_AUDIO,
                                  "A weighted sum of L and R drives one filter on both outputs.",
                                  RR_STEREO_INPUT};
  static const rr_channels rotor = {RR_IN_AVERAGE,
                                    RR_OUT_STEREO,
                                    RR_CH_AUDIO,
                                    RR_CH_AUDIO,
                                    "The rotor receives the two inputs at half level.",
                                    RR_STEREO_INPUT};
  static const rr_channels taps = {RR_IN_FOLD,
                                   RR_OUT_STEREO,
                                   RR_CH_AUDIO,
                                   RR_CH_AUDIO,
                                   "L and R are combined before the shared delay taps.",
                                   RR_STEREO_INPUT};
  static const rr_channels feedback = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The delay stages combine L and R with the return from the other unit.",
      RR_STEREO_INPUT};
  static const rr_channels hybrid = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_AUDIO,
      RR_CH_AUDIO,
      "The tank uses a summed input alongside separate L and R paths.",
      RR_STEREO_INPUT};
  static const rr_channels keyed = {RR_IN_ROLES,
                                    RR_OUT_MONO,
                                    RR_CH_AUDIO,
                                    RR_CH_KEY,
                                    "L carries audio. R is the key for the dynamics detector.",
                                    RR_SPECIALIZED_INPUT};
  static const rr_channels voice = {RR_IN_ROLES,
                                    RR_OUT_STEREO,
                                    RR_CH_MODULATOR,
                                    RR_CH_CARRIER,
                                    "L is the modulator. R supplies the carrier.",
                                    RR_SPECIALIZED_INPUT};
  static const rr_channels ring = {
      RR_IN_ROLES,
      RR_OUT_MONO,
      RR_CH_CARRIER,
      RR_CH_MODULATOR,
      "L and R multiply each other. Supply both inputs for a wet signal.",
      RR_SPECIALIZED_INPUT};
  static const rr_channels generator = {
      RR_IN_HYBRID,
      RR_OUT_STEREO,
      RR_CH_UNUSED,
      RR_CH_UNUSED,
      "The generator creates its own wet signal, independent of both inputs.",
      RR_GENERATOR_INPUT};
  static const rr_channels dual = {RR_IN_DUAL,
                                   RR_OUT_STEREO,
                                   RR_CH_AUDIO,
                                   RR_CH_AUDIO,
                                   "Each channel processes its own input.",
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
  (void)values;
  (void)rate;
  if (strcmp(key, "dp4_vcf_distortion") == 0 || strcmp(key, "dp4_guitar_amp1") == 0 ||
      strcmp(key, "dp4_guitar_amp2") == 0 || strcmp(key, "dp4_guitar_amp3") == 0 ||
      strcmp(key, "dp4_speaker_cabinet") == 0 || strcmp(key, "dp4_octave_divider") == 0)
    return &amp;
  if (strcmp(key, "dp4_tunable_speaker") == 0)
    return &cab;
  if (strcmp(key, "dp4_rotating_speaker") == 0)
    return &rotor;
  if (strcmp(key, "dp4_multitap_delay") == 0 || strcmp(key, "dp4_tempo_delay") == 0)
    return &taps;
  if (strcmp(key, "dp4_ddl_2u") == 0)
    return &feedback;
  if (strcmp(key, "dp4_gated_reverb") == 0 || strcmp(key, "dp4_reverse_reverb") == 0 ||
      strcmp(key, "dp4_reverse_reverb2") == 0)
    return &hybrid;
  if (strcmp(key, "dp4_keyed_expander") == 0 || strcmp(key, "dp4_ducker_gate") == 0)
    return &keyed;
  if (strcmp(key, "dp4_vocoder") == 0)
    return &voice;
  if (strcmp(key, "dp4_ring_modulator") == 0)
    return &ring;
  if (strcmp(key, "dp4_sine_noise_gen") == 0)
    return &generator;
  if (strcmp(key, "dp4_parametric_eq") == 0 || strcmp(key, "dp4_no_effect") == 0)
    return &dual;
  return &stereo;
}

static const rr_device device = {.resolutionBits = 16,
                                 .deviceRate = device_rate,
                                 .name = "DP/4",
                                 .effects = k_effects,
                                 .effectCount = (int)(sizeof(k_effects) / sizeof(k_effects[0])),
                                 .value = rr_value,
                                 .format = rr_format,
                                 .formatShort = rr_format_short,
                                 .syncKind = rr_sync_kind,
                                 .role = param_role,
                                 .tempo = device_tempo,
                                 .milliseconds = rr_milliseconds,
                                 .parse = rr_parse,
                                 .channels = device_channels,
                                 .blend = device_blend};

const rr_device *dp4_device(void) { return &device; }
