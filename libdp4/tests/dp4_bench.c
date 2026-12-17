/* Throughput of every effect's interleaved entry point on the generated input:
 * dp4_bench [name...] prints nanoseconds per frame and how many times faster than
 * real time the effect runs at the device rate. */
#define _POSIX_C_SOURCE 200809L

#include "dp4_effect.h"
#include "dp4_signal.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define BENCH_FRAMES (1u << 18)
#define BENCH_REPEATS 3u

static double seconds(void) {
  struct timespec now;
  if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
    return -1.0;
  }
  return (double)now.tv_sec + 1e-9 * (double)now.tv_nsec;
}

static int bench(const dp4_effect *effect, const int32_t *in, int32_t *out) {
  int32_t values[64];
  if (effect->knobs > sizeof values / sizeof values[0]) {
    return -1;
  }
  dp4_effect_defaults(effect, values);
  void *instance = effect->open(values);
  if (instance == NULL) {
    return -1;
  }
  double best = 1e30;
  for (unsigned repeat = 0; repeat < BENCH_REPEATS; repeat++) {
    const double start = seconds();
    effect->interleaved(instance, in, out, BENCH_FRAMES);
    const double elapsed = seconds() - start;
    if (start < 0.0 || elapsed <= 0.0) {
      effect->close(instance);
      return -1;
    }
    best = elapsed < best ? elapsed : best;
  }
  effect->close(instance);
  const double per_frame = best * 1e9 / (double)BENCH_FRAMES;
  const double realtime = (double)BENCH_FRAMES / best / ((double)DP4_DEVICE_RATE_MHZ / 1000.0);
  printf("%-20s %8.1f ns/frame   %7.1fx real time\n", effect->name, per_frame, realtime);
  return 0;
}

int main(int argc, char **argv) {
  int32_t *in = malloc(2u * BENCH_FRAMES * sizeof *in);
  int32_t *out = malloc(2u * BENCH_FRAMES * sizeof *out);
  dp4_signal signal;
  if (in == NULL || out == NULL || dp4_signal_init(&signal, DP4_EFFECT_RATE) != 0) {
    fprintf(stderr, "dp4_bench: out of memory\n");
    free(in);
    free(out);
    return 1;
  }
  for (unsigned frame = 0; frame < BENCH_FRAMES; frame++) {
    int32_t left, right;
    dp4_signal_next(&signal, &left, &right);
    in[2u * frame] = left;
    in[2u * frame + 1u] = right;
  }
  size_t count;
  const dp4_effect *const *effects = dp4_effect_list(&count);
  if (argc > 1) {
    count = (size_t)argc - 1u;
  }
  int status = 0;
  for (size_t i = 0; i < count; i++) {
    const dp4_effect *effect = argc < 2 ? effects[i] : dp4_effect_find(argv[i + 1u]);
    if (effect == NULL) {
      fprintf(stderr, "dp4_bench: unknown effect %s\n", argv[i + 1u]);
      status = 1;
    } else if (bench(effect, in, out) != 0) {
      fprintf(stderr, "dp4_bench: could not measure %s\n", effect->name);
      status = 1;
    }
  }
  free(in);
  free(out);
  return status;
}
