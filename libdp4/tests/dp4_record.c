/* Fixture recorder CLI: dp4_record <name> <path>, where <name> is an effect, or
 * --list. The firmware adapters dp4_effects.h lists are linked in; nothing else
 * here knows about the emulator. */
#include "dp4_record.h"

#include "dp4_fixture.h"
#include "dp4_signal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const dp4_firmware_ops *const k_firmware[] = {
#define DP4_FIRMWARE_ENTRY(name) &dp4_firmware_##name,
    DP4_EFFECTS(DP4_FIRMWARE_ENTRY)
#undef DP4_FIRMWARE_ENTRY
};

#define FIRMWARE_COUNT (sizeof k_firmware / sizeof k_firmware[0])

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

/* Each knob on its own, the others at default: every position when the knob has 32
 * or fewer, else 32 spread evenly plus the default. Then four multi-knob presets -
 * every knob at 33 %, at 66 %, at its minimum and at its maximum - each built one
 * knob at a time and each stepped through its six points. */
static unsigned setup_vectors(const dp4_effect *effect, int32_t *vectors, unsigned cap) {
  unsigned knobs = effect->knobs;
  int32_t *candidate = malloc(knobs * sizeof *candidate);
  int32_t *target = malloc(knobs * sizeof *target);
  if (candidate == NULL || target == NULL) {
    free(candidate);
    free(target);
    return 0;
  }
  dp4_effect_defaults(effect, candidate);
  memcpy(vectors, candidate, knobs * sizeof *candidate);
  unsigned count = 1;

  for (unsigned knob = 0; knob < knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    int span = record->max - record->min;
    unsigned positions = span + 1 <= 32 ? (unsigned)(span + 1) : 32u;
    for (unsigned i = 0; i < positions && count < cap; i++) {
      int value;
      if (span + 1 <= 32) {
        value = record->min + (int)i;
      } else {
        value = record->min + (int)((i * (unsigned)span + 15u) / 31u);
      }
      candidate[knob] = value;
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
      const dp4_knob *record = &effect->knob[knob];
      if (preset == 0u) {
        target[knob] = dp4_knob_at(record, 1u, 3u);
      } else if (preset == 1u) {
        target[knob] = dp4_knob_at(record, 2u, 3u);
      } else if (preset == 2u) {
        target[knob] = record->min;
      } else {
        target[knob] = record->max;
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
      const dp4_knob *record = &effect->knob[knob];
      const int points[6] = {record->min,
                             dp4_knob_at(record, 1u, 3u),
                             dp4_knob_at(record, 2u, 3u),
                             record->max,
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
  free(candidate);
  free(target);
  return count;
}

int dp4_record_effect(const dp4_firmware_ops *ops, const char *path) {
  const dp4_effect *effect = ops->effect;
  if (effect == NULL) {
    fprintf(stderr, "dp4: the firmware adapter names no effect\n");
    return -1;
  }
  const char *broken = dp4_effect_check(effect);
  if (broken != NULL) {
    fprintf(stderr, "dp4: %s describes itself badly: %s\n", effect->name, broken);
    return -1;
  }
  unsigned knobs = effect->knobs;
  unsigned words = effect->word_count;
  unsigned setup_count = 0;
  unsigned segments = 0;
  unsigned long frames = 0;
  unsigned char *record = NULL;
  int32_t *values = NULL;
  int32_t *vectors = NULL;
  dp4_segment *segment = NULL;
  dp4_fixture_writer writer;
  int writer_open = 0;
  dp4_firmware *firmware = ops->open();
  if (firmware == NULL) {
    return -1;
  }

  unsigned max_vectors = 1u + knobs * 64u;
  values = malloc((knobs + words) * sizeof *values);
  vectors = malloc(max_vectors * knobs * sizeof *vectors);
  record = malloc(4u * (knobs + words));
  segment = malloc((DP4_EFFECT_SEGMENTS(knobs)) * sizeof *segment);
  if (values == NULL || vectors == NULL || record == NULL || segment == NULL) {
    goto fail;
  }

  if (dp4_fixture_writer_open(&writer, path) != 0) {
    goto fail;
  }
  writer_open = 1;

  for (unsigned knob = 0; knob < knobs; knob++) {
    dp4_fixture_knob entry;
    memset(&entry, 0, sizeof entry);
    size_t length = strlen(effect->knob[knob].name);
    memcpy(entry.name, effect->knob[knob].name, length + 1u);
    entry.min = effect->knob[knob].min;
    entry.max = effect->knob[knob].max;
    entry.def = effect->knob[knob].def;
    unsigned char bytes[DP4_FIX_KNOBS_SIZE];
    dp4_fixture_put_knob(bytes, &entry);
    if (dp4_fixture_writer_add(&writer, DP4_FIX_KNOBS, sizeof bytes, bytes) != 0) {
      goto fail;
    }
  }

  /* The instance is at the defaults, so the first vector turns nothing. */
  unsigned count = setup_vectors(effect, vectors, max_vectors);
  if (count == 0u) {
    goto fail;
  }
  for (unsigned knob = 0; knob < knobs; knob++) {
    values[knob] = effect->knob[knob].def;
  }
  for (unsigned vector = 0; vector < count; vector++) {
    const int32_t *want = vectors + (size_t)vector * knobs;
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (want[knob] == values[knob]) {
        continue;
      }
      if (ops->set_knob(firmware, knob, (int)want[knob]) != 0) {
        goto fail;
      }
      values[knob] = want[knob];
    }
    dp4_fixture_put_i32(record, knobs, want);
    if (ops->words(firmware, values + knobs) != 0) {
      goto fail;
    }
    dp4_fixture_put_i32(record + 4u * knobs, words, values + knobs);
    if (dp4_fixture_writer_add(&writer, DP4_FIX_SETUP, 4u * (knobs + words), record) != 0) {
      goto fail;
    }
    setup_count++;
  }

  ops->close(firmware);
  firmware = ops->open();
  if (firmware == NULL) {
    goto fail;
  }
  int32_t *current = vectors; /* the setup vectors are done with */
  for (unsigned knob = 0; knob < knobs; knob++) {
    current[knob] = effect->knob[knob].def;
    values[knob] = effect->knob[knob].def;
  }
  segments = dp4_effect_segments(effect, segment, DP4_EFFECT_SEGMENTS(knobs));
  if (segments == 0u) {
    goto fail;
  }
  dp4_signal signal;
  if (dp4_signal_init(&signal, DP4_EFFECT_RATE) != 0) {
    goto fail;
  }
  for (unsigned index = 0; index < segments; index++) {
    dp4_effect_values(effect, &segment[index], values);
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (values[knob] == current[knob]) {
        continue;
      }
      if (ops->set_knob(firmware, knob, (int)values[knob]) != 0) {
        goto fail;
      }
      current[knob] = values[knob];
    }
    dp4_fixture_put_segment(record, knobs, values, segment[index].frames);
    if (dp4_fixture_writer_add(&writer, DP4_FIX_SEGMENT, 4u * (knobs + 1u), record) != 0) {
      goto fail;
    }
    for (uint32_t frame = 0; frame < segment[index].frames; frame++) {
      int32_t left = 0;
      int32_t right = 0;
      int32_t out_left = 0;
      int32_t out_right = 0;
      dp4_signal_next(&signal, &left, &right);
      if (ops->frame(firmware, left, right, &out_left, &out_right) != 0) {
        fprintf(stderr, "%s: audio frame %lu never reached the stop\n", effect->name,
                frames + frame);
        goto fail;
      }
      dp4_fixture_put_output(record, out_left, out_right);
      if (dp4_fixture_writer_add(&writer, DP4_FIX_OUTPUT, DP4_FIX_OUTPUT_SIZE, record) != 0) {
        goto fail;
      }
    }
    frames += segment[index].frames;
  }

  if (dp4_fixture_writer_close(&writer) != 0) {
    fprintf(stderr, "%s: cannot write %s\n", effect->name, path);
    goto fail;
  }
  printf("%-15s recorded %u settings, %u segments, %lu frames to %s\n", effect->name, setup_count,
         segments, frames, path);
  free(values);
  free(vectors);
  free(record);
  free(segment);
  ops->close(firmware);
  return 0;

fail:
  if (writer_open != 0) {
    dp4_fixture_writer_abort(&writer);
  }
  free(values);
  free(vectors);
  free(record);
  free(segment);
  if (firmware != NULL) {
    ops->close(firmware);
  }
  return -1;
}

int main(int argc, char **argv) {
  if (argc == 2 && strcmp(argv[1], "--list") == 0) {
    for (size_t i = 0; i < FIRMWARE_COUNT; i++) {
      puts(k_firmware[i]->effect->name);
    }
    return 0;
  }
  if (argc != 3) {
    fprintf(stderr, "usage: %s <name> <path>\n       %s --list\n", argv[0], argv[0]);
    return 2;
  }
  for (size_t i = 0; i < FIRMWARE_COUNT; i++) {
    if (strcmp(argv[1], k_firmware[i]->effect->name) == 0) {
      return dp4_record_effect(k_firmware[i], argv[2]) == 0 ? 0 : 1;
    }
  }
  fprintf(stderr, "%s: nothing to record is called %s\n", argv[0], argv[1]);
  return 2;
}
