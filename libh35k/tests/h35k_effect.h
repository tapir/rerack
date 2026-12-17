/* One effect described once: its knob table and the native adapter the checker
 * drives. The recorder reads the same table through the firmware, so the two
 * sides cannot drift.
 */
#ifndef H35K_EFFECT_H
#define H35K_EFFECT_H

#include "h35k.h"
#include "h35k_da.h"
#include "h35k_effects.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define H35K_EFFECT_RATE H35K_DEVICE_RATE
#define H35K_EFFECT_SEGMENT 4096u
/* Frames a delay-time knob's max segment holds: one pass of the 64 K-word delay
 * memory at 44.1 kHz. */
#define H35K_EFFECT_HOLD 65536u

typedef struct {
  const char *name;    /* as the firmware descriptor prints it */
  int min;
  int max;
  int def;
  uint32_t max_frames; /* frames its max segment holds; 0 for its ordinary segment */
  uint32_t frames;     /* frames its ordinary segments hold; 0 for H35K_EFFECT_SEGMENT */
  int reach;           /* the largest value the device's own edit path sets, when below
                          max; 0 when it is max. The script stays within it. */
  int step;            /* the script's positions are this many units apart above min;
                          0 for 1 */
} h35k_knob;

typedef struct {
  const char *name; /* fixture stem */
  unsigned knobs;
  const h35k_knob *knob;
  uint32_t setup_words; /* 16-bit DSP words per setup record */
  /* The native setup words for one knob vector: 0 on success. */
  int (*setup)(const int32_t *values, int16_t *words);
  /* 0 when the setup refuses each NULL pointer. */
  int (*rejects)(void);
  /* An instance set up from one knob vector, NULL on failure. */
  void *(*open)(const int32_t *values);
  int (*set_knob)(void *instance, unsigned knob, int value);
  void (*split)(void *instance, const int16_t *left, const int16_t *right, int16_t *out_left,
                int16_t *out_right, size_t frames);
  void (*f32)(void *instance, const float *left, const float *right, float *out_left,
              float *out_right, size_t frames);
  void (*interleaved)(void *instance, const int16_t *in, int16_t *out, size_t frames);
  void (*frame)(void *instance, const int16_t in[2], int16_t out[2]);
  /* Synthesizer-clocked effects only, NULL for the others: one frame's
   * conversions, in time order; returns their count. */
  size_t (*conversions)(void *instance, const int16_t in[2], h35k_da_conversion *conversions);
  /* Effects with a free-running modulation source only, NULL for the others: the
   * module's align call, and the words of the state it sets (every modulation phase
   * and the sub-block position), at most H35K_EFFECT_PHASES; returns their count. */
  void (*align)(void *instance, double seconds);
  size_t (*phases)(const void *instance, uint32_t *words);
  /* Effects whose align call follows a rule beyond some position, NULL for the others:
   * 0 when the sweep words are not a state the effect can be in. */
  int (*reachable)(const void *instance);
  void (*close)(void *instance);
} h35k_effect;

#define H35K_EFFECT_PHASES 32u

/* What a config and a state hold before the library writes them: the setup and
 * state_init have to write every word an output depends on. */
#define H35K_EFFECT_POISON 0xA5

/* The native adapter of one effect and its h35k_effect_<fixture> object, through
 * the interface every library module h35k_<module>_* has. The file gives the knob
 * table and two functions:
 *
 *   void raw(const int32_t *values, h35k_<module>_setup_raw *raw)
 *       one knob vector, in table order, as the module's raw values
 *   void words(const h35k_<module>_config *config, int16_t *words)
 *       the config's setup words, in the order the firmware adapter reads them
 */
#define H35K_EFFECT_DEFINE(fixture, module, knob_table, raw, words, word_count)                    \
  H35K_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                    \
  H35K_EFFECT_OBJECT_(fixture, knob_table, word_count, NULL, NULL, NULL, NULL)

