/* Fixture recorder: h35k_record <name> <path>, or --list. The emulator is linked
 * in; the fixtures are the firmware's answers, never this library's. */
#include "h35k_effect.h"
#include "h35k_firmware.h"
#include "h35k_fixture.h"
#include "h35k_signal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const h35k_firmware_ops *const k_firmware[] = {
#define H35K_FIRMWARE_ENTRY(name) &h35k_firmware_##name,
    H35K_EFFECTS(H35K_FIRMWARE_ENTRY)
#undef H35K_FIRMWARE_ENTRY
};

#define FIRMWARE_COUNT (sizeof k_firmware / sizeof k_firmware[0])
#define RECORD_MAX_KNOBS 96u
#define RECORD_MAX_FACTORY 256u

static int vector_present(const int32_t *vectors, unsigned count, unsigned knobs,
                          const int32_t *candidate) {
  for (unsigned vector = 0; vector < count; vector++) {
    unsigned knob = 0;
    while (knob < knobs && vectors[vector * knobs + knob] == candidate[knob]) {
      knob++;
    }
    if (knob == knobs) {
      return 1;
    }
  }
  return 0;
}

/* Each knob on its own, the others at default: every position when the knob has
 * 32 or fewer, else 32 spread evenly plus the default. Then four multi-knob
 * presets - every knob active at 33 %, at 66 %, at its minimum and at its
 * maximum - each built one knob at a time and each stepped through its six
 * points. */
static unsigned setup_vectors(const h35k_effect *effect, int32_t *vectors, unsigned cap) {
  unsigned knobs = effect->knobs;
  if (knobs == 0u || knobs > RECORD_MAX_KNOBS) {
    return 0;
  }
  int32_t candidate[RECORD_MAX_KNOBS] = {0};
  int32_t target[RECORD_MAX_KNOBS] = {0};
  for (unsigned knob = 0; knob < knobs; knob++) {
    candidate[knob] = effect->knob[knob].def;
  }
  for (unsigned knob = 0; knob < knobs; knob++) {
    vectors[knob] = candidate[knob];
  }
  unsigned count = 1;

  for (unsigned knob = 0; knob < knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    int span = h35k_knob_top(record) - record->min;
    unsigned positions = span + 1 <= 32 ? (unsigned)(span + 1) : 32u;
    for (unsigned i = 0; i < positions && count < cap; i++) {
      int value;
      if (span + 1 <= 32) {
        value = record->min + (int)i;
      } else {
        value = record->min + (int)((i * (unsigned)span + 15u) / 31u);
      }
      candidate[knob] = h35k_knob_snap(record, value);
      if (!vector_present(vectors, count, knobs, candidate)) {
        memcpy(vectors + count * knobs, candidate, knobs * sizeof *candidate);
        count++;
      }
    }
    candidate[knob] = record->def;
    if (count < cap && !vector_present(vectors, count, knobs, candidate)) {
      memcpy(vectors + count * knobs, candidate, knobs * sizeof *candidate);
      count++;
    }
  }

  for (unsigned preset = 0; preset < 4u; preset++) {
    for (unsigned knob = 0; knob < knobs; knob++) {
      const h35k_knob *record = &effect->knob[knob];
      if (preset == 0u) {
        target[knob] = h35k_knob_active(record, 1u, 3u);
      } else if (preset == 1u) {
        target[knob] = h35k_knob_active(record, 2u, 3u);
      } else if (preset == 2u) {
        target[knob] = record->min;
      } else {
        target[knob] = h35k_knob_top(record);
      }
    }
    for (unsigned step = knobs; step > 0u; step--) {
      const unsigned knob = step - 1u;
      candidate[knob] = target[knob];
      if (count < cap && !vector_present(vectors, count, knobs, candidate)) {
        memcpy(vectors + count * knobs, candidate, knobs * sizeof *candidate);
        count++;
      }
    }
    for (unsigned knob = 0; knob < knobs; knob++) {
      const h35k_knob *record = &effect->knob[knob];
      const int points[6] = {record->min,
                             h35k_knob_at(record, 1u, 3u),
                             h35k_knob_at(record, 2u, 3u),
                             h35k_knob_top(record),
                             record->def,
                             target[knob]};
      for (unsigned point = 0; point < 6u; point++) {
        candidate[knob] = points[point];
        if (count < cap && !vector_present(vectors, count, knobs, candidate)) {
          memcpy(vectors + count * knobs, candidate, knobs * sizeof *candidate);
          count++;
        }
      }
      candidate[knob] = target[knob];
    }
  }
  return count;
}

