/* The one-unit ROM factory presets through libdp4, against what the firmware's own
 * core plays: for every preset reverse_engineering/harness/preset_audio_dump writes,
 * build the unit's effect from the recalled value array, run the dump's input script
 * and compare the output pair sample for sample.
 *
 *   dp4_preset_audio < dump.jsonl
 *
 * One line per preset on stdout; the exit status is 1 when a sample differs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dp4.h"
#include "dp4_effect.h"

#define MAX_FRAMES 4096u

static int failures;

static void fail(const char *what, const char *detail) {
  printf("  %s: %s\n", what, detail);
  failures++;
}

static int hex_digit(char digit) {
  if (digit >= '0' && digit <= '9') {
    return digit - '0';
  }
  if (digit >= 'a' && digit <= 'f') {
    return digit - 'a' + 10;
  }
  if (digit >= 'A' && digit <= 'F') {
    return digit - 'A' + 10;
  }
  return -1;
}

/* The value quoted after `key`, as bytes; returns its length or -1. */
static long read_hex(const char *line, const char *key, unsigned char *out, long cap) {
  const char *at = strstr(line, key);
  long count = 0;
  if (at == NULL) {
    return -1;
  }
  at += strlen(key);
  while (hex_digit(at[0]) >= 0 && hex_digit(at[1]) >= 0) {
    if (count >= cap) {
      return -1;
    }
    out[count++] = (unsigned char)((hex_digit(at[0]) << 4) | hex_digit(at[1]));
    at += 2;
  }
  return count;
}

static long read_number(const char *line, const char *key) {
  const char *at = strstr(line, key);
  if (at == NULL) {
    return -1;
  }
  return strtol(at + strlen(key), NULL, 10);
}

/* One knob's value in a unit's value array: a two-byte value is big-endian, and a
 * window that runs below zero stores a signed byte. */
static int32_t knob_value(const dp4_knob *knob, const unsigned char *values) {
  int32_t raw;
  if (knob->bytes == 2u) {
    raw = (int32_t)(((unsigned)values[knob->offset] << 8) | values[knob->offset + 1u]);
  } else if (knob->min < 0) {
    raw = (int32_t)(int8_t)values[knob->offset];
  } else {
    raw = (int32_t)values[knob->offset];
  }
  return raw;
}

static const dp4_effect *find_algorithm(unsigned algorithm) {
  size_t count = 0;
  const dp4_effect *const *effects = dp4_effect_list(&count);
  for (size_t index = 0; index < count; index++) {
    // The framework's own stand-in claims algorithm 0, which is No Effect.
    if (strcmp(effects[index]->name, "selftest") != 0 && effects[index]->algorithm == algorithm) {
      return effects[index];
    }
  }
  return NULL;
}

/* The dump's sixteen-bit stereo pairs as Q15 words. */
static long read_pairs(const char *line, const char *key, int32_t *out, long cap) {
  unsigned char bytes[8 * MAX_FRAMES];
  long const length = read_hex(line, key, bytes, (long)sizeof bytes);
  if (length < 0 || (length % 4) != 0 || length / 4 > cap) {
    return -1;
  }
  long const frames = length / 4;
  for (long frame = 0; frame < frames; frame++) {
    for (unsigned channel = 0; channel < DP4_CHANNELS; channel++) {
      unsigned const at = (unsigned)(frame * 4 + channel * 2);
      unsigned const word = ((unsigned)bytes[at] << 8) | bytes[at + 1u];
      out[frame * 2 + channel] = (word & 0x8000u) != 0u ? (int32_t)word - 0x10000 : (int32_t)word;
    }
  }
  return frames;
}

static void check_line(const char *line) {
  long const preset = read_number(line, "\"preset\":");
  long const frames = read_number(line, "\"frames\":");
  long const algorithm = read_number(line, "\"algorithm\":");
  if (preset < 0 || frames <= 0 || frames > MAX_FRAMES || algorithm < 0) {
    fail("preset", "the dump line carries no preset, frame count or algorithm");
    return;
  }
  unsigned char values[DP4_EFFECT_VALUES_BYTES + 2];
  long const length = read_hex(line, "\"values\":\"", values, (long)sizeof values);
  if (length != (long)DP4_EFFECT_VALUES_BYTES) {
    fail("preset", "the dump line carries no value array");
    return;
  }
  const dp4_effect *effect = find_algorithm((unsigned)algorithm);
  if (effect == NULL) {
    printf("preset %ld: algorithm %ld has no library effect\n", preset, algorithm);
    failures++;
    return;
  }
  static int32_t in[2 * MAX_FRAMES];
  static int32_t want[2 * MAX_FRAMES];
  static int32_t got[2 * MAX_FRAMES];
  long const in_frames = read_pairs(line, "\"in\":\"", in, MAX_FRAMES);
  long const out_frames = read_pairs(line, "\"out\":\"", want, MAX_FRAMES);
  if (in_frames != frames || out_frames != frames) {
    fail("preset", "the dump's script is not its frame count");
    return;
  }
  int32_t knobs[64];
  if (effect->knobs > sizeof knobs / sizeof knobs[0]) {
    fail("preset", "an effect has more knobs than the check holds");
    return;
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    knobs[knob] = knob_value(&effect->knob[knob], values);
  }
  void *instance = effect->open(knobs);
  if (instance == NULL) {
    fail("preset", "an effect refused the preset's knob vector");
    return;
  }
  for (long frame = 0; frame < frames; frame++) {
    effect->frame(instance, in + (2 * frame), got + (2 * frame));
  }
  long worst = 0;
  long first_bad = -1;
  for (long frame = 0; frame < frames; frame++) {
    for (unsigned channel = 0; channel < DP4_CHANNELS; channel++) {
      long const delta = labs((long)got[2 * frame + channel] - want[2 * frame + channel]);
      if (delta > worst) {
        worst = delta;
      }
      if (delta != 0 && first_bad < 0) {
        first_bad = frame;
      }
    }
  }
  printf("preset %ld (%s): %ld frames, %s", preset, effect->name, frames,
         worst == 0 ? "bit-exact" : "DIFFERS");
  if (worst != 0) {
    printf(" (worst %ld, first at frame %ld)", worst, first_bad);
    failures++;
  }
  printf("\n");
  effect->close(instance);
}

int main(void) {
  static char line[1 << 17];
  long presets = 0;
  if (fgets(line, (int)sizeof line, stdin) == NULL) {
    fprintf(stderr, "usage: dp4_preset_audio < dump.jsonl\n");
    return 1;
  }
  do {
    if (strstr(line, "\"preset\":") != NULL) {
      check_line(line);
      presets++;
    }
  } while (fgets(line, (int)sizeof line, stdin) != NULL);
  printf("preset audio: %ld preset(s), %d failing\n", presets, failures);
  return failures == 0 ? 0 : 1;
}