/* The same for an effect with an align call: `phases` is
 *
 *   size_t phases(const h35k_<module>_state *state, uint32_t *words)
 *
 * and writes every word the call sets, returning how many. */
#define H35K_EFFECT_DEFINE_ALIGN(fixture, module, knob_table, raw, words, word_count, phases)      \
  H35K_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                    \
  H35K_EFFECT_ALIGN_(fixture, module, phases)                                                      \
  H35K_EFFECT_OBJECT_(fixture, knob_table, word_count, NULL, fixture##_align, fixture##_phases,    \
                      NULL)

/* The same for an effect whose align call follows a rule beyond some position:
 * `reachable` is
 *
 *   int reachable(const h35k_<module>_state *state, const h35k_<module>_config *config)
 *
 * and says whether the sweep words are a state the effect can be in. */
#define H35K_EFFECT_DEFINE_SWEEP(fixture, module, knob_table, raw, words, word_count, phases,      \
                                 reachable)                                                        \
  H35K_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                    \
  H35K_EFFECT_ALIGN_(fixture, module, phases)                                                      \
                                                                                                   \
  static int fixture##_reachable(const void *instance) {                                           \
    const fixture##_native *self = instance;                                                       \
    return reachable(&self->state, &self->config);                                                 \
  }                                                                                                \
                                                                                                   \
  H35K_EFFECT_OBJECT_(fixture, knob_table, word_count, NULL, fixture##_align, fixture##_phases,    \
                      fixture##_reachable)

/* The same for an effect whose D/As run off the synthesizers: the module also
 * has h35k_<module>_process_conversions. */
#define H35K_EFFECT_DEFINE_DA(fixture, module, knob_table, raw, words, word_count)                 \
  H35K_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                                    \
                                                                                                   \
  static size_t fixture##_conversions(void *instance, const int16_t in[2],                         \
                                      h35k_da_conversion *conversions) {                           \
    fixture##_native *self = instance;                                                             \
    return h35k_##module##_process_conversions(&self->state, &self->config, in, conversions);      \
  }                                                                                                \
                                                                                                   \
  H35K_EFFECT_OBJECT_(fixture, knob_table, word_count, fixture##_conversions, NULL, NULL, NULL)

#define H35K_EFFECT_ALIGN_(fixture, module, phases)                                                \
  static void fixture##_align(void *instance, double seconds) {                                    \
    fixture##_native *self = instance;                                                             \
    h35k_##module##_align(&self->state, &self->config, seconds);                                   \
  }                                                                                                \
                                                                                                   \
  static size_t fixture##_phases(const void *instance, uint32_t *out) {                            \
    const fixture##_native *self = instance;                                                       \
    return phases(&self->state, out);                                                              \
  }

#define H35K_EFFECT_KNOBS_(knob_table) (sizeof(knob_table) / sizeof(knob_table)[0])

