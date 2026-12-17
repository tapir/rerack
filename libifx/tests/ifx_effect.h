/* One effect described once: its knob table and the native adapter the checker
 * drives. The recorder reads the same table through the firmware, so the two
 * sides cannot drift. */
#ifndef IFX_EFFECT_H
#define IFX_EFFECT_H

#include "ifx.h"
#include "ifx_effects.h"
#include "ifx_process.h"

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define IFX_EFFECT_SEGMENT 4096u
/* Frames a delay-time knob's maximum segment holds: the 2-Tap line's 1,500 ms. */
#define IFX_EFFECT_HOLD 60000u
#define IFX_EFFECT_SETTLE 8192u

typedef struct {
  const char *name;    /* as the firmware's name table prints it */
  int min;
  int max;
  int def;
  uint32_t max_frames; /* frames its max segment holds; 0 for IFX_EFFECT_SEGMENT */
  int active;          /* the value the active walk uses */
  int mode;            /* 1 for a mode knob: every value gets its own active walk */
  int param;           /* the MCU parameter index the firmware edits */
} ifx_effect_knob;

typedef struct {
  int knob;
  int value;
  uint32_t frames;
} ifx_effect_extra;

typedef struct {
  const char *name; /* fixture stem */
  unsigned knobs;
  const ifx_effect_knob *knob;
  const ifx_effect_extra *extra; /* turns after the generated script */
  unsigned extras;
  uint32_t setup_words; /* coefficient words per setup record */
  int (*setup)(const int32_t *values, int32_t *words);
  int (*rejects)(void);
  void *(*open)(const int32_t *values);
  int (*set_knob)(void *instance, unsigned knob, int value);
  /* The library's own knobs: analog_direct 0 and output_level 100 in every fixture run. */
  int (*set_analog)(void *instance, int analog_direct, int output_level);
  void (*split)(void *instance, const int32_t *in, int32_t *out_left, int32_t *out_right,
                size_t frames);
  void (*f32)(void *instance, const float *in_l, const float *in_r, float *out_left,
              float *out_right, size_t frames);
  void (*interleaved)(void *instance, const int32_t *in, int32_t *out, size_t frames);
  void (*frame)(void *instance, int32_t in, int32_t out[2]);
  void *(*clone)(const void *instance);
  void (*close)(void *instance);
  size_t size; /* the instance in bytes, as clone copies it */
  /* An effect with a modulation source also has its align call and the words the call sets:
   * `phases` the ones it sets exactly, and `scrub` zeroes all of them in the instance. A chorus
   * effect also has `sweeps`, the voices' sweep positions behind their write pointer in 2^-24
   * words modulo `*ring`, which align sets to within half a word; its phases are then each
   * voice's two LFO words. */
  void (*align)(void *instance, double seconds);
  unsigned (*phases)(const void *instance, int32_t *words);
  unsigned (*sweeps)(const void *instance, int64_t *positions, int64_t *ring);
  void (*scrub)(void *instance);
} ifx_effect;

#define IFX_EFFECT_PHASES_MAX 64u

#define IFX_EFFECT_POISON 0xA5
#define IFX_EFFECT_EXTRA_MAX 32u

#define IFX_EFFECT_DEFINE(fixture, module, knob_table, raw, extra_table, extra_count)              \
  IFX_EFFECT_ADAPTER_(fixture, module, knob_table, raw)                                            \
  IFX_EFFECT_OBJECT_(fixture, module, knob_table, extra_table, extra_count, NULL, NULL, NULL, NULL)

/* An effect with a modulation source: `phases_fn(const ifx_<module>_state *, int32_t *words)`
 * writes the words align sets exactly, with each read pointer relative to its write pointer, and
 * returns their count; `scrub_fn(ifx_<module>_state *)` zeroes every word align sets as the state
 * holds it. */
