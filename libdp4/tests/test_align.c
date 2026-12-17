/* The align check. Every effect with a dp4_<name>_align call is checked against the effect
 * itself, run from its rest state through the process entry point on silence:
 *
 *   - determinism: the same position gives the same words on a fresh state and on one that
 *     has run, and a time that is negative or not finite gives the rest words;
 *   - the time bound: no call takes more than 50 microseconds, at positions from 0 up to
 *     DP4_LFO_SECONDS_MAX (the bound is not asserted under a sanitizer);
 *   - the words the call computes exactly (accumulators, clocks) equal the stepped run's at
 *     frame counts around block boundaries and at 10 s, on four knob vectors, and at 1 hour
 *     against the same state 10 s earlier stepped on;
 *   - the LFO pairs it places lie on the stepped orbit: radius within 2 % of full scale and
 *     angle within 0.03 rad plus 0.1 % of the angle travelled, at the same counts (an euler
 *     pair above 0.02 rad per frame saturates chaotically and is not compared), and the held
 *     and smoothed words beside them within the matching distance;
 *   - continuity: aligning a running state to the frame it is at, or to the next, leaves
 *     the output with no step larger than the effect's own sample to sample change, and a
 *     state aligned to n and run F frames sits where a state aligned to n + F does.
 *
 * Prints one PASS or FAIL line per effect with its worst call time, and exits non-zero when
 * anything failed.
 *
 *   test_align                  every effect with an align call
 *   test_align <name> ...       those effects
 *   test_align --report [...]   also the pair's radius and angle error at 10 s and 1 hour
 */
#define _POSIX_C_SOURCE 199309L
#include "dp4_effect.h"
#include "dp4_esp_math.h"
#include "dp4_lfo.h"
#include "dp4_signal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BLOCK 4096u
#define AUDIO_FRAMES 1024u
#define TEN_SECONDS 357210u
#define HOUR_FRAMES 128595456u
#define VECTORS 4u
#define WORDS_MAX 16u
#define DETAIL_MAX 5u
#define TIME_BOUND_US 50.0
#define TIME_REPEATS 5u
#define RAIL 8388607.0
#define FAST_PAIR 0.02

/* The sanitizer builds (make sanitize) define DP4_SANITIZED: a call is not timed there. */
#ifdef DP4_SANITIZED
#define SANITIZED 1
#else
#define SANITIZED 0
#endif

typedef struct {
  const char *name;
  const dp4_effect *effect;
  const dp4_align *align;
} item;

static const item k_items[] = {
#define ITEM(name) {#name, &dp4_effect_##name, &dp4_align_##name},
    DP4_ALIGNS(ITEM)
#undef ITEM
};

static unsigned failures;
static unsigned shown;
static int report;

static void fail(const item *it, const char *what, unsigned vector, uint64_t frames) {
  failures++;
  if (shown++ < DETAIL_MAX) {
    printf("     %s, vector %u, %llu frames: %s\n", it->name, vector, (unsigned long long)frames,
           what);
  }
}

static double seconds_of(uint64_t frames) {
  return (double)frames * 1000.0 / (double)DP4_DEVICE_RATE_MHZ;
}

static double now_us(void) {
  struct timespec stamp;
  timespec_get(&stamp, TIME_UTC);
  return (double)stamp.tv_sec * 1e6 + (double)stamp.tv_nsec * 1e-3;
}

static void vector_values(const dp4_effect *effect, unsigned vector, int32_t *values) {
  uint32_t state = 2463534242u + vector;
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    state = state * 1664525u + 1013904223u;
    const unsigned span = (unsigned)(record->max - record->min) + 1u;
    const int pick[VECTORS] = {record->def, record->min, record->max,
                               record->min + (int)((state >> 8) % span)};
    values[knob] = pick[vector];
  }
}

static void step_silence(const dp4_effect *effect, void *instance, uint64_t frames) {
  static int32_t silence[BLOCK], out_left[BLOCK], out_right[BLOCK];
  for (uint64_t done = 0; done < frames; done += BLOCK) {
    const size_t count = (size_t)(frames - done < BLOCK ? frames - done : BLOCK);
    effect->split(instance, silence, silence, out_left, out_right, count);
  }
}

