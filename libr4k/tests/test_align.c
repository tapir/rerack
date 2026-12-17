/* LFO alignment: a rest state aligned to a time must hold the modulation words
 * a rest state holds after running that long on silence, at every rate and
 * for odd lengths around the eight-frame block, and an aligned running state
 * must equal the stepped one down to the last word.
 */
#include "r4k_reverb4.h"
#include "r4k_reverb4_setup.h"
#include "r4k_vss3.h"
#include "r4k_vss3_setup.h"
#include "r4k_vss4.h"
#include "r4k_vss4_setup.h"

#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { RATES = 4, SLOTS = 16, PHASES = 14 };

static const unsigned k_rates[RATES] = {44100, 48000, 88200, 96000};

/* The latest time align accepts: the last whole block below 2^40 frames. */
#define CAP_FRAMES ((UINT64_C(1) << 40) - R4K_CHUNK_FRAMES)

enum { TIMING_RUNS = 200 };
#define TIMING_LIMIT_US 50.0

/* Frames to run from the rest state, including odd lengths around a block. */
static const uint64_t k_frames[] = {0, 1, 7, 8, 9, 15, 17, 1000, 4097};
enum { FRAME_LIST = sizeof k_frames / sizeof *k_frames };

static void silence(int32_t *in, size_t frames) {
  memset(in, 0, frames * R4K_CHANNELS * sizeof *in);
}

static void noise(int32_t *in, size_t frames, uint32_t *seed) {
  for (size_t i = 0; i < frames * R4K_CHANNELS; ++i) {
    *seed = *seed * 1664525u + 1013904223u;
    in[i] = (int32_t)((*seed >> 9) & 0x3fffffu) - 0x200000;
  }
}

/* The effect behind one set of entry points: how to build a config, how to
 * step and align it, and which words carry its modulation. */
typedef struct {
  const char *name;
  size_t state_size;
  int (*config)(unsigned rate, unsigned variant, void *config);
  void (*init)(void *state, const void *config);
  void (*run)(void *state, const void *config, const int32_t *in, int32_t *out, size_t frames);
  void (*align)(void *state, const void *config, double seconds);
  bool (*same)(const void *a, const void *b);
  unsigned variants;
} effect;

static int32_t g_input[R4K_CHANNELS * 4096];
static int32_t g_output[R4K_CHANNELS * 4096];

static void run_frames(const effect *e, void *state, const void *config, uint64_t frames, bool loud,
                       uint32_t *seed) {
  while (frames > 0) {
    const size_t count = frames > 4096 ? 4096 : (size_t)frames;
    if (loud) {
      noise(g_input, count, seed);
    } else {
      silence(g_input, count);
    }
    e->run(state, config, g_input, g_output, count);
    frames -= count;
  }
}

static double seconds_of(uint64_t frames, unsigned rate) { return (double)frames / (double)rate; }

/* Reverb 4: the two phases at X:0x2ce and X:0x2d7. */
static int reverb4_config(unsigned rate, unsigned variant, void *config) {
  r4k_context context;
  if (r4k_context_init(&context, rate) != 0) {
    return -1;
  }
  const r4k_reverb4_setup_raw raw = {.decay = 40,
                                     .pre_delay = 10,
                                     .mod_type = (int)(1 + variant % 2),
                                     .mod_rate = 7 * (int)variant - 10,
                                     .mod_depth = 12,
                                     .early_level = -20,
                                     .reverb_level = -10,
                                     .dry_level = -100,
                                     .reverb_type = (int)(variant * 5)};
  return r4k_reverb4_setup_config(&context, &raw, config);
}

static void reverb4_init(void *state, const void *config) { r4k_reverb4_state_init(state, config); }

static void reverb4_run(void *state, const void *config, const int32_t *in, int32_t *out,
                        size_t frames) {
  r4k_reverb4_process_interleaved(state, config, in, out, frames);
}

static void reverb4_align(void *state, const void *config, double seconds) {
  r4k_reverb4_align(state, config, seconds);
}

static bool reverb4_same(const void *a, const void *b) {
  const r4k_reverb4_state *x = a, *y = b;
  return x->tank.work[6] == y->tank.work[6] && x->tank.work[15] == y->tank.work[15];
}

/* Counters that start with bit 5 set or about to carry out of it, a gain already
 * under way, ramps and speeds anywhere, and every flag of the schedule cleared on
 * odd slots: words no setup writes, which hold the closed form to the general
 * rule. */
