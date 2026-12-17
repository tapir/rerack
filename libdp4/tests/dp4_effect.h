/* One effect described once: its knob table, the algorithm's own identity on the
 * OS side, and the native adapter the checker drives. The recorder reads the same
 * table through the firmware, so the two sides cannot drift.
 *
 * A knob carries the firmware fields the recorder needs because one generic
 * adapter drives every algorithm through the OS's own parameter code: the byte
 * offset of the knob's value in the unit's 34-byte value array (byte 0 is the
 * algorithm number, Volume sits at 32 and Mix at 33) and the value's width there,
 * 1 or 2 bytes, two-byte values big-endian. The setup words are the 24-bit GPR
 * values the OS wrote into ESP unit (first unit + unit) GPR gpr, sign-extended in
 * an int32_t, in the order the native config lists them. A knob's window is what a
 * knob edit reaches; setup takes the value its byte can hold, because the OS stages
 * a preset's stored byte unclamped.
 */
#ifndef DP4_EFFECT_H
#define DP4_EFFECT_H

#include "dp4.h"
#include "dp4_effects.h"
#include "dp4_fixture.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The rate the generated signal is built for, in Hz as dp4_signal_init() takes
 * it. It belongs to the recorded input, not to the device, and the fixture header
 * holds the exact rate as DP4_FIXTURE_RATE_MHZ (dp4_fixture.h). */
#define DP4_EFFECT_RATE 38760u
#define DP4_EFFECT_SEGMENT 4096u

/* The OS side of an algorithm: the algorithm number, a factory preset that uses
 * it, that preset's class, and how many ESP units the algorithm occupies. */
#define DP4_EFFECT_ALGORITHMS 62u
#define DP4_EFFECT_PRESETS 100u
#define DP4_EFFECT_CLASSES 4u
/* A preset number that stands for "no factory preset loads this algorithm": the
 * recorder recalls a one-unit preset and then picks the algorithm through the
 * OS's own algorithm selector, so `preset_class` carries nothing and the
 * algorithm number is the only OS-side input. Ring Modulator and Octave Divider
 * occur in no factory preset, and Ducker/Gate and Keyed Expander only in
 * two-unit ones. */
#define DP4_EFFECT_SELECT 0xFFu
/* Bytes in the unit's value array: the algorithm number, 31 parameters, Mix. */
#define DP4_EFFECT_VALUES_BYTES 34u

typedef struct {
  const char *name;    /* as the firmware's parameter table prints it */
  int min;
  int max;
  int def;
  uint32_t max_frames; /* frames its max segment holds, long enough to wrap a delay's
                          memory; 0 for the effect's segment */
  unsigned offset;     /* byte offset of the value in the unit's 34-byte value array */
  unsigned bytes;      /* 1 or 2; a two-byte value is big-endian in that array */
} dp4_knob;

/* One setup word: ESP unit `unit`, GPR `gpr`. */
typedef struct {
  unsigned unit;
  unsigned gpr;
} dp4_word_ref;

typedef struct {
  const char *name;     /* fixture stem */
  unsigned algorithm;   /* 0..61 */
  unsigned preset;      /* the OS preset number 0..99 of a factory preset using it */
  unsigned preset_class;/* 0..3 for 1U..4U */
  unsigned units;       /* 1, 2 or 4 ESP units the algorithm occupies */
  uint32_t segment;     /* frames a segment holds; 0 for DP4_EFFECT_SEGMENT */
  unsigned knobs;
  const dp4_knob *knob;
  /* The ESP unit each knob's value array belongs to, indexed like `knob`: 0..units-1.
   * NULL puts every knob on the algorithm's first unit, which is every algorithm but
   * the Vocoder, whose four units each keep their own array. */
  const unsigned *knob_unit;
  const dp4_word_ref *word_ref;
  unsigned word_count; /* setup words per setup record */
  /* The native setup words for one knob vector: 0 on success. */
  int (*setup)(const int32_t *values, int32_t *words);
  /* 0 when the setup refuses each NULL pointer and a context without a rate. */
  int (*rejects)(void);
  /* An instance set up from one knob vector. NULL on failure. */
  void *(*open)(const int32_t *values);
  int (*set_knob)(void *instance, unsigned knob, int value);
  void (*split)(void *instance, const int32_t *left, const int32_t *right, int32_t *out_left,
                int32_t *out_right, size_t frames);
  void (*f32)(void *instance, const float *left, const float *right, float *out_left,
              float *out_right, size_t frames);
  void (*interleaved)(void *instance, const int32_t *in, int32_t *out, size_t frames);
  void (*frame)(void *instance, const int32_t in[2], int32_t out[2]);
  void (*close)(void *instance);
} dp4_effect;