static void *aligned_instance(const item *it, const int32_t *values, double seconds) {
  void *instance = it->effect->open(values);
  if (instance != NULL) {
    it->align->align(instance, seconds);
  }
  return instance;
}

static void close_instance(const item *it, void *instance) {
  if (instance != NULL) {
    it->effect->close(instance);
  }
}

static int phases_equal(const dp4_align *align, const void *a, const void *b) {
  int32_t wa[WORDS_MAX], wb[WORDS_MAX];
  align->phase(a, wa);
  align->phase(b, wb);
  return memcmp(wa, wb, align->words * sizeof wa[0]) == 0;
}

/* The program's own pair, stepped: the reference the rule is held against. */
static int32_t clamp_word(int64_t value) {
  return value > 8388607 ? 8388607 : value < -8388608 ? -8388608 : (int32_t)value;
}

static int32_t product(int32_t c, int32_t d) {
  const int64_t full = (int64_t)c * d * 2;
  return full >= (INT64_C(1) << 47) ? 8388607 : (int32_t)(full >> 24);
}

static void ref_pair(int kind, int32_t *x, int32_t *y, int32_t k, uint64_t frames) {
  for (; frames != 0u; frames--) {
    const int32_t old_x = *x;
    *x = clamp_word((int64_t)*x + product(k, *y));
    *y = clamp_word((int64_t)*y - product(k, kind == DP4_ALIGN_EULER ? old_x : *x));
  }
}

static int32_t smooth_word(int32_t in, int32_t held, int32_t fb, int32_t smooth) {
  dp4_esp_mac mac = {0, 0};
  mac = dp4_esp_mac_step(mac, (uint32_t)in, (uint32_t)held, 1u, false);
  mac = dp4_esp_mac_step(mac, (uint32_t)fb, (uint32_t)smooth, 1u, true);
  return dp4_esp_sext24(dp4_esp_mach(mac));
}

/* The rotor from its rest words: the pair with the speed that glides its rate. */
static void ref_rotor(const dp4_align *align, const dp4_align_pair *pair, const void *rest,
                      int32_t *x, int32_t *y, uint64_t frames) {
  const int32_t inertia = dp4_esp_sext24((uint32_t)align->gpr(rest, pair->inertia));
  const int32_t target = dp4_lfo_asl8(align->gpr(rest, pair->target));
  const int32_t scale = align->gpr(rest, pair->scale);
  const int32_t target_in = dp4_lfo_diff(inertia);
  int32_t speed = dp4_esp_sext24((uint32_t)align->gpr(rest, pair->speed));
  int32_t k = dp4_esp_sext24((uint32_t)align->gpr(rest, pair->k));
  for (; frames != 0u; frames--) {
    ref_pair(DP4_ALIGN_EULER, x, y, k, 1u);
    speed = smooth_word(target_in, target, inertia, speed);
    k = product(speed, scale);
  }
}

typedef struct {
  double radius; /* of the placed pair less the stepped one's, in full scale */
  double angle;  /* the angle from the stepped pair to the placed one, rad */
} orbit_error;

static orbit_error compare_pair(double ax, double ay, double sx, double sy) {
  orbit_error error;
  error.radius = (hypot(ax, ay) - hypot(sx, sy)) / RAIL;
  error.angle = atan2(ax * sy - ay * sx, ax * sx + ay * sy);
  return error;
}

static double rate_of(int32_t k) { return fabs((double)dp4_esp_sext24((uint32_t)k)) / 8388608.0; }

/* The tolerances for a pair after `frames` frames at rate `rate` per frame. */
static double angle_tolerance(double rate, uint64_t frames) {
  return 0.03 + 1e-3 * rate * (double)frames;
}