static void vss3_scramble(r4k_vss3_config *config) {
  uint32_t seed = 1;
  for (unsigned slot = 0; slot < SLOTS; ++slot) {
    seed = seed * 1664525u + 1013904223u;
    const int32_t low = (int32_t)((seed >> 8) & 0x1f);
    const int32_t low_bits[4] = {0x3f, 0x20 | (low & 0x1e), low, 0x20 | low};
    int32_t *counter = &config->coef[R4K_VSS3_MODULATION_SCHEDULE + 4 * slot];
    *counter = (*counter & ~0x3f) | low_bits[slot % 4];
    if (slot % 2 == 1) {
      *counter &= ~0x400;
    }
    config->coef[R4K_VSS3_MODULATION_GAIN + 4 * slot] = (int32_t)((seed >> 4) & 0x3fffff);
    config->coef[R4K_VSS3_MODULATION_GAIN + 4 * slot + 1] = (int32_t)((seed >> 12) & 0xff) - 100;
    if (slot < R4K_VSS3_TAPS) {
      config->ramp[slot] = (int32_t)((seed >> 3) & 0x7fffff);
      config->speed[slot] = (int32_t)((seed >> 9) & 0xffff);
    }
  }
}

/* VSS-3: per slot the ramp, the counter and the gain with its step. */
static int vss3_config(unsigned rate, unsigned variant, void *config) {
  r4k_context context;
  if (r4k_context_init(&context, rate) != 0) {
    return -1;
  }
  const r4k_vss3_setup_raw raw = {.decay = 30,
                                  .rev_delay = 20,
                                  .lo_cut = 10,
                                  .lo_damp = -10,
                                  .hi_cut = 200,
                                  .lo_decay = 100,
                                  .lo_mid_decay = 100,
                                  .hi_mid_decay = 100,
                                  .hi_decay = 80,
                                  .lo_xover = 100,
                                  .mid_xover = 150,
                                  .hi_xover = 200,
                                  .space_mod_type = (int)(variant % 6),
                                  .space_mod_depth = 10,
                                  .space_mod_rate = 40 * (int)variant - 60,
                                  .space_mod_width = 50,
                                  .mod_type = (int)(1 + variant % 6),
                                  .mod_rate = 50 * (int)variant - 100,
                                  .mod_width = 100 * (int)(variant % 3),
                                  .early_level = -20,
                                  .reverb_level = -10,
                                  .early_type = 40,
                                  .pre_delay = 10,
                                  .reverb_type = 1,
                                  .early_size = 1,
                                  .width = 2,
                                  .dry_level = -100};
  const int status = r4k_vss3_setup_config(&context, &raw, config);
  if (variant == 2) {
    vss3_scramble(config);
  }
  return status;
}

static void vss3_init(void *state, const void *config) { r4k_vss3_state_init(state, config); }

static void vss3_run(void *state, const void *config, const int32_t *in, int32_t *out,
                     size_t frames) {
  r4k_vss3_process_interleaved(state, config, in, out, frames);
}

static void vss3_align(void *state, const void *config, double seconds) {
  r4k_vss3_align(state, config, seconds);
}

static bool vss3_same(const void *a, const void *b) {
  const r4k_vss3_state *x = a, *y = b;
  for (unsigned slot = 0; slot < SLOTS; ++slot) {
    if (x->delay[1][0x18001u + 32u * slot] != y->delay[1][0x18001u + 32u * slot] ||
        x->reflection_schedule[4 * slot] != y->reflection_schedule[4 * slot] ||
        x->modulation_gain[4 * slot] != y->modulation_gain[4 * slot] ||
        x->modulation_gain[4 * slot + 1] != y->modulation_gain[4 * slot + 1]) {
      return false;
    }
  }
  return true;
}

/* VSS-4: the fourteen phases at X:0xd4, the call count at Y:8 and the update
 * record at X:0x53. */
static int vss4_config(unsigned rate, unsigned variant, void *config) {
  r4k_context context;
  if (r4k_context_init(&context, rate) != 0) {
    return -1;
  }
  const r4k_vss4_setup_raw raw = {.decay = 2000,
                                  .df_size = 8,
                                  .pre_delay = 10,
                                  .early_level = -20,
                                  .df_level = -10,
                                  .location = 2 + 4 * (int)(variant % 2),
                                  .position_a = 20,
                                  .position_b = 28,
                                  .early_stop = 100,
                                  .mod_type = (int)(1 + 3 * variant),
                                  .mod_depth = 100,
                                  .mod_rate = 40 * (int)variant - 40,
                                  .lo_cut = 10,
                                  .lo_damp = -10,
                                  .hi_cut = 200,
                                  .lo_decay = 100,
                                  .lo_mid_decay = 100,
                                  .hi_mid_decay = 100,
                                  .hi_decay = 100,
                                  .lo_xover = 60,
                                  .mid_xover = 120,
                                  .hi_xover = 180,
                                  .dry_level = -100};
  return r4k_vss4_setup_config(&context, &raw, config);
}

