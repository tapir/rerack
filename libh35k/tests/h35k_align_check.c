/* The align calls: every effect with a free-running modulation source is run from
 * its rest state through n frames of silence, and a second instance of the same
 * setting is aligned to n frames; the words of the state the call sets must match
 * wherever the call is exact, and the call must be deterministic, take under 50
 * microseconds at any position, leave a state the effect can be in and let the
 * effect run on from it. Prints one PASS or FAIL line per effect and exits non-zero
 * when anything failed. */
#define _POSIX_C_SOURCE 200809L

#include "h35k_digiplex_core.h"
#include "h35k_effect.h"
#include "h35k_signal.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHUNK 4096u
#define STRESS 8u
#define RANDOM_SETTINGS 4u
#define OUTPUT_FRAMES 4096u
#define DIRTY_FRAMES 3000u
#define DETAIL_MAX 5u
#define HOUR_FRAMES (3600u * H35K_EFFECT_RATE)
#define HOUR_STEPPED (2u * H35K_EFFECT_RATE)
#define TIME_RANDOM_POSITIONS 48u
#define TIME_REPEATS 3u
#define SMOOTH_HISTORY 4096u
#define SMOOTH_FRAMES 32768u

/* An instrumented build (the Makefile's sanitizers, coverage, no optimization) runs the
 * library several times slower, so it only has to keep the call bounded. */
#if defined(H35K_INSTRUMENTED) || !defined(__OPTIMIZE__)
#define TIME_LIMIT_US 1000.0
#else
#define TIME_LIMIT_US 50.0
#endif

/* Where the words are compared: every frame of the first 600 and of windows around
 * 1 s, 4.5 s and 10 s, which takes in every phase of the loop slots, the 3-, 6- and
 * 64-frame cycles and every turn the sweeps make there, and a spread of other counts
 * up to 30 s. The default setting runs to the last, the others to 10 s. */
static const uint64_t k_spread[] = {
    1000, 1023, 1024, 1025, 4095, 4096, 4097, 12345, 100000, 1000000, 1323000, 1323002,
};
static const struct {
  uint64_t first;
  uint64_t count;
} k_windows[] = {{0, 600}, {44000, 200}, {200000, 300}, {440900, 300}};
#define POINTS_MAX 2048u
#define SHORT_LIMIT 441300u

static uint64_t g_points[POINTS_MAX];
static size_t g_point_count;