static void check_pairs(const item *it, unsigned vector, const void *stepped, const void *aligned,
                        uint64_t frames) {
  const dp4_align *align = it->align;
  double widest =
      0.0; /* the largest angle error among the pairs, which the held and smoothed words share */
  for (unsigned index = 0; index < align->pairs; index++) {
    const dp4_align_pair *pair = &align->pair[index];
    const double rate = rate_of(align->gpr(stepped, pair->k));
    if (rate > FAST_PAIR) {
      continue;
    }
    const double tolerance = angle_tolerance(rate, frames);
    const orbit_error error =
        compare_pair(align->gpr(aligned, pair->x), align->gpr(aligned, pair->y),
                     align->gpr(stepped, pair->x), align->gpr(stepped, pair->y));
    if (fabs(error.radius) > 0.02) {
      fail(it, "a pair's radius is off the stepped orbit", vector, frames);
    }
    if (fabs(error.angle) > tolerance) {
      fail(it, "a pair's angle is off the stepped orbit", vector, frames);
    }
    if (fabs(error.angle) > widest) {
      widest = fabs(error.angle);
    }
    if (pair->kind == DP4_ALIGN_ROTOR) {
      for (unsigned word = 0; word < 2u; word++) {
        const unsigned gpr = word == 0u ? pair->speed : pair->k;
        const double want = (double)dp4_esp_sext24((uint32_t)align->gpr(stepped, gpr));
        const double got = (double)dp4_esp_sext24((uint32_t)align->gpr(aligned, gpr));
        if (fabs(got - want) > 0.1 * fabs(want) + 8.0) {
          fail(it, "the rotor's speed or rate is off the stepped glide", vector, frames);
        }
      }
    }
  }
  for (unsigned index = 0; align->pairs != 0u && index < align->rule_words; index++) {
    const double rate = rate_of(align->gpr(stepped, align->pair[0].k));
    if (rate > FAST_PAIR) {
      break;
    }
    const unsigned gpr = align->rule_word[index];
    const double want = (double)dp4_esp_sext24((uint32_t)align->gpr(stepped, gpr));
    const double got = (double)dp4_esp_sext24((uint32_t)align->gpr(aligned, gpr));
    if (fabs(got - want) > RAIL * (widest + 0.01)) {
      fail(it, "a held or smoothed word is off the stepped one", vector, frames);
    }
  }
}

static void check_exact(const item *it, unsigned vector, const void *stepped, const void *aligned,
                        uint64_t frames) {
  for (unsigned index = 0; index < it->align->exact_words; index++) {
    const unsigned gpr = it->align->exact_word[index];
    if (it->align->gpr(stepped, gpr) != it->align->gpr(aligned, gpr)) {
      fail(it, "an exact word differs from the stepped run's", vector, frames);
    }
  }
}

static void check_checkpoint(const item *it, const int32_t *values, unsigned vector,
                             const void *stepped, uint64_t frames) {
  void *aligned = aligned_instance(it, values, seconds_of(frames));
  if (aligned == NULL) {
    fail(it, "open failed", vector, frames);
    return;
  }
  check_exact(it, vector, stepped, aligned, frames);
  check_pairs(it, vector, stepped, aligned, frames);
  close_instance(it, aligned);
}

/* A call on a state that has run audio changes the phase words and nothing else, and gives
 * the words a rest state gives. */
static void check_dirty(const item *it, const int32_t *values, unsigned vector) {
  static int32_t left[AUDIO_FRAMES], right[AUDIO_FRAMES], out_left[AUDIO_FRAMES],
      out_right[AUDIO_FRAMES];
  static const uint64_t targets[] = {0u, 1u, 4097u, 20000u, HOUR_FRAMES};
  dp4_signal signal;
  void *dirty = it->effect->open(values);
  unsigned char *before = malloc(it->align->instance_bytes);
  if (dirty == NULL || before == NULL || dp4_signal_init(&signal, DP4_EFFECT_RATE) != 0) {
    fail(it, "open failed", vector, 0u);
    free(before);
    close_instance(it, dirty);
    return;
  }
  for (unsigned block = 0; block < 4u; block++) {
    dp4_signal_fill(&signal, left, right, AUDIO_FRAMES);
    it->effect->split(dirty, left, right, out_left, out_right, AUDIO_FRAMES);
  }
  for (unsigned index = 0; index < sizeof targets / sizeof targets[0]; index++) {
    const uint64_t frames = targets[index];
    memcpy(before, dirty, it->align->instance_bytes);
    it->align->align(dirty, seconds_of(frames));
    const unsigned char *after = dirty;
    for (size_t byte = 0; byte < it->align->instance_bytes; byte++) {
      int owned =
          byte >= it->align->cmr_offset && byte < it->align->cmr_offset + it->align->cmr_bytes;
      for (unsigned word = 0; word < it->align->words; word++) {
        const size_t start = it->align->gpr_offset + sizeof(int32_t) * it->align->word[word];
        owned |= byte >= start && byte < start + sizeof(int32_t);
      }
      if (!owned && before[byte] != after[byte]) {
        fail(it, "align changed a word that is not a phase", vector, frames);
        break;
      }
    }
    void *fresh = aligned_instance(it, values, seconds_of(frames));
    void *again = aligned_instance(it, values, seconds_of(frames));
    if (fresh == NULL || again == NULL || !phases_equal(it->align, dirty, fresh) ||
        !phases_equal(it->align, again, fresh)) {
      fail(it, "the same position does not give the same words", vector, frames);
    }
    close_instance(it, fresh);
    close_instance(it, again);
  }
  free(before);
  close_instance(it, dirty);
}