#define H35K_EFFECT_ADAPTER_(fixture, module, knob_table, raw, words)                              \
  typedef struct {                                                                                 \
    h35k_##module##_config config;                                                                 \
    h35k_##module##_state state;                                                                   \
    int32_t values[H35K_EFFECT_KNOBS_(knob_table)];                                                \
  } fixture##_native;                                                                              \
                                                                                                   \
  static int fixture##_config(const int32_t *values, h35k_##module##_config *config) {             \
    h35k_##module##_setup_raw raw_values;                                                          \
    raw(values, &raw_values);                                                                      \
    return h35k_##module##_setup_config(&raw_values, config);                                      \
  }                                                                                                \
                                                                                                   \
  static int fixture##_setup(const int32_t *values, int16_t *setup_words) {                        \
    h35k_##module##_config config;                                                                 \
    memset(&config, H35K_EFFECT_POISON, sizeof config);                                            \
    if (fixture##_config(values, &config) != 0) {                                                  \
      return -1;                                                                                   \
    }                                                                                              \
    words(&config, setup_words);                                                                   \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static int fixture##_rejects(void) {                                                             \
    int32_t values[H35K_EFFECT_KNOBS_(knob_table)] = {0};                                          \
    for (size_t knob = 0; knob < H35K_EFFECT_KNOBS_(knob_table); knob++) {                         \
      values[knob] = (knob_table)[knob].def;                                                       \
    }                                                                                              \
    h35k_##module##_setup_raw raw_values;                                                          \
    h35k_##module##_config config;                                                                 \
    raw(values, &raw_values);                                                                      \
    return h35k_##module##_setup_config(NULL, &config) == -1 &&                                    \
                   h35k_##module##_setup_config(&raw_values, NULL) == -1                           \
               ? 0                                                                                 \
               : -1;                                                                               \
  }                                                                                                \
                                                                                                   \
  static void *fixture##_open(const int32_t *values) {                                             \
    fixture##_native *self = malloc(sizeof *self);                                                 \
    if (self == NULL) {                                                                            \
      return NULL;                                                                                 \
    }                                                                                              \
    memset(self, H35K_EFFECT_POISON, sizeof *self);                                                \
    memcpy(self->values, values, sizeof self->values);                                             \
    if (fixture##_config(self->values, &self->config) != 0) {                                      \
      free(self);                                                                                  \
      return NULL;                                                                                 \
    }                                                                                              \
    h35k_##module##_state_init(&self->state, &self->config);                                       \
    return self;                                                                                   \
  }                                                                                                \
                                                                                                   \
  static int fixture##_set_knob(void *instance, unsigned knob, int value) {                        \
    fixture##_native *self = instance;                                                             \
    const int32_t previous = self->values[knob];                                                   \
    h35k_##module##_config config;                                                                 \
    self->values[knob] = (int32_t)value;                                                           \
    memset(&config, H35K_EFFECT_POISON, sizeof config);                                            \
    if (fixture##_config(self->values, &config) != 0) {                                            \
      self->values[knob] = previous;                                                               \
      return -1;                                                                                   \
    }                                                                                              \
    self->config = config;                                                                         \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static void fixture##_split(void *instance, const int16_t *left, const int16_t *right,           \
                              int16_t *out_left, int16_t *out_right, size_t frames) {              \
    fixture##_native *self = instance;                                                             \
    h35k_##module##_process_split(&self->state, &self->config, left, right, out_left, out_right,   \
                                  frames);                                                         \
  }                                                                                                \
                                                                                                   \
  static void fixture##_f32(void *instance, const float *left, const float *right,                 \
                            float *out_left, float *out_right, size_t frames) {                    \
    fixture##_native *self = instance;                                                             \
    h35k_##module##_process_f32(&self->state, &self->config, left, right, out_left, out_right,     \
                                frames);                                                           \
  }                                                                                                \
                                                                                                   \
  static void fixture##_interleaved(void *instance, const int16_t *in, int16_t *out,               \
                                    size_t frames) {                                               \
    fixture##_native *self = instance;                                                             \
    h35k_##module##_process_interleaved(&self->state, &self->config, in, out, frames);             \
  }                                                                                                \
                                                                                                   \
  static void fixture##_frame(void *instance, const int16_t in[2], int16_t out[2]) {               \
    fixture##_native *self = instance;                                                             \
    h35k_##module##_process_frame(&self->state, &self->config, in, out);                           \
  }                                                                                                \
                                                                                                   \
  static void fixture##_close(void *instance) { free(instance); }

