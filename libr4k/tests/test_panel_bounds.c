/* Every raw knob against the firmware's front-panel window, read from
 * panel-bounds.be32: a value just outside a bound must build the config of the
 * bound itself, and the bound must build a different config than its inside
 * neighbour, so a setup neither widens nor narrows the window the panel has.
 *
 * k_deviations is the allow-list of windows that differ from the panel bound,
 * k_excluded names the panel words that are not numeric knobs of a setup, and
 * k_flat the ends the config cannot resolve. One rate covers every rate: the
 * clamp runs before the rate dispatch, and 48 kHz runs the single-rate path
 * where every knob reaches the words.
 */
#include "r4k.h"
#include "r4k_test_hash.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  EFFECT_COUNT = 7,
  PROBE_RATE = 48000,
  BOUNDS_MAX = 512,
  MAGIC_BYTES = 8,
};

static const char k_magic[MAGIC_BYTES + 1] = "R4KPB001";
static const char *const k_effect_names[EFFECT_COUNT] = {"ambiator", "dvr2", "nonlin2", "reverb4",
                                                         "vss3",     "vss4", "vss4ts"};

typedef struct {
  unsigned effect;
  unsigned word;
  int low;
  int high;
} bound;

typedef struct {
  unsigned effect;
  unsigned word;
  size_t offset;
} knob;

/* The windows the library keeps on purpose, which the firmware's bounds table
 * does not describe. */
typedef struct {
  unsigned effect;
  unsigned word;
  int low;
  int high;
  const char *reason;
} deviation;

/* An end where the mapping quantizes or saturates, so the config cannot tell
 * the bound from its neighbour: the clamp is still proved there, the exact end
 * is not. A reason that stops being flat is a stale exemption and fails. */
typedef struct {
  unsigned effect;
  unsigned word;
  const char *low;
  const char *high;
} flat_end;

typedef struct {
  unsigned effect;
  unsigned word;
  const char *reason;
} excluded;

/* Reference preset values, every knob inside its window. */
static const r4k_ambiator_setup_raw k_ambiator = {.size = 100,
                                                  .shade = 0,
                                                  .diffusion = 1,
                                                  .location = 0,
                                                  .material = 2,
                                                  .wet_level = 0,
                                                  .dry_level = 0,
                                                  .position = 0,
                                                  .dry_enabled = true};

static const r4k_dvr2_setup_raw k_dvr2 = {.pre_delay = 125,
                                          .decay = 32,
                                          .lo_decay = 10,
                                          .hi_decay = 67,
                                          .q_scale = 14,
                                          .hi_cut = 26,
                                          .input_trans = 0,
                                          .trim_lo = 1,
                                          .mod_depth = 30,
                                          .lo_res = 0,
                                          .wet_level = 0,
                                          .dry_level = 0,
                                          .dry_enabled = true};

static const r4k_nonlin2_setup_raw k_nonlin2 = {.attack = 0,
                                                .hold = 90,
                                                .release = 91,
                                                .pre_delay = 0,
                                                .style = 0,
                                                .diffuse = 100,
                                                .width = 100,
                                                .lo_cut = 0,
                                                .hi_cut = 184,
                                                .twist_type = 7,
                                                .twist_ratio = 0,
                                                .wet_level = 0,
                                                .dry_level = 0,
                                                .dry_enabled = true};

static const r4k_reverb4_setup_raw k_reverb4 = {.decay = 126,
                                                .pre_delay = 20,
                                                .diffuse = 0,
                                                .lo_color = -3,
                                                .hi_color = -16,
                                                .hi_factor = -10,
                                                .tweak = 0,
                                                .mod_type = 1,
                                                .mod_rate = 0,
                                                .mod_depth = 0,
                                                .early_level = -20,
                                                .reverb_level = 0,
                                                .dry_level = 0,
                                                .reverb_type = 1};

static const r4k_vss3_setup_raw k_vss3 = {.decay = 123,
                                          .rev_delay = 0,
                                          .lo_cut = 76,
                                          .lo_damp = 0,
                                          .hi_cut = 167,
                                          .hi_soften = 0,
                                          .lo_decay = 100,
                                          .lo_mid_decay = 101,
                                          .hi_mid_decay = 103,
                                          .hi_decay = 70,
                                          .lo_xover = 56,
                                          .mid_xover = 95,
                                          .hi_xover = 145,
                                          .diffuse = -12,
                                          .space_mod_type = 1,
                                          .space_mod_depth = 30,
                                          .space_mod_rate = 0,
                                          .space_mod_width = 0,
                                          .mod_type = 1,
                                          .mod_rate = -21,
                                          .mod_width = 7,
                                          .hi_color = -1,
                                          .early_level = 0,
                                          .reverb_level = 0,
                                          .early_balance = 0,
                                          .balance = -8,
                                          .early_type = 41,
                                          .pre_delay = 0,
                                          .reverb_type = 3,
                                          .early_size = 1,
                                          .early_position = 1,
                                          .width = 3,
                                          .dry_level = 0,
                                          .dry_enabled = true};