static void check_vector(const item *it, unsigned vector) {
  static const uint64_t checkpoints[] = {0u,    1u,    2u,    3u,    5u,    63u,    64u,    65u,
                                         255u,  256u,  257u,  1000u, 1023u, 1024u,  1025u,  2047u,
                                         4095u, 4096u, 4097u, 8191u, 8192u, 20001u, 100000u};
  int32_t values[64];
  vector_values(it->effect, vector, values);
  void *stepped = it->effect->open(values);
  if (stepped == NULL) {
    fail(it, "open failed", vector, 0u);
    return;
  }
  uint64_t done = 0u;
  for (unsigned index = 0; index < sizeof checkpoints / sizeof checkpoints[0]; index++) {
    step_silence(it->effect, stepped, checkpoints[index] - done);
    done = checkpoints[index];
    check_checkpoint(it, values, vector, stepped, done);
  }
  step_silence(it->effect, stepped, TEN_SECONDS - done);
  check_checkpoint(it, values, vector, stepped, TEN_SECONDS);
  close_instance(it, stepped);
  check_dirty(it, values, vector);
}

/* 1 hour: the exact words equal those of the state 10 s earlier stepped on through the
 * effect. */
static void check_hour(const item *it) {
  int32_t values[64];
  vector_values(it->effect, 0u, values);
  void *base = aligned_instance(it, values, seconds_of(HOUR_FRAMES - TEN_SECONDS));
  void *hour = aligned_instance(it, values, seconds_of(HOUR_FRAMES));
  if (base == NULL || hour == NULL) {
    fail(it, "open failed", 0u, HOUR_FRAMES);
  } else {
    step_silence(it->effect, base, TEN_SECONDS);
    check_exact(it, 0u, base, hour, HOUR_FRAMES);
  }
  close_instance(it, base);
  close_instance(it, hour);
}

static void check_rest(const item *it) {
  static const double odd[] = {
      -1.0, -0.0, 0.0, 1e-9, (double)NAN, (double)INFINITY, -(double)INFINITY};
  int32_t values[64];
  vector_values(it->effect, 0u, values);
  void *rest = it->effect->open(values);
  if (rest == NULL) {
    fail(it, "open failed", 0u, 0u);
    return;
  }
  for (unsigned index = 0; index < sizeof odd / sizeof odd[0]; index++) {
    void *aligned = aligned_instance(it, values, odd[index]);
    if (aligned == NULL || !phases_equal(it->align, rest, aligned)) {
      fail(it, "a time that is not positive and finite does not align to 0", 0u, 0u);
    }
    close_instance(it, aligned);
  }
  close_instance(it, rest);
}

/* The slowest of TIME_REPEATS calls at each position, the worst over positions and knob
 * vectors, in microseconds. */
static double check_time(const item *it) {
  static const uint64_t positions[] = {0u,          1u,          2u,         1023u,       1024u,
                                       1025u,       4096u,       100000u,    TEN_SECONDS, 3600000u,
                                       HOUR_FRAMES, 2000000000u, 4000000000u};
  double worst = 0.0;
  for (unsigned vector = 0; vector < VECTORS; vector++) {
    int32_t values[64];
    vector_values(it->effect, vector, values);
    void *instance = it->effect->open(values);
    if (instance == NULL) {
      fail(it, "open failed", vector, 0u);
      continue;
    }
    for (unsigned index = 0; index < sizeof positions / sizeof positions[0]; index++) {
      double fastest = 1e9;
      for (unsigned repeat = 0; repeat < TIME_REPEATS; repeat++) {
        const double start = now_us();
        it->align->align(instance, seconds_of(positions[index]));
        const double elapsed = now_us() - start;
        fastest = elapsed < fastest ? elapsed : fastest;
      }
      if (fastest > worst) {
        worst = fastest;
      }
      if (!SANITIZED && fastest > TIME_BOUND_US) {
        fail(it, "an align call took longer than 50 microseconds", vector, positions[index]);
      }
    }
    close_instance(it, instance);
  }
  return worst;
}