static int compare_points(const void *a, const void *b) {
  const uint64_t x = *(const uint64_t *)a;
  const uint64_t y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

static void build_points(void) {
  for (size_t i = 0; i < sizeof k_windows / sizeof k_windows[0]; i++) {
    for (uint64_t n = 0; n < k_windows[i].count; n++) {
      g_points[g_point_count++] = k_windows[i].first + n;
    }
  }
  for (size_t i = 0; i < sizeof k_spread / sizeof k_spread[0]; i++) {
    g_points[g_point_count++] = k_spread[i];
  }
  qsort(g_points, g_point_count, sizeof g_points[0], compare_points);
}

typedef struct {
  const char *knob;
  int value;
} override;

/* `pinned` are the knobs a random setting holds at 0: the sources an LFO or a detuner
 * takes a modulation from, whose signal the call does not replay. `stress` are
 * settings of the defaults that make the sources turn over fast or stand still, so
 * every turn, splice and retarget is reached in the first seconds. The call is exact
 * up to `exact_frames` (the defaults up to `default_frames`); beyond that the first
 * `exact_words` words stay exact and the rest follow a rule. */
typedef struct {
  const char *effect;
  const char *pinned[6];
  override stress[STRESS][16];
  int exact_output; /* the output after align equals the output after the stepped run */
  uint64_t exact_frames;
  uint64_t default_frames;
  unsigned exact_words;
} align_case;

#define SWEEP_FRAMES (3u * H35K_DIGIPLEX_CORE_SWEEP_STEPS)

static const align_case k_cases[] = {
    {"phaser",
     {NULL},
     {{{"swp rate", 10000}}, {{"swp rate", 7}, {"mode", 2}}},
     1,
     UINT64_MAX,
     0,
     0},
    {"modfactory1",
     {"lfo1 in", "lfo2 in", "lfo1 mod", "lfo2 mod", NULL},
     {{{"lfo1 frq", 30000}, {"lfo2 frq", 12345}},
      {{"lfo1wave", 8}, {"lfo2wave", 11}, {"lfo1 frq", 3000}, {"lfo2 frq", 200}},
      {{"lfo1wave", 6}, {"lfo1 frq", 30000}, {"lfo2wave", 9}, {"lfo2 frq", 1}}},
     0,
     UINT64_MAX,
     0,
     0},
    {"modfactory2",
     {"lfo in", "lfo mod", "modamt 1", "modamt 2", "dtn1 mod", "dtn2 mod"},
     {{{"detune 1", 100},
       {"detune 2", -100},
       {"splice 1", 1},
       {"splice 2", 3},
       {"dtn1 dly", 0},
       {"dtn2 dly", 1},
       {"fade 1", 1}},
      {{"lfo freq", 30000}, {"lfo wave", 8}},
      {{"detune 1", 1},
       {"detune 2", -3},
       {"splice 1", 700},
       {"splice 2", 700},
       {"dtn1 dly", 175},
       {"dtn2 dly", 175},
       {"lfo wave", 12}}},
     0,
     UINT64_MAX,
     0,
     0},
    {"stringmodeller",
     {NULL},
     {{{"speed", 100}, {"depth", 2}},
      {{"speed", 100}, {"depth", 0}},
      {{"speed", 0}},
      {{"speed", 99}, {"depth", 1}},
      {{"speed", 97}, {"depth", 3}},
      {{"speed", 61}, {"depth", 1}},
      {{"speed", 83}, {"depth", 2}},
      {{"speed", 37}, {"depth", 0}}},
     0,
     UINT64_MAX,
     0,
     0},
    {"patchfactory", {NULL}, {{{NULL, 0}}}, 0, UINT64_MAX, 0, 0},
    {"sweptcombs",
     {NULL},
     {{{"m rate", 100},
       {"m depth", 100},
       {"rate 1", 100},
       {"rate 2", 100},
       {"rate 3", 100},
       {"rate 4", 100},
       {"rate 5", 100},
       {"rate 6", 100},
       {"depth 1", 1},
       {"depth 2", 2},
       {"depth 3", 1},
       {"depth 4", 3},
       {"depth 5", 1},
       {"depth 6", 2}},
      {{"m rate", 100},
       {"depth 1", 0},
       {"depth 2", 0},
       {"depth 3", 0},
       {"depth 4", 0},
       {"depth 5", 0},
       {"depth 6", 40}},
      {{"m rate", 100},
       {"m depth", 100},
       {"rate 1", 0},
       {"depth 1", 5},
       {"rate 2", 100},
       {"depth 2", 3},
       {"rate 3", 100},
       {"depth 3", 0}},
      {{"delay 1", 10},
       {"delay 2", 60},
       {"delay 3", 120},
       {"delay 4", 30},
       {"delay 5", 200},
       {"delay 6", 90},
       {"depth 1", 0},
       {"depth 2", 0},
       {"depth 3", 0},
       {"depth 4", 0},
       {"depth 5", 0},
       {"depth 6", 0},
       {"glide sp", 100},
       {"m delay", 100}}},
     1,
     SWEEP_FRAMES,
     441000,
     2},
    {"sweptreverb",
     {NULL},
     {{{"m rate", 100},
       {"m depth", 100},
       {"rate 1", 100},
       {"rate 2", 100},
       {"rate 3", 100},
       {"rate 4", 100},
       {"rate 5", 100},
       {"rate 6", 100},
       {"depth 1", 1},
       {"depth 2", 2},
       {"depth 3", 1},
       {"depth 4", 3},
       {"depth 5", 1},
       {"depth 6", 2}},
      {{"m rate", 100},
       {"depth 1", 0},
       {"depth 2", 0},
       {"depth 3", 0},
       {"depth 4", 0},
       {"depth 5", 0},
       {"depth 6", 100}},
      {{"m rate", 100},
       {"m depth", 100},
       {"rate 1", 0},
       {"depth 1", 5},
       {"rate 2", 100},
       {"depth 2", 3},
       {"rate 3", 100},
       {"depth 3", 0}},
      {{"delay 1", 10},
       {"delay 2", 60},
       {"delay 3", 120},
       {"delay 4", 30},
       {"delay 5", 200},
       {"delay 6", 90},
       {"depth 1", 0},
       {"depth 2", 0},
       {"depth 3", 0},
       {"depth 4", 0},
       {"depth 5", 0},
       {"depth 6", 0},
       {"glide sp", 100}}},
     1,
     SWEEP_FRAMES,
     10000,
     5},
};

#define LIST_EFFECT(name) &h35k_effect_##name,
static const h35k_effect *const k_effects[] = {H35K_EFFECTS(LIST_EFFECT)};
#undef LIST_EFFECT

static const int16_t k_silence[CHUNK];
static int16_t g_out_left[CHUNK];
static int16_t g_out_right[CHUNK];

typedef struct {
  unsigned failures;
  unsigned shown;
  unsigned settings;
  unsigned positions;
  double worst_us;
} report;

static void __attribute__((format(printf, 3, 4))) fail(report *r, const h35k_effect *effect,
                                                       const char *format, ...) {
  va_list args;
  r->failures++;
  if (r->shown >= DETAIL_MAX) {
    return;
  }
  r->shown++;
  printf("     %s: ", effect->name);
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  putchar('\n');
}

static void run_silence(const h35k_effect *effect, void *instance, uint64_t frames) {
  while (frames != 0u) {
    const size_t count = frames < CHUNK ? (size_t)frames : CHUNK;
    effect->split(instance, k_silence, k_silence, g_out_left, g_out_right, count);
    frames -= count;
  }
}

/* The first `limit` words of two instances, or every word. */
static int same_words(const h35k_effect *effect, const void *a, const void *b, size_t limit) {
  uint32_t words_a[H35K_EFFECT_PHASES];
  uint32_t words_b[H35K_EFFECT_PHASES];
  const size_t count_a = effect->phases(a, words_a);
  const size_t count_b = effect->phases(b, words_b);
  if (limit == 0u || limit > count_a) {
    return count_a == count_b && memcmp(words_a, words_b, count_a * sizeof words_a[0]) == 0;
  }
  return memcmp(words_a, words_b, limit * sizeof words_a[0]) == 0;
}

static void first_difference(const h35k_effect *effect, const void *stepped, const void *aligned,
                             char *text, size_t bytes) {
  uint32_t words_a[H35K_EFFECT_PHASES];
  uint32_t words_b[H35K_EFFECT_PHASES];
  const size_t count = effect->phases(stepped, words_a);
  (void)effect->phases(aligned, words_b);
  for (size_t i = 0; i < count; i++) {
    if (words_a[i] != words_b[i]) {
      snprintf(text, bytes, "word %zu stepped %08X aligned %08X", i, (unsigned)words_a[i],
               (unsigned)words_b[i]);
      return;
    }
  }
  snprintf(text, bytes, "no difference");
}

static double seconds_of(uint64_t frames) { return (double)frames / (double)H35K_EFFECT_RATE; }

static void random_setting(const h35k_effect *effect, const align_case *spec, uint32_t *seed,
                           int32_t *values) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const h35k_knob *record = &effect->knob[knob];
    const uint32_t span = (uint32_t)(record->max - record->min) + 1u;
    values[knob] = record->min + (int32_t)(h35k_signal_xorshift(seed) % span);
    for (unsigned pin = 0; pin < 6u && spec->pinned[pin] != NULL; pin++) {
      if (strcmp(record->name, spec->pinned[pin]) == 0) {
        values[knob] = 0;
      }
    }
  }
}

