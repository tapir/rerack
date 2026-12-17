/* The checker: replays the recorded firmware answers through the native library,
 * offline, and checks the host-facing pieces the firmware has no answer for.
 * Prints one PASS or FAIL line per item, at most DETAIL_MAX detail lines per
 * item, and exits non-zero when anything failed. */
#include "ifx.h"
#include "ifx_align.h"
#include "ifx_dsp_math.h"
#include "ifx_effect.h"
#include "ifx_fixture.h"
#include "ifx_mixer_core.h"
#include "ifx_process.h"
#include "ifx_signal.h"
#include "ifx_tables.h"

#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FIXTURE_DIR "tests/fixtures"
#define DETAIL_MAX 500u
#define HOST_FRAMES 4096u

#define IFX_EFFECT_POINTER(name) &ifx_effect_##name,
static const ifx_effect *const k_effects[] = {IFX_EFFECTS(IFX_EFFECT_POINTER)};
#undef IFX_EFFECT_POINTER

/* --- the knob lists ------------------------------------------------------ */

/* A row of an IFX_X_SETUP_KNOBS list: the key its host knows it by, the label the firmware prints,
 * the inclusive window setup clamps it to and the configuration's factory preset. */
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

static const list_knob k_reverb_knobs[] = {IFX_REVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_delay_knobs[] = {IFX_DELAY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_chorus8_knobs[] = {IFX_CHORUS8_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_pitch_knobs[] = {IFX_PITCH_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_chorus_reverb_knobs[] = {IFX_CHORUS_REVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_pitch_reverb_knobs[] = {IFX_PITCH_REVERB_SETUP_KNOBS(KNOB_ROW)};

#undef KNOB_ROW

static const knob_list k_knob_lists[] = {
    {"reverb", k_reverb_knobs, KNOB_COUNT(k_reverb_knobs)},
    {"delay", k_delay_knobs, KNOB_COUNT(k_delay_knobs)},
    {"chorus8", k_chorus8_knobs, KNOB_COUNT(k_chorus8_knobs)},
    {"pitch", k_pitch_knobs, KNOB_COUNT(k_pitch_knobs)},
    {"chorus_reverb", k_chorus_reverb_knobs, KNOB_COUNT(k_chorus_reverb_knobs)},
    {"pitch_reverb", k_pitch_reverb_knobs, KNOB_COUNT(k_pitch_reverb_knobs)},
};

#undef KNOB_COUNT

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

static uint32_t next_random(uint32_t *state) {
  *state = *state * 1664525u + 1013904223u;
  return *state >> 8;
}

/* --- the tables fixture -------------------------------------------------- */

typedef struct {
  const char *name;
  const int32_t *words;
  uint32_t count;
} native_table;

static const native_table k_tables[] = {
    {"ifx_level_table", ifx_level_table, IFX_LEVEL_TABLE_WORDS},
    {"ifx_pan_table", ifx_pan_table, IFX_PAN_TABLE_WORDS},
    {"ifx_hush_threshold_table", ifx_hush_threshold_table, IFX_HUSH_THRESHOLD_TABLE_WORDS},
    {"ifx_hush_slope_table", ifx_hush_slope_table, IFX_HUSH_SLOPE_TABLE_WORDS},
    {"ifx_hush_release_table", ifx_hush_release_table, IFX_HUSH_RELEASE_TABLE_WORDS},
    {"ifx_ducker_release_table", ifx_ducker_release_table, IFX_DUCKER_RELEASE_TABLE_WORDS},
    {"ifx_gate_decay_table", ifx_gate_decay_table, IFX_GATE_DECAY_TABLE_WORDS},
    {"ifx_gate_hold_table", ifx_gate_hold_table, IFX_GATE_HOLD_TABLE_WORDS},
    {"ifx_coarse_pitch_table", ifx_coarse_pitch_table, IFX_COARSE_PITCH_TABLE_WORDS},
    {"ifx_fine_pitch_table", ifx_fine_pitch_table, IFX_FINE_PITCH_TABLE_WORDS},
    {"ifx_reverb_type_table", &ifx_reverb_type_table[0][0],
     IFX_REVERB_TYPE_COUNT * IFX_REVERB_TYPE_TABLE_WORDS},
    {"ifx_direct_table", ifx_direct_table, IFX_DIRECT_TABLE_WORDS},
};

#define TABLE_COUNT (sizeof k_tables / sizeof k_tables[0])

static const native_table *find_table(const char *name) {
  for (size_t i = 0; i < TABLE_COUNT; i++) {
    if (strcmp(name, k_tables[i].name) == 0) {
      return &k_tables[i];
    }
  }
  return NULL;
}

/* Every table ifx_tables.c keeps, word for word against the firmware's, and
 * every effect knob's window against the MCU's parameter table. */
static unsigned check_tables(void) {
  item_failures = 0;
  item_shown = 0;
  ifx_fixture fixture;
  if (ifx_fixture_load(&fixture, FIXTURE_DIR "/tables.bin") != 0) {
    printf("%-17s FAIL  cannot load " FIXTURE_DIR "/tables.bin\n", "tables");
    return 1;
  }
  uint32_t index_count = 0;
  uint32_t index_size = 0;
  uint32_t word_count = 0;
  uint32_t word_size = 0;
  const void *index_records =
      ifx_fixture_records(&fixture, IFX_FIX_TABLE_INDEX, &index_count, &index_size);
  const void *words = ifx_fixture_records(&fixture, IFX_FIX_TABLE_WORDS, &word_count, &word_size);
  unsigned matched = 0;
  if (index_records == NULL || words == NULL || index_size != IFX_FIX_TABLE_INDEX_SIZE ||
      word_size != IFX_FIX_TABLE_WORDS_SIZE) {
    detail("the fixture holds no usable table sections");
    failed();
    goto done;
  }
  unsigned char seen[TABLE_COUNT];
  memset(seen, 0, sizeof seen);
  ifx_fixture_table window;
  int have_window = 0;
  for (uint32_t record = 0; record < index_count; record++) {
    ifx_fixture_table index;
    ifx_fixture_get_table((const unsigned char *)index_records + (size_t)index_size * record,
                          &index);
    if (index.first > word_count || index.count > word_count - index.first) {
      detail("%s runs past the fixture's table words", index.name);
      failed();
      continue;
    }
    if (strcmp(index.name, "mcu_window_table") == 0) {
      window = index;
      have_window = 1;
      continue;
    }
    const native_table *table = find_table(index.name);
    if (table == NULL) {
      detail("the fixture holds %s, which the library does not", index.name);
      failed();
      continue;
    }
    if (index.count != table->count) {
      detail("%s is %u words, the library has %u", index.name, (unsigned)index.count,
             (unsigned)table->count);
      failed();
      continue;
    }
    seen[table - k_tables] = 1;
    for (uint32_t word = 0; word < index.count; word++) {
      const int32_t want = ifx_fixture_get_word((const unsigned char *)words +
                                                word_size * (size_t)(index.first + word));
      const int32_t got = table->words[word];
      if (want != got) {
        detail("%s word %u: %06X, firmware %06X", index.name, (unsigned)word,
               (uint32_t)got & 0xFFFFFFu, (uint32_t)want & 0xFFFFFFu);
        failed();
        break;
      }
    }
  }
  unsigned missing = 0;
  for (size_t i = 0; i < TABLE_COUNT; i++) {
    if (seen[i] != 0u) {
      matched++;
    } else if (missing++ == 0u) {
      detail("the fixture holds no %s", k_tables[i].name);
      failed();
    }
  }
  if (missing != 0u) {
    detail("the fixture covers %u of the %u tables", matched, (unsigned)TABLE_COUNT);
    failed();
  }

  if (have_window == 0) {
    detail("the fixture holds no mcu_window_table");
    failed();
  } else {
    for (unsigned e = 0; e < sizeof k_effects / sizeof k_effects[0]; e++) {
      const ifx_effect *effect = k_effects[e];
      for (unsigned knob = 0; knob < effect->knobs; knob++) {
        const ifx_effect_knob *record = &effect->knob[knob];
        if (record->param < 0 || (uint32_t)record->param >= window.count) {
          detail("%s %s: parameter %d is outside the window table", effect->name, record->name,
                 record->param);
          failed();
          continue;
        }
        const int32_t limit =
            ifx_fixture_get_word((const unsigned char *)words +
                                 word_size * (size_t)(window.first + (uint32_t)record->param));
        if (record->min != 0 || record->max + 1 != limit) {
          detail("%s %s: min %d max %d, window %d", effect->name, record->name, record->min,
                 record->max, (int)limit);
          failed();
        }
      }
    }
  }

done:
  ifx_fixture_free(&fixture);
  int ok = item_failures == 0;
  printf("%-17s %s  %u tables, %u words\n", "tables", ok ? "PASS" : "FAIL", index_count,
         word_count);
  return ok ? 0 : 1;
}

/* --- the process entry points ------------------------------------------- */

typedef struct {
  int32_t bias;
  int32_t scale;
} ifx_host_config;

typedef struct {
  ifx_process_block block;
  int32_t blocks;
} ifx_host_state;

static void host_state_init(ifx_host_state *state, const ifx_host_config *config) {
  (void)config;
  ifx_process_block_init(&state->block);
  state->blocks = 0;
}

/* Wrap an integer to a valid Q23 word. */
static int32_t host_word(int64_t value) { return ifx_s24((uint32_t)(int32_t)value); }

/* Each block writes a running sum of its input, so a reordered frame shows, and
 * adds the block counter and the config of the frame that completed it. */
static void host_block(ifx_host_state *state, const ifx_host_config *config,
                       const int32_t in[IFX_BLOCK_FRAMES], int32_t out_l[IFX_BLOCK_FRAMES],
                       int32_t out_r[IFX_BLOCK_FRAMES]) {
  int64_t run = 0;
  for (unsigned i = 0; i < IFX_BLOCK_FRAMES; i++) {
    run += in[i];
    out_l[i] = host_word(run + config->bias + state->blocks);
    out_r[i] = host_word(-run + config->scale * (int64_t)(i + 1u) + state->blocks);
  }
  state->blocks++;
}

void ifx_host_process_split(ifx_host_state *state, const ifx_host_config *config, const int32_t *in,
                            int32_t *out_l, int32_t *out_r, size_t frames);
void ifx_host_process_f32(ifx_host_state *state, const ifx_host_config *config, const float *in_l,
                          const float *in_r, float *out_l, float *out_r, size_t frames);
void ifx_host_process_interleaved(ifx_host_state *state, const ifx_host_config *config,
                                  const int32_t *in, int32_t *out, size_t frames);
void ifx_host_process_frame(ifx_host_state *state, const ifx_host_config *config, int32_t in,
                            int32_t out[2]);

IFX_PROCESS_DEFINE(host, host_block)

typedef enum {
  HOST_SPLIT,
  HOST_FLOAT,
  HOST_INTERLEAVED,
  HOST_FRAME,
} host_mode;

static size_t next_chunk(uint32_t *seed, size_t remaining, unsigned *index) {
  static const size_t k_sizes[] = {0u, 1u, 31u, 32u, 33u, 7u, 64u, 255u, 512u, 1024u, 3u, 0u, 1u};
  size_t count;
  if (*index < sizeof k_sizes / sizeof k_sizes[0]) {
    count = k_sizes[(*index)++];
  } else {
    count = 1u + next_random(seed) % 200u;
  }
  return count > remaining ? remaining : count;
}

/* One pass through one entry point with the same chunk plan for every mode. */
static int host_render(host_mode mode, const int32_t *in, size_t frames,
                       const ifx_host_config *config, int32_t *left, int32_t *right,
                       uint32_t seed) {
  ifx_host_state state;
  host_state_init(&state, config);
  if (mode == HOST_FLOAT) {
    float *fin = malloc(frames * sizeof *fin);
    float *fl = malloc(frames * sizeof *fl);
    float *fr = malloc(frames * sizeof *fr);
    if (fin == NULL || fl == NULL || fr == NULL) {
      free(fin);
      free(fl);
      free(fr);
      return -1;
    }
    for (size_t i = 0; i < frames; i++) {
      fin[i] = (float)in[i] * 0x1p-23f;
    }
    size_t pos = 0;
    unsigned index = 0;
    while (pos < frames) {
      size_t count = next_chunk(&seed, frames - pos, &index);
      ifx_host_process_f32(&state, config, fin + pos, fin + pos, fl + pos, fr + pos, count);
      pos += count;
    }
    ifx_f32_to_q23(left, fl, frames);
    ifx_f32_to_q23(right, fr, frames);
    free(fin);
    free(fl);
    free(fr);
    return 0;
  }
  if (mode == HOST_INTERLEAVED) {
    int32_t *pairs = malloc(2u * frames * sizeof *pairs);
    if (pairs == NULL) {
      return -1;
    }
    size_t pos = 0;
    unsigned index = 0;
    while (pos < frames) {
      size_t count = next_chunk(&seed, frames - pos, &index);
      ifx_host_process_interleaved(&state, config, in + pos, pairs + 2u * pos, count);
      pos += count;
    }
    for (size_t i = 0; i < frames; i++) {
      left[i] = pairs[2u * i];
      right[i] = pairs[2u * i + 1u];
    }
    free(pairs);
    return 0;
  }
  if (mode == HOST_FRAME) {
    for (size_t i = 0; i < frames; i++) {
      int32_t out[2];
      ifx_host_process_frame(&state, config, in[i], out);
      left[i] = out[0];
      right[i] = out[1];
    }
    return 0;
  }
  size_t pos = 0;
  unsigned index = 0;
  while (pos < frames) {
    size_t count = next_chunk(&seed, frames - pos, &index);
    ifx_host_process_split(&state, config, in + pos, left + pos, right + pos, count);
    pos += count;
  }
  return 0;
}

/* The float entry point with two independent inputs, in random chunks. */
static void host_render_stereo(const float *in_l, const float *in_r, size_t frames,
                               const ifx_host_config *config, float *out_l, float *out_r,
                               uint32_t seed) {
  ifx_host_state state;
  host_state_init(&state, config);
  size_t pos = 0;
  unsigned index = 0;
  while (pos < frames) {
    size_t count = next_chunk(&seed, frames - pos, &index);
    ifx_host_process_f32(&state, config, in_l + pos, in_r + pos, out_l + pos, out_r + pos, count);
    pos += count;
  }
}

/* Exactly 32 frames of zero rest output, then the block's answer; the config of
 * the frame that completed the block is the one it uses. */
static unsigned check_latency(void) {
  item_failures = 0;
  item_shown = 0;
  static int32_t in[96];
  static int32_t out_l[96];
  static int32_t out_r[96];
  const ifx_host_config a = {1000, 3};
  const ifx_host_config b = {-2000, 5};
  ifx_host_state state;
  host_state_init(&state, &a);
  for (unsigned i = 0; i < 96u; i++) {
    in[i] = (int32_t)((i * 7919u) % 1000003u) - 500000;
    const ifx_host_config *config = i == 31u ? &b : &a;
    int32_t out[2];
    ifx_host_process_frame(&state, config, in[i], out);
    out_l[i] = out[0];
    out_r[i] = out[1];
  }
  int ok = 1;
  for (unsigned i = 0; i < 32u; i++) {
    if (out_l[i] != 0 || out_r[i] != 0) {
      detail("output frame %u is not the rest output", i);
      failed();
      ok = 0;
      break;
    }
  }
  for (unsigned block = 0; block < 2u && ok != 0; block++) {
    const ifx_host_config *config = block == 0u ? &b : &a;
    int64_t run = 0;
    for (unsigned i = 0; i < 32u; i++) {
      run += in[32u * block + i];
      const int32_t want_l = host_word(run + config->bias + (int32_t)block);
      const int32_t want_r = host_word(-run + config->scale * (int64_t)(i + 1u) + (int32_t)block);
      const unsigned at = 32u * (block + 1u) + i;
      if (out_l[at] != want_l || out_r[at] != want_r) {
        detail("output frame %u is not block %u's answer", at, block);
        failed();
        ok = 0;
        break;
      }
    }
  }
  printf("%-17s %s  %u frames, config at the completing frame\n", "host/latency",
         item_failures == 0 ? "PASS" : "FAIL", 96u);
  return item_failures == 0 ? 0 : 1;
}

static unsigned check_entry_points(void) {
  item_failures = 0;
  item_shown = 0;
  int32_t *in = malloc(HOST_FRAMES * sizeof *in);
  int32_t *want_l = malloc(HOST_FRAMES * sizeof *want_l);
  int32_t *want_r = malloc(HOST_FRAMES * sizeof *want_r);
  int32_t *got_l = malloc(HOST_FRAMES * sizeof *got_l);
  int32_t *got_r = malloc(HOST_FRAMES * sizeof *got_r);
  if (in == NULL || want_l == NULL || want_r == NULL || got_l == NULL || got_r == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  const ifx_host_config config = {12345, 7};
  uint32_t state = 0x12345678u;
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    state = state * 1664525u + 1013904223u;
    in[i] = (int32_t)(state >> 8) - 0x800000;
  }
  in[0] = 0x7FFFFF;
  in[1] = -0x800000;
  in[2] = 0;
  if (host_render(HOST_SPLIT, in, HOST_FRAMES, &config, want_l, want_r, 0x9E3779B9u) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }
  const host_mode modes[] = {HOST_FLOAT, HOST_INTERLEAVED, HOST_FRAME};
  const char *const names[] = {"float", "interleaved", "frame"};
  for (size_t mode = 0; mode < sizeof modes / sizeof modes[0]; mode++) {
    if (host_render(modes[mode], in, HOST_FRAMES, &config, got_l, got_r, 0x9E3779B9u) != 0) {
      detail("%s: out of memory", names[mode]);
      failed();
      continue;
    }
    for (size_t i = 0; i < HOST_FRAMES; i++) {
      if (got_l[i] != want_l[i] || got_r[i] != want_r[i]) {
        detail("%s differs at frame %zu: L %d/%d R %d/%d", names[mode], i, (int)got_l[i],
               (int)want_l[i], (int)got_r[i], (int)want_r[i]);
        failed();
        break;
      }
    }
  }
done:
  free(in);
  free(want_l);
  free(want_r);
  free(got_l);
  free(got_r);
  printf("%-17s %s  %u frames through four entry points, both float inputs equal\n", "host/entries",
         item_failures == 0 ? "PASS" : "FAIL", HOST_FRAMES);
  return item_failures == 0 ? 0 : 1;
}

/* The float entry point's front end: the one word the DSP sees is the mean of
 * the two channels, so either channel alone reaches the effect and the two act
 * alike. */
static unsigned check_stereo(void) {
  item_failures = 0;
  item_shown = 0;
  float *left = malloc(HOST_FRAMES * sizeof *left);
  float *right = malloc(HOST_FRAMES * sizeof *right);
  float *mixed = malloc(HOST_FRAMES * sizeof *mixed);
  float *out_l = malloc(HOST_FRAMES * sizeof *out_l);
  float *out_r = malloc(HOST_FRAMES * sizeof *out_r);
  int32_t *mean_word = malloc(HOST_FRAMES * sizeof *mean_word);
  int32_t *want_l = malloc(HOST_FRAMES * sizeof *want_l);
  int32_t *want_r = malloc(HOST_FRAMES * sizeof *want_r);
  int32_t *got_l = malloc(HOST_FRAMES * sizeof *got_l);
  int32_t *got_r = malloc(HOST_FRAMES * sizeof *got_r);
  if (left == NULL || right == NULL || mixed == NULL || out_l == NULL || out_r == NULL ||
      mean_word == NULL || want_l == NULL || want_r == NULL || got_l == NULL || got_r == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  const ifx_host_config config = {-777, 3};
  uint32_t state = 0x51ED270Bu;
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    left[i] = (float)((int32_t)(next_random(&state) & 0xFFFFFFu) - 0x800000) * 0x1p-23f;
    right[i] = (float)((int32_t)(next_random(&state) & 0xFFFFFFu) - 0x800000) * 0x1p-23f;
    mixed[i] = 0.5f * (left[i] + right[i]);
  }
  ifx_f32_to_q23(mean_word, mixed, HOST_FRAMES);
  if (host_render(HOST_SPLIT, mean_word, HOST_FRAMES, &config, want_l, want_r, 0x77u) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }
  host_render_stereo(left, right, HOST_FRAMES, &config, out_l, out_r, 0x77u);
  ifx_f32_to_q23(got_l, out_l, HOST_FRAMES);
  ifx_f32_to_q23(got_r, out_r, HOST_FRAMES);
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    if (got_l[i] != want_l[i] || got_r[i] != want_r[i]) {
      detail("frame %zu is L %d R %d, the mean of both channels L %d R %d", i, (int)got_l[i],
             (int)got_r[i], (int)want_l[i], (int)want_r[i]);
      failed();
      break;
    }
  }
  memset(left, 0, HOST_FRAMES * sizeof *left);
  host_render_stereo(left, right, HOST_FRAMES, &config, out_l, out_r, 0x77u);
  int silent = 1;
  for (size_t i = IFX_BLOCK_FRAMES; i < HOST_FRAMES; i++) {
    if (out_l[i] != 0.0f || out_r[i] != 0.0f) {
      silent = 0;
      break;
    }
  }
  if (silent != 0) {
    detail("a signal on the right input alone does not reach the effect");
    failed();
  }
  ifx_f32_to_q23(got_l, out_l, HOST_FRAMES);
  ifx_f32_to_q23(got_r, out_r, HOST_FRAMES);
  host_render_stereo(right, left, HOST_FRAMES, &config, out_l, out_r, 0x77u);
  ifx_f32_to_q23(want_l, out_l, HOST_FRAMES);
  ifx_f32_to_q23(want_r, out_r, HOST_FRAMES);
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("the left and right inputs do not act alike");
    failed();
  }
done:
  free(left);
  free(right);
  free(mixed);
  free(out_l);
  free(out_r);
  free(mean_word);
  free(want_l);
  free(want_r);
  free(got_l);
  free(got_r);
  printf("%-17s %s  %u frames, the mean of two channels\n", "host/stereo",
         item_failures == 0 ? "PASS" : "FAIL", HOST_FRAMES);
  return item_failures == 0 ? 0 : 1;
}

static unsigned check_in_place(void) {
  item_failures = 0;
  item_shown = 0;
  int32_t *in = malloc(HOST_FRAMES * sizeof *in);
  int32_t *want_l = malloc(HOST_FRAMES * sizeof *want_l);
  int32_t *want_r = malloc(HOST_FRAMES * sizeof *want_r);
  int32_t *got_l = malloc(HOST_FRAMES * sizeof *got_l);
  int32_t *got_r = malloc(HOST_FRAMES * sizeof *got_r);
  float *fin = malloc(HOST_FRAMES * sizeof *fin);
  float *fout = malloc(HOST_FRAMES * sizeof *fout);
  if (in == NULL || want_l == NULL || want_r == NULL || got_l == NULL || got_r == NULL ||
      fin == NULL || fout == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  const ifx_host_config config = {-321, 4};
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    in[i] = (int32_t)((i * 15485863u) % 16777216u) - 0x800000;
    fin[i] = (float)in[i] * 0x1p-23f;
  }
  if (host_render(HOST_SPLIT, in, HOST_FRAMES, &config, want_l, want_r, 0x5A5A5A5Au) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }

  int32_t *copy = malloc(HOST_FRAMES * sizeof *copy);
  if (copy == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  memcpy(copy, in, HOST_FRAMES * sizeof *in);
  ifx_host_state state;
  host_state_init(&state, &config);
  ifx_host_process_split(&state, &config, copy, copy, got_r, HOST_FRAMES);
  if (memcmp(copy, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("split with the left output in place differs");
    failed();
  }
  memcpy(copy, in, HOST_FRAMES * sizeof *in);
  host_state_init(&state, &config);
  ifx_host_process_split(&state, &config, copy, got_l, copy, HOST_FRAMES);
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(copy, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("split with the right output in place differs");
    failed();
  }

  for (size_t i = 0; i < HOST_FRAMES; i++) {
    fin[i] = (float)in[i] * 0x1p-23f;
  }
  host_state_init(&state, &config);
  ifx_host_process_f32(&state, &config, fin, fin, fin, fout, HOST_FRAMES);
  ifx_f32_to_q23(got_l, fin, HOST_FRAMES);
  ifx_f32_to_q23(got_r, fout, HOST_FRAMES);
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("float with the left output in place differs");
    failed();
  }
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    fin[i] = (float)in[i] * 0x1p-23f;
  }
  host_state_init(&state, &config);
  ifx_host_process_f32(&state, &config, fin, fin, fout, fin, HOST_FRAMES);
  ifx_f32_to_q23(got_l, fout, HOST_FRAMES);
  ifx_f32_to_q23(got_r, fin, HOST_FRAMES);
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("float with the right output in place differs");
    failed();
  }
  free(copy);
done:
  free(in);
  free(want_l);
  free(want_r);
  free(got_l);
  free(got_r);
  free(fin);
  free(fout);
  printf("%-17s %s  split and float in place\n", "host/in-place",
         item_failures == 0 ? "PASS" : "FAIL");
  return item_failures == 0 ? 0 : 1;
}

static unsigned check_junk(void) {
  item_failures = 0;
  item_shown = 0;
  int32_t *clean = malloc(HOST_FRAMES * sizeof *clean);
  int32_t *dirty = malloc(HOST_FRAMES * sizeof *dirty);
  int32_t *want_l = malloc(HOST_FRAMES * sizeof *want_l);
  int32_t *want_r = malloc(HOST_FRAMES * sizeof *want_r);
  int32_t *got_l = malloc(HOST_FRAMES * sizeof *got_l);
  int32_t *got_r = malloc(HOST_FRAMES * sizeof *got_r);
  if (clean == NULL || dirty == NULL || want_l == NULL || want_r == NULL || got_l == NULL ||
      got_r == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  const ifx_host_config config = {7, 2};
  for (size_t i = 0; i < HOST_FRAMES; i++) {
    clean[i] = (int32_t)(((i * 2654435761u) >> 8) & 0xFFFFFFu) - 0x800000;
    dirty[i] = (int32_t)((uint32_t)clean[i] | 0x5A000000u);
  }
  if (host_render(HOST_SPLIT, clean, HOST_FRAMES, &config, want_l, want_r, 0x1234u) != 0 ||
      host_render(HOST_SPLIT, dirty, HOST_FRAMES, &config, got_l, got_r, 0x1234u) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("split reads bits above 23");
    failed();
  }
  if (host_render(HOST_INTERLEAVED, dirty, HOST_FRAMES, &config, got_l, got_r, 0x1234u) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("interleaved reads bits above 23");
    failed();
  }
  if (host_render(HOST_FRAME, dirty, HOST_FRAMES, &config, got_l, got_r, 0x1234u) != 0) {
    detail("out of memory");
    failed();
    goto done;
  }
  if (memcmp(got_l, want_l, HOST_FRAMES * sizeof *want_l) != 0 ||
      memcmp(got_r, want_r, HOST_FRAMES * sizeof *want_r) != 0) {
    detail("frame reads bits above 23");
    failed();
  }
done:
  free(clean);
  free(dirty);
  free(want_l);
  free(want_r);
  free(got_l);
  free(got_r);
  printf("%-17s %s  upper input bits ignored\n", "host/junk", item_failures == 0 ? "PASS" : "FAIL");
  return item_failures == 0 ? 0 : 1;
}

/* --- the analog stages -------------------------------------------------- */

#define ANALOG_FRAMES 16384u
#define ANALOG_BLOCKS (ANALOG_FRAMES / IFX_BLOCK_FRAMES)

typedef struct {
  int left;   /* L DIR LVL */
  int right;  /* R DIR LVL */
  int post;   /* DIRECT HUSH */
  int direct; /* analog_direct as passed, before setup clamps it */
  int output; /* output_level as passed */
} analog_setting;

/* The setting at input frame `frame`, turned mid-block every 64 frames: every
 * DIR LVL with L and R apart, POST, the switch past both ends of its window
 * and off, the defaults for the full-scale input, every OUTPUT LEVEL, past
 * both ends of its window, then turns 7 frames apart. */
static analog_setting analog_schedule(uint32_t frame) {
  analog_setting setting = {58, 46, 0, 1, 100};
  const uint32_t step = (frame + 47u) / 64u;
  if (step < 59u) {
    setting.left = (int)step;
    setting.right = 58 - (int)step;
  } else if (step < 66u) {
    setting.post = 1;
  } else if (step < 70u) {
    setting.direct = 2;
  } else if (step < 74u) {
    setting.direct = -1;
  } else if (step < 78u) {
    setting.direct = 0;
  } else if (step >= 128u && step < 229u) {
    setting.output = (int)step - 128;
  } else if (step >= 229u && step < 233u) {
    setting.output = -1;
  } else if (step >= 233u && step < 237u) {
    setting.output = 101;
  } else if (step >= 237u) {
    setting.output = (int)((frame / 7u * 37u) % 101u);
  }
  return setting;
}

/* Noise with junk above bit 23 and the extremes, and a full-scale square
 * whose dry and wet add past both rails. */
static int32_t analog_input(uint32_t frame, uint32_t *seed) {
  const uint32_t step = (frame + 47u) / 64u;
  if (step >= 78u && step < 128u) {
    return (frame / 512u) % 2u == 0u ? 0x7FFFFF : -0x800000;
  }
  const uint32_t random = next_random(seed);
  if (frame % 101u == 0u) {
    return (frame / 101u) % 2u == 0u ? 0x7FFFFF : -0x800000;
  }
  const int32_t word = (int32_t)(random & 0xFFFFFFu) - 0x800000;
  return (frame & 1u) != 0u ? (int32_t)((uint32_t)word | 0xA5000000u) : word;
}

static int analog_find(const ifx_effect *effect, int param) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    if (effect->knob[knob].param == param) {
      return (int)knob;
    }
  }
  return -1;
}

static int analog_apply(const ifx_effect *effect, void *instance, const int knob[3],
                        const analog_setting *setting, int direct, int output) {
  return effect->set_knob(instance, (unsigned)knob[0], setting->left) != 0 ||
                 effect->set_knob(instance, (unsigned)knob[1], setting->right) != 0 ||
                 effect->set_knob(instance, (unsigned)knob[2], setting->post) != 0 ||
                 effect->set_analog(instance, direct, output) != 0
             ? -1
             : 0;
}

/* The latch a setting selects: the MCU's byte at PRE, zero at POST or with
 * the switch off after clamping. */
static int32_t analog_latch(const analog_setting *setting, int level) {
  return setting->direct >= 1 && setting->post == 0 ? ifx_direct_table[level] : 0;
}

/* OUTPUT LEVEL's gain, 0x10000 at 100 % after clamping. */
static int64_t analog_gain(const analog_setting *setting) {
  const int level = setting->output < 0 ? 0 : (setting->output > 100 ? 100 : setting->output);
  return ((int64_t)level * 0x10000 + 50) / 100;
}

#define ANALOG_RAMP_FRAMES 1024

/* The two latches in 2^-16 units and the gain, gliding together: a new target
 * restarts the ramp from where they are, along a smoothstep over
 * ANALOG_RAMP_FRAMES. */
typedef struct {
  int64_t level[3];
  int64_t from[3];
  int64_t to[3];
  int64_t pos;
} analog_ramp;

static void analog_ramp_target(analog_ramp *ramp, const analog_setting *setting) {
  const int64_t target[3] = {analog_latch(setting, setting->left) * 0x10000,
                             analog_latch(setting, setting->right) * 0x10000, analog_gain(setting)};
  if (memcmp(target, ramp->to, sizeof target) != 0) {
    memcpy(ramp->from, ramp->level, sizeof ramp->from);
    memcpy(ramp->to, target, sizeof ramp->to);
    ramp->pos = 0;
  }
}

static void analog_ramp_step(analog_ramp *ramp) {
  if (ramp->pos == ANALOG_RAMP_FRAMES) {
    return;
  }
  const int64_t x = ++ramp->pos;
  const int64_t share = x * x * (3 * ANALOG_RAMP_FRAMES - 2 * x); /* in 2^-30 units */
  for (unsigned word = 0; word < 3u; word++) {
    ramp->level[word] =
        ramp->from[word] + (((ramp->to[word] - ramp->from[word]) * share + (1 << 29)) >> 30);
  }
}

/* Two instances on the same input and turns: one with the analog stages as
 * every fixture runs them (direct off, output 100 %), one as scheduled. The
 * second must be the first plus the dry, saturated, then scaled by the
 * output gain, the latches and the gain gliding to each block's setting. */
static void check_analog_effect(const ifx_effect *effect, unsigned *high, unsigned *low) {
  const int knob[3] = {analog_find(effect, 3), analog_find(effect, 4), analog_find(effect, 5)};
  if (knob[0] < 0 || knob[1] < 0 || knob[2] < 0) {
    detail("%s: no L DIR LVL, R DIR LVL or DIRECT HUSH knob", effect->name);
    failed();
    return;
  }
  int32_t values[64];
  for (unsigned k = 0; k < effect->knobs; k++) {
    values[k] = effect->knob[k].def;
  }
  void *off = effect->open(values);
  void *on = effect->open(values);
  int32_t *in = malloc(ANALOG_FRAMES * sizeof *in);
  int32_t (*want)[2] = malloc(ANALOG_FRAMES * sizeof *want);
  int32_t (*got)[2] = malloc(ANALOG_FRAMES * sizeof *got);
  analog_setting *block = malloc((ANALOG_BLOCKS + 1u) * sizeof *block);
  if (off == NULL || on == NULL || in == NULL || want == NULL || got == NULL || block == NULL) {
    detail("%s: out of memory", effect->name);
    failed();
    goto done;
  }
  /* block[0] is what the instances opened with; block[b + 1] is block b's. */
  block[0] = (analog_setting){0, 0, 0, 0, 100};
  uint32_t seed = 0xD1EC7u;
  analog_setting current = {-1, -1, -1, -1, -1};
  for (uint32_t frame = 0; frame < ANALOG_FRAMES; frame++) {
    const analog_setting next = analog_schedule(frame);
    if (memcmp(&next, &current, sizeof next) != 0) {
      current = next;
      if (analog_apply(effect, off, knob, &current, 0, 100) != 0 ||
          analog_apply(effect, on, knob, &current, current.direct, current.output) != 0) {
        detail("%s: setup failed at frame %u", effect->name, (unsigned)frame);
        failed();
        goto done;
      }
    }
    in[frame] = analog_input(frame, &seed);
    effect->frame(off, in[frame], want[frame]);
    effect->frame(on, in[frame], got[frame]);
    if (frame % IFX_BLOCK_FRAMES == IFX_BLOCK_FRAMES - 1u) {
      block[frame / IFX_BLOCK_FRAMES + 1u] = current;
    }
  }
  analog_ramp ramp = {.pos = ANALOG_RAMP_FRAMES};
  analog_ramp_target(&ramp, &block[0]);
  memcpy(ramp.level, ramp.to, sizeof ramp.level);
  ramp.pos = ANALOG_RAMP_FRAMES;
  for (uint32_t frame = 0; frame < ANALOG_FRAMES; frame++) {
    int32_t expect[2] = {want[frame][0], want[frame][1]};
    if (frame >= IFX_BLOCK_FRAMES) {
      if (frame % IFX_BLOCK_FRAMES == 0u) {
        analog_ramp_target(&ramp, &block[frame / IFX_BLOCK_FRAMES]);
      }
      analog_ramp_step(&ramp);
      const int64_t dry = -(int64_t)ifx_s24((uint32_t)in[frame - IFX_BLOCK_FRAMES]);
      const int64_t gain = ramp.level[2];
      for (unsigned side = 0; side < 2u; side++) {
        int64_t sum = want[frame][side] + ((dry * ramp.level[side] + (1 << 23)) >> 24);
        if (sum > IFX_W24_MAX) {
          (*high)++;
          sum = IFX_W24_MAX;
        } else if (sum < IFX_W24_MIN) {
          (*low)++;
          sum = IFX_W24_MIN;
        }
        expect[side] = (int32_t)((sum * gain + 0x8000) >> 16);
      }
    }
    if (got[frame][0] != expect[0] || got[frame][1] != expect[1]) {
      detail("%s: frame %u is L %d R %d, the definition L %d R %d", effect->name, (unsigned)frame,
             (int)got[frame][0], (int)got[frame][1], (int)expect[0], (int)expect[1]);
      failed();
      break;
    }
  }
done:
  if (off != NULL) {
    effect->close(off);
  }
  if (on != NULL) {
    effect->close(on);
  }
  free(in);
  free(want);
  free(got);
  free(block);
}

static unsigned check_analog(void) {
  item_failures = 0;
  item_shown = 0;
  unsigned high = 0;
  unsigned low = 0;
  for (unsigned e = 0; e < sizeof k_effects / sizeof k_effects[0]; e++) {
    check_analog_effect(k_effects[e], &high, &low);
  }
  if (high == 0u || low == 0u) {
    detail("the dry saturates %u times high and %u low; both must happen", high, low);
    failed();
  }
  printf("%-17s %s  %u effects, %u frames each, %u and %u saturated\n", "host/analog",
         item_failures == 0 ? "PASS" : "FAIL", (unsigned)(sizeof k_effects / sizeof k_effects[0]),
         ANALOG_FRAMES, high, low);
  return item_failures == 0 ? 0 : 1;
}

/* --- the align calls ---------------------------------------------------- */

#define ALIGN_CHUNK 4096u
#define ALIGN_KNOBS_MAX 64u
#define ALIGN_AUDIO 4096u
#define ALIGN_BUSY 3001u
/* Frames the regeneration limiter, which steps once a block, needs to settle. */
#define ALIGN_WARM 2048u
#define ALIGN_RANDOM 4u
#define ALIGN_SETTINGS (7u + ALIGN_RANDOM)
/* The settings below this keep every sweep away from its resync window, so every LFO must match
 * the stepped run's. */
#define ALIGN_CLEAR 4u
/* Frames run on after an align when the result is held to the align of the later position. */
#define ALIGN_RUN 12288u
/* Half a word, in the 2^-24 words the sweeps are compared in. */
#define ALIGN_SWEEP_TOLERANCE ((int64_t)1 << 23)
/* 2^-11 of full scale: aligned and stepped output on a tone differ by a seventh of this. */
#define ALIGN_TONE_TOLERANCE 0x1000
#define ALIGN_BOUND_NS 50000
#define ALIGN_REPEATS 16

static const uint32_t k_align_frames[] = {0u,  1u,    31u,   32u,   33u,    63u,     64u,    65u,
                                          95u, 4095u, 4096u, 4097u, 12345u, 100003u, 390000u};
static const uint32_t k_align_output_frames[] = {12288u, 99968u};
#define ALIGN_HOUR 140400000u
#define ALIGN_HALF_DAY 1684800000u
/* Positions in frames: the start, 1 s, 10 minutes, one hour and 12 hours less the run. */
static const uint32_t k_align_far[] = {0u, 39000u, 23400000u, ALIGN_HOUR,
                                       ALIGN_HALF_DAY - ALIGN_RUN};
static const double k_align_seconds[] = {0.0, 1.0, 600.0, 3600.0, 43200.0, 43200.5};

typedef struct {
  unsigned phases;
  unsigned sweeps;
  int32_t phase[IFX_EFFECT_PHASES_MAX];
  int64_t sweep[IFX_EFFECT_PHASES_MAX];
  int64_t ring;
} align_words;

/* The words a full stepped run through silence holds at a position, which a check cannot afford
 * to reach: tests/align_golden.h, written by `ifx_check golden <effect> <setting>`. */
typedef struct {
  const char *effect;
  unsigned setting;
  uint32_t frames;
  unsigned voices;
  int32_t lfo[8][2];
  int64_t sweep[8];
} align_golden;

#include "align_golden.h"

static unsigned align_compared;
static unsigned align_skipped;
static int64_t align_worst_ns;
static int64_t align_worst_sweep;
static int32_t align_worst_tone;

static int knob_named(const ifx_effect_knob *knob, const char *prefix) {
  return strncmp(knob->name, prefix, strlen(prefix)) == 0;
}

/* One align setting's knob vector: the defaults, every knob on its active value, on its minimum
 * or on its maximum, DEPTH at its maximum with RATE at its minimum or one above it (the sweeps
 * run into their filter pointer's window there), DEPTH at a third with RATE at its minimum (a
 * sweep that drifts for 10 s without reaching the window), and seeded random vectors. */
static void align_values(const ifx_effect *effect, unsigned setting, int32_t *values) {
  uint32_t seed = 0x2545F491u + setting;
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
    int value = record->def;
    switch (setting) {
    case 0:
      break;
    case 1:
      value = record->active;
      break;
    case 2:
      value = record->min;
      break;
    case 3:
      value = record->max;
      break;
    case 4:
    case 5:
      if (knob_named(record, "DEPTH")) {
        value = record->max;
      } else if (knob_named(record, "RATE")) {
        value = record->min + (int)(setting - 4u);
      }
      break;
    case 6:
      if (knob_named(record, "DEPTH")) {
        value = ifx_knob_at(record, 1u, 3u);
      } else if (knob_named(record, "RATE")) {
        value = record->min;
      }
      break;
    default:
      value = record->min + (int)(next_random(&seed) % (uint32_t)(record->max - record->min + 1));
      break;
    }
    values[knob] = value;
  }
}