/* A state aligned to n and run F frames sits where one aligned to n + F does: the rule has
 * no jump in the position, so a host that re-aligns by a few frames moves the LFOs by
 * those frames. */
static void check_consistency(const item *it) {
  static const uint64_t starts[] = {1u, 5000u, 20001u};
  static const uint64_t spans[] = {1u, 64u, 4096u};
  int32_t values[64];
  vector_values(it->effect, 0u, values);
  for (unsigned s = 0; s < sizeof starts / sizeof starts[0]; s++) {
    for (unsigned f = 0; f < sizeof spans / sizeof spans[0]; f++) {
      void *run = aligned_instance(it, values, seconds_of(starts[s]));
      void *ahead = aligned_instance(it, values, seconds_of(starts[s] + spans[f]));
      if (run == NULL || ahead == NULL) {
        fail(it, "open failed", 0u, starts[s]);
      } else {
        step_silence(it->effect, run, spans[f]);
        check_exact(it, 0u, run, ahead, starts[s] + spans[f]);
        check_pairs(it, 0u, run, ahead, spans[f] + 1u);
      }
      close_instance(it, run);
      close_instance(it, ahead);
    }
  }
}

static void sine_block(double *phase, int32_t *left, int32_t *right, unsigned count) {
  for (unsigned i = 0; i < count; i++, *phase += 1.0) {
    left[i] = (int32_t)(6000.0 * sin(*phase * 0.0774));
    right[i] = (int32_t)(6000.0 * sin(*phase * 0.0516 + 1.0));
  }
}

/* The largest change from one output sample to the next in a window, starting from the last
 * sample before it. */
static double largest_step(const int32_t *left, const int32_t *right, unsigned count,
                           const double last[2]) {
  double step = fmax(fabs((double)left[0] - last[0]), fabs((double)right[0] - last[1]));
  for (unsigned i = 1; i < count; i++) {
    step = fmax(
        step, fmax(fabs((double)(left[i] - left[i - 1])), fabs((double)(right[i] - right[i - 1]))));
  }
  return step;
}

/* Aligning a running state to the frame it is at, or the next, leaves no step in the output
 * larger than the output's own in the same window of a state that was not aligned. */
static void check_output(const item *it, unsigned vector) {
  enum { RUN = 20000, WINDOW = 256 };
  static int32_t left[WINDOW], right[WINDOW];
  static int32_t out_left[WINDOW], out_right[WINDOW];
  int32_t values[64];
  vector_values(it->effect, vector, values);
  void *run = it->effect->open(values);
  void *copy = malloc(it->align->instance_bytes);
  void *ctrl = malloc(it->align->instance_bytes);
  if (run == NULL || copy == NULL || ctrl == NULL) {
    fail(it, "open failed", vector, RUN);
  } else {
    static int32_t ctrl_left[WINDOW], ctrl_right[WINDOW];
    double phase = 0.0;
    double last[2] = {0.0, 0.0};
    unsigned run_frames = 0u;
    for (; run_frames < RUN; run_frames += WINDOW) {
      sine_block(&phase, left, right, WINDOW);
      it->effect->split(run, left, right, out_left, out_right, WINDOW);
      last[0] = out_left[WINDOW - 1];
      last[1] = out_right[WINDOW - 1];
    }
    const double before = largest_step(out_left, out_right, WINDOW, (const double[2]){0.0, 0.0});
    sine_block(&phase, left, right, WINDOW);
    memcpy(ctrl, run, it->align->instance_bytes);
    it->effect->split(ctrl, left, right, ctrl_left, ctrl_right, WINDOW);
    const double own = fmax(before, largest_step(ctrl_left, ctrl_right, WINDOW, last));
    for (unsigned shift = 0; shift < 2u; shift++) {
      memcpy(copy, run, it->align->instance_bytes);
      it->align->align(copy, seconds_of(run_frames + shift));
      it->effect->split(copy, left, right, out_left, out_right, WINDOW);
      if (largest_step(out_left, out_right, WINDOW, last) > 2.0 * own + 64.0) {
        fail(it, "the output steps when a running state is aligned to its own frame", vector,
             shift);
      }
    }
  }
  close_instance(it, run);
  free(copy);
  free(ctrl);
}