#define IFX_EFFECT_DEFINE_ALIGN(fixture, module, knob_table, raw, extra_table, extra_count,        \
                                phases_fn, scrub_fn)                                               \
  IFX_EFFECT_ADAPTER_(fixture, module, knob_table, raw)                                            \
  IFX_EFFECT_ALIGN_(fixture, module, phases_fn, scrub_fn)                                          \
  IFX_EFFECT_OBJECT_(fixture, module, knob_table, extra_table, extra_count, fixture##_align,       \
                     fixture##_phases, NULL, fixture##_scrub)

/* The same for an effect whose sweeps align sets approximately: `sweeps_fn(const
 * ifx_<module>_state *, int64_t *positions, int64_t *ring)`. */
#define IFX_EFFECT_DEFINE_ALIGN_SWEEPS(fixture, module, knob_table, raw, extra_table, extra_count, \
                                       phases_fn, sweeps_fn, scrub_fn)                             \
  IFX_EFFECT_ADAPTER_(fixture, module, knob_table, raw)                                            \
  IFX_EFFECT_ALIGN_(fixture, module, phases_fn, scrub_fn)                                          \
  static unsigned fixture##_sweeps(const void *instance, int64_t *positions, int64_t *ring) {      \
    const fixture##_native *self = instance;                                                       \
    return sweeps_fn(&self->state, positions, ring);                                               \
  }                                                                                                \
                                                                                                   \
  IFX_EFFECT_OBJECT_(fixture, module, knob_table, extra_table, extra_count, fixture##_align,       \
                     fixture##_phases, fixture##_sweeps, fixture##_scrub)

#define IFX_EFFECT_ALIGN_(fixture, module, phases_fn, scrub_fn)                                    \
  static void fixture##_align(void *instance, double seconds) {                                    \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_align(&self->state, &self->config, seconds);                                    \
  }                                                                                                \
                                                                                                   \
  static unsigned fixture##_phases(const void *instance, int32_t *words) {                         \
    const fixture##_native *self = instance;                                                       \
    return phases_fn(&self->state, words);                                                         \
  }                                                                                                \
                                                                                                   \
  static void fixture##_scrub(void *instance) {                                                    \
    fixture##_native *self = instance;                                                             \
    scrub_fn(&self->state);                                                                        \
  }

#define IFX_EFFECT_ADAPTER_(fixture, module, knob_table, raw)                                      \
  typedef struct {                                                                                 \
    ifx_##module##_config config;                                                                  \
    ifx_##module##_state state;                                                                    \
    int32_t values[sizeof(knob_table) / sizeof(knob_table)[0]];                                    \
    int analog_direct;                                                                             \
    int output_level;                                                                              \
  } fixture##_native;                                                                              \
                                                                                                   \
  static int fixture##_config(const int32_t *values, int analog_direct, int output_level,          \
                              ifx_##module##_config *config) {                                     \
    ifx_##module##_setup_raw raw_values;                                                           \
    raw(values, &raw_values);                                                                      \
    raw_values.analog_direct = analog_direct;                                                      \
    raw_values.output_level = output_level;                                                        \
    return ifx_##module##_setup_config(&raw_values, config);                                       \
  }                                                                                                \
                                                                                                   \
  static int fixture##_setup(const int32_t *values, int32_t *setup_words) {                        \
    ifx_##module##_config config;                                                                  \
    memset(&config, IFX_EFFECT_POISON, sizeof config);                                             \
    if (fixture##_config(values, 0, 100, &config) != 0) {                                          \
      return -1;                                                                                   \
    }                                                                                              \
    memcpy(setup_words, config.coef, sizeof config.coef);                                          \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static int fixture##_rejects(void) {                                                             \
    int32_t values[sizeof(knob_table) / sizeof(knob_table)[0]] = {0};                              \
    for (size_t knob = 0; knob < sizeof(knob_table) / sizeof(knob_table)[0]; knob++) {             \
      values[knob] = (knob_table)[knob].def;                                                       \
    }                                                                                              \
    ifx_##module##_setup_raw raw_values;                                                           \
    ifx_##module##_config config;                                                                  \
    raw(values, &raw_values);                                                                      \
    return ifx_##module##_setup_config(NULL, &config) == -1 &&                                     \
                   ifx_##module##_setup_config(&raw_values, NULL) == -1                            \
               ? 0                                                                                 \
               : -1;                                                                               \
  }                                                                                                \
                                                                                                   \
  static void *fixture##_open(const int32_t *values) {                                             \
    fixture##_native *self = malloc(sizeof *self);                                                 \
    if (self == NULL) {                                                                            \
      return NULL;                                                                                 \
    }                                                                                              \
    memset(self, IFX_EFFECT_POISON, sizeof *self);                                                 \
    memcpy(self->values, values, sizeof self->values);                                             \
    self->analog_direct = 0;                                                                       \
    self->output_level = 100;                                                                      \
    if (fixture##_config(self->values, self->analog_direct, self->output_level, &self->config) !=  \
        0) {                                                                                       \
      free(self);                                                                                  \
      return NULL;                                                                                 \
    }                                                                                              \
    ifx_##module##_state_init(&self->state, &self->config);                                        \
    return self;                                                                                   \
  }                                                                                                \
                                                                                                   \
  static int fixture##_set_knob(void *instance, unsigned knob, int value) {                        \
    fixture##_native *self = instance;                                                             \
    const int32_t previous = self->values[knob];                                                   \
    ifx_##module##_config config;                                                                  \
    self->values[knob] = (int32_t)value;                                                           \
    memset(&config, IFX_EFFECT_POISON, sizeof config);                                             \
    if (fixture##_config(self->values, self->analog_direct, self->output_level, &config) != 0) {   \
      self->values[knob] = previous;                                                               \
      return -1;                                                                                   \
    }                                                                                              \
    self->config = config;                                                                         \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static int fixture##_set_analog(void *instance, int analog_direct, int output_level) {           \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_config config;                                                                  \
    memset(&config, IFX_EFFECT_POISON, sizeof config);                                             \
    if (fixture##_config(self->values, analog_direct, output_level, &config) != 0) {               \
      return -1;                                                                                   \
    }                                                                                              \
    self->analog_direct = analog_direct;                                                           \
    self->output_level = output_level;                                                             \
    self->config = config;                                                                         \
    return 0;                                                                                      \
  }                                                                                                \
                                                                                                   \
  static void fixture##_split(void *instance, const int32_t *in, int32_t *out_left,                \
                              int32_t *out_right, size_t frames) {                                 \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_process_split(&self->state, &self->config, in, out_left, out_right, frames);    \
  }                                                                                                \
                                                                                                   \
  static void fixture##_f32(void *instance, const float *in_l, const float *in_r, float *out_left, \
                            float *out_right, size_t frames) {                                     \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_process_f32(&self->state, &self->config, in_l, in_r, out_left, out_right,       \
                               frames);                                                            \
  }                                                                                                \
                                                                                                   \
  static void fixture##_interleaved(void *instance, const int32_t *in, int32_t *out,               \
                                    size_t frames) {                                               \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_process_interleaved(&self->state, &self->config, in, out, frames);              \
  }                                                                                                \
                                                                                                   \
  static void fixture##_frame(void *instance, int32_t in, int32_t out[2]) {                        \
    fixture##_native *self = instance;                                                             \
    ifx_##module##_process_frame(&self->state, &self->config, in, out);                            \
  }                                                                                                \
                                                                                                   \
  static void *fixture##_clone(const void *instance) {                                             \
    fixture##_native *self = malloc(sizeof *self);                                                 \
    if (self != NULL) {                                                                            \
      memcpy(self, instance, sizeof *self);                                                        \
    }                                                                                              \
    return self;                                                                                   \
  }                                                                                                \
                                                                                                   \
  static void fixture##_close(void *instance) { free(instance); }