static void align_silence(const ifx_effect *effect, void *instance, uint32_t frames) {
  static const int32_t zeros[ALIGN_CHUNK];
  static int32_t out_l[ALIGN_CHUNK];
  static int32_t out_r[ALIGN_CHUNK];
  while (frames > 0u) {
    const uint32_t count = frames < ALIGN_CHUNK ? frames : ALIGN_CHUNK;
    effect->split(instance, zeros, out_l, out_r, count);
    frames -= count;
  }
}

static void align_instance_failed(const char *label) {
  detail("%s: open failed", label);
  failed();
}

static double align_position(uint32_t frames) { return (double)frames / IFX_DEVICE_RATE; }

static void align_read(const ifx_effect *effect, const void *instance, align_words *words) {
  words->phases = effect->phases(instance, words->phase);
  words->sweeps = 0;
  words->ring = 0;
  if (effect->sweeps != NULL) {
    words->sweeps = effect->sweeps(instance, words->sweep, &words->ring);
  }
}

static int64_t align_distance(int64_t a, int64_t b, int64_t ring) {
  int64_t d = (a - b) % ring;
  if (d > ring / 2) {
    d -= ring;
  }
  if (d < -ring / 2) {
    d += ring;
  }
  return d < 0 ? -d : d;
}

/* An effect whose align is exact must match word for word. For a sweeping one, each voice whose
 * LFO matches must have its sweep within `tolerance`, or exactly when the LFO is 0, which is a
 * voice at rate 0 whose every step is the same; a voice whose LFO differs has resynced in the
 * stepped run, which the align cannot follow, and only a `clear` voice may not. */
