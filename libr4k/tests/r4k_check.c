#define _POSIX_C_SOURCE 200809L

#include "r4k.h"
#include "r4k_ambiator_internal.h"
#include "r4k_diagnostics.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_preset_io.h"
#include "r4k_reverb4_internal.h"
#include "r4k_signal.h"
#include "r4k_tables.h"
#include "r4k_vss3_internal.h"
#include "r4k_vss4_core_internal.h"

#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
  const char *name;
  const char *magic;
  size_t config_bytes;
  size_t state_bytes;
  unsigned words;
  unsigned blocks;
  unsigned streams;
  bool ambiator;
  bool (*configure)(void *, const r4k_context *, const int16_t *);
  void (*init)(void *, const void *);
  void (*split)(void *, const void *, const int32_t *, const int32_t *, int32_t *, int32_t *,
                size_t);
  void (*f32)(void *, const void *, float *, float *, size_t);
  void (*interleaved)(void *, const void *, int32_t *, size_t);
  void (*frame)(void *, const void *, int32_t[R4K_CHANNELS]);
  void (*pending)(void *, int32_t *);
} r4k_effect;

#define R4K_EFFECT_DEFINE(name, magic, words, blocks, streams, ambiator, pending)                  \
  static bool name##_configure(void *config, const r4k_context *ctx, const int16_t *preset) {      \
    const r4k_##name##_setup_raw raw = name##_raw(preset);                                         \
    return r4k_##name##_setup_config(ctx, &raw, config) == 0;                                      \
  }                                                                                                \
  static void name##_init(void *state, const void *config) {                                       \
    r4k_##name##_state_init(state, config);                                                        \
  }                                                                                                \
  static void name##_split(void *state, const void *config, const int32_t *l, const int32_t *r,    \
                           int32_t *out_l, int32_t *out_r, size_t n) {                             \
    r4k_##name##_process_split(state, config, l, r, out_l, out_r, n);                              \
  }                                                                                                \
  static void name##_f32(void *state, const void *config, float *l, float *r, size_t n) {          \
    r4k_##name##_process_f32(state, config, l, r, l, r, n);                                        \
  }                                                                                                \
  static void name##_interleaved(void *state, const void *config, int32_t *data, size_t n) {       \
    r4k_##name##_process_interleaved(state, config, data, data, n);                                \
  }                                                                                                \
  static void name##_frame(void *state, const void *config, int32_t pair[R4K_CHANNELS]) {          \
    r4k_##name##_process_frame(state, config, pair, pair);                                         \
  }                                                                                                \
  static const r4k_effect r4k_effect_##name = {                                                    \
      #name,                                                                                       \
      magic,                                                                                       \
      sizeof(r4k_##name##_config),                                                                 \
      sizeof(r4k_##name##_state),                                                                  \
      words,                                                                                       \
      blocks,                                                                                      \
      streams,                                                                                     \
      ambiator,                                                                                    \
      name##_configure,                                                                            \
      name##_init,                                                                                 \
      name##_split,                                                                                \
      name##_f32,                                                                                  \
      name##_interleaved,                                                                          \
      name##_frame,                                                                                \
      pending,                                                                                     \
  }

static inline int r4k_effect_decay_ms(int word) {
  return word <= 100 ? 10 * word : 100 * word - 9000;
}

static r4k_ambiator_setup_raw ambiator_raw(const int16_t *word) {
  return (r4k_ambiator_setup_raw){
      .size = word[0],
      .shade = word[1],
      .dry_enabled = true,
      .dry_level = word[2],
      .wet_level = word[3],
      .position = word[7],
      .diffusion = word[4],
      .location = word[5],
      .material = word[6],
  };
}

// cppcheck-suppress constParameterCallback -- the callback accepts mutable effect state
static void ambiator_pending(void *state, int32_t *output) {
  r4k_ambiator_pending(state, output + 2 * R4K_CHUNK_FRAMES);
}

R4K_EFFECT_DEFINE(ambiator, R4K_AMBIATOR_BOX_MAGIC, 9, R4K_AMBIATOR_BOX_BLOCKS, 2, true,
                  ambiator_pending);

static r4k_dvr2_setup_raw dvr2_raw(const int16_t *word) {
  r4k_dvr2_setup_raw raw = {
      .pre_delay = word[14],
      .wet_level = word[5],
      .dry_level = word[3],
      .dry_enabled = true,
      .decay = word[11],
      .lo_decay = word[12],
      .hi_decay = word[13],
      .q_scale = word[32],
      .hi_cut = word[31],
      .input_trans = word[33],
      .trim_lo = word[34],
      .mod_depth = word[15],
      .lo_res = word[16],
      .legacy_mode = word[0] == 0,
  };
  if (raw.legacy_mode) {
    raw.decay = r4k_tables_dvr2_legacy_decay[r4k_clamp_raw(word[7], 0, 15)];
    raw.lo_decay = 5 * (1 + r4k_clamp_raw(word[8], 0, 3));
    raw.hi_decay = r4k_tables_dvr2_legacy_hi_decay[r4k_clamp_raw(word[9], 0, 3)];
    raw.pre_delay = 20 * r4k_clamp_raw(word[10], 0, 3);
  }
  return raw;
}

// cppcheck-suppress constParameterCallback -- the VSS4 reader needs a writable state
static void dvr2_pending(void *state, int32_t *output) {
  const r4k_dvr2_state *dvr2 = state;
  memcpy(output + 2 * R4K_CHUNK_FRAMES, dvr2->y_status, 2 * R4K_CHUNK_FRAMES * sizeof *output);
}

R4K_EFFECT_DEFINE(dvr2, R4K_DVR2_PRESET_MAGIC, 35, R4K_PRESET_BLOCKS, 4, false, dvr2_pending);

static r4k_nonlin2_setup_raw nonlin2_raw(const int16_t *word) {
  return (r4k_nonlin2_setup_raw){
      .dry_enabled = true,
      .dry_level = word[2],
      .wet_level = word[3],
      .pre_delay = word[4],
      .attack = word[5],
      .hold = word[6],
      .release = word[7],
      .lo_cut = word[8],
      .hi_cut = word[9],
      .style = word[10],
      .diffuse = word[11],
      .twist_type = word[12],
      .twist_ratio = word[13],
      .width = word[14],
  };
}

// cppcheck-suppress constParameterCallback -- the pending callback takes a writable state
static void nonlin2_pending(void *state, int32_t *output) {
  r4k_nonlin2_output pending;
  r4k_nonlin2_read(state, &pending);
  memcpy(output + 2 * R4K_CHUNK_FRAMES, pending.sample[2], 2 * R4K_CHUNK_FRAMES * sizeof *output);
}

R4K_EFFECT_DEFINE(nonlin2, R4K_NONLIN2_PRESET_MAGIC, 15, R4K_PRESET_BLOCKS, 2, false,
                  nonlin2_pending);

static r4k_reverb4_setup_raw reverb4_raw(const int16_t *word) {
  return (r4k_reverb4_setup_raw){
      .decay = word[0],
      .pre_delay = word[1],
      .diffuse = word[2],
      .lo_color = word[3],
      .hi_color = word[4],
      .hi_factor = word[5],
      .tweak = word[6],
      .mod_type = word[7],
      .mod_rate = word[8],
      .mod_depth = word[9],
      .early_level = word[10],
      .reverb_level = word[11],
      .dry_level = word[12],
      .reverb_type = word[13],
  };
}

// cppcheck-suppress constParameterCallback -- the callback accepts mutable effect state
static void reverb4_pending(void *state, int32_t *output) {
  r4k_reverb4_status_read(state, output + 2 * R4K_CHUNK_FRAMES);
}

R4K_EFFECT_DEFINE(reverb4, R4K_REVERB4_PRESET_MAGIC, 14, R4K_PRESET_BLOCKS, 2, false,
                  reverb4_pending);

static r4k_vss3_setup_raw vss3_raw(const int16_t *word) {
  return (r4k_vss3_setup_raw){
      .decay = word[4],
      .rev_delay = word[5],
      .lo_cut = word[6],
      .lo_damp = word[7],
      .hi_cut = word[8],
      .hi_soften = word[9],
      .lo_decay = word[10],
      .lo_mid_decay = word[11],
      .hi_mid_decay = word[12],
      .hi_decay = word[13],
      .lo_xover = word[14],
      .mid_xover = word[15],
      .hi_xover = word[16],
      .diffuse = word[17],
      .space_mod_type = word[19],
      .space_mod_depth = word[20],
      .space_mod_rate = word[21],
      .space_mod_width = word[22],
      .mod_type = word[23],
      .mod_rate = word[24],
      .mod_width = word[25],
      .hi_color = word[26],
      .early_level = word[27],
      .reverb_level = word[28],
      .early_balance = word[29],
      .balance = word[30],
      .early_type = word[31],
      .pre_delay = word[32],
      .reverb_type = word[33],
      .early_size = word[36],
      .early_position = word[49],
      .width = word[50],
      .dry_level = word[51],
      .dry_enabled = true,
  };
}

// cppcheck-suppress constParameterCallback -- the VSS4 reader needs a writable state
static void vss3_pending(void *state, int32_t *output) { r4k_vss3_aperture_read(state, output); }

R4K_EFFECT_DEFINE(vss3, R4K_VSS3_PRESET_MAGIC, 52, R4K_PRESET_BLOCKS, 4, false, vss3_pending);

static r4k_vss4_setup_raw vss4_raw(const int16_t *word) {
  return (r4k_vss4_setup_raw){
      .decay = r4k_effect_decay_ms(word[0]),
      .df_size = word[1],
      .early_start = word[2],
      .pre_delay = word[3],
      .early_level = word[4],
      .df_level = word[5],
      .location = word[9],
      .position_a = word[11],
      .position_b = word[12],
      .early_stop = word[13],
      .diffuse = word[14],
      .mod_type = word[15],
      .mod_depth = word[16],
      .mod_rate = word[17],
      .early_lo_color = word[18],
      .early_hi_color = word[19],
      .early_reduction = word[20],
      .reverb_type = word[21],
      .lo_cut = word[22],
      .lo_damp = word[23],
      .hi_cut = word[24],
      .hi_soften = word[25],
      .lo_decay = word[26],
      .lo_mid_decay = word[27],
      .hi_mid_decay = word[28],
      .hi_decay = word[29],
      .lo_xover = word[30],
      .mid_xover = word[31],
      .hi_xover = word[32],
      .dry_level = word[6],
      .dry_enabled = true,
      .dry_pan = word[33] != 0,
  };
}

static void vss4_pending(void *state, int32_t *output) {
  r4k_vss4_state *vss4 = state;
  r4k_vss4_wet_pending(&vss4->core, vss4->core.image, output);
}

R4K_EFFECT_DEFINE(vss4, R4K_VSS4_PRESET_MAGIC, 33, R4K_PRESET_BLOCKS, 4, false, vss4_pending);

static r4k_vss4ts_setup_raw vss4ts_raw(const int16_t *word) {
  r4k_vss4ts_setup_raw raw = {.link = word[80] != 0};
  for (unsigned engine = 0; engine < 2; ++engine) {
    const int16_t *knob = word + 20u * engine;
    raw.engine[engine] = (r4k_vss4ts_engine_raw){
        .reverb_type = knob[0],
        .build = knob[1],
        .decay = r4k_effect_decay_ms(knob[2]),
        .pre_delay = knob[3],
        .diffuse = knob[4],
        .lo_cut = knob[5],
        .lo_damp = knob[6],
        .hi_cut = knob[7],
        .hi_soften = knob[8],
        .lo_decay = knob[9],
        .lo_mid_decay = knob[10],
        .hi_mid_decay = knob[11],
        .hi_decay = knob[12],
        .lo_xover = knob[13],
        .mid_xover = knob[14],
        .hi_xover = knob[15],
        .wet_level = knob[18],
        .dry_level = knob[19],
    };
  }
  return raw;
}

static void vss4ts_pending(void *state, int32_t *output) {
  r4k_vss4ts_state *vss4ts = state;
  r4k_vss4_wet_pending(&vss4ts->core, R4K_VSS4_TS, output);
}

R4K_EFFECT_DEFINE(vss4ts, R4K_VSS4TS_PRESET_MAGIC, 81, R4K_PRESET_BLOCKS, 2, false, vss4ts_pending);

/* --- the knob lists ------------------------------------------------------ */

/* A row of an R4K_X_SETUP_KNOBS list: its raw member's offset and the
 * reference preset's value for it. */
typedef struct {
  size_t offset;
  int def;
} list_knob;

#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_ambiator_setup_raw, member), (def)},
static const list_knob k_ambiator_knobs[] = {R4K_AMBIATOR_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_dvr2_setup_raw, member), (def)},
static const list_knob k_dvr2_knobs[] = {R4K_DVR2_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_nonlin2_setup_raw, member), (def)},
static const list_knob k_nonlin2_knobs[] = {R4K_NONLIN2_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_reverb4_setup_raw, member), (def)},
static const list_knob k_reverb4_knobs[] = {R4K_REVERB4_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss3_setup_raw, member), (def)},
static const list_knob k_vss3_knobs[] = {R4K_VSS3_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss4_setup_raw, member), (def)},
static const list_knob k_vss4_knobs[] = {R4K_VSS4_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW
#define KNOB_ROW(key, member, name, minimum, maximum, def)                                         \
  {offsetof(r4k_vss4ts_setup_raw, member), (def)},
static const list_knob k_vss4ts_knobs[] = {R4K_VSS4TS_SETUP_KNOBS(KNOB_ROW)};
#undef KNOB_ROW

/* The effect, its reference preset fixture stem and its knob list. */
typedef struct {
  const char *effect;
  const char *preset;
  const list_knob *rows;
  unsigned count;
} knob_reference;

#define KNOB_REFERENCE(effect, preset, rows)                                                       \
  {effect, preset, rows, (unsigned)(sizeof rows / sizeof rows[0])}
static const knob_reference k_knob_references[] = {
    KNOB_REFERENCE("ambiator", "ambiator-box", k_ambiator_knobs),
    KNOB_REFERENCE("dvr2", "dvr2-preset", k_dvr2_knobs),
    KNOB_REFERENCE("nonlin2", "nonlin2-tight", k_nonlin2_knobs),
    KNOB_REFERENCE("reverb4", "reverb4-soft-hall", k_reverb4_knobs),
    KNOB_REFERENCE("vss3", "vss3-preset", k_vss3_knobs),
    KNOB_REFERENCE("vss4", "vss4-preset", k_vss4_knobs),
    KNOB_REFERENCE("vss4ts", "vss4ts-dual-plate", k_vss4ts_knobs),
};
#undef KNOB_REFERENCE

/* The knob list of `effect` when `path` is its reference preset's 48 kHz fixture. */
static const knob_reference *reference_for(const char *path, const r4k_effect *effect) {
  const char *base = strrchr(path, '/');
  base = base != NULL ? base + 1 : path;
  for (size_t i = 0; i < sizeof k_knob_references / sizeof k_knob_references[0]; ++i) {
    const knob_reference *reference = &k_knob_references[i];
    char name[64];
    const int written = snprintf(name, sizeof name, "%s-48.u24be", reference->preset);
    if (written > 0 && (size_t)written < sizeof name && strcmp(base, name) == 0 &&
        strcmp(effect->name, reference->effect) == 0) {
      return reference;
    }
  }
  return NULL;
}

static bool check_rows(const knob_reference *reference, const void *raw, size_t size) {
  bool ok = true;
  for (unsigned i = 0; i < reference->count; ++i) {
    const list_knob *row = &reference->rows[i];
    if (row->offset + sizeof(int) > size) {
      fprintf(stderr, "%s: knob %u lies outside the raw setup struct\n", reference->effect, i);
      ok = false;
      continue;
    }
    int value;
    memcpy(&value, (const char *)raw + row->offset, sizeof value);
    if (value != row->def) {
      fprintf(stderr, "%s: knob %u is %d, its knob list row has %d\n", reference->effect, i, value,
              row->def);
      ok = false;
    }
  }
  return ok;
}

/* Every knob list row's default against the reference preset fixture's raw value. */
static bool check_knob_list(const knob_reference *reference, const int16_t *preset) {
#define CHECK_ROWS(name)                                                                           \
  do {                                                                                             \
    const r4k_##name##_setup_raw raw = name##_raw(preset);                                         \
    return check_rows(reference, &raw, sizeof raw);                                                \
  } while (0)
  if (strcmp(reference->effect, "ambiator") == 0) {
    CHECK_ROWS(ambiator);
  }
  if (strcmp(reference->effect, "dvr2") == 0) {
    CHECK_ROWS(dvr2);
  }
  if (strcmp(reference->effect, "nonlin2") == 0) {
    CHECK_ROWS(nonlin2);
  }
  if (strcmp(reference->effect, "reverb4") == 0) {
    CHECK_ROWS(reverb4);
  }
  if (strcmp(reference->effect, "vss3") == 0) {
    CHECK_ROWS(vss3);
  }
  if (strcmp(reference->effect, "vss4") == 0) {
    CHECK_ROWS(vss4);
  }
  if (strcmp(reference->effect, "vss4ts") == 0) {
    CHECK_ROWS(vss4ts);
  }
  fprintf(stderr, "%s: no reference preset reader\n", reference->effect);
  return false;
#undef CHECK_ROWS
}

static r4k_vss4ts_link_edit vss4ts_link_group(unsigned knob) {
  if (knob <= 1) {
    return R4K_VSS4TS_LINK_TYPE_BUILD;
  }
  if (knob == 2) {
    return R4K_VSS4TS_LINK_DECAY;
  }
  if (knob == 3) {
    return R4K_VSS4TS_LINK_PRE_DELAY;
  }
  if (knob >= 5 && knob <= 7) {
    return R4K_VSS4TS_LINK_INPUT_TONE;
  }
  if (knob <= 15) {
    return R4K_VSS4TS_LINK_DECAY_SHAPE;
  }
  return knob == 18 ? R4K_VSS4TS_LINK_WET : R4K_VSS4TS_LINK_DRY;
}

/* Apply one edit to the raw values the way the host follows the firmware edit, link copies
 * included. Parameters 16, 17 and 40..79 change no setup word. */
static void vss4ts_apply_change(r4k_vss4ts_setup_raw *raw, unsigned parameter, int value) {
  if (parameter == 80) {
    raw->link = value != 0;
    r4k_vss4ts_setup_apply_link(raw, 0, R4K_VSS4TS_LINK_TOGGLE);
    return;
  }
  if (parameter >= 40) {
    return;
  }
  const unsigned engine = parameter / 20;
  const unsigned knob = parameter % 20;
  r4k_vss4ts_engine_raw *knobs = &raw->engine[engine];
  switch (knob) {
  case 0:
    knobs->reverb_type = value;
    break;
  case 1:
    knobs->build = value;
    break;
  case 2:
    knobs->decay = r4k_effect_decay_ms(value);
    break;
  case 3:
    knobs->pre_delay = value;
    break;
  case 4:
    knobs->diffuse = value;
    break;
  case 5:
    knobs->lo_cut = value;
    break;
  case 6:
    knobs->lo_damp = value;
    break;
  case 7:
    knobs->hi_cut = value;
    break;
  case 8:
    knobs->hi_soften = value;
    break;
  case 9:
    knobs->lo_decay = value;
    break;
  case 10:
    knobs->lo_mid_decay = value;
    break;
  case 11:
    knobs->hi_mid_decay = value;
    break;
  case 12:
    knobs->hi_decay = value;
    break;
  case 13:
    knobs->lo_xover = value;
    break;
  case 14:
    knobs->mid_xover = value;
    break;
  case 15:
    knobs->hi_xover = value;
    break;
  case 16:
  case 17:
    return;
  case 18:
    knobs->wet_level = value;
    break;
  case 19:
    knobs->dry_level = value;
    break;
  default:
    return;
  }
  r4k_vss4ts_setup_apply_link(raw, engine, vss4ts_link_group(knob));
}

static bool vss4ts_configure_edit(void *config, const r4k_context *context, const int16_t *preset,
                                  unsigned parameter) {
  r4k_vss4ts_setup_raw raw = vss4ts_raw(preset);
  if (parameter == 80) {
    r4k_vss4ts_setup_apply_link(&raw, 0, R4K_VSS4TS_LINK_TOGGLE);
  } else if (parameter < 40) {
    const unsigned engine = parameter / 20;
    const unsigned knob = parameter % 20;
    if (knob != 16 && knob != 17) {
      r4k_vss4ts_setup_apply_link(&raw, engine, vss4ts_link_group(knob));
    }
  }
  return r4k_vss4ts_setup_config(context, &raw, config) == 0;
}

static const r4k_effect *const k_effects[] = {
    &r4k_effect_ambiator, &r4k_effect_dvr2, &r4k_effect_nonlin2, &r4k_effect_reverb4,
    &r4k_effect_vss3,     &r4k_effect_vss4, &r4k_effect_vss4ts,
};

typedef struct {
  uint32_t frame;
  unsigned parameter;
  int16_t value;
} preset_change;

typedef struct {
  const r4k_effect *effect;
  int16_t preset[81];
  uint32_t rate;
  bool stress;
  bool dry;
  bool vss4_pan;
  bool status;
  bool coverage;
  unsigned input_mode;
  uint32_t input_blocks;
  uint32_t blocks;
  bool sequence;
  unsigned edit_count;
  preset_change edit[R4K_EDITS_MAX];
  uint32_t edit_frame;
  uint32_t edit_parameter;
  int16_t edit_value;
  long audio_offset;
} preset_fixture;

typedef struct {
  const void **configs;
  uint32_t *frames;
  unsigned count;
} check_schedule;

static const r4k_effect *check_algorithm(uint32_t algorithm) {
  switch (algorithm) {
  case 2:
    return &r4k_effect_vss4;
  case 3:
    return &r4k_effect_vss4ts;
  case 4:
    return &r4k_effect_vss3;
  case 6:
    return &r4k_effect_reverb4;
  case 7:
    return &r4k_effect_dvr2;
  case 8:
    return &r4k_effect_nonlin2;
  case 9:
    return &r4k_effect_ambiator;
  default:
    return NULL;
  }
}

static int16_t check_raw_word(uint32_t word) {
  return (int16_t)((int32_t)word - (word >= 0x8000u ? 0x10000 : 0));
}

static const r4k_effect *check_effect(FILE *file, preset_fixture *fixture) {
  char magic[8];
  if (fread(magic, 1, sizeof magic, file) != sizeof magic) {
    return NULL;
  }
  if (memcmp(magic, R4K_STATUS_MAGIC, sizeof magic) == 0) {
    fixture->status = true;
    if (fread(magic, 1, sizeof magic, file) != sizeof magic) {
      return NULL;
    }
  }
  if (memcmp(magic, R4K_AUDIO_MAGIC, sizeof magic) == 0) {
    uint32_t algorithm;
    uint32_t mode;
    uint32_t input;
    uint32_t tail;
    if (!r4k_preset_read_word(file, &algorithm) || !r4k_preset_read_word(file, &mode) ||
        !r4k_preset_read_word(file, &input) || !r4k_preset_read_word(file, &tail) ||
        mode >= R4K_AUDIO_MODE_COUNT || input == 0 || input > R4K_AUDIO_BLOCKS_MAX ||
        tail > R4K_AUDIO_BLOCKS_MAX || input + tail > R4K_AUDIO_BLOCKS_MAX) {
      return NULL;
    }
    const r4k_effect *effect = check_algorithm(algorithm);
    if (effect == NULL) {
      return NULL;
    }
    fixture->coverage = true;
    fixture->input_mode = (unsigned)mode;
    fixture->input_blocks = input;
    fixture->blocks = input + tail;
    return effect;
  }
  const bool sequence_dry = memcmp(magic, R4K_AUTOMATION_SEQUENCE_DRY_MAGIC, sizeof magic) == 0;
  const bool sequence =
      sequence_dry || memcmp(magic, R4K_AUTOMATION_SEQUENCE_MAGIC, sizeof magic) == 0;
  if (sequence) {
    uint32_t count;
    if (!r4k_preset_read_word(file, &count) || count == 0 || count > R4K_EDITS_MAX) {
      return NULL;
    }
    fixture->sequence = true;
    fixture->dry = sequence_dry;
    fixture->edit_count = (unsigned)count;
    for (unsigned i = 0; i < count; ++i) {
      uint32_t frame;
      uint32_t parameter;
      uint32_t value;
      if (!r4k_preset_read_word(file, &frame) || !r4k_preset_read_word(file, &parameter) ||
          !r4k_preset_read_word(file, &value) || value > UINT16_MAX) {
        return NULL;
      }
      fixture->edit[i] =
          (preset_change){.frame = frame, .parameter = parameter, .value = check_raw_word(value)};
    }
    if (fread(magic, 1, sizeof magic, file) != sizeof magic) {
      return NULL;
    }
  } else {
    const bool dry_edit = memcmp(magic, R4K_AUTOMATION_DRY_MAGIC, sizeof magic) == 0;
    const bool dry_preset = memcmp(magic, R4K_PRESET_DRY_MAGIC, sizeof magic) == 0;
    fixture->dry = dry_edit || dry_preset;
    if (dry_edit || memcmp(magic, R4K_AUTOMATION_MAGIC, sizeof magic) == 0) {
      uint32_t value;
      if (!r4k_preset_read_word(file, &fixture->edit_frame) || fixture->edit_frame == 0 ||
          !r4k_preset_read_word(file, &fixture->edit_parameter) ||
          !r4k_preset_read_word(file, &value) || value > UINT16_MAX ||
          fread(magic, 1, sizeof magic, file) != sizeof magic) {
        return NULL;
      }
      fixture->edit_value = check_raw_word(value);
    } else if (dry_preset && fread(magic, 1, sizeof magic, file) != sizeof magic) {
      return NULL;
    }
  }
  if (memcmp(magic, R4K_VSS4_PAN_MAGIC, sizeof magic) == 0) {
    fixture->vss4_pan = true;
    return &r4k_effect_vss4;
  }
  for (size_t i = 0; i < sizeof k_effects / sizeof *k_effects; ++i) {
    if (memcmp(magic, k_effects[i]->magic, sizeof magic) == 0) {
      return k_effects[i];
    }
  }
  return NULL;
}

static bool check_edit_is_noop(const preset_fixture *fixture) {
  const unsigned word = fixture->edit_parameter;
  if (fixture->effect == &r4k_effect_vss4ts) {
    if (word == 80 && fixture->edit_value == 0) {
      return true;
    }
    if (!fixture->dry && (word == 19 || word == 39)) {
      return true;
    }
    if ((word == 38 || word == 39) && fixture->preset[80] != 0 &&
        fixture->preset[word] == fixture->preset[word - 20]) {
      return true;
    }
  }
  return !fixture->dry && ((fixture->effect == &r4k_effect_nonlin2 && word == 2) ||
                           (fixture->effect == &r4k_effect_ambiator && (word == 2 || word == 7)) ||
                           (fixture->effect == &r4k_effect_dvr2 && word == 3) ||
                           (fixture->effect == &r4k_effect_vss3 && word == 51) ||
                           (fixture->effect == &r4k_effect_vss4 && (word == 6 || word == 33)));
}

static void check_kill_dry_words(const r4k_effect *effect, bool dry, int16_t *preset) {
  if (dry) {
    return;
  }
  if (effect == &r4k_effect_nonlin2 || effect == &r4k_effect_ambiator) {
    preset[2] = -100;
  } else if (effect == &r4k_effect_dvr2) {
    preset[3] = -100;
  } else if (effect == &r4k_effect_reverb4) {
    preset[12] = -100;
  } else if (effect == &r4k_effect_vss3) {
    preset[51] = -100;
  } else if (effect == &r4k_effect_vss4) {
    preset[6] = -100;
  } else if (effect == &r4k_effect_vss4ts) {
    preset[19] = preset[39] = -100;
  }
}

static void check_kill_dry(preset_fixture *fixture) {
  check_kill_dry_words(fixture->effect, fixture->dry, fixture->preset);
}

static bool check_preset_header(FILE *file, const char *path, preset_fixture *fixture) {
  const r4k_effect *effect = check_effect(file, fixture);
  if (effect == NULL || !r4k_preset_read_rate(file, &fixture->rate, &fixture->stress)) {
    return false;
  }
  fixture->effect = effect;
  if (fixture->status && (effect->streams != 2 || effect->pending == NULL)) {
    return false;
  }
  if (fixture->coverage) {
    if (fixture->stress) {
      return false;
    }
    for (unsigned i = 0; i < effect->words; ++i) {
      uint8_t bytes[2];
      if (fread(bytes, 1, sizeof bytes, file) != sizeof bytes) {
        return false;
      }
      fixture->preset[i] = check_raw_word((uint32_t)bytes[0] << 8 | bytes[1]);
    }
    check_kill_dry(fixture);
    return !effect->ambiator || fixture->preset[8] == 0;
  }
  if (effect->streams == 4) {
    uint32_t stress;
    if (!r4k_preset_read_word(file, &stress) || stress > 1 || fixture->stress) {
      return false;
    }
    fixture->stress = stress != 0;
  }
  const unsigned words = effect->words + (fixture->vss4_pan ? 1u : 0u);
  for (unsigned i = 0; i < words; ++i) {
    uint32_t word;
    if (effect->ambiator) {
      if (!r4k_preset_read_word(file, &word) || word > UINT16_MAX) {
        return false;
      }
    } else {
      uint8_t bytes[2];
      if (fread(bytes, 1, sizeof bytes, file) != sizeof bytes) {
        return false;
      }
      word = (uint32_t)bytes[0] << 8 | bytes[1];
    }
    fixture->preset[i] = check_raw_word(word);
  }
  if ((fixture->dry && effect != &r4k_effect_ambiator && effect != &r4k_effect_dvr2 &&
       effect != &r4k_effect_nonlin2 && effect != &r4k_effect_reverb4 &&
       effect != &r4k_effect_vss3 && effect != &r4k_effect_vss4 && effect != &r4k_effect_vss4ts) ||
      (fixture->dry && effect == &r4k_effect_vss4 && !fixture->vss4_pan) ||
      (fixture->edit_frame != 0 &&
       (!fixture->stress || fixture->edit_frame >= effect->blocks * R4K_CHUNK_FRAMES ||
        fixture->edit_parameter >= words ||
        fixture->preset[fixture->edit_parameter] == fixture->edit_value))) {
    return false;
  }
  if (fixture->sequence) {
    if (!fixture->stress) {
      return false;
    }
    for (unsigned i = 0; i < fixture->edit_count; ++i) {
      const preset_change *change = &fixture->edit[i];
      if (change->frame >= effect->blocks * R4K_CHUNK_FRAMES || change->parameter >= words) {
        return false;
      }
    }
  }
  const knob_reference *reference = reference_for(path, effect);
  if (reference != NULL && !check_knob_list(reference, fixture->preset)) {
    return false;
  }
  check_kill_dry(fixture);
  return !effect->ambiator || fixture->preset[8] == 0;
}

static unsigned check_blocks(const preset_fixture *fixture) {
  return fixture->coverage ? (unsigned)fixture->blocks : fixture->effect->blocks;
}

static bool check_has_status(const preset_fixture *fixture) {
  return fixture->status || fixture->effect->streams == 4;
}

static unsigned check_streams(const preset_fixture *fixture) {
  return fixture->effect->streams + (fixture->status ? 2u : 0u);
}

static bool check_audio_offset(FILE *file, preset_fixture *fixture) {
  const long start = ftell(file);
  if (start < 0 || fseek(file, 0, SEEK_END) != 0) {
    return false;
  }
  const uint64_t audio_bytes =
      (uint64_t)check_blocks(fixture) * R4K_CHUNK_FRAMES * check_streams(fixture) * 3u;
  const long end = ftell(file);
  if (audio_bytes > LONG_MAX || end < (long)audio_bytes || end - (long)audio_bytes != start) {
    return false;
  }
  fixture->audio_offset = end - (long)audio_bytes;
  return true;
}

static int32_t check_signed_word(uint32_t word) {
  return (int32_t)(word & 0x7fffffu) - (int32_t)(word & 0x800000u);
}

typedef enum {
  CHECK_SPLIT,
  CHECK_FLOAT,
  CHECK_INTERLEAVED,
  CHECK_FRAME,
  CHECK_FORMATS
} check_format;

static bool check_audio(FILE *file, const preset_fixture *fixture, void *state, const void *config,
                        const check_schedule *schedule, check_format format,
                        bool expect_edit_difference) {
  const r4k_effect *effect = fixture->effect;
  if (fseek(file, fixture->audio_offset, SEEK_SET) != 0) {
    return false;
  }
  effect->init(state, config);
  enum { BUFFER = 257 };
  const unsigned frames = check_blocks(fixture) * R4K_CHUNK_FRAMES;
  const uint32_t input_frames = fixture->input_blocks * R4K_CHUNK_FRAMES;
  r4k_signal signal;
  r4k_signal_init(&signal, fixture->rate);
  int32_t pending[4 * R4K_CHUNK_FRAMES];
  uint32_t seed = UINT32_C(0xb498729e);
  unsigned next_change = 0;
  for (unsigned start = 0; start < frames;) {
    seed = UINT32_C(1664525) * seed + UINT32_C(1013904223);
    unsigned n = 1u + seed % BUFFER;
    if (n > frames - start) {
      n = frames - start;
    }
    if (schedule != NULL) {
      while (next_change < schedule->count && schedule->frames[next_change] <= start) {
        config = schedule->configs[next_change];
        ++next_change;
      }
      if (next_change < schedule->count && schedule->frames[next_change] < start + n) {
        n = schedule->frames[next_change] - start;
      }
    }
    int32_t samples[R4K_CHANNELS][BUFFER];
    float floats[R4K_CHANNELS][BUFFER];
    int32_t pairs[R4K_CHANNELS * BUFFER];
    int32_t status[2][BUFFER];
    for (unsigned i = 0; i < n; ++i) {
      const uint32_t frame = start + i;
      uint32_t words[R4K_CHANNELS] = {0, 0};
      if (fixture->coverage && fixture->input_mode == R4K_AUDIO_SIGNAL) {
        r4k_signal_next(&signal, &words[0], &words[1]);
      }
      const bool live = !fixture->coverage || frame < input_frames;
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        uint32_t word = 0;
        if (!fixture->coverage) {
          word = r4k_preset_input_word(frame, channel, fixture->stress);
        } else if (live && fixture->input_mode == R4K_AUDIO_SIGNAL) {
          word = words[channel];
        } else if (live && fixture->input_mode == R4K_AUDIO_IMPULSE) {
          word = r4k_preset_input_word(frame, channel, false);
        }
        samples[channel][i] = (int32_t)(0x5a000000u | word);
        pairs[i * R4K_CHANNELS + channel] = samples[channel][i];
        if (format == CHECK_FLOAT) {
          floats[channel][i] = (float)check_signed_word(word) * 0x1p-23f;
        }
      }
    }
    switch (format) {
    case CHECK_SPLIT:
      effect->split(state, config, samples[0], samples[1], samples[0], samples[1], n);
      break;
    case CHECK_FLOAT:
      effect->f32(state, config, floats[0], floats[1], n);
      break;
    case CHECK_INTERLEAVED:
      effect->interleaved(state, config, pairs, n);
      break;
    case CHECK_FRAME:
      for (unsigned i = 0; i < n; ++i) {
        if (effect->pending != NULL && check_streams(fixture) > R4K_CHANNELS) {
          const unsigned slot = (start + i) % R4K_CHUNK_FRAMES;
          if (slot == 0) {
            effect->pending(state, pending);
          }
          status[0][i] = pending[2 * R4K_CHUNK_FRAMES + slot];
          status[1][i] = pending[3 * R4K_CHUNK_FRAMES + slot];
        }
        effect->frame(state, config, pairs + R4K_CHANNELS * i);
      }
      break;
    case CHECK_FORMATS:
      return false;
    }
    for (unsigned i = 0; i < n; ++i) {
      for (unsigned channel = 0; channel < check_streams(fixture); ++channel) {
        uint32_t word;
        if (!r4k_preset_read_word(file, &word)) {
          return false;
        }
        if (channel >= R4K_CHANNELS) {
          if (format == CHECK_FRAME &&
              ((uint32_t)status[channel - R4K_CHANNELS][i] & 0xffffffu) != word) {
            fprintf(stderr, "%s status frame %u stream %u: C %06" PRIx32 " != DSP %06" PRIx32 "\n",
                    effect->name, start + i, channel,
                    (uint32_t)status[channel - R4K_CHANNELS][i] & 0xffffffu, word);
            return false;
          }
          continue;
        }
        const int32_t expected = check_signed_word(word);
        if (format == CHECK_FLOAT) {
          const float want = (float)expected * 0x1p-23f;
          if (floats[channel][i] != want) {
            fprintf(stderr, "%s f32 frame %u channel %u: C %a != DSP %a\n", effect->name, start + i,
                    channel, (double)floats[channel][i], (double)want);
            return false;
          }
          continue;
        }
        const int32_t got =
            format == CHECK_SPLIT ? samples[channel][i] : pairs[i * R4K_CHANNELS + channel];
        if (got != expected) {
          const unsigned edit_block = fixture->edit_frame / R4K_CHUNK_FRAMES;
          if (expect_edit_difference &&
              start + i >= edit_block * R4K_CHUNK_FRAMES + R4K_LATENCY_FRAMES) {
            return true;
          }
          static const char *const names[] = {"split", "f32", "interleaved", "frame"};
          fprintf(stderr, "%s %s frame %u channel %u: C %06" PRIx32 " != DSP %06" PRIx32 "\n",
                  effect->name, names[format], start + i, channel, (uint32_t)got & 0xffffffu, word);
          return false;
        }
      }
    }
    start += n;
  }
  if (expect_edit_difference) {
    fputs("recorded edit did not change the audio\n", stderr);
    return false;
  }
  return fgetc(file) == EOF && !ferror(file);
}