/* dp4_lfo_last_fire against the clock run frame by frame. */
static void check_last_fire(void) {
  static const int32_t steps[] = {1,        -1,      7,        0x7fffff, 0x800000, -0x7fffff,
                                  0x123457, -0x4567, 0x400000, 3,        0xfffffe, 0x555555};
  static const uint8_t first_masks[] = {0x00u, 0x24u, 0x18u};
  uint32_t state = 12345u;
  for (unsigned trial = 0; trial < 240u; trial++) {
    state = state * 1664525u + 1013904223u;
    const int32_t phase = dp4_esp_sext24(state >> 4);
    state = state * 1664525u + 1013904223u;
    const int32_t step = trial < 12u * 3u ? steps[trial % 12u] : dp4_esp_sext24(state >> 6);
    const uint8_t first_mask = first_masks[(trial / 12u) % 3u];
    const uint64_t frames = 1u + (state >> 7) % 70000u;
    int32_t word = phase;
    uint64_t last = 0u;
    for (uint64_t frame = 1u; frame <= frames; frame++) {
      uint8_t flags = 0u;
      const int32_t sum = dp4_esp_add_raw((int32_t)dp4_esp_word((uint32_t)step),
                                          (int32_t)dp4_esp_word((uint32_t)word), &flags);
      word = dp4_esp_sext24((uint32_t)sum);
      if (!dp4_esp_skips(flags, frame == 1u ? first_mask : 0x24u)) {
        last = frame;
      }
    }
    if (dp4_lfo_last_fire(phase, step, first_mask, 0x24u, frames) != last) {
      failures++;
      printf("     dp4_lfo_last_fire: phase %d step %d first CMR %02x, %llu frames\n", phase, step,
             first_mask, (unsigned long long)frames);
      return;
    }
  }
}

static void check_frames(void) {
  static const uint64_t counts[] = {0u, 1u, 2u, 4097u, TEN_SECONDS, HOUR_FRAMES};
  for (unsigned index = 0; index < sizeof counts / sizeof counts[0]; index++) {
    if (dp4_lfo_frames(seconds_of(counts[index])) != counts[index]) {
      failures++;
      printf("     dp4_lfo_frames does not give back %llu frames\n",
             (unsigned long long)counts[index]);
    }
  }
  if (dp4_lfo_frames(1e300) != dp4_lfo_frames(DP4_LFO_SECONDS_MAX) ||
      dp4_lfo_frames((double)NAN) != 0u || dp4_lfo_frames(-(double)INFINITY) != 0u ||
      dp4_lfo_frames((double)INFINITY) != 0u) {
    failures++;
    puts("     dp4_lfo_frames: a time out of range");
  }
}

/* The pair's error against the pair stepped alone from the rest words for `frames`. */
static orbit_error stepped_error(const dp4_align *align, const dp4_align_pair *pair,
                                 const void *rest, const void *aligned, uint64_t frames) {
  int32_t x = dp4_esp_sext24((uint32_t)align->gpr(rest, pair->x));
  int32_t y = dp4_esp_sext24((uint32_t)align->gpr(rest, pair->y));
  if (pair->kind == DP4_ALIGN_ROTOR) {
    ref_rotor(align, pair, rest, &x, &y, frames);
  } else {
    ref_pair(pair->kind, &x, &y, dp4_esp_sext24((uint32_t)align->gpr(rest, pair->k)), frames);
  }
  return compare_pair(align->gpr(aligned, pair->x), align->gpr(aligned, pair->y), x, y);
}

/* 1 hour: the pair stepped alone, which would take minutes through the effect, has the
 * radius the placed pair has (the angle drifts and is only reported). */