static void align_compare_words(const ifx_effect *effect, const align_words *w,
                                const align_words *g, int64_t tolerance, int clear,
                                const char *label, double seconds) {
  if (w->phases != g->phases || w->sweeps != g->sweeps) {
    detail("%s: %.9g s: the word counts differ", label, seconds);
    failed();
    return;
  }
  if (effect->sweeps == NULL) {
    for (unsigned i = 0; i < w->phases; i++) {
      if (w->phase[i] != g->phase[i]) {
        detail("%s: %.9g s: phase word %u is %08x, the stepped run's %08x", label, seconds, i,
               (unsigned)g->phase[i], (unsigned)w->phase[i]);
        failed();
        return;
      }
    }
    align_compared++;
    return;
  }
  for (unsigned v = 0; v < w->sweeps; v++) {
    const int32_t *const lfo = &w->phase[2u * v];
    if (lfo[0] != g->phase[2u * v] || lfo[1] != g->phase[2u * v + 1u]) {
      if (clear) {
        detail("%s: %.9g s: voice %u LFO is %08x:%06x, the stepped run's %08x:%06x", label, seconds,
               v, (unsigned)g->phase[2u * v], (unsigned)g->phase[2u * v + 1u] & 0xFFFFFFu,
               (unsigned)lfo[0], (unsigned)lfo[1] & 0xFFFFFFu);
        failed();
      }
      align_skipped++;
      continue;
    }
    const int64_t distance = align_distance(w->sweep[v], g->sweep[v], w->ring);
    const int64_t limit = lfo[0] == 0 && lfo[1] == 0 ? 0 : tolerance;
    align_worst_sweep = distance > align_worst_sweep ? distance : align_worst_sweep;
    if (distance > limit) {
      detail("%s: %.9g s: voice %u sweep is %.4f words from the stepped run's", label, seconds, v,
             (double)distance / 16777216.0);
      failed();
    }
    align_compared++;
  }
}