#define H35K_EFFECT_OBJECT_(fixture, knob_table, word_count, conversions_function, align_function, \
                            phases_function, reachable_function)                                   \
  const h35k_effect h35k_effect_##fixture = {                                                      \
      .name = #fixture,                                                                            \
      .knobs = (unsigned)H35K_EFFECT_KNOBS_(knob_table),                                           \
      .knob = (knob_table),                                                                        \
      .setup_words = (word_count),                                                                 \
      .setup = fixture##_setup,                                                                    \
      .rejects = fixture##_rejects,                                                                \
      .open = fixture##_open,                                                                      \
      .set_knob = fixture##_set_knob,                                                              \
      .split = fixture##_split,                                                                    \
      .f32 = fixture##_f32,                                                                        \
      .interleaved = fixture##_interleaved,                                                        \
      .frame = fixture##_frame,                                                                    \
      .conversions = (conversions_function),                                                       \
      .align = (align_function),                                                                   \
      .phases = (phases_function),                                                                 \
      .reachable = (reachable_function),                                                           \
      .close = fixture##_close,                                                                    \
  };

/* Frames between the fast turns: short enough that each lands while the glide
 * the turn before started still moves. */
#define H35K_EFFECT_FAST 64u
#define H35K_EFFECT_FAST_TURNS 10u

/* `knob` is the knob the segment sets to `value`, or H35K_ALL for the defaults. */
#define H35K_ALL (-1)

typedef struct {
  int knob;
  int value;
  uint32_t frames;
} h35k_segment;

#define H35K_EFFECT_SEGMENTS(knobs) (5u + (10u + 2u * H35K_EFFECT_FAST_TURNS) * (knobs))

static inline int h35k_knob_clamp(const h35k_knob *knob, int value) {
  return value < knob->min ? knob->min : value > knob->max ? knob->max : value;
}

/* A scripted position: the knob's min plus a multiple of its step. */
static inline int h35k_knob_snap(const h35k_knob *knob, int value) {
  const int step = knob->step > 1 ? knob->step : 1;
  return knob->min + (value - knob->min) / step * step;
}

/* The top of the knob's scripted range. */
static inline int h35k_knob_top(const h35k_knob *knob) {
  return h35k_knob_snap(knob, knob->reach != 0 ? knob->reach : knob->max);
}

static inline int h35k_knob_at(const h35k_knob *knob, unsigned num, unsigned den) {
  const unsigned span = (unsigned)(h35k_knob_top(knob) - knob->min);
  return h35k_knob_snap(knob, knob->min + (int)((span * num + den / 2u) / den));
}

/* An active non-default setting for multi-knob runs: two-state switches flipped
 * from their default, continuous knobs at num/den of their span. */
static inline int h35k_knob_active(const h35k_knob *knob, unsigned num, unsigned den) {
  if (knob->min == 0 && knob->max == 1) {
    return 1 - knob->def;
  }
  return h35k_knob_at(knob, num, den);
}

/* Defaults; for each knob its min, 33 %, 66 %, max and default; two more at the
 * defaults; then the multi-knob active walk, sweep and fast turns; a walk back
 * to the defaults; then ten fast turns per knob from the defaults; and the
 * defaults again. Segment i runs i % 4 frames past its length, so the turns land
 * on every frame of the test grid. Returns the count written, 0 when `cap` is
 * too small. */
static inline uint32_t h35k_knob_frames(const h35k_knob *record) {
  return record->frames != 0u ? record->frames : H35K_EFFECT_SEGMENT;
}