static void vss4_init(void *state, const void *config) { r4k_vss4_state_init(state, config); }

static void vss4_run(void *state, const void *config, const int32_t *in, int32_t *out,
                     size_t frames) {
  r4k_vss4_process_interleaved(state, config, in, out, frames);
}

static void vss4_align(void *state, const void *config, double seconds) {
  r4k_vss4_align(state, config, seconds);
}

static int32_t vss4_phase(const r4k_vss4_state *state, unsigned line) {
  const unsigned address = 0xd4 + 2 * line;
  return address < 0xe0 ? state->core.x.modulation[address - 0xa0]
                        : state->core.x.reflection[address - 0xe0];
}

static bool vss4_same(const void *a, const void *b) {
  const r4k_vss4_state *x = a, *y = b;
  for (unsigned line = 0; line < PHASES; ++line) {
    if (vss4_phase(x, line) != vss4_phase(y, line)) {
      return false;
    }
  }
  return x->core.y.control[8] == y->core.y.control[8] &&
         memcmp(&x->core.x.descriptors[0x13], &y->core.x.descriptors[0x13], 4 * sizeof(int32_t)) ==
             0;
}

static bool check_effect(const effect *e, void *config, void *stepped, void *fresh) {
  for (unsigned r = 0; r < RATES; ++r) {
    const unsigned rate = k_rates[r];
    for (unsigned variant = 0; variant < e->variants; ++variant) {
      if (e->config(rate, variant, config) != 0) {
        fprintf(stderr, "%s: no config at %u Hz\n", e->name, rate);
        return false;
      }
      uint64_t frames[FRAME_LIST + 2];
      size_t count = 0;
      for (size_t i = 0; i < FRAME_LIST; ++i) {
        frames[count++] = k_frames[i];
      }
      frames[count++] = rate;
      if (variant == 0 && rate == 48000) {
        frames[count++] = 10u * rate;
      }
      e->init(stepped, config);
      uint64_t done = 0;
      for (size_t i = 0; i < count; ++i) {
        run_frames(e, stepped, config, frames[i] - done, false, NULL);
        done = frames[i];
        e->init(fresh, config);
        e->align(fresh, config, seconds_of(done, rate));
        if (!e->same(stepped, fresh)) {
          fprintf(stderr, "%s %u Hz variant %u: %" PRIu64 " frames of silence and align differ\n",
                  e->name, rate, variant, done);
          return false;
        }
      }
    }
  }
  return true;
}

/* An hour and the cap: the aligned state, stepped on a few seconds, must meet
 * the state aligned that much later. VSS-3 picks its modulation slot from the
 * delay cursor, so the gap is whole 32-call cycles. */
static bool check_far(const effect *e, void *config, void *stepped, void *fresh) {
  for (unsigned r = 0; r < RATES; ++r) {
    const unsigned rate = k_rates[r];
    if (e->config(rate, 1, config) != 0) {
      return false;
    }
    const uint64_t gap = 64u * (uint64_t)(rate / 64u);
    const uint64_t times[] = {3600u * (uint64_t)rate, CAP_FRAMES};
    for (size_t i = 0; i < sizeof times / sizeof *times; ++i) {
      e->init(stepped, config);
      e->align(stepped, config, seconds_of(times[i] - gap, rate));
      run_frames(e, stepped, config, gap, false, NULL);
      e->init(fresh, config);
      e->align(fresh, config, seconds_of(times[i], rate));
      if (!e->same(stepped, fresh)) {
        fprintf(stderr,
                "%s %u Hz: align to %" PRIu64 " frames and %" PRIu64
                " frames of silence differ from align to the end\n",
                e->name, rate, times[i] - gap, gap);
        return false;
      }
    }
  }
  return true;
}