/* At every position a fresh instance and one that has played audio and been aligned
 * elsewhere must give the same words; up to `exact` frames they must be the words of
 * a stepped run through silence, beyond it the words the call keeps exact must be, and
 * the rest a state the effect can be in. */
static void check_positions(report *r, const h35k_effect *effect, const align_case *spec,
                            const int32_t *values, uint64_t limit, uint64_t exact) {
  void *stepped = effect->open(values);
  void *fresh = effect->open(values);
  void *dirty = effect->open(values);
  if (stepped == NULL || fresh == NULL || dirty == NULL) {
    fail(r, effect, "open failed");
    goto done;
  }
  h35k_signal signal;
  h35k_signal_init(&signal);
  for (unsigned done = 0; done < DIRTY_FRAMES; done += CHUNK) {
    int16_t left[CHUNK];
    int16_t right[CHUNK];
    const size_t count = DIRTY_FRAMES - done < CHUNK ? DIRTY_FRAMES - done : CHUNK;
    h35k_signal_fill(&signal, left, right, count);
    effect->split(dirty, left, right, g_out_left, g_out_right, count);
  }
  uint64_t at = 0;
  for (size_t i = 0; i < g_point_count && g_points[i] <= limit; i++) {
    run_silence(effect, stepped, g_points[i] - at);
    at = g_points[i];
    effect->align(fresh, seconds_of(at));
    effect->align(dirty, seconds_of(at));
    char text[96];
    if (!same_words(effect, fresh, dirty, 0u)) {
      first_difference(effect, fresh, dirty, text, sizeof text);
      fail(r, effect, "%llu frames, a played state aligns differently: %s", (unsigned long long)at,
           text);
    }
    if (!same_words(effect, stepped, fresh, at <= exact ? 0u : spec->exact_words)) {
      first_difference(effect, stepped, fresh, text, sizeof text);
      fail(r, effect, "%llu frames, rest state: %s", (unsigned long long)at, text);
    }
    if (at > exact && effect->reachable != NULL && !effect->reachable(fresh)) {
      fail(r, effect, "%llu frames: the lines are not in a state the effect can be in",
           (unsigned long long)at);
    }
    r->positions++;
  }
done:
  effect->close(dirty);
  effect->close(fresh);
  effect->close(stepped);
}