static const r4k_vss4_setup_raw k_vss4 = {.decay = 1020,
                                          .df_size = 12,
                                          .early_start = 0,
                                          .pre_delay = 2,
                                          .early_level = 0,
                                          .df_level = -2,
                                          .location = 7,
                                          .position_a = 40,
                                          .position_b = 8,
                                          .early_stop = 100,
                                          .diffuse = 18,
                                          .mod_type = 4,
                                          .mod_depth = 200,
                                          .mod_rate = 10,
                                          .early_lo_color = 7,
                                          .early_hi_color = -3,
                                          .early_reduction = 0,
                                          .reverb_type = 0,
                                          .lo_cut = 0,
                                          .lo_damp = 0,
                                          .hi_cut = 168,
                                          .hi_soften = -7,
                                          .lo_decay = 103,
                                          .lo_mid_decay = 134,
                                          .hi_mid_decay = 83,
                                          .hi_decay = 48,
                                          .lo_xover = 88,
                                          .mid_xover = 137,
                                          .hi_xover = 184,
                                          .dry_level = 0,
                                          .dry_enabled = true,
                                          .dry_pan = true};

static const r4k_vss4ts_setup_raw k_vss4ts = {.engine = {{.reverb_type = 0,
                                                          .build = 0,
                                                          .decay = 1300,
                                                          .pre_delay = 72,
                                                          .diffuse = 0,
                                                          .lo_cut = 71,
                                                          .lo_damp = -4,
                                                          .hi_cut = 193,
                                                          .hi_soften = 0,
                                                          .lo_decay = 104,
                                                          .lo_mid_decay = 100,
                                                          .hi_mid_decay = 76,
                                                          .hi_decay = 82,
                                                          .lo_xover = 104,
                                                          .mid_xover = 160,
                                                          .hi_xover = 192,
                                                          .wet_level = 0,
                                                          .dry_level = 0},
                                                         {.reverb_type = 2,
                                                          .build = 1,
                                                          .decay = 1300,
                                                          .pre_delay = 77,
                                                          .diffuse = 0,
                                                          .lo_cut = 71,
                                                          .lo_damp = -4,
                                                          .hi_cut = 193,
                                                          .hi_soften = 0,
                                                          .lo_decay = 104,
                                                          .lo_mid_decay = 100,
                                                          .hi_mid_decay = 76,
                                                          .hi_decay = 82,
                                                          .lo_xover = 104,
                                                          .mid_xover = 160,
                                                          .hi_xover = 192,
                                                          .wet_level = 0,
                                                          .dry_level = 0}},
                                              .link = false};