static void align_compare(const ifx_effect *effect, const void *want, const void *got,
                          int64_t tolerance, int clear, const char *label, double seconds) {
  align_words w;
  align_words g;
  align_read(effect, want, &w);
  align_read(effect, got, &g);
  align_compare_words(effect, &w, &g, tolerance, clear, label, seconds);
}

/* Words equal exactly: what align gives is the same from every prior state. */
static void align_same(const ifx_effect *effect, const void *want, const void *got,
                       const char *label, double seconds) {
  align_compare(effect, want, got, 0, 1, label, seconds);
}

/* A fresh instance aligned to each frame count against the stepped run, and one that holds audio
 * and ring pointers of its own against the same run, with nothing but the phase words changed.
 * A frame count short of a block must be exact. */
static void align_stepped(const ifx_effect *effect, const int32_t *values, const char *label,
                          int clear) {
  static int32_t audio[ALIGN_AUDIO];
  static int32_t out_l[ALIGN_AUDIO];
  static int32_t out_r[ALIGN_AUDIO];
  void *stepped = effect->open(values);
  void *busy = effect->open(values);
  if (stepped == NULL || busy == NULL) {
    align_instance_failed(label);
    effect->close(stepped);
    effect->close(busy);
    return;
  }
  ifx_signal signal;
  ifx_signal_init(&signal);
  ifx_signal_fill(&signal, audio, ALIGN_AUDIO);
  effect->split(busy, audio, out_l, out_r, ALIGN_BUSY);
  uint32_t done = 0;
  for (size_t i = 0; i < sizeof k_align_frames / sizeof k_align_frames[0]; i++) {
    const uint32_t frames = k_align_frames[i];
    align_silence(effect, stepped, frames - done);
    done = frames;
    const double seconds = align_position(frames);
    const int64_t tolerance = frames < IFX_BLOCK_FRAMES ? 0 : ALIGN_SWEEP_TOLERANCE;
    void *fresh = effect->open(values);
    void *held = effect->clone(busy);
    void *again = effect->clone(busy);
    void *before = effect->clone(busy);
    if (fresh == NULL || held == NULL || again == NULL || before == NULL) {
      align_instance_failed(label);
    } else {
      effect->align(fresh, seconds);
      align_compare(effect, stepped, fresh, tolerance, clear, label, seconds);
      effect->align(held, seconds);
      align_compare(effect, stepped, held, tolerance, clear, label, seconds);
      align_same(effect, fresh, held, label, seconds);
      effect->align(again, 7.0);
      effect->align(again, seconds);
      align_same(effect, fresh, again, label, seconds);
      effect->scrub(held);
      effect->scrub(before);
      if (memcmp(held, before, effect->size) != 0) {
        detail("%s: %.9g s: align changed more than the phase words", label, seconds);
        failed();
      }
    }
    effect->close(fresh);
    effect->close(held);
    effect->close(again);
    effect->close(before);
  }
  effect->close(stepped);
  effect->close(busy);
}