/* An exact call leaves the state a stepped run is in, so running on from it for d
 * frames must give what aligning to n + d gives. */
static void check_run_on(report *r, const h35k_effect *effect, const int32_t *values,
                         uint64_t exact) {
  static const struct {
    uint64_t n;
    uint64_t d;
  } k_pairs[] = {{0, 1},    {0, 2},     {1, 1},          {2, 3},       {3, 64},
                 {5, 100},  {100, 100}, {200, 150},      {383, 1},     {1234, 2},
                 {4093, 3}, {5, 5000},  {100000, 12345}, {441000, 100}};
  for (size_t i = 0; i < sizeof k_pairs / sizeof k_pairs[0]; i++) {
    if (k_pairs[i].n + k_pairs[i].d > exact) {
      continue;
    }
    void *ran = effect->open(values);
    void *jumped = effect->open(values);
    if (ran == NULL || jumped == NULL) {
      fail(r, effect, "open failed");
    } else {
      effect->align(ran, seconds_of(k_pairs[i].n));
      run_silence(effect, ran, k_pairs[i].d);
      effect->align(jumped, seconds_of(k_pairs[i].n + k_pairs[i].d));
      if (!same_words(effect, ran, jumped, 0u)) {
        char text[96];
        first_difference(effect, ran, jumped, text, sizeof text);
        fail(r, effect, "aligned to %llu then run %llu frames: %s",
             (unsigned long long)k_pairs[i].n, (unsigned long long)k_pairs[i].d, text);
      }
    }
    effect->close(jumped);
    effect->close(ran);
  }
}

/* An hour: the instance aligned to an hour less two seconds and run through them
 * against one aligned to the hour. */
static void check_hour(report *r, const h35k_effect *effect, const int32_t *values) {
  void *stepped = effect->open(values);
  void *aligned = effect->open(values);
  if (stepped == NULL || aligned == NULL) {
    fail(r, effect, "open failed");
  } else {
    effect->align(stepped, seconds_of(HOUR_FRAMES - HOUR_STEPPED));
    run_silence(effect, stepped, HOUR_STEPPED);
    effect->align(aligned, seconds_of(HOUR_FRAMES));
    if (!same_words(effect, stepped, aligned, 0u)) {
      char text[96];
      first_difference(effect, stepped, aligned, text, sizeof text);
      fail(r, effect, "an hour: %s", text);
    }
  }
  effect->close(aligned);
  effect->close(stepped);
}