/* Every numeric knob, with the panel word the firmware stores it in. */
static const knob k_knobs[] = {
    {0, 0, offsetof(r4k_ambiator_setup_raw, size)},
    {0, 1, offsetof(r4k_ambiator_setup_raw, shade)},
    {0, 2, offsetof(r4k_ambiator_setup_raw, dry_level)},
    {0, 3, offsetof(r4k_ambiator_setup_raw, wet_level)},
    {0, 4, offsetof(r4k_ambiator_setup_raw, diffusion)},
    {0, 5, offsetof(r4k_ambiator_setup_raw, location)},
    {0, 6, offsetof(r4k_ambiator_setup_raw, material)},
    {0, 7, offsetof(r4k_ambiator_setup_raw, position)},
    {1, 3, offsetof(r4k_dvr2_setup_raw, dry_level)},
    {1, 5, offsetof(r4k_dvr2_setup_raw, wet_level)},
    {1, 11, offsetof(r4k_dvr2_setup_raw, decay)},
    {1, 12, offsetof(r4k_dvr2_setup_raw, lo_decay)},
    {1, 13, offsetof(r4k_dvr2_setup_raw, hi_decay)},
    {1, 14, offsetof(r4k_dvr2_setup_raw, pre_delay)},
    {1, 15, offsetof(r4k_dvr2_setup_raw, mod_depth)},
    {1, 16, offsetof(r4k_dvr2_setup_raw, lo_res)},
    {1, 31, offsetof(r4k_dvr2_setup_raw, hi_cut)},
    {1, 32, offsetof(r4k_dvr2_setup_raw, q_scale)},
    {1, 33, offsetof(r4k_dvr2_setup_raw, input_trans)},
    {1, 34, offsetof(r4k_dvr2_setup_raw, trim_lo)},
    {2, 2, offsetof(r4k_nonlin2_setup_raw, dry_level)},
    {2, 3, offsetof(r4k_nonlin2_setup_raw, wet_level)},
    {2, 4, offsetof(r4k_nonlin2_setup_raw, pre_delay)},
    {2, 5, offsetof(r4k_nonlin2_setup_raw, attack)},
    {2, 6, offsetof(r4k_nonlin2_setup_raw, hold)},
    {2, 7, offsetof(r4k_nonlin2_setup_raw, release)},
    {2, 8, offsetof(r4k_nonlin2_setup_raw, lo_cut)},
    {2, 9, offsetof(r4k_nonlin2_setup_raw, hi_cut)},
    {2, 10, offsetof(r4k_nonlin2_setup_raw, style)},
    {2, 11, offsetof(r4k_nonlin2_setup_raw, diffuse)},
    {2, 12, offsetof(r4k_nonlin2_setup_raw, twist_type)},
    {2, 13, offsetof(r4k_nonlin2_setup_raw, twist_ratio)},
    {2, 14, offsetof(r4k_nonlin2_setup_raw, width)},
    {3, 0, offsetof(r4k_reverb4_setup_raw, decay)},
    {3, 1, offsetof(r4k_reverb4_setup_raw, pre_delay)},
    {3, 2, offsetof(r4k_reverb4_setup_raw, diffuse)},
    {3, 3, offsetof(r4k_reverb4_setup_raw, lo_color)},
    {3, 4, offsetof(r4k_reverb4_setup_raw, hi_color)},
    {3, 5, offsetof(r4k_reverb4_setup_raw, hi_factor)},
    {3, 6, offsetof(r4k_reverb4_setup_raw, tweak)},
    {3, 7, offsetof(r4k_reverb4_setup_raw, mod_type)},
    {3, 8, offsetof(r4k_reverb4_setup_raw, mod_rate)},
    {3, 9, offsetof(r4k_reverb4_setup_raw, mod_depth)},
    {3, 10, offsetof(r4k_reverb4_setup_raw, early_level)},
    {3, 11, offsetof(r4k_reverb4_setup_raw, reverb_level)},
    {3, 12, offsetof(r4k_reverb4_setup_raw, dry_level)},
    {3, 13, offsetof(r4k_reverb4_setup_raw, reverb_type)},
    {4, 4, offsetof(r4k_vss3_setup_raw, decay)},
    {4, 5, offsetof(r4k_vss3_setup_raw, rev_delay)},
    {4, 6, offsetof(r4k_vss3_setup_raw, lo_cut)},
    {4, 7, offsetof(r4k_vss3_setup_raw, lo_damp)},
    {4, 8, offsetof(r4k_vss3_setup_raw, hi_cut)},
    {4, 9, offsetof(r4k_vss3_setup_raw, hi_soften)},
    {4, 10, offsetof(r4k_vss3_setup_raw, lo_decay)},
    {4, 11, offsetof(r4k_vss3_setup_raw, lo_mid_decay)},
    {4, 12, offsetof(r4k_vss3_setup_raw, hi_mid_decay)},
    {4, 13, offsetof(r4k_vss3_setup_raw, hi_decay)},
    {4, 14, offsetof(r4k_vss3_setup_raw, lo_xover)},
    {4, 15, offsetof(r4k_vss3_setup_raw, mid_xover)},
    {4, 16, offsetof(r4k_vss3_setup_raw, hi_xover)},
    {4, 17, offsetof(r4k_vss3_setup_raw, diffuse)},
    {4, 19, offsetof(r4k_vss3_setup_raw, space_mod_type)},
    {4, 20, offsetof(r4k_vss3_setup_raw, space_mod_depth)},
    {4, 21, offsetof(r4k_vss3_setup_raw, space_mod_rate)},
    {4, 22, offsetof(r4k_vss3_setup_raw, space_mod_width)},
    {4, 23, offsetof(r4k_vss3_setup_raw, mod_type)},
    {4, 24, offsetof(r4k_vss3_setup_raw, mod_rate)},
    {4, 25, offsetof(r4k_vss3_setup_raw, mod_width)},
    {4, 26, offsetof(r4k_vss3_setup_raw, hi_color)},
    {4, 27, offsetof(r4k_vss3_setup_raw, early_level)},
    {4, 28, offsetof(r4k_vss3_setup_raw, reverb_level)},
    {4, 29, offsetof(r4k_vss3_setup_raw, early_balance)},
    {4, 30, offsetof(r4k_vss3_setup_raw, balance)},
    {4, 31, offsetof(r4k_vss3_setup_raw, early_type)},
    {4, 32, offsetof(r4k_vss3_setup_raw, pre_delay)},
    {4, 33, offsetof(r4k_vss3_setup_raw, reverb_type)},
    {4, 36, offsetof(r4k_vss3_setup_raw, early_size)},
    {4, 49, offsetof(r4k_vss3_setup_raw, early_position)},
    {4, 50, offsetof(r4k_vss3_setup_raw, width)},
    {4, 51, offsetof(r4k_vss3_setup_raw, dry_level)},
    {5, 0, offsetof(r4k_vss4_setup_raw, decay)},
    {5, 1, offsetof(r4k_vss4_setup_raw, df_size)},
    {5, 2, offsetof(r4k_vss4_setup_raw, early_start)},
    {5, 3, offsetof(r4k_vss4_setup_raw, pre_delay)},
    {5, 4, offsetof(r4k_vss4_setup_raw, early_level)},
    {5, 5, offsetof(r4k_vss4_setup_raw, df_level)},
    {5, 6, offsetof(r4k_vss4_setup_raw, dry_level)},
    {5, 9, offsetof(r4k_vss4_setup_raw, location)},
    {5, 11, offsetof(r4k_vss4_setup_raw, position_a)},
    {5, 12, offsetof(r4k_vss4_setup_raw, position_b)},
    {5, 13, offsetof(r4k_vss4_setup_raw, early_stop)},
    {5, 14, offsetof(r4k_vss4_setup_raw, diffuse)},
    {5, 15, offsetof(r4k_vss4_setup_raw, mod_type)},
    {5, 16, offsetof(r4k_vss4_setup_raw, mod_depth)},
    {5, 17, offsetof(r4k_vss4_setup_raw, mod_rate)},
    {5, 18, offsetof(r4k_vss4_setup_raw, early_lo_color)},
    {5, 19, offsetof(r4k_vss4_setup_raw, early_hi_color)},
    {5, 20, offsetof(r4k_vss4_setup_raw, early_reduction)},
    {5, 21, offsetof(r4k_vss4_setup_raw, reverb_type)},
    {5, 22, offsetof(r4k_vss4_setup_raw, lo_cut)},
    {5, 23, offsetof(r4k_vss4_setup_raw, lo_damp)},
    {5, 24, offsetof(r4k_vss4_setup_raw, hi_cut)},
    {5, 25, offsetof(r4k_vss4_setup_raw, hi_soften)},
    {5, 26, offsetof(r4k_vss4_setup_raw, lo_decay)},
    {5, 27, offsetof(r4k_vss4_setup_raw, lo_mid_decay)},
    {5, 28, offsetof(r4k_vss4_setup_raw, hi_mid_decay)},
    {5, 29, offsetof(r4k_vss4_setup_raw, hi_decay)},
    {5, 30, offsetof(r4k_vss4_setup_raw, lo_xover)},
    {5, 31, offsetof(r4k_vss4_setup_raw, mid_xover)},
    {5, 32, offsetof(r4k_vss4_setup_raw, hi_xover)},
    {6, 0, offsetof(r4k_vss4ts_setup_raw, engine[0].reverb_type)},
    {6, 1, offsetof(r4k_vss4ts_setup_raw, engine[0].build)},
    {6, 2, offsetof(r4k_vss4ts_setup_raw, engine[0].decay)},
    {6, 3, offsetof(r4k_vss4ts_setup_raw, engine[0].pre_delay)},
    {6, 4, offsetof(r4k_vss4ts_setup_raw, engine[0].diffuse)},
    {6, 5, offsetof(r4k_vss4ts_setup_raw, engine[0].lo_cut)},
    {6, 6, offsetof(r4k_vss4ts_setup_raw, engine[0].lo_damp)},
    {6, 7, offsetof(r4k_vss4ts_setup_raw, engine[0].hi_cut)},
    {6, 8, offsetof(r4k_vss4ts_setup_raw, engine[0].hi_soften)},
    {6, 9, offsetof(r4k_vss4ts_setup_raw, engine[0].lo_decay)},
    {6, 10, offsetof(r4k_vss4ts_setup_raw, engine[0].lo_mid_decay)},
    {6, 11, offsetof(r4k_vss4ts_setup_raw, engine[0].hi_mid_decay)},
    {6, 12, offsetof(r4k_vss4ts_setup_raw, engine[0].hi_decay)},
    {6, 13, offsetof(r4k_vss4ts_setup_raw, engine[0].lo_xover)},
    {6, 14, offsetof(r4k_vss4ts_setup_raw, engine[0].mid_xover)},
    {6, 15, offsetof(r4k_vss4ts_setup_raw, engine[0].hi_xover)},
    {6, 18, offsetof(r4k_vss4ts_setup_raw, engine[0].wet_level)},
    {6, 19, offsetof(r4k_vss4ts_setup_raw, engine[0].dry_level)},
    {6, 20, offsetof(r4k_vss4ts_setup_raw, engine[1].reverb_type)},
    {6, 21, offsetof(r4k_vss4ts_setup_raw, engine[1].build)},
    {6, 22, offsetof(r4k_vss4ts_setup_raw, engine[1].decay)},
    {6, 23, offsetof(r4k_vss4ts_setup_raw, engine[1].pre_delay)},
    {6, 24, offsetof(r4k_vss4ts_setup_raw, engine[1].diffuse)},
    {6, 25, offsetof(r4k_vss4ts_setup_raw, engine[1].lo_cut)},
    {6, 26, offsetof(r4k_vss4ts_setup_raw, engine[1].lo_damp)},
    {6, 27, offsetof(r4k_vss4ts_setup_raw, engine[1].hi_cut)},
    {6, 28, offsetof(r4k_vss4ts_setup_raw, engine[1].hi_soften)},
    {6, 29, offsetof(r4k_vss4ts_setup_raw, engine[1].lo_decay)},
    {6, 30, offsetof(r4k_vss4ts_setup_raw, engine[1].lo_mid_decay)},
    {6, 31, offsetof(r4k_vss4ts_setup_raw, engine[1].hi_mid_decay)},
    {6, 32, offsetof(r4k_vss4ts_setup_raw, engine[1].hi_decay)},
    {6, 33, offsetof(r4k_vss4ts_setup_raw, engine[1].lo_xover)},
    {6, 34, offsetof(r4k_vss4ts_setup_raw, engine[1].mid_xover)},
    {6, 35, offsetof(r4k_vss4ts_setup_raw, engine[1].hi_xover)},
    {6, 38, offsetof(r4k_vss4ts_setup_raw, engine[1].wet_level)},
    {6, 39, offsetof(r4k_vss4ts_setup_raw, engine[1].dry_level)},
};