/* What a config and a state hold before the library writes them: the setup and
 * state_init have to write every word an output depends on. */
#define DP4_EFFECT_POISON 0xA5

/* The native adapter of one effect and its dp4_effect_<fixture> object, through
 * the interface every library module dp4_<module>_* has. The file gives the knob
 * table and two functions:
 *
 *   void raw(const int32_t *values, dp4_<module>_setup_raw *raw)
 *       one knob vector, in table order
 *   void words(const dp4_<module>_config *config, int32_t *words)
 *       the config's setup words, in the order the firmware adapter reads them
 *
 * The trailing arguments are the OS side: the setup words' unit and GPR table, the
 * segment length in frames (0 for DP4_EFFECT_SEGMENT), the algorithm number, the
 * factory preset number using it, its preset class and the unit count.
 */
#define DP4_EFFECT_DEFINE(fixture, module, knob_table, raw, words, word_count, ...)                \
  DP4_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                     \
  DP4_EFFECT_OBJECT_(fixture, knob_table, word_count, NULL, __VA_ARGS__)

/* The same for an effect whose knobs do not all live on the algorithm's first unit: its
 * value arrays are per unit, so the parallel `knob_units` table names each knob's. */
#define DP4_EFFECT_DEFINE_UNITS(fixture, module, knob_table, knob_units, raw, words, word_count,   \
                                ...)                                                               \
  DP4_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                     \
  DP4_EFFECT_OBJECT_(fixture, knob_table, word_count, (knob_units), __VA_ARGS__)

#define DP4_EFFECT_KNOBS_(knob_table) (sizeof(knob_table) / sizeof(knob_table)[0])