/* An instance aligned and run on is where the later position aligns to: the closed forms agree
 * with the process path at every position up to 12 hours, which no stepped run could reach. */
static void align_continues(const ifx_effect *effect, const int32_t *values, const char *label,
                            int clear) {
  for (size_t i = 0; i < sizeof k_align_far / sizeof k_align_far[0]; i++) {
    void *run = effect->open(values);
    void *later = effect->open(values);
    if (run == NULL || later == NULL) {
      align_instance_failed(label);
    } else {
      effect->align(run, align_position(k_align_far[i]));
      align_silence(effect, run, ALIGN_RUN);
      effect->align(later, align_position(k_align_far[i] + ALIGN_RUN));
      align_compare(effect, later, run, ALIGN_SWEEP_TOLERANCE, clear, label,
                    align_position(k_align_far[i] + ALIGN_RUN));
    }
    effect->close(run);
    effect->close(later);
  }
}

/* After silence, the stepped run and an aligned instance, warmed up for the limiter, answer the
 * same tone alike: exactly for an exact align, within a fraction of the tone's slope otherwise,
 * and only where no voice resynced. */
static void align_output(const ifx_effect *effect, const int32_t *values, const char *label,
                         int clear) {
  static int32_t tone[ALIGN_AUDIO];
  static int32_t want[2][ALIGN_AUDIO];
  static int32_t got[2][ALIGN_AUDIO];
  for (unsigned i = 0; i < ALIGN_AUDIO; i++) {
    tone[i] =
        (int32_t)(0.25 * 8388607.0 * sin(6.283185307179586 * 440.0 * (double)i / IFX_DEVICE_RATE));
  }
  for (size_t i = 0; i < sizeof k_align_output_frames / sizeof k_align_output_frames[0]; i++) {
    const uint32_t frames = k_align_output_frames[i];
    void *stepped = effect->open(values);
    void *aligned = effect->open(values);
    if (stepped == NULL || aligned == NULL) {
      align_instance_failed(label);
    } else {
      align_silence(effect, stepped, frames);
      align_silence(effect, aligned, ALIGN_WARM);
      effect->align(aligned, align_position(frames));
      const unsigned skipped = align_skipped;
      align_compare(effect, stepped, aligned, ALIGN_SWEEP_TOLERANCE, clear, label,
                    align_position(frames));
      effect->split(stepped, tone, want[0], want[1], ALIGN_AUDIO);
      effect->split(aligned, tone, got[0], got[1], ALIGN_AUDIO);
      int32_t worst = 0;
      for (unsigned side = 0; side < 2u; side++) {
        for (unsigned k = 0; k < ALIGN_AUDIO; k++) {
          const int32_t d = got[side][k] > want[side][k] ? got[side][k] - want[side][k]
                                                         : want[side][k] - got[side][k];
          worst = d > worst ? d : worst;
        }
      }
      const int32_t limit = effect->sweeps == NULL ? 0 : ALIGN_TONE_TOLERANCE;
      if (align_skipped == skipped) {
        align_worst_tone = worst > align_worst_tone ? worst : align_worst_tone;
      }
      if (align_skipped == skipped && worst > limit) {
        detail("%s: the output after %u silent frames is %d from the aligned instance's, over %d",
               label, (unsigned)frames, (int)worst, (int)limit);
        failed();
      }
    }
    effect->close(stepped);
    effect->close(aligned);
  }
}