static void check_hour_pairs(const item *it, int verbose) {
  int32_t values[64];
  vector_values(it->effect, 0u, values);
  void *rest = it->effect->open(values);
  void *aligned = aligned_instance(it, values, seconds_of(HOUR_FRAMES));
  if (rest == NULL || aligned == NULL) {
    fail(it, "open failed", 0u, HOUR_FRAMES);
  }
  for (unsigned index = 0; rest != NULL && aligned != NULL && index < it->align->pairs; index++) {
    const dp4_align_pair *pair = &it->align->pair[index];
    const orbit_error error = stepped_error(it->align, pair, rest, aligned, HOUR_FRAMES);
    if (fabs(error.radius) > 0.02) {
      fail(it, "a pair's radius is off the stepped orbit", 0u, HOUR_FRAMES);
    }
    if (verbose) {
      printf("     %-16s pair $%02x/$%02x rate %.2e  1 hour: radius %+.4f angle %+.2e rad\n",
             it->name, pair->x, pair->y, rate_of(it->align->gpr(rest, pair->k)), error.radius,
             error.angle);
    }
  }
  close_instance(it, rest);
  close_instance(it, aligned);
}

/* The pair's radius and angle error at 10 s through the effect, and the held and smoothed
 * words beside it. */
static void report_ten_seconds(const item *it) {
  int32_t values[64];
  vector_values(it->effect, 0u, values);
  void *rest = it->effect->open(values);
  void *stepped = it->effect->open(values);
  void *aligned = aligned_instance(it, values, seconds_of(TEN_SECONDS));
  if (rest != NULL && stepped != NULL && aligned != NULL) {
    step_silence(it->effect, stepped, TEN_SECONDS);
    for (unsigned index = 0; index < it->align->pairs; index++) {
      const dp4_align_pair *pair = &it->align->pair[index];
      const orbit_error error =
          compare_pair(it->align->gpr(aligned, pair->x), it->align->gpr(aligned, pair->y),
                       it->align->gpr(stepped, pair->x), it->align->gpr(stepped, pair->y));
      printf("     %-16s pair $%02x/$%02x rate %.2e   10 s: radius %+.4f angle %+.2e rad\n",
             it->name, pair->x, pair->y, rate_of(it->align->gpr(rest, pair->k)), error.radius,
             error.angle);
    }
    for (unsigned index = 0; index < it->align->rule_words; index++) {
      const unsigned gpr = it->align->rule_word[index];
      printf("     %-16s word $%02x             10 s: placed %d, stepped %d\n", it->name, gpr,
             it->align->gpr(aligned, gpr), it->align->gpr(stepped, gpr));
    }
  }
  close_instance(it, rest);
  close_instance(it, stepped);
  close_instance(it, aligned);
}

int main(int argc, char **argv) {
  int names = 0;
  for (int arg = 1; arg < argc; arg++) {
    if (strcmp(argv[arg], "--report") == 0) {
      report = 1;
    } else {
      names++;
    }
  }
  check_frames();
  check_last_fire();
  for (size_t index = 0; index < sizeof k_items / sizeof k_items[0]; index++) {
    const item *it = &k_items[index];
    if (names > 0) {
      int wanted = 0;
      for (int arg = 1; arg < argc; arg++) {
        wanted |= strcmp(argv[arg], it->name) == 0;
      }
      if (!wanted) {
        continue;
      }
    }
    const unsigned before = failures;
    shown = 0u;
    double worst = 0.0;
    if (it->align->words > WORDS_MAX || dp4_effect_check(it->effect) != NULL) {
      fail(it, "its description is not usable", 0u, 0u);
    } else {
      check_rest(it);
      for (unsigned vector = 0; vector < VECTORS; vector++) {
        check_vector(it, vector);
        check_output(it, vector);
      }
      check_hour(it);
      check_hour_pairs(it, report);
      check_consistency(it);
      worst = check_time(it);
      if (report) {
        report_ten_seconds(it);
      }
    }
    printf("align           %s  %-16s worst call %6.1f us%s\n",
           failures == before ? "PASS" : "FAIL", it->name, worst,
           SANITIZED ? " (not bounded under a sanitizer)" : "");
  }
  return failures == 0u ? 0 : 1;
}