#define IFX_EFFECT_OBJECT_(fixture, module, knob_table, extra_table, extra_count, align_call,      \
                           phases_call, sweeps_call, scrub_call)                                   \
  _Static_assert((extra_count) <= IFX_EFFECT_EXTRA_MAX, "too many extra turns");                   \
  const ifx_effect ifx_effect_##fixture = {                                                        \
      .name = #fixture,                                                                            \
      .knobs = (unsigned)(sizeof(knob_table) / sizeof(knob_table)[0]),                             \
      .knob = (knob_table),                                                                        \
      .extra = (extra_table),                                                                      \
      .extras = (extra_count),                                                                     \
      .setup_words = (uint32_t)(sizeof(((ifx_##module##_config *)0)->coef) / sizeof(int32_t)),     \
      .setup = fixture##_setup,                                                                    \
      .rejects = fixture##_rejects,                                                                \
      .open = fixture##_open,                                                                      \
      .set_knob = fixture##_set_knob,                                                              \
      .set_analog = fixture##_set_analog,                                                          \
      .split = fixture##_split,                                                                    \
      .f32 = fixture##_f32,                                                                        \
      .interleaved = fixture##_interleaved,                                                        \
      .frame = fixture##_frame,                                                                    \
      .clone = fixture##_clone,                                                                    \
      .close = fixture##_close,                                                                    \
      .size = sizeof(fixture##_native),                                                            \
      .align = (align_call),                                                                       \
      .phases = (phases_call),                                                                     \
      .sweeps = (sweeps_call),                                                                     \
      .scrub = (scrub_call),                                                                       \
  };

#define IFX_EFFECT_FAST 64u
#define IFX_EFFECT_FAST_TURNS 10u
#define IFX_ALL (-1)

typedef struct {
  int knob;
  int value;
  uint32_t frames;
} ifx_segment;

#define IFX_EFFECT_SEGMENTS(knobs)                                                                 \
  (5u + (10u + 2u * IFX_EFFECT_FAST_TURNS) * (knobs) + 8u * (2u * (knobs) + 1u) +                  \
   IFX_EFFECT_EXTRA_MAX)

static inline int ifx_knob_clamp(const ifx_effect_knob *knob, int value) {
  return value < knob->min ? knob->min : value > knob->max ? knob->max : value;
}

static inline int ifx_knob_at(const ifx_effect_knob *knob, unsigned num, unsigned den) {
  const unsigned span = (unsigned)(knob->max - knob->min);
  return knob->min + (int)((span * num + den / 2u) / den);
}

static inline unsigned ifx_effect_segments(const ifx_effect *effect, ifx_segment *segment,
                                           unsigned cap) {
  if (cap < IFX_EFFECT_SEGMENTS(effect->knobs)) {
    return 0;
  }
  unsigned n = 0;
  segment[n++] = (ifx_segment){IFX_ALL, 0, IFX_EFFECT_SEGMENT};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    uint32_t longest = record->max_frames != 0u ? record->max_frames : IFX_EFFECT_SEGMENT;
    segment[n++] = (ifx_segment){(int)knob, record->min, IFX_EFFECT_SEGMENT};
    segment[n++] = (ifx_segment){(int)knob, ifx_knob_at(record, 1u, 3u), IFX_EFFECT_SEGMENT};
    segment[n++] = (ifx_segment){(int)knob, ifx_knob_at(record, 2u, 3u), IFX_EFFECT_SEGMENT};
    segment[n++] = (ifx_segment){(int)knob, record->max, longest};
    segment[n++] = (ifx_segment){(int)knob, record->def, IFX_EFFECT_SEGMENT};
  }
  segment[n++] = (ifx_segment){IFX_ALL, 0, IFX_EFFECT_SEGMENT};
  segment[n++] = (ifx_segment){IFX_ALL, 0, IFX_EFFECT_SEGMENT};
  for (unsigned step = effect->knobs; step > 0u; step--) {
    const unsigned knob = step - 1u;
    const ifx_effect_knob *record = &effect->knob[knob];
    segment[n++] = (ifx_segment){(int)knob, record->active, IFX_EFFECT_SEGMENT};
  }
  for (unsigned mode_knob = 0; mode_knob < effect->knobs; mode_knob++) {
    const ifx_effect_knob *mode_record = &effect->knob[mode_knob];
    if (mode_record->mode == 0) {
      continue;
    }
    for (int mode_value = mode_record->min; mode_value <= mode_record->max; mode_value++) {
      segment[n++] = (ifx_segment){(int)mode_knob, mode_value, IFX_EFFECT_SETTLE};
      for (unsigned knob = 0; knob < effect->knobs; knob++) {
        if (knob == mode_knob) {
          continue;
        }
        segment[n++] = (ifx_segment){(int)knob, effect->knob[knob].def, IFX_EFFECT_SEGMENT};
      }
      for (unsigned step = effect->knobs; step > 0u; step--) {
        const unsigned knob = step - 1u;
        if (knob == mode_knob) {
          continue;
        }
        segment[n++] = (ifx_segment){(int)knob, effect->knob[knob].active, IFX_EFFECT_SEGMENT};
      }
    }
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    uint32_t longest = record->max_frames != 0u ? record->max_frames : IFX_EFFECT_SEGMENT;
    segment[n++] = (ifx_segment){(int)knob, ifx_knob_at(record, 1u, 3u), IFX_EFFECT_SEGMENT};
    segment[n++] = (ifx_segment){(int)knob, record->max, longest};
    segment[n++] = (ifx_segment){(int)knob, record->active, IFX_EFFECT_SEGMENT};
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    const int active = record->active;
    const int fast[IFX_EFFECT_FAST_TURNS] = {active + 1,
                                             active + 2,
                                             active + 3,
                                             ifx_knob_at(record, 1u, 3u),
                                             ifx_knob_at(record, 2u, 3u),
                                             record->max,
                                             record->min,
                                             record->min + 1,
                                             record->min + 2,
                                             active};
    for (unsigned turn = 0; turn < IFX_EFFECT_FAST_TURNS; turn++) {
      segment[n++] = (ifx_segment){(int)knob, ifx_knob_clamp(record, fast[turn]), IFX_EFFECT_FAST};
    }
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    segment[n++] = (ifx_segment){(int)knob, record->def, IFX_EFFECT_FAST};
  }
  segment[n++] = (ifx_segment){IFX_ALL, 0, IFX_EFFECT_SEGMENT};
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    const int def = record->def;
    const int fast[IFX_EFFECT_FAST_TURNS] = {def + 1,
                                             def + 2,
                                             def + 3,
                                             ifx_knob_at(record, 1u, 3u),
                                             ifx_knob_at(record, 2u, 3u),
                                             record->max,
                                             record->min,
                                             record->min + 1,
                                             record->min + 2,
                                             def};
    for (unsigned turn = 0; turn < IFX_EFFECT_FAST_TURNS; turn++) {
      segment[n++] = (ifx_segment){(int)knob, ifx_knob_clamp(record, fast[turn]), IFX_EFFECT_FAST};
    }
  }
  segment[n++] = (ifx_segment){IFX_ALL, 0, IFX_EFFECT_SEGMENT};
  for (unsigned i = 0; i < effect->extras; i++) {
    const ifx_effect_extra *extra = &effect->extra[i];
    segment[n++] = (ifx_segment){extra->knob, extra->value, extra->frames};
  }
  for (unsigned i = 0; i < n; i++) {
    segment[i].frames += i % 4u;
  }
  return n;
}

static inline void ifx_effect_defaults(const ifx_effect *effect, int32_t *values) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    values[knob] = effect->knob[knob].def;
  }
}