/* A row of an R4K_X_SETUP_KNOBS list, with its raw member's offset, window and
 * default. */
typedef struct {
  size_t offset;
  int min;
  int max;
  int def;
} list_knob;

#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_ambiator_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_ambiator_rows[] = {R4K_AMBIATOR_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_dvr2_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_dvr2_rows[] = {R4K_DVR2_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_nonlin2_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_nonlin2_rows[] = {R4K_NONLIN2_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_reverb4_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_reverb4_rows[] = {R4K_REVERB4_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss3_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_vss3_rows[] = {R4K_VSS3_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss4_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_vss4_rows[] = {R4K_VSS4_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss4ts_setup_raw, member), (minimum), (maximum), (def)},
static const list_knob k_vss4ts_rows[] = {R4K_VSS4TS_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW

static const struct {
  const list_knob *rows;
  size_t count;
} k_lists[EFFECT_COUNT] = {
    {k_ambiator_rows, sizeof k_ambiator_rows / sizeof k_ambiator_rows[0]},
    {k_dvr2_rows, sizeof k_dvr2_rows / sizeof k_dvr2_rows[0]},
    {k_nonlin2_rows, sizeof k_nonlin2_rows / sizeof k_nonlin2_rows[0]},
    {k_reverb4_rows, sizeof k_reverb4_rows / sizeof k_reverb4_rows[0]},
    {k_vss3_rows, sizeof k_vss3_rows / sizeof k_vss3_rows[0]},
    {k_vss4_rows, sizeof k_vss4_rows / sizeof k_vss4_rows[0]},
    {k_vss4ts_rows, sizeof k_vss4ts_rows / sizeof k_vss4ts_rows[0]},
};

static const deviation k_deviations[] = {
    {4, 14, 0, 255, "the raw setup takes every crossover code the DSP tables hold"},
    {4, 15, 0, 255, "the raw setup takes every crossover code the DSP tables hold"},
    {4, 16, 0, 255, "the raw setup takes every crossover code the DSP tables hold"},
    {4, 19, 0, 8, "the stored codes 6..8 stage the same words as Off"},
    {5, 0, 100, 20000, "the API takes milliseconds; the load packs codes 10..290"},
    {6, 2, 100, 20000, "the API takes milliseconds; the load packs codes 10..290"},
    {6, 22, 100, 20000, "the API takes milliseconds; the load packs codes 10..290"},
    {3, 0, 1, 290, "setup takes the descriptor window; the type window is the bind's"},
    {3, 1, 0, 150, "setup takes the descriptor window; the type window is the bind's"},
    {3, 7, 0, 2, "setup takes the descriptor window; the type window is the bind's"},
};

static const char k_ratio_floor[] = "the band design floors a decay ratio under 10";
static const char k_decay_pack[] = "the packed decay code steps by 10 ms up to one second";
static const char k_percent[] = "a percentage of a short reflection sequence rounds to one count";

static const flat_end k_flat[] = {
    {0, 1, "the shade travel saturates in ambiator_limit",
     "the shade travel saturates in ambiator_limit"},
    {2, 5, NULL, "the 500 ms budget caps Attack, so its top holds"},
    {2, 6, NULL, "Hold past the budget leaves Attack at its floor"},
    {2, 7, "0 and 1 ms share the shortest time", NULL},
    {3, 0, "the first codes size the room the same", NULL},
    {4, 10, k_ratio_floor, NULL},
    {4, 11, k_ratio_floor, NULL},
    {4, 12, k_ratio_floor, NULL},
    {4, 13, k_ratio_floor, NULL},
    {4, 17, NULL, "the width stage saturates past +10"},
    {4, 22, "the width scales a sample count, so its first steps round",
     "the width scales a sample count, so its last steps round"},
    {4, 25, "the width scales a sample count, so its first steps round", NULL},
    {5, 0, k_decay_pack, NULL},
    {5, 2, k_percent, NULL},
    {5, 13, k_percent, NULL},
    {5, 11, "neighbouring positions select one descriptor group",
     "neighbouring positions select one descriptor group"},
    {5, 12, "neighbouring positions select one descriptor group",
     "neighbouring positions select one descriptor group"},
    {5, 16, "the depth scales a fractional offset below one word", NULL},
    {5, 18, "the shelf's first color steps round to one word", NULL},
    {5, 19, "the shelf's first color steps round to one word", NULL},
    {5, 25, "the shelf's first soften steps round to one word", NULL},
    {5, 26, k_ratio_floor, NULL},
    {5, 27, k_ratio_floor, NULL},
    {5, 28, k_ratio_floor, NULL},
    {5, 29, k_ratio_floor, NULL},
    {6, 2, k_decay_pack, NULL},
    {6, 9, k_ratio_floor, NULL},
    {6, 10, k_ratio_floor, NULL},
    {6, 11, k_ratio_floor, NULL},
    {6, 12, k_ratio_floor, NULL},
    {6, 22, k_decay_pack, NULL},
    {6, 29, k_ratio_floor, NULL},
    {6, 30, k_ratio_floor, NULL},
    {6, 31, k_ratio_floor, NULL},
    {6, 32, k_ratio_floor, NULL},
};

static const excluded k_excluded[] = {
    {4, 35, "the setup reads no field for Early Lo Cut"},
    {5, 33, "a flag, not a numeric knob"},
    {6, 80, "a flag, not a numeric knob"},
};

static bool read_u32(FILE *file, uint32_t *value) {
  unsigned char bytes[4];
  if (fread(bytes, 1, sizeof bytes, file) != sizeof bytes) {
    return false;
  }
  *value = (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
  return true;
}

static bool load_bounds(bound *table, size_t *count) {
  const char *dir = getenv("FIXTURES");
  if (dir == NULL || dir[0] == '\0') {
    dir = "tests/fixtures";
  }
  char path[1024];
  const int written = snprintf(path, sizeof path, "%s/panel-bounds.be32", dir);
  if (written < 0 || (size_t)written >= sizeof path) {
    fprintf(stderr, "fixture path too long: %s\n", dir);
    return false;
  }
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  char magic[MAGIC_BYTES];
  uint32_t records = 0;
  bool ok = fread(magic, 1, sizeof magic, file) == sizeof magic &&
            memcmp(magic, k_magic, sizeof magic) == 0 && read_u32(file, &records) &&
            records <= BOUNDS_MAX;
  if (!ok) {
    fprintf(stderr, "%s: not a panel bounds table\n", path);
  }
  for (size_t i = 0; ok && i < records; ++i) {
    uint32_t effect = 0;
    uint32_t word = 0;
    uint32_t low = 0;
    uint32_t high = 0;
    ok = read_u32(file, &effect) && read_u32(file, &word) && read_u32(file, &low) &&
         read_u32(file, &high) && effect < EFFECT_COUNT && word <= 0xFFFFu &&
         (int32_t)low <= (int32_t)high;
    if (!ok) {
      fprintf(stderr, "%s: record %zu is malformed\n", path, i);
    } else {
      table[i] = (bound){effect, word, (int)(int32_t)low, (int)(int32_t)high};
    }
  }
  if (ok && fgetc(file) != EOF) {
    fprintf(stderr, "%s: %u records, then more bytes\n", path, records);
    ok = false;
  }
  if (fclose(file) != 0) {
    ok = false;
  }
  *count = ok ? records : 0;
  return ok;
}

static const bound *find_bound(const bound *table, size_t count, unsigned effect, unsigned word) {
  for (size_t i = 0; i < count; ++i) {
    if (table[i].effect == effect && table[i].word == word) {
      return &table[i];
    }
  }
  return NULL;
}

static const deviation *find_deviation(unsigned effect, unsigned word) {
  for (size_t i = 0; i < sizeof k_deviations / sizeof *k_deviations; ++i) {
    if (k_deviations[i].effect == effect && k_deviations[i].word == word) {
      return &k_deviations[i];
    }
  }
  return NULL;
}

static const flat_end *find_flat(unsigned effect, unsigned word) {
  for (size_t i = 0; i < sizeof k_flat / sizeof *k_flat; ++i) {
    if (k_flat[i].effect == effect && k_flat[i].word == word) {
      return &k_flat[i];
    }
  }
  return NULL;
}

static void explain(const deviation *d) {
  if (d != NULL) {
    fprintf(stderr, "  window: %s\n", d->reason);
  }
}

/* Every knob list row names one panel knob at its own offset and keeps its
 * window and a default inside it, in struct order, and every panel knob has
 * one row. */
static size_t check_knob_lists(const bound *table, size_t count) {
  size_t failures = 0;
  for (unsigned effect = 0; effect < EFFECT_COUNT; ++effect) {
    const list_knob *rows = k_lists[effect].rows;
    const size_t total = k_lists[effect].count;
    for (size_t i = 0; i < total; ++i) {
      const list_knob *row = &rows[i];
      if (i > 0 && row->offset <= rows[i - 1].offset) {
        fprintf(stderr, "%s: knob list row %zu is not in struct order\n", k_effect_names[effect],
                i);
        ++failures;
      }
      if (row->def < row->min || row->def > row->max) {
        fprintf(stderr, "%s: knob list row %zu default %d lies outside %d..%d\n",
                k_effect_names[effect], i, row->def, row->min, row->max);
        ++failures;
      }
      const knob *matched = NULL;
      size_t matches = 0;
      for (size_t k = 0; k < sizeof k_knobs / sizeof *k_knobs; ++k) {
        if (k_knobs[k].effect == effect && k_knobs[k].offset == row->offset) {
          matched = &k_knobs[k];
          ++matches;
        }
      }
      if (matches != 1) {
        fprintf(stderr, "%s: knob list row %zu at offset %zu is %zu panel knobs\n",
                k_effect_names[effect], i, row->offset, matches);
        ++failures;
        continue;
      }
      const bound *b = find_bound(table, count, effect, matched->word);
      if (b == NULL) {
        continue;
      }
      const deviation *d = find_deviation(effect, matched->word);
      const int low = d != NULL ? d->low : b->low;
      const int high = d != NULL ? d->high : b->high;
      if (row->min != low || row->max != high) {
        fprintf(stderr, "%s word %u: the knob list row is %d..%d, the setup clamps %d..%d\n",
                k_effect_names[effect], matched->word, row->min, row->max, low, high);
        explain(d);
        ++failures;
      }
    }
    for (size_t k = 0; k < sizeof k_knobs / sizeof *k_knobs; ++k) {
      if (k_knobs[k].effect != effect) {
        continue;
      }
      size_t matches = 0;
      for (size_t i = 0; i < total; ++i) {
        if (rows[i].offset == k_knobs[k].offset) {
          ++matches;
        }
      }
      if (matches != 1) {
        fprintf(stderr, "%s word %u: %zu knob list rows at offset %zu\n", k_effect_names[effect],
                k_knobs[k].word, matches, k_knobs[k].offset);
        ++failures;
      }
    }
  }
  return failures;
}

static uint64_t digest(int status, const void *config, size_t size) {
  const uint64_t hash = r4k_test_hash_bytes(R4K_TEST_HASH_SEED, &status, sizeof status);
  return status == 0 ? r4k_test_hash_bytes(hash, config, size) : hash;
}

static void set_knob(void *raw, size_t offset, int value) {
  memcpy((char *)raw + offset, &value, sizeof value);
}

static uint64_t probe(const r4k_context *context, const knob *k, int value) {
  switch (k->effect) {
  case 0: {
    r4k_ambiator_setup_raw raw = k_ambiator;
    r4k_ambiator_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_ambiator_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 1: {
    r4k_dvr2_setup_raw raw = k_dvr2;
    r4k_dvr2_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_dvr2_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 2: {
    r4k_nonlin2_setup_raw raw = k_nonlin2;
    r4k_nonlin2_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_nonlin2_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 3: {
    r4k_reverb4_setup_raw raw = k_reverb4;
    r4k_reverb4_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_reverb4_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 4: {
    r4k_vss3_setup_raw raw = k_vss3;
    r4k_vss3_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_vss3_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 5: {
    r4k_vss4_setup_raw raw = k_vss4;
    r4k_vss4_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_vss4_setup_config(context, &raw, &config), &config, sizeof config);
  }
  case 6: {
    r4k_vss4ts_setup_raw raw = k_vss4ts;
    r4k_vss4ts_config config;
    set_knob(&raw, k->offset, value);
    return digest(r4k_vss4ts_setup_config(context, &raw, &config), &config, sizeof config);
  }
  default:
    return 0;
  }
}

/* The fixture must name every knob and every exclusion, and the allow-lists
 * must name knobs that exist, or one of them has gone stale. */
static size_t check_coverage(const bound *table, size_t count) {
  size_t failures = 0;
  for (size_t i = 0; i < count; ++i) {
    const bound *b = &table[i];
    bool known = false;
    for (size_t k = 0; k < sizeof k_knobs / sizeof *k_knobs; ++k) {
      known = known || (k_knobs[k].effect == b->effect && k_knobs[k].word == b->word);
    }
    for (size_t k = 0; k < sizeof k_excluded / sizeof *k_excluded; ++k) {
      known = known || (k_excluded[k].effect == b->effect && k_excluded[k].word == b->word);
    }
    if (!known) {
      fprintf(stderr, "%s word %u: the fixture holds a word with no knob row\n",
              k_effect_names[b->effect], b->word);
      ++failures;
    }
  }
  for (size_t k = 0; k < sizeof k_knobs / sizeof *k_knobs; ++k) {
    if (find_bound(table, count, k_knobs[k].effect, k_knobs[k].word) == NULL) {
      fprintf(stderr, "%s word %u: the knob has no firmware bound\n",
              k_effect_names[k_knobs[k].effect], k_knobs[k].word);
      ++failures;
    }
  }
  for (size_t k = 0; k < sizeof k_excluded / sizeof *k_excluded; ++k) {
    if (find_bound(table, count, k_excluded[k].effect, k_excluded[k].word) == NULL) {
      fprintf(stderr, "%s word %u: the exclusion names no firmware word: %s\n",
              k_effect_names[k_excluded[k].effect], k_excluded[k].word, k_excluded[k].reason);
      ++failures;
    }
  }
  for (size_t d = 0; d < sizeof k_deviations / sizeof *k_deviations; ++d) {
    if (find_bound(table, count, k_deviations[d].effect, k_deviations[d].word) == NULL) {
      fprintf(stderr, "%s word %u: the deviation names no firmware word\n",
              k_effect_names[k_deviations[d].effect], k_deviations[d].word);
      ++failures;
    }
  }
  for (size_t f = 0; f < sizeof k_flat / sizeof *k_flat; ++f) {
    if (find_bound(table, count, k_flat[f].effect, k_flat[f].word) == NULL) {
      fprintf(stderr, "%s word %u: the flat end names no firmware word\n",
              k_effect_names[k_flat[f].effect], k_flat[f].word);
      ++failures;
    }
  }
  return failures;
}

int main(void) {
  bound table[BOUNDS_MAX];
  size_t count = 0;
  r4k_context context;
  if (!load_bounds(table, &count) || r4k_context_init(&context, PROBE_RATE) != 0) {
    return EXIT_FAILURE;
  }
  size_t failures = check_coverage(table, count);
  failures += check_knob_lists(table, count);
  size_t checked = 0;
  size_t flat = 0;
  for (size_t i = 0; i < sizeof k_knobs / sizeof *k_knobs; ++i) {
    const knob *k = &k_knobs[i];
    const bound *b = find_bound(table, count, k->effect, k->word);
    if (b == NULL) {
      continue;
    }
    const deviation *d = find_deviation(k->effect, k->word);
    const flat_end *f = find_flat(k->effect, k->word);
    const int low = d != NULL ? d->low : b->low;
    const int high = d != NULL ? d->high : b->high;
    const char *name = k_effect_names[k->effect];
    if (low >= high) {
      fprintf(stderr, "%s word %u: the window %d..%d is empty\n", name, k->word, low, high);
      explain(d);
      ++failures;
      continue;
    }
    const uint64_t at_low = probe(&context, k, low);
    const uint64_t at_high = probe(&context, k, high);
    if (at_low != probe(&context, k, low - 1) || at_high != probe(&context, k, high + 1)) {
      fprintf(stderr, "%s word %u: %d or %d does not clamp to the window %d..%d\n", name, k->word,
              low - 1, high + 1, low, high);
      explain(d);
      ++failures;
      continue;
    }
    const char *low_reason = f != NULL ? f->low : NULL;
    const char *high_reason = f != NULL ? f->high : NULL;
    const bool flat_low = at_low == probe(&context, k, low + 1);
    const bool flat_high = at_high == probe(&context, k, high - 1);
    if (flat_low != (low_reason != NULL) || flat_high != (high_reason != NULL)) {
      fprintf(stderr, "%s word %u: the window %d..%d is flat at %s, the exemption names %s\n", name,
              k->word, low, high,
              flat_low ? (flat_high ? "both ends" : "the low end") : "the high end",
              low_reason != NULL ? (high_reason != NULL ? "both ends" : "the low end")
                                 : "the high end");
      explain(d);
      ++failures;
      continue;
    }
    flat += (size_t)flat_low + (size_t)flat_high;
    ++checked;
  }
  if (failures == 0) {
    printf("panel bounds: %zu knobs clamp to the firmware windows, %zu ends cannot resolve them\n",
           checked, flat);
  }
  return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