#define DP4_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                               \
  typedef struct {                                                                                 \
    dp4_context context;                                                                           \
    dp4_##module##_config config;                                                                  \
    dp4_##module##_state state;                                                                    \
    int32_t values[DP4_EFFECT_KNOBS_(knob_table)];                                                 \
  } fixture##_native;                                                                              \
                                                                                                   \
  static int fixture##_config(const int32_t *values, const dp4_context *context,                   \
                              dp4_##module##_config *config) {                                     \
    dp4_##module##_setup_raw raw_values;                                                           \
    raw(values, &raw_values);                                                                      \
    return dp4_##module##_setup_config(context, &raw_values, config);                              \
  }                                                                                                \
                                                                                                   \
  static int fixture##_setup(const int32_t *values, int32_t *setup_words) {                        \
    dp4_context context;                                                                           \
    dp4_##module##_config config;                                                                  \
    memset(&config, DP4_EFFECT_POISON, sizeof config);                                             \
    if (dp4_context_init(&context) != 0 || fixture##_config(values, &context, &config) != 0) {     \
      return -1;                                                                                   \
    }                                                                                              \
    words(&config, setup_words);                                                                   \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static int fixture##_rejects(void) {                                                             \
    int32_t values[DP4_EFFECT_KNOBS_(knob_table)] = {0};                                           \
    for (size_t knob = 0; knob < DP4_EFFECT_KNOBS_(knob_table); knob++) {                          \
      values[knob] = (knob_table)[knob].def;                                                       \
    }                                                                                              \
    dp4_context context;                                                                           \
    const dp4_context no_rate = {0};                                                               \
    dp4_##module##_setup_raw raw_values;                                                           \
    dp4_##module##_config config;                                                                  \
    raw(values, &raw_values);                                                                      \
    if (dp4_context_init(&context) != 0) {                                                         \
      return -1;                                                                                   \
    }                                                                                              \
    return dp4_##module##_setup_config(NULL, &raw_values, &config) == -1 &&                        \
                   dp4_##module##_setup_config(&no_rate, &raw_values, &config) == -1 &&            \
                   dp4_##module##_setup_config(&context, NULL, &config) == -1 &&                   \
                   dp4_##module##_setup_config(&context, &raw_values, NULL) == -1                  \
               ? 0                                                                                 \
               : -1;                                                                               \
  }                                                                                                \
                                                                                                   \
  static void *fixture##_open(const int32_t *values) {                                             \
    fixture##_native *self = malloc(sizeof *self);                                                 \
    if (self == NULL) {                                                                            \
      return NULL;                                                                                 \
    }                                                                                              \
    memset(self, DP4_EFFECT_POISON, sizeof *self);                                                 \
    memcpy(self->values, values, sizeof self->values);                                             \
    if (dp4_context_init(&self->context) != 0 ||                                                   \
        fixture##_config(self->values, &self->context, &self->config) != 0) {                      \
      free(self);                                                                                  \
      return NULL;                                                                                 \
    }                                                                                              \
    dp4_##module##_state_init(&self->state, &self->config);                                        \
    return self;                                                                                   \
  }                                                                                                \
                                                                                                   \
  static int fixture##_set_knob(void *instance, unsigned knob, int value) {                        \
    fixture##_native *self = instance;                                                             \
    const int32_t previous = self->values[knob];                                                   \
    dp4_##module##_config config;                                                                  \
    self->values[knob] = (int32_t)value;                                                           \
    memset(&config, DP4_EFFECT_POISON, sizeof config);                                             \
    if (fixture##_config(self->values, &self->context, &config) != 0) {                            \
      self->values[knob] = previous;                                                               \
      return -1;                                                                                   \
    }                                                                                              \
    self->config = config;                                                                         \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static void fixture##_split(void *instance, const int32_t *left, const int32_t *right,           \
                              int32_t *out_left, int32_t *out_right, size_t frames) {              \
    fixture##_native *self = instance;                                                             \
    dp4_##module##_process_split(&self->state, &self->config, left, right, out_left, out_right,    \
                                 frames);                                                          \
  }                                                                                                \
                                                                                                   \
  static void fixture##_f32(void *instance, const float *left, const float *right,                 \
                            float *out_left, float *out_right, size_t frames) {                    \
    fixture##_native *self = instance;                                                             \
    dp4_##module##_process_f32(&self->state, &self->config, left, right, out_left, out_right,      \
                               frames);                                                            \
  }                                                                                                \
                                                                                                   \
  static void fixture##_interleaved(void *instance, const int32_t *in, int32_t *out,               \
                                    size_t frames) {                                               \
    fixture##_native *self = instance;                                                             \
    dp4_##module##_process_interleaved(&self->state, &self->config, in, out, frames);              \
  }                                                                                                \
                                                                                                   \
  static void fixture##_frame(void *instance, const int32_t in[2], int32_t out[2]) {               \
    fixture##_native *self = instance;                                                             \
    dp4_##module##_process_frame(&self->state, &self->config, in, out);                            \
  }                                                                                                \
                                                                                                   \
  static void fixture##_close(void *instance) { free(instance); }

#define DP4_EFFECT_OBJECT_(p_fixture, p_table, p_words, p_knob_units, p_refs, p_segment,           \
                           p_algorithm, p_preset, p_class, p_units)                                \
  const dp4_effect dp4_effect_##p_fixture = {                                                      \
      .name = #p_fixture,                                                                          \
      .algorithm = (p_algorithm),                                                                  \
      .preset = (p_preset),                                                                        \
      .preset_class = (p_class),                                                                   \
      .units = (p_units),                                                                          \
      .segment = (p_segment),                                                                      \
      .knobs = (unsigned)DP4_EFFECT_KNOBS_(p_table),                                               \
      .knob = (p_table),                                                                           \
      .knob_unit = (p_knob_units),                                                                 \
      .word_ref = (p_refs),                                                                        \
      .word_count = (p_words),                                                                     \
      .setup = p_fixture##_setup,                                                                  \
      .rejects = p_fixture##_rejects,                                                              \
      .open = p_fixture##_open,                                                                    \
      .set_knob = p_fixture##_set_knob,                                                            \
      .split = p_fixture##_split,                                                                  \
      .f32 = p_fixture##_f32,                                                                      \
      .interleaved = p_fixture##_interleaved,                                                      \
      .frame = p_fixture##_frame,                                                                  \
      .close = p_fixture##_close,                                                                  \
  };