static int64_t now_ns(void) {
  struct timespec now;
  timespec_get(&now, TIME_UTC);
  return (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

/* Align runs on the audio thread at transport start and on every jump, so a call
 * at any time must take a bounded few microseconds. The best of many runs keeps a
 * loaded machine from failing it; the worst best is printed. */
static bool check_timing(const effect *e, void *config, void *state) {
  double worst = 0.0;
  for (unsigned r = 0; r < RATES; ++r) {
    const unsigned rate = k_rates[r];
    for (unsigned variant = 0; variant < e->variants; ++variant) {
      if (e->config(rate, variant, config) != 0) {
        return false;
      }
      e->init(state, config);
      const uint64_t times[] = {0, 3600u * (uint64_t)rate, CAP_FRAMES};
      for (size_t i = 0; i < sizeof times / sizeof *times; ++i) {
        int64_t best = INT64_MAX;
        for (unsigned run = 0; run < TIMING_RUNS; ++run) {
          const int64_t start = now_ns();
          e->align(state, config, seconds_of(times[i], rate));
          const int64_t took = now_ns() - start;
          best = took < best ? took : best;
        }
        worst = 1e-3 * (double)best > worst ? 1e-3 * (double)best : worst;
      }
    }
  }
  printf("align time %-8s worst %.2f us at 0, 1 h and the cap (limit %.0f us)\n", e->name, worst,
         TIMING_LIMIT_US);
  if (worst > TIMING_LIMIT_US) {
    fprintf(stderr, "%s: align took %.2f us\n", e->name, worst);
    return false;
  }
  return true;
}

/* A running state with audio in it, moved away and back, is the state it was. */
static bool check_round_trip(const effect *e, void *config, void *stepped, void *copy) {
  for (unsigned r = 0; r < RATES; ++r) {
    const unsigned rate = k_rates[r];
    if (e->config(rate, 0, config) != 0) {
      return false;
    }
    uint32_t seed = 7;
    e->init(stepped, config);
    run_frames(e, stepped, config, (uint64_t)rate + 3, true, &seed);
    memcpy(copy, stepped, e->state_size);
    e->align(copy, config, 0.317);
    e->align(copy, config, seconds_of((uint64_t)rate + 3, rate));
    if (memcmp(copy, stepped, e->state_size) != 0) {
      fprintf(stderr, "%s %u Hz: align away and back changed the state\n", e->name, rate);
      return false;
    }
    e->align(copy, config, nan(""));
    e->align(copy, config, -1.0);
    e->align(copy, config, HUGE_VAL);
    e->align(copy, config, 1e300);
    memcpy(stepped, copy, e->state_size);
    e->align(stepped, config, 0.0);
    if (memcmp(copy, stepped, e->state_size) != 0) {
      fprintf(stderr, "%s %u Hz: a bad time did not align to 0\n", e->name, rate);
      return false;
    }
  }
  return true;
}

static bool check_guards(const effect *e, void *config, void *foreign, void *state, void *copy) {
  if (e->config(48000, 0, config) != 0 || e->config(44100, 0, foreign) != 0) {
    return false;
  }
  e->init(state, config);
  memcpy(copy, state, e->state_size);
  e->align(NULL, config, 1.0);
  e->align(state, NULL, 1.0);
  e->align(state, foreign, 12.5);
  if (memcmp(copy, state, e->state_size) != 0) {
    fprintf(stderr, "%s: a missing argument or a config for another rate moved the state\n",
            e->name);
    return false;
  }
  return true;
}

int main(void) {
  static r4k_reverb4_config reverb4_cfg, reverb4_other;
  static r4k_vss3_config vss3_cfg, vss3_other;
  static r4k_vss4_config vss4_cfg, vss4_other;
  static r4k_reverb4_state reverb4_a, reverb4_b;
  static r4k_vss3_state vss3_a, vss3_b;
  static r4k_vss4_state vss4_a, vss4_b;
  const effect effects[] = {
      {"reverb4", sizeof(r4k_reverb4_state), reverb4_config, reverb4_init, reverb4_run,
       reverb4_align, reverb4_same, 3},
      {"vss3", sizeof(r4k_vss3_state), vss3_config, vss3_init, vss3_run, vss3_align, vss3_same, 3},
      {"vss4", sizeof(r4k_vss4_state), vss4_config, vss4_init, vss4_run, vss4_align, vss4_same, 2},
  };
  void *configs[] = {&reverb4_cfg, &vss3_cfg, &vss4_cfg};
  void *others[] = {&reverb4_other, &vss3_other, &vss4_other};
  void *states[][2] = {{&reverb4_a, &reverb4_b}, {&vss3_a, &vss3_b}, {&vss4_a, &vss4_b}};
  for (size_t i = 0; i < sizeof effects / sizeof *effects; ++i) {
    const effect *e = &effects[i];
    if (!check_effect(e, configs[i], states[i][0], states[i][1]) ||
        !check_far(e, configs[i], states[i][0], states[i][1]) ||
        !check_timing(e, configs[i], states[i][0]) ||
        !check_round_trip(e, configs[i], states[i][0], states[i][1]) ||
        !check_guards(e, configs[i], others[i], states[i][0], states[i][1])) {
      return EXIT_FAILURE;
    }
  }
  puts("align: rest, stepped, hour, cap and round trip agree for Reverb 4, VSS-3 and VSS-4");
  return EXIT_SUCCESS;
}