enum { BENCH_BUFFER = 128, BENCH_SIGNAL = 65536, BENCH_RUNS = 7 };

static bool bench_now(uint64_t *ns) {
  struct timespec time;
  if (clock_gettime(CLOCK_MONOTONIC, &time) != 0) {
    perror("clock_gettime");
    return false;
  }
  *ns = (uint64_t)time.tv_sec * UINT64_C(1000000000) + (uint64_t)time.tv_nsec;
  return true;
}

static int bench_compare(const void *left, const void *right) {
  const double a = *(const double *)left;
  const double b = *(const double *)right;
  return (a > b) - (a < b);
}

static bool bench_run(const char *path, const preset_fixture *fixture, void *state,
                      const void *config) {
  int32_t (*signal)[BENCH_SIGNAL] = malloc(R4K_CHANNELS * sizeof *signal);
  if (signal == NULL) {
    return false;
  }
  for (unsigned c = 0; c < R4K_CHANNELS; ++c) {
    for (unsigned i = 0; i < BENCH_SIGNAL; ++i) {
      signal[c][i] = check_signed_word(r4k_preset_input_word(i, c, true));
    }
  }
  const r4k_effect *effect = fixture->effect;
  effect->init(state, config);
  int32_t out[R4K_CHANNELS][BENCH_BUFFER];
  double times[BENCH_RUNS];
  unsigned pos = 0;
  bool ok = true;
  for (unsigned run = 0; ok && run <= BENCH_RUNS; ++run) {
    const unsigned frames = fixture->rate * (run == 0 ? 1u : 2u);
    uint64_t start;
    uint64_t end;
    if (!bench_now(&start)) {
      ok = false;
      break;
    }
    for (unsigned done = 0; done < frames;) {
      const unsigned remaining = frames - done;
      unsigned count = remaining < BENCH_BUFFER ? remaining : BENCH_BUFFER;
      if (count > BENCH_SIGNAL - pos) {
        count = BENCH_SIGNAL - pos;
      }
      effect->split(state, config, signal[0] + pos, signal[1] + pos, out[0], out[1], count);
      pos = (pos + count) % BENCH_SIGNAL;
      done += count;
    }
    ok = bench_now(&end);
    if (ok && run != 0) {
      times[run - 1] = (double)(end - start) / frames;
    }
  }
  free(signal);
  if (ok) {
    qsort(times, BENCH_RUNS, sizeof times[0], bench_compare);
    const double median = times[BENCH_RUNS / 2];
    printf("%s: %" PRIu32 " Hz %8.1f ns/frame %6.2f %% of real time\n", path, fixture->rate, median,
           median * fixture->rate / 1e7);
  }
  return ok;
}