static inline void ifx_effect_values(const ifx_effect *effect, const ifx_segment *segment,
                                     int32_t *values) {
  if (segment->knob == IFX_ALL) {
    ifx_effect_defaults(effect, values);
  } else {
    values[segment->knob] = segment->value;
  }
}

/* The chorus core's first `voices` voices: two LFO words each, then a sweep position each, its
 * index taken behind the pointer the filter ring's writes advance, since that distance is what
 * plays. $2000 is the ring's base in the library's layouts. */
static inline unsigned ifx_effect_chorus_phases(const ifx_chorus_core_state *chorus,
                                                unsigned voices, int32_t *words) {
  for (unsigned v = 0; v < voices; v++) {
    words[2u * v] = chorus->phase[v][2];
    words[2u * v + 1u] = chorus->phase[v][3];
  }
  return 2u * voices;
}

static inline unsigned ifx_effect_chorus_sweeps(const ifx_chorus_core_state *chorus,
                                                uint32_t pointer, unsigned voices, uint32_t ring_m,
                                                int64_t *positions, int64_t *ring) {
  for (unsigned v = 0; v < voices; v++) {
    const uint32_t index = ((uint32_t)chorus->phase[v][0] - (pointer - 0x2000u)) & ring_m;
    positions[v] = (int64_t)(((uint64_t)index << 24) | ((uint32_t)chorus->phase[v][1] & 0xFFFFFFu));
  }
  *ring = ((int64_t)ring_m + 1) << 24;
  return voices;
}