static inline unsigned h35k_effect_segments(const h35k_effect *effect, h35k_segment *segment,
                                            unsigned cap) {
  if (cap < H35K_EFFECT_SEGMENTS(effect->knobs)) {
    return 0;
  }
  unsigned n = 0;
  segment[n++] = (h35k_segment){H35K_ALL, 0, H35K_EFFECT_SEGMENT};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    const uint32_t normal = h35k_knob_frames(record);
    const uint32_t longest = record->max_frames != 0u ? record->max_frames : normal;
    segment[n++] = (h35k_segment){(int)knob, record->min, normal};
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_at(record, 1u, 3u), normal};
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_at(record, 2u, 3u), normal};
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_top(record), longest};
    segment[n++] = (h35k_segment){(int)knob, record->def, normal};
  }
  segment[n++] = (h35k_segment){H35K_ALL, 0, H35K_EFFECT_SEGMENT};
  segment[n++] = (h35k_segment){H35K_ALL, 0, H35K_EFFECT_SEGMENT};

  for (unsigned step = effect->knobs; step > 0u; step--) {
    const unsigned knob = step - 1u;
    const h35k_knob *record = &effect->knob[knob];
    segment[n++] =
        (h35k_segment){(int)knob, h35k_knob_active(record, 2u, 3u), h35k_knob_frames(record)};
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    const uint32_t normal = h35k_knob_frames(record);
    const uint32_t longest = record->max_frames != 0u ? record->max_frames : normal;
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_at(record, 1u, 3u), normal};
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_top(record), longest};
    segment[n++] = (h35k_segment){(int)knob, h35k_knob_active(record, 2u, 3u), normal};
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    const int active = h35k_knob_active(record, 2u, 3u);
    const int fast[H35K_EFFECT_FAST_TURNS] = {
        active + 1,
        active + 2,
        active + 3,
        h35k_knob_at(record, 1u, 3u),
        h35k_knob_at(record, 2u, 3u),
        h35k_knob_top(record),
        record->min,
        record->min + 1,
        record->min + 2,
        active,
    };
    for (unsigned turn = 0; turn < H35K_EFFECT_FAST_TURNS; turn++) {
      const int value =
          turn + 1u < H35K_EFFECT_FAST_TURNS ? h35k_knob_snap(record, fast[turn]) : fast[turn];
      segment[n++] = (h35k_segment){(int)knob, h35k_knob_clamp(record, value), H35K_EFFECT_FAST};
    }
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    segment[n++] = (h35k_segment){(int)knob, record->def, H35K_EFFECT_FAST};
  }

  segment[n++] = (h35k_segment){H35K_ALL, 0, H35K_EFFECT_SEGMENT};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    const int def = record->def;
    const int fast[H35K_EFFECT_FAST_TURNS] = {
        def + 1,
        def + 2,
        def + 3,
        h35k_knob_at(record, 1u, 3u),
        h35k_knob_at(record, 2u, 3u),
        h35k_knob_top(record),
        record->min,
        record->min + 1,
        record->min + 2,
        def,
    };
    for (unsigned turn = 0; turn < H35K_EFFECT_FAST_TURNS; turn++) {
      const int value =
          turn + 1u < H35K_EFFECT_FAST_TURNS ? h35k_knob_snap(record, fast[turn]) : fast[turn];
      segment[n++] = (h35k_segment){(int)knob, h35k_knob_clamp(record, value), H35K_EFFECT_FAST};
    }
  }
  segment[n++] = (h35k_segment){H35K_ALL, 0, H35K_EFFECT_SEGMENT};
  for (unsigned i = 0; i < n; i++) {
    segment[i].frames += i % 4u;
  }
  return n;
}

/* Every knob at its default, the setting a fixture's setup record describes. */
static inline void h35k_effect_defaults(const h35k_effect *effect, int32_t *values) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    values[knob] = effect->knob[knob].def;
  }
}

/* The knob vector a segment runs with: its own value with the others carried
 * over from the segment before, or every knob at its default for H35K_ALL. */
static inline void h35k_effect_values(const h35k_effect *effect, const h35k_segment *segment,
                                      int32_t *values) {
  if (segment->knob == H35K_ALL) {
    h35k_effect_defaults(effect, values);
  } else {
    values[segment->knob] = segment->value;
  }
}

#define H35K_EFFECT_DECLARE(name) extern const h35k_effect h35k_effect_##name;
H35K_EFFECTS(H35K_EFFECT_DECLARE)
#undef H35K_EFFECT_DECLARE

#endif /* H35K_EFFECT_H */