/* The frames after a silent run and after an align are the same when the effect's
 * output follows its modulation and the input alone. */
static void check_output(report *r, const h35k_effect *effect, const int32_t *values,
                         uint64_t exact) {
  static const uint64_t k_runs[] = {0, 1, 2, 3, 100, 12345, 100000};
  for (size_t i = 0; i < sizeof k_runs / sizeof k_runs[0]; i++) {
    if (k_runs[i] > exact) {
      continue;
    }
    void *stepped = effect->open(values);
    void *aligned = effect->open(values);
    if (stepped == NULL || aligned == NULL) {
      fail(r, effect, "open failed");
    } else {
      run_silence(effect, stepped, k_runs[i]);
      effect->align(aligned, seconds_of(k_runs[i]));
      h35k_signal signal;
      h35k_signal_init(&signal);
      int16_t left[OUTPUT_FRAMES];
      int16_t right[OUTPUT_FRAMES];
      int16_t want_left[OUTPUT_FRAMES];
      int16_t want_right[OUTPUT_FRAMES];
      int16_t got_left[OUTPUT_FRAMES];
      int16_t got_right[OUTPUT_FRAMES];
      h35k_signal_fill(&signal, left, right, OUTPUT_FRAMES);
      effect->split(stepped, left, right, want_left, want_right, OUTPUT_FRAMES);
      effect->split(aligned, left, right, got_left, got_right, OUTPUT_FRAMES);
      for (unsigned frame = 0; frame < OUTPUT_FRAMES; frame++) {
        if (want_left[frame] != got_left[frame] || want_right[frame] != got_right[frame]) {
          fail(r, effect, "output after %llu frames differs at frame %u",
               (unsigned long long)k_runs[i], frame);
          break;
        }
      }
    }
    effect->close(aligned);
    effect->close(stepped);
  }
}

static double now_us(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (double)now.tv_sec * 1e6 + (double)now.tv_nsec * 1e-3;
}

/* Every call takes the same bounded time wherever it aligns to: the fastest of a few
 * calls (a busy machine only slows them) at the positions below, the longest times a
 * sweep or a splice can need among them, a spread of others up to the largest count,
 * must stay under the limit. */
static void check_time(report *r, const h35k_effect *effect, const int32_t *values,
                       uint64_t exact) {
  static const uint64_t k_fixed[] = {
      1,        3,         100,        1000,        44100,       441000,      4410000,
      12345678, 158760000, 1000000000, 2147483648u, 3000000000u, 4294967295u, UINT64_C(1) << 32,
  };
  void *instance = effect->open(values);
  uint32_t seed = 0x9E3779B9u;
  if (instance == NULL) {
    fail(r, effect, "open failed");
    return;
  }
  for (size_t i = 0; i < sizeof k_fixed / sizeof k_fixed[0] + TIME_RANDOM_POSITIONS; i++) {
    const uint64_t at =
        i < sizeof k_fixed / sizeof k_fixed[0]
            ? k_fixed[i]
            : ((uint64_t)h35k_signal_xorshift(&seed) << 16 ^ h35k_signal_xorshift(&seed)) %
                  ((UINT64_C(1) << 32) + 1u);
    double best = 1e9;
    for (unsigned repeat = 0; repeat < TIME_REPEATS; repeat++) {
      const double start = now_us();
      effect->align(instance, seconds_of(at));
      const double took = now_us() - start;
      best = took < best ? took : best;
    }
    r->worst_us = best > r->worst_us ? best : r->worst_us;
    if (best > TIME_LIMIT_US) {
      fail(r, effect, "align to %llu frames took %.1f us, over %.0f", (unsigned long long)at, best,
           TIME_LIMIT_US);
    }
    if (at > exact && effect->reachable != NULL && !effect->reachable(instance)) {
      fail(r, effect, "%llu frames: the lines are not in a state the effect can be in",
           (unsigned long long)at);
    }
  }
  effect->close(instance);
}