static inline void ifx_effect_chorus_scrub(ifx_chorus_core_state *chorus, unsigned voices) {
  memset(chorus->phase, 0, voices * sizeof chorus->phase[0]);
}

/* The pitch core's first `voices` voices, five words each: both grains' integer words taken
 * behind the pointer like a chorus sweep's, their fractions, then the crossfade gain. */
static inline unsigned ifx_effect_pitch_phases(const ifx_pitch_core_state *pitch, unsigned voices,
                                               uint32_t ring_m, int32_t *words) {
  const uint32_t pointer = pitch->filter2_write - 0x2000u;
  for (unsigned v = 0; v < voices; v++) {
    const int32_t *const voice = pitch->voice[v];
    words[5u * v] = (int32_t)(((uint32_t)voice[0] - pointer) & ring_m);
    words[5u * v + 1u] = voice[1];
    words[5u * v + 2u] = (int32_t)(((uint32_t)voice[3] - pointer) & ring_m);
    words[5u * v + 3u] = voice[4];
    words[5u * v + 4u] = voice[6];
  }
  return 5u * voices;
}

static inline void ifx_effect_pitch_scrub(ifx_pitch_core_state *pitch, unsigned voices) {
  for (unsigned v = 0; v < voices; v++) {
    int32_t *const voice = pitch->voice[v];
    voice[0] = voice[1] = voice[3] = voice[4] = voice[6] = 0;
  }
}

#define IFX_EFFECT_DECLARE(name) extern const ifx_effect ifx_effect_##name;
IFX_EFFECTS(IFX_EFFECT_DECLARE)
#undef IFX_EFFECT_DECLARE

#endif /* IFX_EFFECT_H */