static int64_t align_now_ns(void) {
  struct timespec now;
  timespec_get(&now, TIME_UTC);
  return (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

/* Every call at every position runs in bounded time: the best of a few calls under the bound, so
 * that a busy machine does not fail it. A call that is slow by a wide margin stops the repeats. */
static void align_bound(const ifx_effect *effect, const int32_t *values, const char *label) {
  void *instance = effect->open(values);
  if (instance == NULL) {
    align_instance_failed(label);
    return;
  }
  for (size_t i = 0; i < sizeof k_align_seconds / sizeof k_align_seconds[0]; i++) {
    int64_t best = INT64_MAX;
    for (unsigned repeat = 0; repeat < ALIGN_REPEATS && best >= ALIGN_BOUND_NS; repeat++) {
      const int64_t start = align_now_ns();
      effect->align(instance, k_align_seconds[i]);
      const int64_t took = align_now_ns() - start;
      best = took < best ? took : best;
      if (took > 100 * (int64_t)ALIGN_BOUND_NS) {
        break;
      }
    }
    if (best >= ALIGN_BOUND_NS) {
      detail("%s: %.9g s: align takes %lld ns, the bound is %d", label, k_align_seconds[i],
             (long long)best, ALIGN_BOUND_NS);
      failed();
    }
    align_worst_ns = best > align_worst_ns ? best : align_worst_ns;
  }
  effect->close(instance);
}

typedef struct {
  double seconds;
  uint64_t blocks;
} align_position_rule;

/* A position rounds to the nearest frame, then down to whole blocks; a negative one, one that is
 * not finite and one past 12 hours is 0. */
static int align_positions_ok(void) {
  static const align_position_rule k_positions[] = {
      {0.0, 0},
      {-0.0, 0},
      {(double)NAN, 0},
      {(double)INFINITY, 0},
      {-(double)INFINITY, 0},
      {-1e-9, 0},
      {-1.0, 0},
      {1e300, 0},
      {DBL_MAX, 0},
      {43200.000001, 0},
      {43200.0, 52650000},
      {3600.0, 4387500},
      {1.0, 1218},
      {31.4 / IFX_DEVICE_RATE, 0},
      {31.6 / IFX_DEVICE_RATE, 1},
      {32.0 / IFX_DEVICE_RATE, 1},
      {63.4 / IFX_DEVICE_RATE, 1},
      {63.6 / IFX_DEVICE_RATE, 2},
      {29.0 / 16.0, 2209},
  };
  int ok = 1;
  for (size_t i = 0; i < sizeof k_positions / sizeof k_positions[0]; i++) {
    const uint64_t blocks = ifx_align_blocks(k_positions[i].seconds);
    if (blocks != k_positions[i].blocks) {
      detail("%.17g s spans %llu blocks, not %llu", k_positions[i].seconds,
             (unsigned long long)blocks, (unsigned long long)k_positions[i].blocks);
      failed();
      ok = 0;
    }
  }
  return ok;
}

/* The aligned words at the far positions against the stepped run's: the sweeps' rounding drift,
 * which only a long run shows, stays within half a word. */
static void align_golden_check(const ifx_effect *effect, const int32_t *values, unsigned setting) {
  for (size_t i = 0; i < sizeof k_align_golden / sizeof k_align_golden[0]; i++) {
    const align_golden *golden = &k_align_golden[i];
    if (strcmp(golden->effect, effect->name) != 0 || golden->setting != setting) {
      continue;
    }
    void *instance = effect->open(values);
    if (instance == NULL) {
      align_instance_failed(effect->name);
      continue;
    }
    effect->align(instance, align_position(golden->frames));
    align_words got;
    align_words want;
    align_read(effect, instance, &got);
    want = got;
    want.phases = 2u * golden->voices;
    want.sweeps = golden->voices;
    for (unsigned v = 0; v < golden->voices; v++) {
      want.phase[2u * v] = golden->lfo[v][0];
      want.phase[2u * v + 1u] = golden->lfo[v][1];
      want.sweep[v] = golden->sweep[v];
    }
    align_compare_words(effect, &want, &got, ALIGN_SWEEP_TOLERANCE, 1, effect->name,
                        align_position(golden->frames));
    effect->close(instance);
  }
}

/* Prints the golden entries of one effect and setting: the effect run through silence to one hour
 * and to 12 hours. */
static int align_golden_print(const char *name, unsigned setting) {
  const ifx_effect *effect = NULL;
  for (unsigned e = 0; e < sizeof k_effects / sizeof k_effects[0]; e++) {
    if (strcmp(k_effects[e]->name, name) == 0 && k_effects[e]->sweeps != NULL) {
      effect = k_effects[e];
    }
  }
  int32_t values[ALIGN_KNOBS_MAX];
  if (effect == NULL || setting >= ALIGN_SETTINGS) {
    return 2;
  }
  align_values(effect, setting, values);
  void *instance = effect->open(values);
  const uint32_t positions[] = {ALIGN_HOUR, ALIGN_HALF_DAY};
  uint32_t done = 0;
  for (unsigned i = 0; i < 2; i++) {
    align_silence(effect, instance, positions[i] - done);
    done = positions[i];
    align_words words;
    align_read(effect, instance, &words);
    printf("    {\"%s\", %u, %uu, %u, {", name, setting, (unsigned)done, words.sweeps);
    for (unsigned v = 0; v < words.sweeps; v++) {
      printf("%s{%d, %d}", v == 0u ? "" : ", ", (int)words.phase[2u * v],
             (int)words.phase[2u * v + 1u]);
    }
    printf("}, {");
    for (unsigned v = 0; v < words.sweeps; v++) {
      printf("%s%lldLL", v == 0u ? "" : ", ", (long long)words.sweep[v]);
    }
    printf("}},\n");
  }
  effect->close(instance);
  return 0;
}

static void check_align_effect(const ifx_effect *effect) {
  int32_t values[ALIGN_KNOBS_MAX];
  char label[64];
  for (unsigned setting = 0; setting < ALIGN_SETTINGS; setting++) {
    align_values(effect, setting, values);
    snprintf(label, sizeof label, "%s setting %u", effect->name, setting);
    const int clear = setting < ALIGN_CLEAR;
    align_stepped(effect, values, label, clear);
    align_continues(effect, values, label, clear);
    align_output(effect, values, label, clear);
    align_bound(effect, values, label);
    align_golden_check(effect, values, setting);
  }
}

static unsigned check_align(void) {
  item_failures = 0;
  item_shown = 0;
  align_compared = 0;
  align_skipped = 0;
  align_worst_ns = 0;
  align_worst_sweep = 0;
  align_worst_tone = 0;
  unsigned aligned = 0;
  if (align_positions_ok()) {
    for (unsigned e = 0; e < sizeof k_effects / sizeof k_effects[0]; e++) {
      if (k_effects[e]->align != NULL) {
        check_align_effect(k_effects[e]);
        aligned++;
      }
    }
  }
  const int ok = item_failures == 0 && aligned != 0u && align_compared != 0u;
  printf("%-17s %s  %u effects, %u settings, %u comparisons (%u voices resynced), worst sweep "
         "%.3f words, worst tone %d, slowest align %.1f us of %d\n",
         "host/align", ok ? "PASS" : "FAIL", aligned, ALIGN_SETTINGS, align_compared, align_skipped,
         (double)align_worst_sweep / 16777216.0, (int)align_worst_tone,
         (double)align_worst_ns / 1000.0, ALIGN_BOUND_NS / 1000);
  return ok ? 0 : 1;
}

static unsigned check_host(void) {
  unsigned failures = 0;
  failures += check_latency();
  failures += check_entry_points();
  failures += check_stereo();
  failures += check_in_place();
  failures += check_junk();
  failures += check_analog();
  failures += check_align();
  return failures;
}

/* --- effect fixtures ---------------------------------------------------- */

static int32_t expected_word(int32_t device_word) {
  int32_t value = device_word - IFX_MIXER_CORE_OFFSET;
  if (value > IFX_W24_MAX) {
    value = IFX_W24_MAX;
  } else if (value < IFX_W24_MIN) {
    value = IFX_W24_MIN;
  }
  return value;
}

static void segment_label(const ifx_effect *effect, const int32_t *values, char *buffer,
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

static int check_effect_knobs(const ifx_effect *effect, const ifx_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = ifx_fixture_records(fixture, IFX_FIX_KNOBS, &count, &size);
  int ok = records != NULL && count == effect->knobs;
  for (unsigned knob = 0; ok && knob < effect->knobs; knob++) {
    ifx_fixture_knob entry;
    ifx_fixture_get_knob((const unsigned char *)records + (size_t)size * knob, &entry);
    const ifx_effect_knob *want = &effect->knob[knob];
    ok = strcmp(entry.name, want->name) == 0 && entry.min == want->min && entry.max == want->max &&
         entry.def == want->def;
  }
  if (!ok) {
    detail("fixture out of date: run make record-fixture FIXTURE=%s", effect->name);
    failed();
  }
  return ok;
}

static unsigned check_effect_setup(const ifx_effect *effect, const ifx_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = ifx_fixture_records(fixture, IFX_FIX_SETUP, &count, &size);
  unsigned knobs = effect->knobs;
  unsigned words = effect->setup_words;
  if (records == NULL || count == 0u || size != 4u * (knobs + words)) {
    detail("the fixture holds no usable setup records");
    failed();
    return 0;
  }
  int32_t *values = malloc((knobs + words) * sizeof *values);
  int32_t *mine = malloc(words * sizeof *mine);
  if (values == NULL || mine == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(mine);
    return 0;
  }
  for (uint32_t record = 0; record < count; record++) {
    ifx_fixture_get_i32((const unsigned char *)records + (size_t)size * record, knobs + words,
                        values);
    if (effect->setup(values, mine) != 0) {
      char label[64];
      segment_label(effect, values, label, sizeof label);
      detail("setting %u (%s) has no native setup", record, label);
      failed();
      continue;
    }
    for (unsigned word = 0; word < words; word++) {
      uint32_t want = (uint32_t)values[knobs + word] & 0xFFFFFFu;
      uint32_t got = (uint32_t)mine[word] & 0xFFFFFFu;
      if (want != got) {
        char label[64];
        segment_label(effect, values, label, sizeof label);
        detail("setting %u (%s) word %u: %06X, firmware %06X", record, label, word, got, want);
        failed();
        break;
      }
    }
  }
  free(values);
  free(mine);
  return count;
}

typedef struct {
  const ifx_effect *effect;
  const int32_t *values;
  const uint32_t *frames;
  unsigned segments;
  const int32_t *q23;
  const float *f32;
  const unsigned char *outputs;
} effect_job;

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
    return "24-bit";
  }
}

#define CHUNK_MAX 512u

static unsigned effect_audio_run(const effect_job *job, audio_mode mode, uint32_t seed) {
  const ifx_effect *effect = job->effect;
  unsigned knobs = effect->knobs;
  unsigned mismatches = 0;
  int32_t *scratch_left = malloc(CHUNK_MAX * sizeof *scratch_left);
  int32_t *scratch_right = malloc(CHUNK_MAX * sizeof *scratch_right);
  int32_t *pairs = malloc(2u * CHUNK_MAX * sizeof *pairs);
  int32_t *mono = malloc(CHUNK_MAX * sizeof *mono);
  int32_t *got_left = malloc(CHUNK_MAX * sizeof *got_left);
  int32_t *got_right = malloc(CHUNK_MAX * sizeof *got_right);
  float *fl = malloc(CHUNK_MAX * sizeof *fl);
  float *fr = malloc(CHUNK_MAX * sizeof *fr);
  int32_t *current = malloc(knobs * sizeof *current);
  if (scratch_left == NULL || scratch_right == NULL || pairs == NULL || mono == NULL ||
      got_left == NULL || got_right == NULL || fl == NULL || fr == NULL || current == NULL) {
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
      const int paired = mode == AUDIO_INTERLEAVED || mode == AUDIO_FRAME;
      const int32_t high = mode == AUDIO_FLOAT ? 0 : 0x5A000000;
      for (size_t frame = 0; frame < chunk; frame++) {
        mono[frame] = job->q23[position + frame] ^ high;
      }
      switch (mode) {
      case AUDIO_SPLIT:
        effect->split(instance, mono, scratch_left, scratch_right, chunk);
        break;
      case AUDIO_FLOAT:
        effect->f32(instance, job->f32 + position, job->f32 + position, fl, fr, chunk);
        ifx_f32_to_q23(scratch_left, fl, chunk);
        ifx_f32_to_q23(scratch_right, fr, chunk);
        break;
      case AUDIO_INTERLEAVED:
        effect->interleaved(instance, mono, pairs, chunk);
        break;
      case AUDIO_FRAME:
        for (size_t frame = 0; frame < chunk; frame++) {
          effect->frame(instance, mono[frame], pairs + 2u * frame);
        }
        break;
      }
      for (size_t frame = 0; frame < chunk; frame++) {
        got_left[frame] = paired != 0 ? pairs[2u * frame] : scratch_left[frame];
        got_right[frame] = paired != 0 ? pairs[2u * frame + 1u] : scratch_right[frame];
      }
      for (size_t frame = position; frame < end && frame < position + chunk; frame++) {
        int32_t want_left = 0;
        int32_t want_right = 0;
        ifx_fixture_get_output(job->outputs + frame * IFX_FIX_OUTPUT_SIZE, &want_left, &want_right);
        int32_t have_left = got_left[frame - position];
        int32_t have_right = got_right[frame - position];
        if (have_left != expected_word(want_left) || have_right != expected_word(want_right)) {
          char label[64];
          segment_label(effect, setting, label, sizeof label);
          detail("segment %u (%s) frame %zu %s: %d/%d, firmware %d/%d", index, label, frame,
                 audio_mode_name(mode), (int)have_left, (int)have_right,
                 (int)expected_word(want_left), (int)expected_word(want_right));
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
  free(mono);
  free(got_left);
  free(got_right);
  free(fl);
  free(fr);
  free(current);
  return mismatches;
}

static size_t check_effect_audio(const ifx_effect *effect, const ifx_fixture *fixture) {
  unsigned knobs = effect->knobs;
  uint32_t segments = 0;
  uint32_t segment_size = 0;
  uint32_t output_count = 0;
  uint32_t output_size = 0;
  const void *segment_records =
      ifx_fixture_records(fixture, IFX_FIX_SEGMENT, &segments, &segment_size);
  const void *outputs = ifx_fixture_records(fixture, IFX_FIX_OUTPUT, &output_count, &output_size);
  if (segment_records == NULL || outputs == NULL || segments == 0u || output_count == 0u ||
      output_size != IFX_FIX_OUTPUT_SIZE) {
    detail("the fixture holds no audio run");
    failed();
    return 0;
  }
  if (segment_size != 4u * (knobs + 1u)) {
    detail("segment records are %u bytes", segment_size);
    failed();
    return 0;
  }
  int32_t *values = malloc((size_t)segments * knobs * sizeof *values);
  uint32_t *frames = malloc(segments * sizeof *frames);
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
    ifx_fixture_get_segment((const unsigned char *)segment_records + (size_t)segment_size * index,
                            knobs, values + (size_t)index * knobs, &count);
    frames[index] = count;
    total += count;
  }
  if (total != output_count) {
    detail("the segments hold %zu frames, the outputs %u", total, output_count);
    failed();
    free(values);
    free(frames);
    return 0;
  }
  effect_job job;
  memset(&job, 0, sizeof job);
  job.effect = effect;
  job.values = values;
  job.frames = frames;
  job.segments = segments;
  job.outputs = outputs;
  int32_t *q23 = malloc(total * sizeof *q23);
  float *f32 = malloc(total * sizeof *f32);
  if (q23 == NULL || f32 == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  ifx_signal signal;
  ifx_signal_init(&signal);
  ifx_signal_fill(&signal, q23, total);
  for (size_t i = 0; i < total; i++) {
    f32[i] = (float)q23[i] * 0x1p-23f;
  }
  job.q23 = q23;
  job.f32 = f32;
  for (int mode = AUDIO_SPLIT; mode <= AUDIO_FRAME; mode++) {
    effect_audio_run(&job, (audio_mode)mode, 0x12345678u);
  }
done:
  free(q23);
  free(f32);
  free(values);
  free(frames);
  return total;
}

/* The list against the fixture's knob table: every fixture knob has one row with its name, window
 * and factory preset, and every row but the library's own two knobs is a fixture knob. */
static void check_knob_list(const ifx_effect *effect) {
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
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const ifx_effect_knob *want = &effect->knob[knob];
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
    if (strcmp(row->key, "analog_direct") == 0 || strcmp(row->key, "output_level") == 0) {
      continue;
    }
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

static void check_effect_range(const ifx_effect *effect) {
  const ifx_segment defaults = {IFX_ALL, 0, 0};
  unsigned knobs = effect->knobs;
  unsigned words = effect->setup_words;
  int32_t *values = malloc(knobs * sizeof *values);
  int32_t *at_end = malloc(words * sizeof *at_end);
  int32_t *past_end = malloc(words * sizeof *past_end);
  if (values == NULL || at_end == NULL || past_end == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(at_end);
    free(past_end);
    return;
  }
  ifx_effect_values(effect, &defaults, values);
  for (unsigned knob = 0; knob < knobs; knob++) {
    const ifx_effect_knob *record = &effect->knob[knob];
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
        const uint32_t want = (uint32_t)at_end[word] & 0xFFFFFFu;
        const uint32_t got = (uint32_t)past_end[word] & 0xFFFFFFu;
        if (want != got) {
          detail("%s: %s = %d %06X, but = %d %06X (word %u)", effect->name, record->name, edge,
                 want, past, got, word);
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

static unsigned check_effect(const ifx_effect *effect) {
  char path[160];
  int length = snprintf(path, sizeof path, FIXTURE_DIR "/%s.bin", effect->name);
  ifx_fixture fixture;
  item_failures = 0;
  item_shown = 0;
  unsigned settings = 0;
  size_t frames = 0;
  if (length < 0 || (size_t)length >= sizeof path || ifx_fixture_load(&fixture, path) != 0) {
    printf("%-17s FAIL  cannot load the fixture\n", effect->name);
    return 1;
  }
  int knobs_ok = check_effect_knobs(effect, &fixture);
  check_knob_list(effect);
  if (effect->rejects() != 0) {
    detail("the setup accepts a NULL pointer");
    failed();
  }
  if (knobs_ok != 0) {
    check_effect_range(effect);
    settings = check_effect_setup(effect, &fixture);
    frames = check_effect_audio(effect, &fixture);
  }
  ifx_fixture_free(&fixture);
  int ok = item_failures == 0;
  printf("%-17s %s  %u settings, %zu frames (split, float, interleaved and frame)\n", effect->name,
         ok ? "PASS" : "FAIL", settings, frames);
  return ok ? 0 : 1;
}

static void usage(const char *program) {
  fprintf(stderr, "usage: %s [tables] [host] [<effect>...], or %s golden <effect> <setting>\n",
          program, program);
  fprintf(stderr, "  no name: all of them\n");
}

int main(int argc, char **argv) {
  unsigned failures = 0;
  if (argc == 4 && strcmp(argv[1], "golden") == 0) {
    return align_golden_print(argv[2], (unsigned)atoi(argv[3]));
  }
  int tables = argc == 1;
  int host = argc == 1;
  int all_effects = argc == 1;
  unsigned selected = 0;
  for (int arg = 1; arg < argc; arg++) {
    if (strcmp(argv[arg], "tables") == 0) {
      tables = 1;
    } else if (strcmp(argv[arg], "host") == 0) {
      host = 1;
    } else {
      unsigned effect = 0;
      while (effect < sizeof k_effects / sizeof k_effects[0] &&
             strcmp(argv[arg], k_effects[effect]->name) != 0) {
        effect++;
      }
      if (effect == sizeof k_effects / sizeof k_effects[0]) {
        usage(argv[0]);
        return 2;
      }
      selected |= 1u << effect;
    }
  }
  if (tables != 0) {
    failures += check_tables();
  }
  if (host != 0) {
    failures += check_host();
  }
  for (unsigned effect = 0; effect < sizeof k_effects / sizeof k_effects[0]; effect++) {
    if (all_effects != 0 || (selected & (1u << effect)) != 0u) {
      failures += check_effect(k_effects[effect]);
    }
  }
  return failures == 0 ? 0 : 1;
}