/* What the align check needs of an effect that has an align call: the GPRs of its first
 * unit the call moves, split by how the call places them, and adapters over the native
 * instance. Describing the effect with DP4_EFFECT_ALIGN defines dp4_align_<fixture>;
 * DP4_ALIGNS in dp4_effects.h lists them.
 *
 *   exact  the words the call computes exactly (accumulators, clocks);
 *   pairs  the LFO pairs it places on their orbit: x and y words, the rate word k they
 *          run at and the kind of the pair (the rotor also names the words of its speed
 *          glide: speed, inertia, target and scale);
 *   rule   the held and smoothed words it places beside a pair.
 */
enum { DP4_ALIGN_LEAPFROG, DP4_ALIGN_EULER, DP4_ALIGN_ROTOR };

typedef struct {
  unsigned x, y, k;
  int kind;
  unsigned speed, inertia, target, scale;
} dp4_align_pair;

typedef struct {
  unsigned words;
  const unsigned *word;
  unsigned exact_words;
  const unsigned *exact_word;
  unsigned rule_words;
  const unsigned *rule_word;
  unsigned pairs;
  const dp4_align_pair *pair;
  size_t instance_bytes;
  size_t gpr_offset; /* of the first unit's GPR array in the instance */
  size_t cmr_bytes;  /* 1 when the call also sets the unit's CMR, which a skip reads next frame */
  size_t cmr_offset;
  void (*align)(void *instance, double seconds);
  void (*phase)(const void *instance, int32_t *out);
  int32_t (*gpr)(const void *instance, unsigned gpr);
} dp4_align;