/* Build one config per normalized edit block, in time order. Edits that share a block are
 * applied in fixture order; VSS4 TS carries its raw values and Link copies across blocks. */
static bool check_sequence_schedule(const preset_fixture *fixture, const r4k_context *context,
                                    check_schedule *schedule, const void ***configs_out,
                                    uint32_t **frames_out, unsigned char **storage) {
  const r4k_effect *effect = fixture->effect;
  const unsigned count = fixture->edit_count;
  uint32_t *frames = malloc((size_t)count * sizeof *frames);
  const void **configs = malloc((size_t)count * sizeof *configs);
  unsigned char *config_storage = malloc((size_t)count * effect->config_bytes);
  if (frames == NULL || configs == NULL || config_storage == NULL) {
    free(frames);
    free(configs);
    free(config_storage);
    return false;
  }
  unsigned groups = 0;
  for (unsigned i = 0; i < count; ++i) {
    const uint32_t frame = fixture->edit[i].frame / R4K_CHUNK_FRAMES * R4K_CHUNK_FRAMES;
    unsigned at = 0;
    while (at < groups && frames[at] != frame) {
      ++at;
    }
    if (at == groups) {
      frames[groups++] = frame;
    }
  }
  for (unsigned i = 1; i < groups; ++i) {
    const uint32_t frame = frames[i];
    unsigned j = i;
    while (j > 0 && frames[j - 1] > frame) {
      frames[j] = frames[j - 1];
      --j;
    }
    frames[j] = frame;
  }
  int16_t preset[81];
  memcpy(preset, fixture->preset, sizeof preset);
  r4k_vss4ts_setup_raw raw = {0};
  if (effect == &r4k_effect_vss4ts) {
    raw = vss4ts_raw(preset);
  }
  for (unsigned group = 0; group < groups; ++group) {
    for (unsigned i = 0; i < count; ++i) {
      const preset_change *change = &fixture->edit[i];
      if (change->frame / R4K_CHUNK_FRAMES * R4K_CHUNK_FRAMES != frames[group]) {
        continue;
      }
      if (effect == &r4k_effect_vss4ts) {
        vss4ts_apply_change(&raw, change->parameter, change->value);
      } else {
        preset[change->parameter] = change->value;
      }
    }
    void *config = config_storage + (size_t)group * effect->config_bytes;
    bool built;
    if (effect == &r4k_effect_vss4ts) {
      if (!fixture->dry) {
        raw.engine[0].dry_level = raw.engine[1].dry_level = -100;
      }
      built = r4k_vss4ts_setup_config(context, &raw, config) == 0;
    } else {
      check_kill_dry_words(effect, fixture->dry, preset);
      built = effect->configure(config, context, preset);
    }
    if (!built) {
      free(frames);
      free(configs);
      free(config_storage);
      return false;
    }
    configs[group] = config;
  }
  schedule->configs = configs;
  schedule->frames = frames;
  schedule->count = groups;
  *configs_out = configs;
  *frames_out = frames;
  *storage = config_storage;
  return true;
}

