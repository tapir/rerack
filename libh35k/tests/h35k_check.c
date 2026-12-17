/* The checker: replays every fixture's firmware answers through the native
 * library, offline, and checks the host-facing additions the firmware has no
 * answer for. Prints one PASS or FAIL line per item, at most five detail lines
 * per item, and exits non-zero when anything failed. */
#include "h35k_convert.h"
#include "h35k_da.h"
#include "h35k_deglitch.h"
#include "h35k_effect.h"
#include "h35k_fixture.h"
#include "h35k_modfactory1_setup.h"
#include "h35k_modfactory2_setup.h"
#include "h35k_resample.h"
#include "h35k_signal.h"
#include "h35k_tms32010.h"
#include "h35k_windows.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_DIR "tests/fixtures"
#define DETAIL_MAX 5u
#define CHUNK_MAX 1024u

static unsigned item_failures;
static unsigned item_shown;

static void __attribute__((format(printf, 1, 2))) detail(const char *format, ...) {
  va_list args;
  if (item_shown >= DETAIL_MAX) {
    return;
  }
  item_shown++;
  fputs("     ", stdout);
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  putchar('\n');
}

static void failed(void) { item_failures++; }

/* --- the knob lists ------------------------------------------------------ */

/* A row of an H35K_X_SETUP_KNOBS list: the key its host knows it by, the label the
 * firmware prints, the inclusive window setup clamps it to and the factory preset. */
typedef struct {
  const char *key;
  const char *name;
  int min;
  int max;
  int def;
} list_knob;

typedef struct {
  const char *effect; /* the fixture stem */
  const list_knob *rows;
  unsigned count;
} knob_list;

#define KNOB_ROW(key, member, name, minimum, maximum, def) {#key, name, minimum, maximum, def},
#define KNOB_COUNT(table) (unsigned)(sizeof table / sizeof table[0])