#define DP4_EFFECT_ALIGN(fixture, module, phase_table, exact_table, exact_count, rule_table,       \
                         rule_count, pair_table, pair_count, owns_cmr)                             \
  static void fixture##_align(void *instance, double seconds) {                                    \
    fixture##_native *self = instance;                                                             \
    dp4_##module##_align(&self->state, &self->config, seconds);                                    \
  }                                                                                                \
                                                                                                   \
  static void fixture##_phase(const void *instance, int32_t *out) {                                \
    const fixture##_native *self = instance;                                                       \
    for (size_t i = 0; i < DP4_EFFECT_KNOBS_(phase_table); i++) {                                  \
      out[i] = self->state.esp.gpr[(phase_table)[i]];                                              \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  static int32_t fixture##_gpr(const void *instance, unsigned gpr) {                               \
    const fixture##_native *self = instance;                                                       \
    return self->state.esp.gpr[gpr];                                                               \
  }                                                                                                \
                                                                                                   \
  const dp4_align dp4_align_##fixture = {                                                          \
      .words = (unsigned)DP4_EFFECT_KNOBS_(phase_table),                                           \
      .word = (phase_table),                                                                       \
      .exact_words = (exact_count),                                                                \
      .exact_word = (exact_table),                                                                 \
      .rule_words = (rule_count),                                                                  \
      .rule_word = (rule_table),                                                                   \
      .pairs = (pair_count),                                                                       \
      .pair = (pair_table),                                                                        \
      .instance_bytes = sizeof(fixture##_native),                                                  \
      .gpr_offset = offsetof(fixture##_native, state.esp.gpr),                                     \
      .cmr_bytes = (owns_cmr),                                                                     \
      .cmr_offset = offsetof(fixture##_native, state.esp.cmr),                                     \
      .align = fixture##_align,                                                                    \
      .phase = fixture##_phase,                                                                    \
      .gpr = fixture##_gpr,                                                                        \
  };

/* Frames between the fast turns: short enough that each lands while the glide the
 * turn before started still moves. */
#define DP4_EFFECT_FAST 64u
#define DP4_EFFECT_FAST_TURNS 10u

/* `knob` is the knob the segment sets to `value`, or DP4_ALL for the defaults. */
#define DP4_ALL (-1)

typedef struct {
  int knob;
  int value;
  uint32_t frames;
} dp4_segment;

#define DP4_EFFECT_SEGMENTS(knobs) (5u + (10u + 2u * DP4_EFFECT_FAST_TURNS) * (knobs))

/* The unit one knob's value array belongs to, as an index into the effect's units. */
static inline unsigned dp4_knob_unit(const dp4_effect *effect, unsigned knob) {
  if ((effect->knob_unit == NULL) || (knob >= effect->knobs)) {
    return 0u;
  }
  return effect->knob_unit[knob];
}

static inline int dp4_knob_clamp(const dp4_knob *knob, int value) {
  return value < knob->min ? knob->min : value > knob->max ? knob->max : value;
}

static inline int dp4_knob_at(const dp4_knob *knob, unsigned num, unsigned den) {
  const unsigned span = (unsigned)(knob->max - knob->min);
  return knob->min + (int)((span * num + den / 2u) / den);
}

/* The description's own invariants, which the recorder and the checker both need
 * before anything else trusts the table: NULL when it holds, else the rule it
 * breaks. */
static inline const char *dp4_effect_check(const dp4_effect *effect) {
  if (effect == NULL || effect->name == NULL) {
    return "no effect";
  }
  if (effect->knob == NULL || effect->knobs == 0u) {
    return "no knob table";
  }
  if (effect->word_ref == NULL || effect->word_count == 0u) {
    return "no setup words";
  }
  if (effect->algorithm >= DP4_EFFECT_ALGORITHMS ||
      (effect->preset >= DP4_EFFECT_PRESETS && effect->preset != DP4_EFFECT_SELECT) ||
      effect->preset_class >= DP4_EFFECT_CLASSES ||
      (effect->units != 1u && effect->units != 2u && effect->units != 4u)) {
    return "its algorithm, preset, preset class or unit count is out of range";
  }
  uint64_t used[4] = {0, 0, 0, 0}; /* one bit per byte of each unit's value array */
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    if (record->name == NULL || record->name[0] == '\0' ||
        strlen(record->name) >= DP4_FIXTURE_NAME) {
      return "a knob's name does not fit the fixture";
    }
    if (record->min > record->def || record->def > record->max) {
      return "a knob's default is outside its window";
    }
    if (record->bytes != 1u && record->bytes != 2u) {
      return "a knob is neither one nor two bytes wide";
    }
    if (record->offset == 0u || record->offset + record->bytes > DP4_EFFECT_VALUES_BYTES) {
      return "a knob lies outside the 34-byte value array";
    }
    const uint64_t mask = ((UINT64_C(1) << record->bytes) - UINT64_C(1)) << record->offset;
    unsigned const unit = dp4_knob_unit(effect, knob);
    if (unit >= effect->units) {
      return "a knob names a unit the effect does not occupy";
    }
    if ((used[unit] & mask) != 0u) {
      return "two knobs share value bytes";
    }
    used[unit] |= mask;
  }
  for (unsigned word = 0; word < effect->word_count; word++) {
    if (effect->word_ref[word].unit >= effect->units) {
      return "a setup word is outside the algorithm's units";
    }
  }
  return NULL;
}

/* The segment length a knob without max_frames runs. */
static inline uint32_t dp4_effect_segment_frames(const dp4_effect *effect) {
  return effect->segment != 0u ? effect->segment : DP4_EFFECT_SEGMENT;
}

/* Defaults; for each knob its min, 33 %, 66 %, max and default; two more at the
 * defaults; then the multi-knob active walk, sweep and fast turns; a walk back to
 * the defaults; then ten fast turns per knob from the defaults; and the defaults
 * again. Segment i runs i % 4 frames past its length, so the turns land on every
 * frame of a four-frame chunk on the device side. Returns the count written, 0
 * when `cap` is too small. */
static inline unsigned dp4_effect_segments(const dp4_effect *effect, dp4_segment *segment,
                                           unsigned cap) {
  if (cap < DP4_EFFECT_SEGMENTS(effect->knobs)) {
    return 0;
  }
  const uint32_t base = dp4_effect_segment_frames(effect);
  unsigned n = 0;
  segment[n++] = (dp4_segment){DP4_ALL, 0, base};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    uint32_t longest = record->max_frames != 0u ? record->max_frames : base;
    segment[n++] = (dp4_segment){(int)knob, record->min, base};
    segment[n++] = (dp4_segment){(int)knob, dp4_knob_at(record, 1u, 3u), base};
    segment[n++] = (dp4_segment){(int)knob, dp4_knob_at(record, 2u, 3u), base};
    segment[n++] = (dp4_segment){(int)knob, record->max, longest};
    segment[n++] = (dp4_segment){(int)knob, record->def, base};
  }
  segment[n++] = (dp4_segment){DP4_ALL, 0, base};
  segment[n++] = (dp4_segment){DP4_ALL, 0, base};

  for (unsigned step = effect->knobs; step > 0u; step--) {
    const unsigned knob = step - 1u;
    const dp4_knob *record = &effect->knob[knob];
    segment[n++] = (dp4_segment){(int)knob, dp4_knob_at(record, 2u, 3u), base};
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    uint32_t longest = record->max_frames != 0u ? record->max_frames : base;
    segment[n++] = (dp4_segment){(int)knob, dp4_knob_at(record, 1u, 3u), base};
    segment[n++] = (dp4_segment){(int)knob, record->max, longest};
    segment[n++] = (dp4_segment){(int)knob, dp4_knob_at(record, 2u, 3u), base};
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    const int active = dp4_knob_at(record, 2u, 3u);
    const int fast[DP4_EFFECT_FAST_TURNS] = {
        active + 1,
        active + 2,
        active + 3,
        dp4_knob_at(record, 1u, 3u),
        dp4_knob_at(record, 2u, 3u),
        record->max,
        record->min,
        record->min + 1,
        record->min + 2,
        active,
    };
    for (unsigned turn = 0; turn < DP4_EFFECT_FAST_TURNS; turn++) {
      segment[n++] = (dp4_segment){(int)knob, dp4_knob_clamp(record, fast[turn]), DP4_EFFECT_FAST};
    }
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    segment[n++] = (dp4_segment){(int)knob, record->def, DP4_EFFECT_FAST};
  }

  segment[n++] = (dp4_segment){DP4_ALL, 0, base};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    const int def = record->def;
    const int fast[DP4_EFFECT_FAST_TURNS] = {
        def + 1,
        def + 2,
        def + 3,
        dp4_knob_at(record, 1u, 3u),
        dp4_knob_at(record, 2u, 3u),
        record->max,
        record->min,
        record->min + 1,
        record->min + 2,
        def,
    };
    for (unsigned turn = 0; turn < DP4_EFFECT_FAST_TURNS; turn++) {
      segment[n++] = (dp4_segment){(int)knob, dp4_knob_clamp(record, fast[turn]), DP4_EFFECT_FAST};
    }
  }
  segment[n++] = (dp4_segment){DP4_ALL, 0, base};
  for (unsigned i = 0; i < n; i++) {
    segment[i].frames += i % 4u;
  }
  return n;
}