static void sine(int16_t *left, int16_t *right, size_t frames, uint64_t first) {
  for (size_t i = 0; i < frames; i++) {
    const double phase =
        2.0 * 3.14159265358979323846 * 220.0 * (double)(first + i) / (double)H35K_EFFECT_RATE;
    left[i] = (int16_t)lrint(8192.0 * sin(phase));
    right[i] = (int16_t)lrint(8192.0 * sin(1.5 * phase));
  }
}

static int32_t largest_step(const int16_t *left, const int16_t *right, size_t from, size_t to) {
  int32_t largest = 0;
  for (size_t i = from + 1u; i < to; i++) {
    const int32_t a = abs(left[i] - left[i - 1u]);
    const int32_t b = abs(right[i] - right[i - 1u]);
    largest = a > largest ? a : largest;
    largest = b > largest ? b : largest;
  }
  return largest;
}

/* A tone starts in an instance that has just been aligned: from the first frames on its
 * output moves from sample to sample no more than the output of a steady run of an
 * instance that was never aligned. */
static void check_smooth(report *r, const h35k_effect *effect, const int32_t *values, uint64_t at) {
  void *jumped = effect->open(values);
  void *ran = effect->open(values);
  if (jumped == NULL || ran == NULL) {
    fail(r, effect, "open failed");
  } else {
    static int16_t in_left[SMOOTH_HISTORY + SMOOTH_FRAMES];
    static int16_t in_right[SMOOTH_HISTORY + SMOOTH_FRAMES];
    static int16_t jumped_left[SMOOTH_FRAMES];
    static int16_t jumped_right[SMOOTH_FRAMES];
    static int16_t ran_left[SMOOTH_HISTORY + SMOOTH_FRAMES];
    static int16_t ran_right[SMOOTH_HISTORY + SMOOTH_FRAMES];
    sine(in_left, in_right, SMOOTH_HISTORY + SMOOTH_FRAMES, 0);
    effect->align(jumped, seconds_of(at));
    effect->split(jumped, in_left, in_right, jumped_left, jumped_right, SMOOTH_FRAMES);
    effect->split(ran, in_left, in_right, ran_left, ran_right, SMOOTH_HISTORY + SMOOTH_FRAMES);
    const int32_t after = largest_step(jumped_left, jumped_right, 0, SMOOTH_FRAMES);
    const int32_t steady =
        largest_step(ran_left, ran_right, SMOOTH_HISTORY, SMOOTH_HISTORY + SMOOTH_FRAMES);
    if (after > 2 * steady + 256) {
      fail(r, effect,
           "after aligning to %llu frames a tone's output steps by %d, a steady run by %d",
           (unsigned long long)at, (int)after, (int)steady);
    }
  }
  effect->close(ran);
  effect->close(jumped);
}

/* A time that is negative or not finite aligns to 0, one that falls between frames to
 * the nearest, and one beyond the largest count is held at it. */
static void check_times(report *r, const h35k_effect *effect, const int32_t *values) {
  void *rest = effect->open(values);
  void *probe = effect->open(values);
  void *near = effect->open(values);
  void *far = effect->open(values);
  if (rest == NULL || probe == NULL || near == NULL || far == NULL) {
    fail(r, effect, "open failed");
    goto done;
  }
  effect->align(probe, seconds_of(5000));
  const double bad[] = {-1.0, -1e300, (double)NAN, (double)INFINITY, -(double)INFINITY};
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    effect->align(probe, bad[i]);
    if (!same_words(effect, rest, probe, 0u)) {
      fail(r, effect, "time %g does not align to the rest state", bad[i]);
    }
  }
  effect->align(probe, (12345.0 + 0.4) / (double)H35K_EFFECT_RATE);
  effect->align(near, seconds_of(12345));
  if (!same_words(effect, near, probe, 0u)) {
    fail(r, effect, "a time 0.4 frames past 12345 does not round down");
  }
  effect->align(probe, (12345.0 + 0.6) / (double)H35K_EFFECT_RATE);
  effect->align(near, seconds_of(12346));
  if (!same_words(effect, near, probe, 0u)) {
    fail(r, effect, "a time 0.6 frames past 12345 does not round up");
  }
  effect->align(probe, 1e300);
  effect->align(far, seconds_of(UINT64_C(1) << 32));
  if (!same_words(effect, far, probe, 0u)) {
    fail(r, effect, "a huge time is not held at 2^32 frames");
  }