/* Where each converter's conversions stand: the last one's absolute time in
 * eighths of a DSP cycle, the step the last timing record gave, and the count. */
typedef struct {
  int64_t last[2];
  int64_t step[2];
  uint32_t count[2];
} record_timing;

/* One frame's conversions: their words, and a timing record wherever a
 * converter's step changes. Conversions arrive in time order, left first. */
static int record_conversions(h35k_fixture_writer *writer, record_timing *timing,
                              unsigned long frame, const h35k_da_conversion *conversions,
                              size_t count, unsigned char *record) {
  int64_t previous = -1;
  for (size_t i = 0; i < count; i++) {
    const unsigned channel = conversions[i].channel;
    const int64_t at = (int64_t)frame * 832 + conversions[i].eighth;
    const int64_t order = at * 2 + (int64_t)channel;
    if (channel > 1u || conversions[i].eighth >= 832u || order <= previous) {
      fprintf(stderr, "frame %lu: conversion %zu out of order\n", frame, i);
      return -1;
    }
    previous = order;
    const int64_t step = timing->count[channel] == 0u ? at : at - timing->last[channel];
    if (timing->count[channel] == 0u || step != timing->step[channel]) {
      h35k_fixture_put_da_timing(record, channel, timing->count[channel], (uint32_t)step);
      if (h35k_fixture_writer_add(writer, H35K_FIX_DA_TIMING, H35K_FIX_DA_TIMING_SIZE, record) !=
          0) {
        return -1;
      }
      timing->step[channel] = step;
    }
    timing->last[channel] = at;
    timing->count[channel]++;
    const int16_t word = conversions[i].word;
    h35k_fixture_put_i16(record, 1u, &word);
    if (h35k_fixture_writer_add(writer, H35K_FIX_DA_WORD, H35K_FIX_DA_WORD_SIZE, record) != 0) {
      return -1;
    }
  }
  return 0;
}

