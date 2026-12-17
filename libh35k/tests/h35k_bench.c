/* The benchmark: runs each effect's audio kernel on Q15 test-signal buffers and
 * reports the median processing time of seven 2 s runs in nanoseconds per stereo
 * frame. Setup, input generation and conversion stay outside the timed region. */
#define _POSIX_C_SOURCE 200809L

#include "h35k_effect.h"
#include "h35k_signal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
  BENCH_BUFFER = 128,
  BENCH_SIGNAL_FRAMES = 65536,
  BENCH_WARMUP_FRAMES = 44100,
  BENCH_RUN_FRAMES = 88200,
  BENCH_RUNS = 7,
  BENCH_MAX_KNOBS = 96
};

static const h35k_effect *const k_effects[] = {
#define H35K_BENCH_ENTRY(name) &h35k_effect_##name,
    H35K_EFFECTS(H35K_BENCH_ENTRY)
#undef H35K_BENCH_ENTRY
        NULL,
};

static int bench_find(const char *name) {
  for (size_t i = 0; k_effects[i] != NULL; i++) {
    if (strcmp(k_effects[i]->name, name) == 0) {
      return (int)i;
    }
  }
  return -1;
}

static int bench_validate(void) {
  int ok = 1;
  for (size_t i = 0; k_effects[i] != NULL; i++) {
    const h35k_effect *effect = k_effects[i];
    if (effect->knobs > (unsigned)BENCH_MAX_KNOBS) {
      fprintf(stderr, "%s: %u knobs\n", effect->name, effect->knobs);
      ok = 0;
    }
  }
  return ok ? 0 : -1;
}

static int64_t bench_now_ns(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (int64_t)now.tv_sec * 1000000000LL + now.tv_nsec;
}

static void bench_run(void *instance, const h35k_effect *effect, const int16_t *in_l,
                      const int16_t *in_r, int16_t *out_l, int16_t *out_r, size_t frames,
                      size_t *at) {
  while (frames != 0u) {
    size_t chunk = frames < BENCH_BUFFER ? frames : BENCH_BUFFER;
    if (chunk > (size_t)BENCH_SIGNAL_FRAMES - *at) {
      chunk = (size_t)BENCH_SIGNAL_FRAMES - *at;
    }
    effect->split(instance, in_l + *at, in_r + *at, out_l, out_r, chunk);
    *at = (*at + chunk) % (size_t)BENCH_SIGNAL_FRAMES;
    frames -= chunk;
  }
}

static int bench_compare(const void *left, const void *right) {
  const double a = *(const double *)left;
  const double b = *(const double *)right;
  return a < b ? -1 : a > b ? 1 : 0;
}

static double bench_measure(const h35k_effect *effect, const int16_t *in_l, const int16_t *in_r) {
  int32_t values[BENCH_MAX_KNOBS];
  h35k_effect_defaults(effect, values);
  void *instance = effect->open(values);
  if (instance == NULL) {
    return -1.0;
  }
  int16_t out_l[BENCH_BUFFER];
  int16_t out_r[BENCH_BUFFER];
  size_t at = 0;
  bench_run(instance, effect, in_l, in_r, out_l, out_r, BENCH_WARMUP_FRAMES, &at);
  double times[BENCH_RUNS];
  for (unsigned run = 0; run < BENCH_RUNS; run++) {
    const int64_t start = bench_now_ns();
    bench_run(instance, effect, in_l, in_r, out_l, out_r, BENCH_RUN_FRAMES, &at);
    const int64_t stop = bench_now_ns();
    times[run] = (double)(stop - start) / (double)BENCH_RUN_FRAMES;
  }
  effect->close(instance);
  qsort(times, BENCH_RUNS, sizeof times[0], bench_compare);
  return times[BENCH_RUNS / 2u];
}

int main(int argc, char **argv) {
  if (bench_validate() != 0) {
    return 2;
  }
  unsigned selected[sizeof k_effects / sizeof k_effects[0]] = {0};
  if (argc == 1) {
    for (size_t i = 0; k_effects[i] != NULL; i++) {
      selected[i] = 1;
    }
  }
  for (int arg = 1; arg < argc; arg++) {
    const int found = bench_find(argv[arg]);
    if (found < 0) {
      fprintf(stderr, "unknown effect: %s\n", argv[arg]);
      return 2;
    }
    selected[(size_t)found] = 1;
  }

  int16_t *in_l = malloc(BENCH_SIGNAL_FRAMES * sizeof *in_l);
  int16_t *in_r = malloc(BENCH_SIGNAL_FRAMES * sizeof *in_r);
  if (in_l == NULL || in_r == NULL) {
    fprintf(stderr, "out of memory\n");
    free(in_l);
    free(in_r);
    return 1;
  }
  h35k_signal signal;
  h35k_signal_init(&signal);
  h35k_signal_fill(&signal, in_l, in_r, BENCH_SIGNAL_FRAMES);

  printf("44.1 kHz, %d-frame buffers, median of %d runs of %d frames\n", BENCH_BUFFER, BENCH_RUNS,
         BENCH_RUN_FRAMES);
  for (size_t i = 0; k_effects[i] != NULL; i++) {
    if (selected[i] == 0u) {
      continue;
    }
    const h35k_effect *effect = k_effects[i];
    const double ns = bench_measure(effect, in_l, in_r);
    if (ns < 0.0) {
      fprintf(stderr, "%s: cannot open\n", effect->name);
      free(in_l);
      free(in_r);
      return 1;
    }
    const double share = ns * 100.0 / (1e9 / (double)H35K_EFFECT_RATE);
    printf("%-17s %9.1f ns/frame   %6.2f %% of real time\n", effect->name, ns, share);
  }
  free(in_l);
  free(in_r);
  return 0;
}