done:
  effect->close(far);
  effect->close(near);
  effect->close(probe);
  effect->close(rest);
}

static const align_case *find_case(const h35k_effect *effect) {
  for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; i++) {
    if (strcmp(k_cases[i].effect, effect->name) == 0) {
      return &k_cases[i];
    }
  }
  return NULL;
}

static int apply_override(const h35k_effect *effect, const override *o, int32_t *values) {
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    if (strcmp(effect->knob[knob].name, o->knob) == 0) {
      values[knob] = o->value;
      return 0;
    }
  }
  return -1;
}

static unsigned check_effect(const h35k_effect *effect) {
  report r = {0, 0, 0, 0, 0.0};
  const align_case *spec = find_case(effect);
  if (spec == NULL) {
    printf("align %-15s FAIL  no case in tests/h35k_align_check.c\n", effect->name);
    return 1;
  }
  int32_t *values = malloc(effect->knobs * sizeof *values);
  if (values == NULL) {
    return 1;
  }
  uint32_t seed = 0x2545F491u;
  for (unsigned setting = 0; setting < 1u + STRESS + RANDOM_SETTINGS; setting++) {
    h35k_effect_defaults(effect, values);
    if (setting >= 1u && setting <= STRESS) {
      const override *stress = spec->stress[setting - 1u];
      if (stress[0].knob == NULL) {
        continue;
      }
      for (unsigned i = 0; i < 16u && stress[i].knob != NULL; i++) {
        if (apply_override(effect, &stress[i], values) != 0) {
          fail(&r, effect, "no knob %s", stress[i].knob);
        }
      }
    } else if (setting > STRESS) {
      random_setting(effect, spec, &seed, values);
    }
    const uint64_t exact = setting == 0u && spec->default_frames > spec->exact_frames
                               ? spec->default_frames
                               : spec->exact_frames;
    check_positions(&r, effect, spec, values, setting == 0u ? UINT64_MAX : SHORT_LIMIT, exact);
    check_run_on(&r, effect, values, exact);
    if (exact == UINT64_MAX) {
      check_hour(&r, effect, values);
    }
    check_time(&r, effect, values, exact);
    if (setting <= STRESS) {
      static const uint64_t k_smooth[] = {7, 100000, 5000000, 158760000};
      for (size_t i = 0; i < sizeof k_smooth / sizeof k_smooth[0]; i++) {
        check_smooth(&r, effect, values, k_smooth[i]);
      }
    }
    if (setting == 0u) {
      check_times(&r, effect, values);
    }
    if (spec->exact_output) {
      check_output(&r, effect, values, exact);
    }
    r.settings++;
  }
  free(values);
  printf("align %-15s %s  %u settings, %u positions to 30 s, worst call %.1f us (limit %.0f)\n",
         effect->name, r.failures == 0u ? "PASS" : "FAIL", r.settings, r.positions, r.worst_us,
         TIME_LIMIT_US);
  return r.failures;
}

int main(void) {
  unsigned failures = 0;
  build_points();
  unsigned checked = 0;
  for (size_t i = 0; i < sizeof k_effects / sizeof k_effects[0]; i++) {
    if (k_effects[i]->align != NULL) {
      failures += check_effect(k_effects[i]);
      checked++;
    }
  }
  if (checked != sizeof k_cases / sizeof k_cases[0]) {
    printf("align FAIL  %u effects have an align call, %zu cases\n", checked,
           sizeof k_cases / sizeof k_cases[0]);
    failures++;
  }
  return failures == 0u ? 0 : 1;
}