static bool check_prepare_rate_reset(const preset_fixture *fixture, void *state) {
  const r4k_effect *effect = fixture->effect;
  const unsigned previous_rate = fixture->rate > 48000u ? 48000u : 96000u;
  r4k_context previous;
  void *config = malloc(effect->config_bytes);
  const bool ok = config != NULL && r4k_context_init(&previous, previous_rate) == 0 &&
                  effect->configure(config, &previous, fixture->preset);
  if (ok) {
    effect->init(state, config);
    /* Leave a partial aperture buffered when changing rate. */
    for (unsigned frame = 0; frame < 16384u + 3u; ++frame) {
      int32_t sample[R4K_CHANNELS];
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        sample[channel] = r4k_s24(r4k_preset_input_word(frame, channel, true));
      }
      effect->frame(state, config, sample);
    }
  }
  free(config);
  return ok;
}

static bool check_one(const char *path, bool benchmark, bool allow_noop, bool rate_reset) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  preset_fixture fixture = {0};
  r4k_context context;
  bool ok =
      check_preset_header(file, path, &fixture) && r4k_context_init(&context, fixture.rate) == 0;
  if (ok) {
    const r4k_effect *effect = fixture.effect;
    void *state = malloc(effect->state_bytes);
    void *config = malloc(effect->config_bytes);
    ok = state != NULL && config != NULL && effect->configure(config, &context, fixture.preset);
    if (ok && effect->ambiator) {
      effect->init(state, config);
      ok = r4k_check_ambiator_layout(file, state, config);
    }
    ok = ok && check_audio_offset(file, &fixture);
    if (ok && benchmark) {
      ok = fixture.edit_frame == 0 && !fixture.sequence && bench_run(path, &fixture, state, config);
    } else if (ok) {
      void *changed = NULL;
      const void *single_configs[1] = {NULL};
      uint32_t single_frames[1] = {0};
      check_schedule schedule = {0};
      const check_schedule *active = NULL;
      const void **sequence_configs = NULL;
      uint32_t *sequence_frames = NULL;
      unsigned char *sequence_storage = NULL;
      const bool unchanged = check_edit_is_noop(&fixture);
      if (fixture.sequence) {
        ok = check_sequence_schedule(&fixture, &context, &schedule, &sequence_configs,
                                     &sequence_frames, &sequence_storage);
        active = &schedule;
      } else if (fixture.edit_frame != 0) {
        changed = malloc(effect->config_bytes);
        fixture.preset[fixture.edit_parameter] = fixture.edit_value;
        check_kill_dry(&fixture);
        ok = changed != NULL &&
             (effect == &r4k_effect_vss4ts
                  ? vss4ts_configure_edit(changed, &context, fixture.preset, fixture.edit_parameter)
                  : effect->configure(changed, &context, fixture.preset));
        single_configs[0] = changed;
        single_frames[0] = fixture.edit_frame;
        schedule = (check_schedule){.configs = single_configs, .frames = single_frames, .count = 1};
        active = &schedule;
      }
      for (check_format format = CHECK_SPLIT; ok && format < CHECK_FORMATS; ++format) {
        ok = (!rate_reset || check_prepare_rate_reset(&fixture, state)) &&
             check_audio(file, &fixture, state, config, active, format, false);
      }
      /* A broad knob sweep can turn a knob that changes no audio. The four replays above still
       * have to match; only the difference probe is skipped. */
      if (ok && changed != NULL && !unchanged && !allow_noop) {
        ok = check_audio(file, &fixture, state, config, NULL, CHECK_SPLIT, true);
      }
      free(sequence_configs);
      free(sequence_frames);
      free(sequence_storage);
      free(changed);
    }
    free(config);
    free(state);
  }
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: %s failed\n", path, benchmark ? "benchmark" : "fixture");
    return false;
  }
  if (!benchmark) {
    printf("%s: %s %" PRIu32 " Hz, %u stereo frames match through all four entry points%s\n", path,
           fixture.effect->name, fixture.rate, check_blocks(&fixture) * R4K_CHUNK_FRAMES,
           check_has_status(&fixture) ? "; DSP status matches" : "");
  }
  return true;
}

int main(int argc, char **argv) {
  if (argc >= 3 && strcmp(argv[1], "--diagnostic") == 0) {
    return r4k_check_diagnostic(argc - 2, argv + 2);
  }
  bool allow_noop = false;
  bool benchmark = false;
  bool rate_reset = false;
  int first = 1;
  while (first < argc) {
    if (strcmp(argv[first], "--allow-noop") == 0) {
      allow_noop = true;
    } else if (strcmp(argv[first], "--benchmark") == 0) {
      benchmark = true;
    } else if (strcmp(argv[first], "--rate-reset") == 0) {
      rate_reset = true;
    } else {
      break;
    }
    ++first;
  }
  if (argc <= first || (benchmark && rate_reset)) {
    fprintf(stderr, "usage: %s [--allow-noop] [--benchmark | --rate-reset] fixture...\n", argv[0]);
    return EXIT_FAILURE;
  }
  for (int i = first; i < argc; ++i) {
    if (!check_one(argv[i], benchmark, allow_noop, rate_reset)) {
      return EXIT_FAILURE;
    }
  }
  return EXIT_SUCCESS;
}