static const list_knob k_banddelay_knobs[] = {H35K_BANDDELAY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_denseroom_knobs[] = {H35K_DENSEROOM_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_diatonicshift_knobs[] = {H35K_DIATONICSHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_dualdigiplex_knobs[] = {H35K_DUALDIGIPLEX_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_dualshift_knobs[] = {H35K_DUALSHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_layeredshift_knobs[] = {H35K_LAYEREDSHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_longdigiplex_knobs[] = {H35K_LONGDIGIPLEX_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_modfactory1_knobs[] = {H35K_MODFACTORY1_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_modfactory2_knobs[] = {H35K_MODFACTORY2_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_multishift_knobs[] = {H35K_MULTISHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_patchfactory_knobs[] = {H35K_PATCHFACTORY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_phaser_knobs[] = {H35K_PHASER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_reverbfactory_knobs[] = {H35K_REVERBFACTORY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_reverseshift_knobs[] = {H35K_REVERSESHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_stereoshift_knobs[] = {H35K_STEREOSHIFT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_stringmodeller_knobs[] = {H35K_STRINGMODELLER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_stutter_knobs[] = {H35K_STUTTER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_sweptcombs_knobs[] = {H35K_SWEPTCOMBS_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_sweptreverb_knobs[] = {H35K_SWEPTREVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_ultratap_knobs[] = {H35K_ULTRATAP_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_vocoder_knobs[] = {H35K_VOCODER_SETUP_KNOBS(KNOB_ROW)};

#undef KNOB_ROW

static const knob_list k_knob_lists[] = {
    {"banddelay", k_banddelay_knobs, KNOB_COUNT(k_banddelay_knobs)},
    {"denseroom", k_denseroom_knobs, KNOB_COUNT(k_denseroom_knobs)},
    {"diatonicshift", k_diatonicshift_knobs, KNOB_COUNT(k_diatonicshift_knobs)},
    {"dualdigiplex", k_dualdigiplex_knobs, KNOB_COUNT(k_dualdigiplex_knobs)},
    {"dualshift", k_dualshift_knobs, KNOB_COUNT(k_dualshift_knobs)},
    {"layeredshift", k_layeredshift_knobs, KNOB_COUNT(k_layeredshift_knobs)},
    {"longdigiplex", k_longdigiplex_knobs, KNOB_COUNT(k_longdigiplex_knobs)},
    {"modfactory1", k_modfactory1_knobs, KNOB_COUNT(k_modfactory1_knobs)},
    {"modfactory2", k_modfactory2_knobs, KNOB_COUNT(k_modfactory2_knobs)},
    {"multishift", k_multishift_knobs, KNOB_COUNT(k_multishift_knobs)},
    {"patchfactory", k_patchfactory_knobs, KNOB_COUNT(k_patchfactory_knobs)},
    {"phaser", k_phaser_knobs, KNOB_COUNT(k_phaser_knobs)},
    {"reverbfactory", k_reverbfactory_knobs, KNOB_COUNT(k_reverbfactory_knobs)},
    {"reverseshift", k_reverseshift_knobs, KNOB_COUNT(k_reverseshift_knobs)},
    {"stereoshift", k_stereoshift_knobs, KNOB_COUNT(k_stereoshift_knobs)},
    {"stringmodeller", k_stringmodeller_knobs, KNOB_COUNT(k_stringmodeller_knobs)},
    {"stutter", k_stutter_knobs, KNOB_COUNT(k_stutter_knobs)},
    {"sweptcombs", k_sweptcombs_knobs, KNOB_COUNT(k_sweptcombs_knobs)},
    {"sweptreverb", k_sweptreverb_knobs, KNOB_COUNT(k_sweptreverb_knobs)},
    {"ultratap", k_ultratap_knobs, KNOB_COUNT(k_ultratap_knobs)},
    {"vocoder", k_vocoder_knobs, KNOB_COUNT(k_vocoder_knobs)},
};

#undef KNOB_COUNT

static uint32_t next_random(uint32_t *state) {
  *state = *state * 1664525u + 1013904223u;
  return *state >> 8;
}

/* The knobs a setting moves from the defaults, for a failure message: up to the
 * first two, and how many more there are. */
static void segment_label(const h35k_effect *effect, const int32_t *values, char *buffer,
                          size_t bytes) {
  unsigned changed[2] = {0, 0};
  unsigned count = 0;
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    if (values[knob] != effect->knob[knob].def) {
      if (count < 2u) {
        changed[count] = knob;
      }
      count++;
    }
  }
  if (count == 0u) {
    snprintf(buffer, bytes, "defaults");
  } else if (count == 1u) {
    snprintf(buffer, bytes, "%.24s = %d", effect->knob[changed[0]].name, (int)values[changed[0]]);
  } else if (count == 2u) {
    snprintf(buffer, bytes, "%.20s = %d, %.20s = %d", effect->knob[changed[0]].name,
             (int)values[changed[0]], effect->knob[changed[1]].name, (int)values[changed[1]]);
  } else {
    snprintf(buffer, bytes, "%.20s = %d (+%u)", effect->knob[changed[0]].name,
             (int)values[changed[0]], count - 1u);
  }
}

static int check_knobs(const h35k_effect *effect, const h35k_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = h35k_fixture_records(fixture, H35K_FIX_KNOBS, &count, &size);
  int ok = records != NULL && count == effect->knobs;
  for (unsigned knob = 0; ok && knob < effect->knobs; knob++) {
    h35k_fixture_knob entry;
    h35k_fixture_get_knob((const unsigned char *)records + (size_t)size * knob, &entry);
    const h35k_knob *want = &effect->knob[knob];
    ok = strcmp(entry.name, want->name) == 0 && entry.min == want->min && entry.max == want->max &&
         entry.def == want->def;
  }
  if (!ok) {
    detail("fixture out of date: run make record-fixture FIXTURE=%s", effect->name);
  }
  return ok;
}

static unsigned check_setup(const h35k_effect *effect, const h35k_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = h35k_fixture_records(fixture, H35K_FIX_SETUP, &count, &size);
  unsigned knobs = effect->knobs;
  unsigned words = effect->setup_words;
  const uint32_t want_size = 4u * knobs + 2u * words;
  if (records == NULL || count == 0u || size != want_size) {
    detail("the fixture holds no usable setup records");
    failed();
    return 0;
  }
  int32_t *values = malloc((size_t)knobs * sizeof *values);
  int16_t *mine = malloc((size_t)words * sizeof *mine);
  int16_t *want = malloc((size_t)words * sizeof *want);
  if (values == NULL || mine == NULL || want == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(mine);
    free(want);
    return 0;
  }
  for (uint32_t record = 0; record < count; record++) {
    h35k_fixture_get_setup((const unsigned char *)records + (size_t)size * record, knobs, values,
                           words, want);
    if (effect->setup(values, mine) != 0) {
      char label[64];
      segment_label(effect, values, label, sizeof label);
      detail("setting %u (%s) has no native setup", record, label);
      failed();
      continue;
    }
    for (unsigned word = 0; word < words; word++) {
      if (mine[word] != want[word]) {
        char label[64];
        segment_label(effect, values, label, sizeof label);
        detail("setting %u (%s) word %u: %d, firmware %d", record, label, word, (int)mine[word],
               (int)want[word]);
        failed();
        break;
      }
    }
  }
  free(values);
  free(mine);
  free(want);
  return count;
}

typedef struct {
  const h35k_effect *effect;
  const int32_t *values; /* knobs per segment */
  const uint32_t *frames;
  unsigned segments;
  const int16_t *q15_left;
  const int16_t *q15_right;
  float *f32_left;
  float *f32_right;
  const unsigned char *outputs;
  /* Synthesizer-clocked effects: frame f's conversions are
   * conversions[first[f]..first[f + 1]). */
  const h35k_da_conversion *conversions;
  const size_t *first;
} audio_job;

/* The entry points one run replays: the two planar ones and the interleaved one
 * chunk alike, the frame one a frame at a time. */
typedef enum { AUDIO_SPLIT, AUDIO_FLOAT, AUDIO_INTERLEAVED, AUDIO_FRAME } audio_mode;

static const char *audio_mode_name(audio_mode mode) {
  switch (mode) {
  case AUDIO_FLOAT:
    return "float";
  case AUDIO_INTERLEAVED:
    return "interleaved";
  case AUDIO_FRAME:
    return "frame";
  case AUDIO_SPLIT:
  default:
    return "16-bit";
  }
}

/* One chunked pass over the whole run through one entry point. */
static unsigned audio_run(const audio_job *job, audio_mode mode, uint32_t seed) {
  const h35k_effect *effect = job->effect;
  unsigned knobs = effect->knobs;
  unsigned mismatches = 0;
  int16_t *scratch_left = malloc(CHUNK_MAX * sizeof *scratch_left);
  int16_t *scratch_right = malloc(CHUNK_MAX * sizeof *scratch_right);
  int16_t *pairs = malloc(2u * CHUNK_MAX * sizeof *pairs);
  int16_t *got_left = malloc(CHUNK_MAX * sizeof *got_left);
  int16_t *got_right = malloc(CHUNK_MAX * sizeof *got_right);
  int32_t *current = malloc(knobs * sizeof *current);
  if (scratch_left == NULL || scratch_right == NULL || pairs == NULL || got_left == NULL ||
      got_right == NULL || current == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  memcpy(current, job->values, knobs * sizeof *current);
  void *instance = effect->open(current);
  if (instance == NULL) {
    detail("the effect refused its default setting");
    failed();
    goto done;
  }
  size_t position = 0;
  for (unsigned index = 0; index < job->segments; index++) {
    const int32_t *setting = job->values + (size_t)index * knobs;
    if (index != 0u) {
      for (unsigned knob = 0; knob < knobs; knob++) {
        if (setting[knob] != current[knob] &&
            effect->set_knob(instance, knob, setting[knob]) != 0) {
          detail("the effect refused %s = %d", effect->knob[knob].name, (int)setting[knob]);
          failed();
        }
      }
      memcpy(current, setting, knobs * sizeof *current);
    }
    size_t end = position + job->frames[index];
    while (position < end) {
      size_t chunk = 1u + next_random(&seed) % CHUNK_MAX;
      if (chunk > end - position) {
        chunk = end - position;
      }
      for (size_t frame = 0; frame < chunk; frame++) {
        pairs[2u * frame] = job->q15_left[position + frame];
        pairs[2u * frame + 1u] = job->q15_right[position + frame];
      }
      switch (mode) {
      case AUDIO_SPLIT:
        effect->split(instance, job->q15_left + position, job->q15_right + position, scratch_left,
                      scratch_right, chunk);
        break;
      case AUDIO_FLOAT:
        effect->f32(instance, job->f32_left + position, job->f32_right + position,
                    job->f32_left + position, job->f32_right + position, chunk);
        h35k_f32_to_q15(scratch_left, job->f32_left + position, chunk);
        h35k_f32_to_q15(scratch_right, job->f32_right + position, chunk);
        break;
      case AUDIO_INTERLEAVED:
        effect->interleaved(instance, pairs, pairs, chunk);
        break;
      case AUDIO_FRAME:
        for (size_t frame = 0; frame < chunk; frame++) {
          effect->frame(instance, pairs + 2u * frame, pairs + 2u * frame);
        }
        break;
      }
      for (size_t frame = 0; frame < chunk; frame++) {
        const int paired = mode == AUDIO_INTERLEAVED || mode == AUDIO_FRAME;
        got_left[frame] = paired != 0 ? pairs[2u * frame] : scratch_left[frame];
        got_right[frame] = paired != 0 ? pairs[2u * frame + 1u] : scratch_right[frame];
      }
      for (size_t frame = position; frame < end && frame < position + chunk; frame++) {
        int16_t want_left = 0;
        int16_t want_right = 0;
        h35k_fixture_get_output(job->outputs + frame * H35K_FIX_OUTPUT_SIZE, &want_left,
                                &want_right);
        const int16_t have_left = got_left[frame - position];
        const int16_t have_right = got_right[frame - position];
        if (have_left != want_left || have_right != want_right) {
          char label[64];
          segment_label(effect, setting, label, sizeof label);
          detail("segment %u (%s) frame %zu %s: %d/%d, firmware %d/%d", index, label, frame,
                 audio_mode_name(mode), (int)have_left, (int)have_right, (int)want_left,
                 (int)want_right);
          mismatches++;
          failed();
        }
      }
      position += chunk;
    }
  }
  effect->close(instance);

done:
  free(scratch_left);
  free(scratch_right);
  free(pairs);
  free(got_left);
  free(got_right);
  free(current);
  return mismatches;
}

/* One pass over the whole run through the effect's conversions, a frame at a
 * time, against the firmware's. */
static void audio_conversions(const audio_job *job) {
  const h35k_effect *effect = job->effect;
  unsigned knobs = effect->knobs;
  int32_t *current = malloc(knobs * sizeof *current);
  if (current == NULL) {
    detail("out of memory");
    failed();
    return;
  }
  memcpy(current, job->values, knobs * sizeof *current);
  void *instance = effect->open(current);
  if (instance == NULL) {
    detail("the effect refused its default setting");
    failed();
    free(current);
    return;
  }
  size_t frame = 0;
  for (unsigned index = 0; index < job->segments; index++) {
    const int32_t *setting = job->values + (size_t)index * knobs;
    for (unsigned knob = 0; knob < knobs; knob++) {
      if (setting[knob] != current[knob] && effect->set_knob(instance, knob, setting[knob]) != 0) {
        detail("the effect refused %s = %d", effect->knob[knob].name, (int)setting[knob]);
        failed();
      }
    }
    memcpy(current, setting, knobs * sizeof *current);
    for (const size_t end = frame + job->frames[index]; frame < end; frame++) {
      const int16_t in[2] = {job->q15_left[frame], job->q15_right[frame]};
      h35k_da_conversion have[H35K_DA_MAX_CONVERSIONS] = {{0}};
      const size_t count = effect->conversions(instance, in, have);
      const h35k_da_conversion *want = job->conversions + job->first[frame];
      const size_t want_count = job->first[frame + 1u] - job->first[frame];
      size_t same = count == want_count && count <= H35K_DA_MAX_CONVERSIONS ? 0u : count + 1u;
      while (same < count && have[same].eighth == want[same].eighth &&
             have[same].channel == want[same].channel && have[same].word == want[same].word) {
        same++;
      }
      if (same != count) {
        char label[64];
        segment_label(effect, setting, label, sizeof label);
        detail("segment %u (%s) frame %zu: %zu conversions, firmware %zu; first at %u ch %u "
               "%d, firmware %u ch %u %d",
               index, label, frame, count, want_count, count > 0u ? have[0].eighth : 0u,
               count > 0u ? have[0].channel : 0u, count > 0u ? have[0].word : 0,
               want_count > 0u ? want[0].eighth : 0u, want_count > 0u ? want[0].channel : 0u,
               want_count > 0u ? want[0].word : 0);
        failed();
      }
    }
  }
  effect->close(instance);
  free(current);
}

/* One converter's conversion times, absolute eighths of a DSP cycle from the
 * start of the run, from the fixture's timing records; at most `capacity`.
 * Returns the count, or SIZE_MAX when they do not fit. */
static size_t da_times(const unsigned char *timing, uint32_t records, unsigned channel, int64_t end,
                       int64_t *times, size_t capacity) {
  size_t count = 0;
  int64_t step = 0;
  int64_t at = 0;
  int started = 0;
  uint32_t r = 0;
  for (;;) {
    for (; r < records; r++) {
      unsigned c = 0;
      uint32_t n = 0;
      uint32_t s = 0;
      h35k_fixture_get_da_timing(timing + (size_t)r * H35K_FIX_DA_TIMING_SIZE, &c, &n, &s);
      if (c != channel) {
        continue;
      }
      if (n > count) {
        break;
      }
      step = s;
      started = 1;
    }
    if (!started) {
      return 0;
    }
    at += step;
    if (at >= end) {
      return count;
    }
    if (count == capacity) {
      return SIZE_MAX;
    }
    times[count++] = at;
  }
}

/* The firmware's conversions, a frame at a time, from the fixture's timing and
 * words; and the outputs the effect owes for them, through the D/A output
 * stage with the Mix codes each segment recorded. 0 on success. */
static int da_expected(const h35k_fixture *fixture, const audio_job *job, size_t total,
                       h35k_da_conversion **conversions_out, size_t **first_out,
                       unsigned char **outputs_out) {
  uint32_t mix_count = 0;
  uint32_t timing_count = 0;
  uint32_t word_count = 0;
  uint32_t size = 0;
  const unsigned char *mix = h35k_fixture_records(fixture, H35K_FIX_DA_MIX, &mix_count, &size);
  if (mix == NULL || mix_count != job->segments || size != H35K_FIX_DA_MIX_SIZE) {
    detail("the fixture holds %u Mix records for %u segments", mix_count, job->segments);
    return -1;
  }
  const unsigned char *timing =
      h35k_fixture_records(fixture, H35K_FIX_DA_TIMING, &timing_count, &size);
  const uint32_t timing_size = size;
  const unsigned char *words = h35k_fixture_records(fixture, H35K_FIX_DA_WORD, &word_count, &size);
  if (timing == NULL || words == NULL || timing_size != H35K_FIX_DA_TIMING_SIZE ||
      size != H35K_FIX_DA_WORD_SIZE) {
    detail("the fixture holds no conversions");
    return -1;
  }
  const int64_t end = (int64_t)total * 832;
  int64_t *times[2] = {malloc(((size_t)word_count + 1u) * sizeof(int64_t)),
                       malloc(((size_t)word_count + 1u) * sizeof(int64_t))};
  h35k_da_conversion *conversions = calloc((size_t)word_count + 1u, sizeof *conversions);
  size_t *first = calloc(total + 1u, sizeof *first);
  unsigned char *outputs = malloc(total * H35K_FIX_OUTPUT_SIZE);
  int ok = times[0] != NULL && times[1] != NULL && conversions != NULL && first != NULL &&
           outputs != NULL;
  if (!ok) {
    detail("out of memory");
  }
  size_t counts[2] = {0, 0};
  for (unsigned channel = 0; ok && channel < 2u; channel++) {
    counts[channel] = da_times(timing, timing_count, channel, end, times[channel], word_count);
    ok = counts[channel] != SIZE_MAX;
  }
  if (ok && counts[0] + counts[1] != word_count) {
    detail("the timing gives %zu conversions, the fixture holds %u", counts[0] + counts[1],
           word_count);
    ok = 0;
  }
  size_t taken[2] = {0, 0};
  for (size_t i = 0; ok && i < word_count; i++) {
    const unsigned channel =
        taken[1] == counts[1] || (taken[0] < counts[0] && times[0][taken[0]] <= times[1][taken[1]])
            ? 0u
            : 1u;
    const int64_t at = times[channel][taken[channel]++];
    int16_t word = 0;
    h35k_fixture_get_i16(words + (size_t)i * H35K_FIX_DA_WORD_SIZE, 1u, &word);
    conversions[i] = (h35k_da_conversion){(uint16_t)(at % 832), (uint8_t)channel, word};
    first[(size_t)(at / 832) + 1u]++;
  }
  for (size_t frame = 0; ok && frame < total; frame++) {
    first[frame + 1u] += first[frame];
  }
  if (ok) {
    h35k_da_output output;
    h35k_da_output_init(&output);
    size_t frame = 0;
    for (unsigned index = 0; index < job->segments; index++) {
      int16_t wet[2];
      int16_t dry[2];
      h35k_fixture_get_da_mix(mix + (size_t)index * H35K_FIX_DA_MIX_SIZE, wet, dry);
      for (const size_t stop = frame + job->frames[index]; frame < stop; frame++) {
        const int16_t in[2] = {job->q15_left[frame], job->q15_right[frame]};
        int16_t out[2];
        h35k_da_output_frame(&output, conversions + first[frame], first[frame + 1u] - first[frame],
                             in, wet, dry, out);
        h35k_fixture_put_output(outputs + frame * H35K_FIX_OUTPUT_SIZE, out[0], out[1]);
      }
    }
  }
  free(times[0]);
  free(times[1]);
  if (!ok) {
    free(conversions);
    free(first);
    free(outputs);
    return -1;
  }
  *conversions_out = conversions;
  *first_out = first;
  *outputs_out = outputs;
  return 0;
}

static size_t check_audio(const h35k_effect *effect, const h35k_fixture *fixture) {
  unsigned knobs = effect->knobs;
  uint32_t segments = 0;
  uint32_t segment_size = 0;
  uint32_t output_count = 0;
  uint32_t output_size = 0;
  const void *segment_records =
      h35k_fixture_records(fixture, H35K_FIX_SEGMENT, &segments, &segment_size);
  const void *outputs = h35k_fixture_records(fixture, H35K_FIX_OUTPUT, &output_count, &output_size);
  const int da = effect->conversions != NULL;
  if (segment_records == NULL || segments == 0u ||
      (!da && (outputs == NULL || output_count == 0u || output_size != H35K_FIX_OUTPUT_SIZE))) {
    detail("the fixture holds no audio run");
    failed();
    return 0;
  }
  if (segment_size != 4u * (knobs + 1u)) {
    detail("segment records are %u bytes", segment_size);
    failed();
    return 0;
  }
  int32_t *values = calloc((size_t)segments * knobs, sizeof *values);
  uint32_t *frames = calloc(segments, sizeof *frames);
  if (values == NULL || frames == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(frames);
    return 0;
  }
  size_t total = 0;
  for (uint32_t index = 0; index < segments; index++) {
    uint32_t count = 0;
    h35k_fixture_get_segment((const unsigned char *)segment_records + (size_t)segment_size * index,
                             knobs, values + (size_t)index * knobs, &count);
    frames[index] = count;
    total += count;
  }
  if (!da && total != output_count) {
    detail("the segments hold %zu frames, the outputs %u", total, output_count);
    failed();
    free(values);
    free(frames);
    return 0;
  }
  audio_job job;
  memset(&job, 0, sizeof job);
  job.effect = effect;
  job.values = values;
  job.frames = frames;
  job.segments = segments;
  job.outputs = outputs;
  h35k_da_conversion *da_conversions = NULL;
  size_t *da_first = NULL;
  unsigned char *da_outputs = NULL;
  int16_t *q15_left = malloc(total * sizeof *q15_left);
  int16_t *q15_right = malloc(total * sizeof *q15_right);
  float *f32_left = malloc(total * sizeof *f32_left);
  float *f32_right = malloc(total * sizeof *f32_right);
  if (q15_left == NULL || q15_right == NULL || f32_left == NULL || f32_right == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  h35k_signal signal;
  h35k_signal_init(&signal);
  h35k_signal_fill(&signal, q15_left, q15_right, total);
  job.q15_left = q15_left;
  job.q15_right = q15_right;
  job.f32_left = f32_left;
  job.f32_right = f32_right;
  h35k_q15_to_f32(f32_left, q15_left, total);
  h35k_q15_to_f32(f32_right, q15_right, total);
  if (da && da_expected(fixture, &job, total, &da_conversions, &da_first, &da_outputs) != 0) {
    failed();
    goto done;
  }
  if (da) {
    job.outputs = da_outputs;
    job.conversions = da_conversions;
    job.first = da_first;
    audio_conversions(&job);
  }
  for (int mode = AUDIO_SPLIT; mode <= AUDIO_FRAME; mode++) {
    audio_run(&job, (audio_mode)mode, 0x12345678u);
  }

done:
  free(da_conversions);
  free(da_first);
  free(da_outputs);
  free(q15_left);
  free(q15_right);
  free(f32_left);
  free(f32_right);
  free(values);
  free(frames);
  return total;
}

/* Every knob's descriptor window is enforced: one step past either end must give
 * the words the end itself gives, the other knobs at their defaults. */
static void check_range(const h35k_effect *effect) {
  const h35k_segment defaults = {H35K_ALL, 0, 0};
  unsigned knobs = effect->knobs;
  unsigned words = effect->setup_words;
  int32_t *values = malloc(knobs * sizeof *values);
  int16_t *at_end = malloc(words * sizeof *at_end);
  int16_t *past_end = malloc(words * sizeof *past_end);
  if (values == NULL || at_end == NULL || past_end == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(at_end);
    free(past_end);
    return;
  }
  h35k_effect_values(effect, &defaults, values);
  for (unsigned knob = 0; knob < knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    for (unsigned side = 0; side < 2u; side++) {
      const int edge = side == 0u ? record->min : record->max;
      const int past = side == 0u ? record->min - 1 : record->max + 1;
      values[knob] = edge;
      const int edge_ok = effect->setup(values, at_end);
      values[knob] = past;
      const int past_ok = effect->setup(values, past_end);
      values[knob] = record->def;
      if (edge_ok != 0 || past_ok != 0) {
        detail("%s: %s = %d or %d has no setup", effect->name, record->name, edge, past);
        failed();
        continue;
      }
      for (unsigned word = 0; word < words; word++) {
        if (at_end[word] != past_end[word]) {
          detail("%s: %s = %d %d, but = %d %d (word %u)", effect->name, record->name, edge,
                 (int)at_end[word], past, (int)past_end[word], word);
          failed();
          break;
        }
      }
    }
  }
  free(values);
  free(at_end);
  free(past_end);
}

/* Each declared window against the firmware descriptor's (tests/h35k_windows.h). With
 * check_setup and check_range pinning the clamp to the declared window, equal here means the
 * clamp is the device's. Returns how many knobs the table covers. */
static unsigned check_firmware_windows(const h35k_effect *effect) {
  unsigned covered = 0;
  for (const h35k_firmware_windows *row = k_firmware_windows; row->effect != NULL; row++) {
    if (strcmp(row->effect, effect->name) != 0) {
      continue;
    }
    if (row->knobs != effect->knobs) {
      detail("%s: the window table has %u knobs, the effect %u", effect->name, row->knobs,
             effect->knobs);
      failed();
      return covered;
    }
    for (unsigned knob = 0; knob < effect->knobs; knob++) {
      const h35k_firmware_window *window = &row->window[knob];
      const h35k_knob *record = &effect->knob[knob];
      if (window->has == 0) {
        continue;
      }
      covered++;
      if (record->min != window->min || record->max != window->max) {
        detail("%s: %s declares %d..%d, the firmware %d..%d", effect->name, record->name,
               record->min, record->max, window->min, window->max);
        failed();
      }
    }
    return covered;
  }
  return covered;
}

/* The effect's knob list against the fixture's knob table: every fixture knob has one row
 * with its name, window and preset, every row is a fixture knob, and no two rows share a
 * key. With check_range pinning the setup's clamp to the table's window, a match here
 * means the list carries the window setup enforces. */
static void check_knob_list(const h35k_effect *effect) {
  const knob_list *list = NULL;
  for (size_t i = 0; i < sizeof k_knob_lists / sizeof k_knob_lists[0]; i++) {
    if (strcmp(effect->name, k_knob_lists[i].effect) == 0) {
      list = &k_knob_lists[i];
    }
  }
  if (list == NULL) {
    detail("%s has no knob list", effect->name);
    failed();
    return;
  }
  for (unsigned i = 0; i < list->count; i++) {
    unsigned same = 0;
    for (unsigned other = 0; other < list->count; other++) {
      if (strcmp(list->rows[other].key, list->rows[i].key) == 0) {
        same++;
      }
    }
    if (same != 1u) {
      detail("%s: %u knob list rows hold the key %s", effect->name, same, list->rows[i].key);
      failed();
    }
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *want = &effect->knob[knob];
    const list_knob *row = NULL;
    unsigned found = 0;
    for (unsigned i = 0; i < list->count; i++) {
      if (strcmp(list->rows[i].name, want->name) == 0) {
        row = &list->rows[i];
        found++;
      }
    }
    if (found != 1u) {
      detail("%s: %u knob list rows are %s", effect->name, found, want->name);
      failed();
    } else if (row->min != want->min || row->max != want->max || row->def != want->def) {
      detail("%s: %s is %d..%d (%d), its knob list row %d..%d (%d)", effect->name, want->name,
             want->min, want->max, want->def, row->min, row->max, row->def);
      failed();
    }
  }
  for (unsigned i = 0; i < list->count; i++) {
    const list_knob *row = &list->rows[i];
    unsigned found = 0;
    for (unsigned knob = 0; knob < effect->knobs; knob++) {
      if (strcmp(effect->knob[knob].name, row->name) == 0) {
        found++;
      }
    }
    if (found != 1u) {
      detail("%s: %s is on %u fixture knobs", effect->name, row->name, found);
      failed();
    }
  }
}

static unsigned check_effect(const h35k_effect *effect) {
  char path[128];
  int length = snprintf(path, sizeof path, "%s/%s.bin", FIXTURE_DIR, effect->name);
  h35k_fixture fixture;
  item_failures = 0;
  item_shown = 0;
  unsigned settings = 0;
  unsigned windows = 0;
  size_t frames = 0;
  if (length < 0 || (size_t)length >= sizeof path || h35k_fixture_load(&fixture, path) != 0) {
    printf("%-18s FAIL  cannot load the fixture\n", effect->name);
    return 1;
  }
  int knobs_ok = check_knobs(effect, &fixture);
  check_knob_list(effect);
  if (knobs_ok == 0) {
    failed();
  }
  if (effect->rejects() != 0) {
    detail("the setup accepts a NULL pointer");
    failed();
  }
  if (knobs_ok != 0) {
    check_range(effect);
    windows = check_firmware_windows(effect);
    settings = check_setup(effect, &fixture);
    frames = check_audio(effect, &fixture);
  }
  h35k_fixture_free(&fixture);
  int ok = item_failures == 0;
  printf("%-18s %s  %u settings, %zu frames (split, float, interleaved and frame), descriptor "
         "windows, %u firmware windows, knob lists, refusals\n",
         effect->name, ok ? "PASS" : "FAIL", settings, frames, windows);
  return ok ? 0 : 1;
}

/* --- the host-facing additions the firmware has no answer for ------------- */

static void expect(int ok, const char *what) {
  if (!ok) {
    detail("%s", what);
    failed();
  }
}

/* The TMS32010 helpers against the harness's own core, recorded on edge and
 * random operands. */
static unsigned check_tms(void) {
  h35k_fixture fixture;
  item_failures = 0;
  item_shown = 0;
  unsigned compared = 0;
  if (h35k_fixture_load(&fixture, FIXTURE_DIR "/tms32010.bin") != 0) {
    detail("cannot read %s/tms32010.bin", FIXTURE_DIR);
    failed();
  } else {
    unsigned failures = 0;
    compared = check_tms32010(&fixture, &failures);
    item_failures += failures;
    h35k_fixture_free(&fixture);
  }
  const int ok = item_failures == 0;
  printf("%-18s %s  %u TMS32010 cases\n", "tms32010", ok ? "PASS" : "FAIL", compared);
  return ok ? 0 : 1;
}

static unsigned check_deglitch(void) {
  static int16_t delay[65536];
  for (unsigned i = 0; i < 65536u; i++) {
    delay[i] = i % 233u < 116u ? INT16_MIN : INT16_MAX;
  }
  h35k_deglitch_params params;
  (void)h35k_deglitch_setup(48, 4, 49, &params);
  h35k_deglitch_history history = {0};
  int16_t period = 3000, fraction = INT16_MAX, splice = 123;
  /* The forced second correlation window reaches past the normalized samples. */
  const int found = h35k_deglitch_analyze_stereo(&params, delay, 46408u, 51411u, 1, &history,
                                                 &period, &fraction, &splice);
  const int full_scale = found == 1 && period == 10 && fraction == 0 && splice == 10;

  /* On silence program 100's pitch scan crosses the end of RAM; its splice stays put. */
  memset(delay, 0, sizeof delay);
  memset(&history, 0, sizeof history);
  splice = h35k_deglitch_setup(12, 2, 70, &params);
  int16_t pitch = splice;
  const int loud = h35k_deglitch_analyze_diatonic(&params, delay, 0, &history, &splice, &pitch);
  const int ok = full_scale && !loud && splice == 156 && pitch == 16;
  printf("%-18s %s  full-scale correlation and silent wrapped pitch search\n", "deglitch",
         ok ? "PASS" : "FAIL");
  return ok ? 0u : 1u;
}

static int check_resample_schedule(void) {
  h35k_resample resample;
  h35k_resample_init(&resample);
  int64_t pending[H35K_RESAMPLE_TAPS] = {0};
  int16_t held = 0;
  uint32_t seed = 1u;
  for (unsigned frame = 0; frame < H35K_RESAMPLE_PHASES * H35K_RESAMPLE_TAPS; frame++) {
    seed = seed * 1664525u + 1013904223u;
    const unsigned phases[] = {0u, frame % H35K_RESAMPLE_PHASES, H35K_RESAMPLE_PHASES - 1u};
    const int16_t sample = (int16_t)((int32_t)(seed >> 16) - 32768);
    const int16_t words[] = {frame % 2u == 0u ? INT16_MIN : INT16_MAX, sample,
                             frame % 2u == 0u ? sample : INT16_MIN};
    for (unsigned event = 0; event < 3u; event++) {
      const int32_t delta = (int32_t)words[event] - held;
      held = words[event];
      h35k_resample_write(&resample, phases[event], held);
      for (unsigned k = 0; k < H35K_RESAMPLE_TAPS; k++) {
        pending[k] += (int64_t)delta * h35k_resample_step[phases[event]][k];
      }
    }
    const double rounded = floor(held + (double)pending[0] / (1 << 30) + 0.5);
    const int16_t expected = rounded > INT16_MAX   ? INT16_MAX
                             : rounded < INT16_MIN ? INT16_MIN
                                                   : (int16_t)rounded;
    if (h35k_resample_frame(&resample) != expected) {
      return 0;
    }
    memmove(pending, pending + 1, sizeof pending - sizeof pending[0]);
    pending[H35K_RESAMPLE_TAPS - 1u] = 0;
  }
  return 1;
}

/* The resampler has no firmware answer: its checks are its definition. Words
 * converted at the start of every frame come back exactly, a held word settles
 * exactly at every eighth, a step follows its table, a 1 kHz sine at 88.2 kHz
 * matches the filtered staircase to 1.5 LSB, the overshoot of a full-scale
 * step clamps, and the D/A output stage composes the resamplers, the dry
 * delay and the Mix. */
static unsigned check_resample_cases(void) {
  const double pi = 3.14159265358979323846;
  unsigned checked = 0;
  h35k_resample resample;
  int ok = 1;

  for (unsigned c = 0; c < H35K_RESAMPLE_PHASES; c++) {
    ok = ok && h35k_resample_step[c][0] == -(1 << 30) &&
         h35k_resample_step[c][H35K_RESAMPLE_TAPS - 1u] == 0;
  }
  expect(ok, "the step table does not run from -1 to 0");
  checked++;

  expect(check_resample_schedule(), "overlapping converter steps differ from the linear schedule");
  checked++;

  h35k_resample_init(&resample);
  int16_t history[H35K_RESAMPLE_DELAY + 1u] = {0};
  uint32_t seed = 1u;
  ok = 1;
  for (unsigned n = 0; n < 4096u; n++) {
    seed = seed * 1664525u + 1013904223u;
    const int16_t word = (int16_t)(seed >> 16);
    memmove(history + 1, history, sizeof history - sizeof history[0]);
    history[0] = word;
    h35k_resample_write(&resample, 0u, word);
    ok = ok && h35k_resample_frame(&resample) == history[H35K_RESAMPLE_DELAY];
  }
  expect(ok, "a 44.1 kHz converter does not come out word for word");
  checked++;

  static const int16_t held[] = {1, -1, 12345, -32768, 32767};
  ok = 1;
  for (unsigned c = 0; c < H35K_RESAMPLE_PHASES; c++) {
    for (size_t i = 0; i < sizeof held / sizeof held[0]; i++) {
      h35k_resample_init(&resample);
      h35k_resample_write(&resample, c, held[i]);
      int16_t out = 0;
      for (unsigned n = 0; n <= H35K_RESAMPLE_TAPS; n++) {
        out = h35k_resample_frame(&resample);
      }
      ok = ok && out == held[i];
    }
  }
  expect(ok, "a held word does not settle exactly");
  checked++;

  h35k_resample_init(&resample);
  h35k_resample_write(&resample, 416u, 1001);
  ok = 1;
  for (unsigned k = 0; k < H35K_RESAMPLE_TAPS; k++) {
    const double exact = 1001.0 + 1001.0 * h35k_resample_step[416][k] / (double)(1 << 30);
    ok = ok && h35k_resample_frame(&resample) == (int16_t)floor(exact + 0.5);
  }
  expect(ok, "a step does not follow its table to the nearest word");
  checked++;

  h35k_resample_init(&resample);
  double worst = 0.0;
  const double f = 1000.0 / 44100.0;
  const double gain = (sin(pi * f * 0.5) / (pi * f * 0.5)) / (sin(pi * f) / (pi * f));
  for (unsigned n = 0; n < 8192u; n++) {
    for (unsigned half = 0; half < 2u; half++) {
      const double t = n + half * 0.5;
      h35k_resample_write(&resample, half * 416u, (int16_t)lrint(16000.0 * sin(2.0 * pi * f * t)));
    }
    const int16_t out = h35k_resample_frame(&resample);
    const double expected = 16000.0 * gain * sin(2.0 * pi * f * (n - H35K_RESAMPLE_DELAY + 0.25));
    if (n > 64u && fabs(out - expected) > worst) {
      worst = fabs(out - expected);
    }
  }
  expect(worst < 1.5, "a sine at 88.2 kHz strays from its filtered staircase");
  checked++;

  h35k_resample_init(&resample);
  h35k_resample_write(&resample, 0u, INT16_MIN);
  int16_t top = INT16_MIN;
  for (unsigned n = 0; n < 2u * H35K_RESAMPLE_TAPS; n++) {
    if (n == H35K_RESAMPLE_TAPS) {
      h35k_resample_write(&resample, 416u, INT16_MAX);
    }
    const int16_t out = h35k_resample_frame(&resample);
    top = out > top ? out : top;
  }
  expect(top == INT16_MAX, "a full-scale step's overshoot does not clamp");
  checked++;

  /* The output stage: each converter through its own resampler, the dry input
   * as late, both scaled by their Mix codes. */
  h35k_da_output output;
  h35k_resample converter[2];
  h35k_da_output_init(&output);
  h35k_resample_init(&converter[0]);
  h35k_resample_init(&converter[1]);
  int16_t dry_history[H35K_RESAMPLE_DELAY + 1u][2] = {{0}};
  static const int16_t wet_code[2] = {0xE3, 0x71};
  static const int16_t dry_code[2] = {0x00, 0x72};
  ok = 1;
  for (unsigned n = 0; n < 4096u; n++) {
    seed = seed * 1664525u + 1013904223u;
    const int16_t in[2] = {(int16_t)(seed >> 16), (int16_t)seed};
    const h35k_da_conversion conversions[3] = {
        {(uint16_t)(seed % 832u), 0u, (int16_t)(seed >> 8)},
        {(uint16_t)(seed % 832u), 1u, (int16_t)(seed >> 12)},
        {831u, 1u, (int16_t)(seed >> 4)},
    };
    const size_t count = n % 3u;
    for (size_t i = 0; i < count; i++) {
      h35k_resample_write(&converter[conversions[i].channel], conversions[i].eighth,
                          conversions[i].word);
    }
    memmove(dry_history + 1, dry_history, sizeof dry_history - sizeof dry_history[0]);
    dry_history[0][0] = in[0];
    dry_history[0][1] = in[1];
    int16_t out[2];
    h35k_da_output_frame(&output, conversions, count, in, wet_code, dry_code, out);
    for (unsigned c = 0; c < 2u; c++) {
      const int32_t mixed = ((int32_t)h35k_resample_frame(&converter[c]) * wet_code[c] +
                             (int32_t)dry_history[H35K_RESAMPLE_DELAY][c] * dry_code[c]) >>
                            8;
      ok = ok && out[c] == (int16_t)(mixed > INT16_MAX   ? INT16_MAX
                                     : mixed < INT16_MIN ? INT16_MIN
                                                         : mixed);
    }
  }
  expect(ok, "the D/A output stage does not resample, delay the dry input and mix");
  checked++;
  return checked;
}

static unsigned check_resample(void) {
  item_failures = 0;
  item_shown = 0;
  const unsigned compared = check_resample_cases();
  const int ok = item_failures == 0;
  printf("%-18s %s  %u resampler properties\n", "resample", ok ? "PASS" : "FAIL", compared);
  return ok ? 0 : 1;
}

/* --- mod factory's tempo path, which the firmware has no answer for ------- */

/* The device's samples per millisecond, the notes and beats the report is checked on,
 * and the LFO steps measured: one step every four frames, and a cycle is 2^21 of the
 * accumulator's units. */
static const double k_tempo_ms = (double)H35K_EFFECT_RATE / 1000.0;

enum { TEMPO_LFO_STEPS = 16384u, TEMPO_LFO_UNITS = 4 * 2 * 1024 * 1024 };

static const int k_tempo_index[5] = {6, 12, 24, 48, 96};
static const double k_tempo_beat[5] = {250.0, 500.0, 512.3, 1000.0, 2000.0};
static const int k_lfo_index[3] = {6, 24, 96};
static const double k_lfo_beat[2] = {250.0, 2000.0};
static const int k_lfo_freq[3] = {0, 300, 30000};

/* The first frame the output leaves zero after an impulse: the echo a delay runs. */
static int modfactory1_echo(const h35k_modfactory1_config *config) {
  static h35k_modfactory1_state state;
  h35k_modfactory1_state_init(&state, config);
  int16_t in[2] = {0, 0};
  int16_t out[2] = {0, 0};
  for (unsigned frame = 0; frame < 32u * 963u + 8u; frame++) {
    in[0] = frame == 0 ? 20000 : 0;
    h35k_modfactory1_process_frame(&state, config, in, out);
    if (out[0] != 0) {
      return (int)frame;
    }
  }
  return -1;
}

static int modfactory2_echo(const h35k_modfactory2_config *config) {
  static h35k_modfactory2_state state;
  h35k_modfactory2_state_init(&state, config);
  int16_t in[2] = {0, 0};
  int16_t out[2] = {0, 0};
  for (unsigned frame = 0; frame < 32u * 963u + 8u; frame++) {
    in[0] = frame == 0 ? 20000 : 0;
    h35k_modfactory2_process_frame(&state, config, in, out);
    if (out[0] != 0) {
      return (int)frame;
    }
  }
  return -1;
}

/* The LFO's phase accumulator at one word: its whole part above a 15-bit fraction. */
static uint32_t modfactory1_phase(const h35k_modfactory1_state *state, unsigned k) {
  return (((uint32_t)(uint16_t)state->phase[k] << 15) + state->phase_lo[k]) & 0x7FFFFFFFu;
}

static uint32_t modfactory2_phase(const h35k_modfactory2_state *state) {
  return (((uint32_t)(uint16_t)state->phase << 15) + state->phase_lo) & 0x7FFFFFFFu;
}

/* A delay's echo against its note and against its report: within 16 samples of the note,
 * or at the limit with limited set, and within one sample of what the report says. */
static void check_delay_echo(int echo, double note_ms, int limit_frames,
                             const h35k_tempo_result *result) {
  if (echo < 0) {
    detail("a %.2f ms delay never sounds", note_ms);
    failed();
    return;
  }
  if (result->limited != 0) {
    expect(echo == limit_frames, "a note past the limit does not hold at it");
  } else {
    expect(fabs((double)echo - note_ms * k_tempo_ms) <= 16.0, "a delay strays from its note");
  }
  expect(fabs((double)echo - result->value * k_tempo_ms) <= 1.0, "the report misses the echo");
}

/* A measured LFO rate against its note and its report: within half a rate word, or at
 * the limit with limited set, and the phase advanced by the word the setup produced. */
static void check_lfo_rate(uint32_t delta, uint32_t advance, double note_hz, int16_t word,
                           const h35k_tempo_result *result) {
  const double hz = (double)delta * (double)H35K_EFFECT_RATE /
                    ((double)TEMPO_LFO_UNITS * (double)TEMPO_LFO_STEPS);
  expect(delta == advance, "the LFO phase does not step by its rate word");
  expect(fabs(hz - result->value) <= 1e-6, "the reported LFO rate is not the one that runs");
  if (result->limited != 0) {
    expect(word == 3567, "a rate past the limit does not hold at the last word");
  } else {
    expect(fabs(hz - note_hz) <= 0.0421, "an LFO rate strays from its note");
  }
}

/* Any beat that is not positive and finite keeps the firmware's own word, whichever
 * knob is set, and the report of the firmware path.
 */
static void check_tempo_firmware(void) {
  static const double k_unusable[6] = {0.0,        -1.0, -0.5, (double)INFINITY, -(double)INFINITY,
                                       (double)NAN};
  h35k_modfactory1_setup_raw one;
  h35k_modfactory2_setup_raw two;
  memset(&one, 0, sizeof one);
  memset(&two, 0, sizeof two);
  one.bpm = 120;
  one.delay_1 = 300;
  one.delay_1_bpm = 24;
  one.delay_2 = 300;
  one.delay_2_bpm = 12;
  one.lfo_1_freq = 4500;
  one.lfo_1_bpm = 6;
  one.lfo_2_freq = 4500;
  one.lfo_2_bpm = 96;
  two.bpm = 120;
  two.delay_1 = 200;
  two.delay_1_bpm = 24;
  two.delay_2 = 200;
  two.delay_2_bpm = 12;
  two.detune_1_delay = 100;
  two.detune_1_bpm = 6;
  two.detune_2_delay = 100;
  two.detune_2_bpm = 48;
  two.lfo_freq = 4500;
  two.lfo_bpm = 6;
  h35k_modfactory1_config firmware_one;
  h35k_modfactory2_config firmware_two;
  if (h35k_modfactory1_setup_config(&one, &firmware_one) != 0 ||
      h35k_modfactory2_setup_config(&two, &firmware_two) != 0) {
    detail("mod factory has no firmware setup");
    failed();
    return;
  }
  for (unsigned i = 0; i < 6u; i++) {
    h35k_modfactory1_config one_config;
    h35k_modfactory2_config two_config;
    one.beat_ms = k_unusable[i];
    two.beat_ms = k_unusable[i];
    expect(h35k_modfactory1_setup_config(&one, &one_config) == 0 &&
               memcmp(&one_config, &firmware_one, sizeof one_config) == 0,
           "an unusable beat does not keep mod factory|one's firmware words");
    expect(h35k_modfactory2_setup_config(&two, &two_config) == 0 &&
               memcmp(&two_config, &firmware_two, sizeof two_config) == 0,
           "an unusable beat does not keep mod factory|two's firmware words");
  }
}

static unsigned check_modfactory1_tempo(void) {
  unsigned checked = 0;
  for (unsigned delay = 0; delay < 2u; delay++) {
    for (unsigned i = 0; i < 5u; i++) {
      for (unsigned b = 0; b < 5u; b++) {
        h35k_modfactory1_setup_raw raw;
        h35k_modfactory1_config config;
        h35k_tempo_result tempo[H35K_MODFACTORY1_TEMPO_RESULTS];
        memset(&raw, 0, sizeof raw);
        raw.bpm = 120;
        raw.beat_ms = k_tempo_beat[b];
        raw.mix = 100;
        raw.delay_1 = 100;
        raw.delay_2 = 100;
        raw.delay_1_bpm = delay == 0u ? k_tempo_index[i] : 0;
        raw.delay_2_bpm = delay == 1u ? k_tempo_index[i] : 0;
        raw.left_out = delay == 0u ? 9 : 10;   /* a delay's bus */
        raw.delay_1_in = delay == 0u ? 1 : 0;  /* left in */
        raw.delay_2_in = delay == 1u ? 1 : 0;
        if (h35k_modfactory1_setup_config(&raw, &config) != 0 ||
            h35k_modfactory1_tempo(&raw, tempo) != H35K_MODFACTORY1_TEMPO_RESULTS) {
          detail("mod factory|one: delay %u at %u/%u has no setup", delay + 1u, i, b);
          failed();
          continue;
        }
        const unsigned other = delay ^ 1u;
        const double note = 100.0 + (double)k_tempo_index[i] * k_tempo_beat[b] / 24.0;
        checked++;
        check_delay_echo(modfactory1_echo(&config), note, 32 * 963 + 7, &tempo[delay]);
        expect(isnan(tempo[other].value) && tempo[other].limited == 0,
               "a delay with no BPM index reports a tempo");
        expect(isnan(tempo[2].value) && isnan(tempo[3].value),
               "an LFO with no BPM index reports a tempo");
      }
    }
  }
  return checked;
}

static unsigned check_modfactory2_tempo(void) {
  unsigned checked = 0;
  for (unsigned delay = 0; delay < 2u; delay++) {
    for (unsigned i = 0; i < 5u; i++) {
      for (unsigned b = 0; b < 5u; b++) {
        h35k_modfactory2_setup_raw raw;
        h35k_modfactory2_config config;
        h35k_tempo_result tempo[H35K_MODFACTORY2_TEMPO_RESULTS];
        memset(&raw, 0, sizeof raw);
        raw.bpm = 120;
        raw.beat_ms = k_tempo_beat[b];
        raw.mix = 100;
        raw.highcut_1 = 20000; /* the taps read their own words */
        raw.highcut_2 = 20000;
        raw.delay_1 = 100;
        raw.delay_2 = 100;
        raw.delay_1_bpm = delay == 0u ? k_tempo_index[i] : 0;
        raw.delay_2_bpm = delay == 1u ? k_tempo_index[i] : 0;
        raw.left_out = delay == 0u ? 9 : 10;
        raw.delay_1_in = delay == 0u ? 1 : 0;
        raw.delay_2_in = delay == 1u ? 1 : 0;
        if (h35k_modfactory2_setup_config(&raw, &config) != 0 ||
            h35k_modfactory2_tempo(&raw, tempo) != H35K_MODFACTORY2_TEMPO_RESULTS) {
          detail("mod factory|two: delay %u at %u/%u has no setup", delay + 1u, i, b);
          failed();
          continue;
        }
        const unsigned other = delay ^ 1u;
        const double note = 100.0 + (double)k_tempo_index[i] * k_tempo_beat[b] / 24.0;
        const int offset = delay == 0u ? 7 : 9;
        checked++;
        check_delay_echo(modfactory2_echo(&config), note, 32 * 756 + offset, &tempo[delay]);
        expect(isnan(tempo[other].value) && tempo[other].limited == 0,
               "a delay with no BPM index reports a tempo");
        expect(isnan(tempo[2].value) && isnan(tempo[3].value) && isnan(tempo[4].value),
               "a detune or LFO with no BPM index reports a tempo");
      }
    }
  }
  for (unsigned i = 0; i < 5u; i++) {
    for (unsigned b = 0; b < 5u; b++) {
      h35k_modfactory2_setup_raw raw;
      h35k_modfactory2_config config;
      h35k_tempo_result tempo[H35K_MODFACTORY2_TEMPO_RESULTS];
      memset(&raw, 0, sizeof raw);
      raw.bpm = 120;
      raw.beat_ms = k_tempo_beat[b];
      raw.detune_1_delay = 20;
      raw.detune_1_bpm = k_tempo_index[i];
      if (h35k_modfactory2_setup_config(&raw, &config) != 0 ||
          h35k_modfactory2_tempo(&raw, tempo) != H35K_MODFACTORY2_TEMPO_RESULTS) {
        detail("mod factory|two: detune 1 at %u/%u has no setup", i, b);
        failed();
        continue;
      }
      const double note = 20.0 + (double)k_tempo_index[i] * k_tempo_beat[b] / 24.0;
      const double held = note > 175.0 ? 175.0 : note;
      checked++;
      expect(config.detune_low[0] == (int16_t)lround(held * k_tempo_ms),
             "a detune delay strays from its note");
      expect(fabs(tempo[2].value * k_tempo_ms - (double)config.detune_low[0]) <= 1e-6,
             "the report misses the detune's read distance");
      expect((tempo[2].limited != 0) == (note > 175.0), "the detune's limit flag is wrong");
      expect(isnan(tempo[3].value) && isnan(tempo[0].value),
             "a quantity with no BPM index reports a tempo");
    }
  }
  return checked;
}

static unsigned check_modfactory1_lfo_tempo(void) {
  unsigned checked = 0;
  for (unsigned k = 0; k < 2u; k++) {
    for (unsigned i = 0; i < 3u; i++) {
      for (unsigned b = 0; b < 2u; b++) {
        for (unsigned f = 0; f < 3u; f++) {
          h35k_modfactory1_setup_raw raw;
          h35k_modfactory1_config config;
          h35k_tempo_result tempo[H35K_MODFACTORY1_TEMPO_RESULTS];
          h35k_modfactory1_state state;
          memset(&raw, 0, sizeof raw);
          raw.bpm = 120;
          raw.beat_ms = k_lfo_beat[b];
          raw.lfo_1_freq = k == 0u ? k_lfo_freq[f] : 0;
          raw.lfo_2_freq = k == 1u ? k_lfo_freq[f] : 0;
          raw.lfo_1_bpm = k == 0u ? k_lfo_index[i] : 0;
          raw.lfo_2_bpm = k == 1u ? k_lfo_index[i] : 0;
          if (h35k_modfactory1_setup_config(&raw, &config) != 0 ||
              h35k_modfactory1_tempo(&raw, tempo) != H35K_MODFACTORY1_TEMPO_RESULTS) {
            detail("mod factory|one: LFO %u at %u/%u/%u has no setup", k + 1u, i, b, f);
            failed();
            continue;
          }
          h35k_modfactory1_state_init(&state, &config);
          const uint32_t start = modfactory1_phase(&state, k);
          int16_t in[2] = {0, 0};
          int16_t out[2];
          for (unsigned frame = 0; frame < 4u * TEMPO_LFO_STEPS; frame++) {
            h35k_modfactory1_process_frame(&state, &config, in, out);
          }
          const uint32_t advance =
              (uint32_t)(((uint64_t)(uint16_t)config.lfo_rate[k] * 16u * TEMPO_LFO_STEPS) &
                         0x7FFFFFFFu);
          const double note =
              (double)k_lfo_freq[f] / 100.0 + 24000.0 / ((double)k_lfo_index[i] * k_lfo_beat[b]);
          checked++;
          check_lfo_rate((modfactory1_phase(&state, k) - start) & 0x7FFFFFFFu, advance, note,
                         config.lfo_rate[k], &tempo[2u + k]);
        }
      }
    }
  }
  return checked;
}

static unsigned check_modfactory2_lfo_tempo(void) {
  unsigned checked = 0;
  for (unsigned i = 0; i < 3u; i++) {
    for (unsigned b = 0; b < 2u; b++) {
      for (unsigned f = 0; f < 3u; f++) {
        h35k_modfactory2_setup_raw raw;
        h35k_modfactory2_config config;
        h35k_tempo_result tempo[H35K_MODFACTORY2_TEMPO_RESULTS];
        h35k_modfactory2_state state;
        memset(&raw, 0, sizeof raw);
        raw.bpm = 120;
        raw.beat_ms = k_lfo_beat[b];
        raw.lfo_freq = k_lfo_freq[f];
        raw.lfo_bpm = k_lfo_index[i];
        raw.detune_1 = 0;
        raw.detune_2 = 0;
        if (h35k_modfactory2_setup_config(&raw, &config) != 0 ||
            h35k_modfactory2_tempo(&raw, tempo) != H35K_MODFACTORY2_TEMPO_RESULTS) {
          detail("mod factory|two: LFO at %u/%u/%u has no setup", i, b, f);
          failed();
          continue;
        }
        h35k_modfactory2_state_init(&state, &config);
        const uint32_t start = modfactory2_phase(&state);
        int16_t in[2] = {0, 0};
        int16_t out[2];
        for (unsigned frame = 0; frame < 4u * TEMPO_LFO_STEPS; frame++) {
          h35k_modfactory2_process_frame(&state, &config, in, out);
        }
        const uint32_t advance =
            (uint32_t)(((uint64_t)(uint16_t)config.lfo_rate * 16u * TEMPO_LFO_STEPS) & 0x7FFFFFFFu);
        const double note =
            (double)k_lfo_freq[f] / 100.0 + 24000.0 / ((double)k_lfo_index[i] * k_lfo_beat[b]);
        checked++;
        check_lfo_rate((modfactory2_phase(&state) - start) & 0x7FFFFFFFu, advance, note,
                       config.lfo_rate, &tempo[H35K_MODFACTORY2_TEMPO_RESULTS - 1u]);
      }
    }
  }
  return checked;
}

static unsigned check_tempo(void) {
  item_failures = 0;
  item_shown = 0;
  unsigned cases = 1u;
  check_tempo_firmware();
  cases += check_modfactory1_tempo();
  cases += check_modfactory2_tempo();
  cases += check_modfactory1_lfo_tempo();
  cases += check_modfactory2_lfo_tempo();
  const int ok = item_failures == 0;
  printf("%-18s %s  %u mod factory notes, rates and limits\n", "tempo", ok ? "PASS" : "FAIL",
         cases);
  return ok ? 0 : 1;
}

static const h35k_effect *const k_effects[] = {
#define H35K_EFFECT_ENTRY(name) &h35k_effect_##name,
    H35K_EFFECTS(H35K_EFFECT_ENTRY)
#undef H35K_EFFECT_ENTRY
        NULL};

static void usage(const char *program) {
  fprintf(stderr, "usage: %s [name ...]\n  names:", program);
  for (size_t i = 0; k_effects[i] != NULL; i++) {
    fprintf(stderr, " %s", k_effects[i]->name);
  }
  fprintf(stderr, " tms32010 deglitch resample tempo\n");
  fprintf(stderr, "  no name: all of them\n");
}

int main(int argc, char **argv) {
  unsigned failures = 0;
  unsigned selected[sizeof k_effects / sizeof k_effects[0]] = {0};
  int tms = argc == 1;
  int deglitch = argc == 1;
  int resample = argc == 1;
  int tempo = argc == 1;
  if (argc == 1) {
    for (size_t i = 0; k_effects[i] != NULL; i++) {
      selected[i] = 1u;
    }
  }
  for (int arg = 1; arg < argc; arg++) {
    if (strcmp(argv[arg], "tms32010") == 0) {
      tms = 1;
      continue;
    }
    if (strcmp(argv[arg], "deglitch") == 0) {
      deglitch = 1;
      continue;
    }
    if (strcmp(argv[arg], "resample") == 0) {
      resample = 1;
      continue;
    }
    if (strcmp(argv[arg], "tempo") == 0) {
      tempo = 1;
      continue;
    }
    size_t match = 0;
    while (k_effects[match] != NULL && strcmp(argv[arg], k_effects[match]->name) != 0) {
      match++;
    }
    if (k_effects[match] == NULL) {
      usage(argv[0]);
      return 2;
    }
    selected[match] = 1;
  }
  for (size_t i = 0; k_effects[i] != NULL; i++) {
    if (selected[i] != 0u) {
      failures += check_effect(k_effects[i]);
    }
  }
  if (tms != 0) {
    failures += check_tms();
  }
  if (deglitch != 0) {
    failures += check_deglitch();
  }
  if (resample != 0) {
    failures += check_resample();
  }
  if (tempo != 0) {
    failures += check_tempo();
  }
  return failures == 0 ? 0 : 1;
}