static int record_effect(const h35k_firmware_ops *ops, const char *path) {
  const h35k_effect *effect = ops->effect;
  const unsigned knobs = effect->knobs;
  unsigned setup_count = 0;
  unsigned segments = 0;
  unsigned long frames = 0;
  unsigned char *record = NULL;
  int16_t *setup_words = NULL;
  int32_t *values = NULL;
  int32_t *vectors = NULL;
  h35k_segment *segment = NULL;
  h35k_fixture_writer writer;
  int writer_open = 0;
  void *firmware = ops->open();
  if (firmware == NULL) {
    return -1;
  }

  int32_t defaults[RECORD_MAX_KNOBS];
  if (knobs > RECORD_MAX_KNOBS) {
    fprintf(stderr, "%s: %u knobs, at most %u\n", effect->name, knobs, RECORD_MAX_KNOBS);
    goto fail;
  }
  if (ops->defaults(firmware, defaults) != 0) {
    fprintf(stderr, "%s: cannot read the firmware's default knobs\n", effect->name);
    goto fail;
  }
  for (unsigned knob = 0; knob < knobs; knob++) {
    if (defaults[knob] != effect->knob[knob].def) {
      fprintf(stderr, "%s: knob %s default is %d in the firmware, %d in the table\n", effect->name,
              effect->knob[knob].name, (int)defaults[knob], effect->knob[knob].def);
      goto fail;
    }
  }

  const unsigned max_vectors = 1u + knobs * 64u + RECORD_MAX_FACTORY;
  const uint32_t setup_size = 4u * knobs + 2u * effect->setup_words;
  setup_words = malloc(effect->setup_words * sizeof *setup_words);
  values = malloc(knobs * sizeof *values);
  vectors = malloc(max_vectors * knobs * sizeof *vectors);
  record = malloc(4u * (knobs + effect->setup_words) + H35K_FIX_KNOBS_SIZE);
  segment = malloc(H35K_EFFECT_SEGMENTS(knobs) * sizeof *segment);
  if (setup_words == NULL || values == NULL || vectors == NULL || record == NULL ||
      segment == NULL) {
    goto fail;
  }
  if (h35k_fixture_writer_open(&writer, path) != 0) {
    goto fail;
  }
  writer_open = 1;

  for (unsigned knob = 0; knob < knobs; knob++) {
    h35k_fixture_knob entry;
    memset(&entry, 0, sizeof entry);
    size_t length = strlen(effect->knob[knob].name);
    if (length >= sizeof entry.name) {
      fprintf(stderr, "%s: knob name %s is too long\n", effect->name, effect->knob[knob].name);
      goto fail;
    }
    memcpy(entry.name, effect->knob[knob].name, length + 1u);
    entry.min = effect->knob[knob].min;
    entry.max = effect->knob[knob].max;
    entry.def = effect->knob[knob].def;
    unsigned char bytes[H35K_FIX_KNOBS_SIZE];
    h35k_fixture_put_knob(bytes, &entry);
    if (h35k_fixture_writer_add(&writer, H35K_FIX_KNOBS, sizeof bytes, bytes) != 0) {
      goto fail;
    }
  }

  unsigned count = setup_vectors(effect, vectors, max_vectors);
  fprintf(stderr, "vectors %u\n", count);
  if (count == 0u) {
    goto fail;
  }
  for (unsigned knob = 0; knob < knobs; knob++) {
    values[knob] = effect->knob[knob].def;
  }
  for (unsigned vector = 0; vector < count; vector++) {
    if (vector % 20u == 0u)
      fprintf(stderr, "vector %u\n", vector);
    const int32_t *want = vectors + (size_t)vector * knobs;
    if (ops->restart == NULL || ops->restart(firmware) != 0 ||
        ops->defaults(firmware, values) != 0) {
      fprintf(stderr, "vector %u restart fail\n", vector);
      goto fail;
    }
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (want[knob] != values[knob]) {
        if (ops->set_knob(firmware, knob, (int)want[knob]) != 0) {
          fprintf(stderr, "vector %u set %u=%d fail\n", vector, knob, (int)want[knob]);
          goto fail;
        }
        values[knob] = want[knob];
      }
    }
    if (ops->words(firmware, setup_words) != 0) {
      fprintf(stderr, "words fail vector %u\n", vector);
      goto fail;
    }
    h35k_fixture_put_setup(record, knobs, want, effect->setup_words, setup_words);
    if (h35k_fixture_writer_add(&writer, H35K_FIX_SETUP, setup_size, record) != 0) {
      fprintf(stderr, "writer fail size %u\n", setup_size);
      goto fail;
    }
    setup_count++;
  }

  int factory_programs[RECORD_MAX_FACTORY];
  unsigned factory_count =
      ops->factory != NULL ? ops->factory(firmware, factory_programs, RECORD_MAX_FACTORY) : 0u;
  if (factory_count > RECORD_MAX_FACTORY) {
    fprintf(stderr, "%u factory programs, more than %u\n", factory_count, RECORD_MAX_FACTORY);
    goto fail;
  }
  for (unsigned factory = 0; factory < factory_count; factory++) {
    int32_t factory_values[RECORD_MAX_KNOBS];
    if (ops->load_program == NULL ||
        ops->load_program(firmware, factory_programs[factory], factory_values) != 0) {
      fprintf(stderr, "factory program %d failed\n", factory_programs[factory]);
      goto fail;
    }
    if (vector_present(vectors, count, knobs, factory_values)) {
      continue;
    }
    int32_t current[RECORD_MAX_KNOBS];
    if (ops->defaults(firmware, current) != 0) {
      goto fail;
    }
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (factory_values[knob] != current[knob] &&
          ops->set_knob(firmware, knob, (int)factory_values[knob]) != 0) {
        fprintf(stderr, "factory %d set %u=%d failed\n", factory_programs[factory], knob,
                (int)factory_values[knob]);
        goto fail;
      }
    }
    if (ops->words(firmware, setup_words) != 0) {
      fprintf(stderr, "words fail factory %d\n", factory_programs[factory]);
      goto fail;
    }
    h35k_fixture_put_setup(record, knobs, factory_values, effect->setup_words, setup_words);
    if (h35k_fixture_writer_add(&writer, H35K_FIX_SETUP, setup_size, record) != 0) {
      goto fail;
    }
    setup_count++;
  }

  fprintf(stderr, "setup done, reopening\n");
  ops->close(firmware);
  firmware = ops->open();
  if (firmware == NULL) {
    fprintf(stderr, "reopen failed\n");
    goto fail;
  }
  fprintf(stderr, "audio start\n");
  int32_t *current = vectors;
  for (unsigned knob = 0; knob < knobs; knob++) {
    current[knob] = effect->knob[knob].def;
    values[knob] = effect->knob[knob].def;
  }
  segments = h35k_effect_segments(effect, segment, H35K_EFFECT_SEGMENTS(knobs));
  if (segments == 0u) {
    goto fail;
  }
  h35k_signal signal;
  h35k_signal_init(&signal);
  record_timing timing;
  memset(&timing, 0, sizeof timing);
  for (unsigned index = 0; index < segments; index++) {
    h35k_effect_values(effect, &segment[index], values);
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (values[knob] != current[knob]) {
        if (ops->set_knob(firmware, knob, (int)values[knob]) != 0) {
          goto fail;
        }
        current[knob] = values[knob];
      }
    }
    h35k_fixture_put_segment(record, knobs, values, segment[index].frames);
    if (h35k_fixture_writer_add(&writer, H35K_FIX_SEGMENT, 4u * (knobs + 1u), record) != 0) {
      goto fail;
    }
    if (ops->conversions != NULL) {
      int16_t wet[2];
      int16_t dry[2];
      if (ops->mix(firmware, wet, dry) != 0) {
        goto fail;
      }
      h35k_fixture_put_da_mix(record, wet, dry);
      if (h35k_fixture_writer_add(&writer, H35K_FIX_DA_MIX, H35K_FIX_DA_MIX_SIZE, record) != 0) {
        goto fail;
      }
    }
    for (uint32_t frame = 0; frame < segment[index].frames; frame++) {
      int16_t left = 0;
      int16_t right = 0;
      int16_t out_left = 0;
      int16_t out_right = 0;
      h35k_signal_next(&signal, &left, &right);
      if (ops->conversions != NULL) {
        h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS];
        size_t converted = 0;
        if (ops->conversions(firmware, left, right, conversions, H35K_DA_MAX_CONVERSIONS,
                             &converted) != 0 ||
            record_conversions(&writer, &timing, frames + frame, conversions, converted, record) !=
                0) {
          fprintf(stderr, "%s: audio frame %lu has no conversions\n", effect->name, frames + frame);
          goto fail;
        }
        continue;
      }
      if (ops->frame(firmware, left, right, &out_left, &out_right) != 0) {
        fprintf(stderr, "%s: audio frame %lu never reached the stop\n", effect->name,
                frames + frame);
        goto fail;
      }
      h35k_fixture_put_output(record, out_left, out_right);
      if (h35k_fixture_writer_add(&writer, H35K_FIX_OUTPUT, H35K_FIX_OUTPUT_SIZE, record) != 0) {
        goto fail;
      }
    }
    frames += segment[index].frames;
  }

  if (h35k_fixture_writer_close(&writer) != 0) {
    fprintf(stderr, "%s: cannot write %s\n", effect->name, path);
    goto fail;
  }
  printf("%-15s recorded %u settings, %u segments, %lu frames to %s\n", effect->name, setup_count,
         segments, frames, path);
  free(values);
  free(vectors);
  free(record);
  free(setup_words);
  free(segment);
  ops->close(firmware);
  return 0;

fail:
  if (writer_open != 0) {
    h35k_fixture_writer_abort(&writer);
  }
  free(values);
  free(vectors);
  free(record);
  free(setup_words);
  free(segment);
  if (firmware != NULL) {
    ops->close(firmware);
  }
  return -1;
}

static int record_one(const char *name, const char *path) {
  for (size_t i = 0; i < FIRMWARE_COUNT; i++) {
    if (strcmp(name, k_firmware[i]->effect->name) == 0) {
      return record_effect(k_firmware[i], path) == 0 ? 0 : 1;
    }
  }
  fprintf(stderr, "nothing recordable is called %s\n", name);
  return 2;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--list") == 0) {
    for (size_t i = 0; i < FIRMWARE_COUNT; i++) {
      puts(k_firmware[i]->effect->name);
    }
    return 0;
  }
  if (argc == 3) {
    return record_one(argv[1], argv[2]);
  }
  fprintf(stderr, "usage: %s --list | <name> <path>\n", argv[0]);
  return 2;
}