/* Every knob at its default, the setting a fixture's setup records start from. */
static inline void dp4_effect_defaults(const dp4_effect *effect, int32_t *values) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    values[knob] = effect->knob[knob].def;
  }
}

/* The knob vector a segment runs with: its own value with the others carried over
 * from the segment before, or every knob at its default for DP4_ALL. */
static inline void dp4_effect_values(const dp4_effect *effect, const dp4_segment *segment,
                                     int32_t *values) {
  if (segment->knob == DP4_ALL) {
    dp4_effect_defaults(effect, values);
  } else {
    values[segment->knob] = segment->value;
  }
}

#define DP4_EFFECT_DECLARE(name) extern const dp4_effect dp4_effect_##name;
DP4_EFFECTS(DP4_EFFECT_DECLARE)
#undef DP4_EFFECT_DECLARE

#define DP4_ALIGN_DECLARE(name) extern const dp4_align dp4_align_##name;
DP4_ALIGNS(DP4_ALIGN_DECLARE)
#undef DP4_ALIGN_DECLARE

static inline const dp4_effect *const *dp4_effect_list(size_t *count) {
  static const dp4_effect *const effects[] = {
#define DP4_EFFECT_ENTRY(name) &dp4_effect_##name,
      DP4_EFFECTS(DP4_EFFECT_ENTRY)
#undef DP4_EFFECT_ENTRY
  };
  *count = sizeof effects / sizeof effects[0];
  return effects;
}

static inline const dp4_effect *dp4_effect_find(const char *name) {
  size_t count;
  const dp4_effect *const *effects = dp4_effect_list(&count);
  for (size_t i = 0; i < count; i++) {
    if (strcmp(name, effects[i]->name) == 0) {
      return effects[i];
    }
  }
  return NULL;
}

#endif /* DP4_EFFECT_H */
