/* VSS-4 TS live update: a same-rate config reaches the running kernel on the
 * aperture boundary, without resetting the delay memory or the filters.
 *
 * The checks below hold the three parts of that contract:
 *   1. staging one config leaves the delay arenas untouched, and a second
 *      staging of the same config changes nothing at all;
 *   2. a config from another rate is refused, so the state keeps the config it
 *      was booted with;
 *   3. the words a knob stages arrive at the frame the chunk renders, whether
 *      the new config is passed on its first frame or its last.
 */
#include "r4k_dsp_math.h"
#include "r4k_vss4ts_internal.h"
#include "r4k_vss4ts_setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void setup(r4k_vss4ts_setup_raw *raw) {
  memset(raw, 0, sizeof *raw);
  for (unsigned engine = 0; engine < 2; ++engine) {
    r4k_vss4ts_engine_raw *knob = &raw->engine[engine];
    knob->reverb_type = 0;
    knob->build = 0;
    knob->decay = 8000;
    knob->pre_delay = 20;
    knob->diffuse = 0;
    knob->lo_cut = 10;
    knob->lo_damp = 0;
    knob->hi_cut = 200;
    knob->hi_soften = 0;
    knob->lo_decay = 100;
    knob->lo_mid_decay = 100;
    knob->hi_mid_decay = 100;
    knob->hi_decay = 100;
    knob->lo_xover = 70;
    knob->mid_xover = 120;
    knob->hi_xover = 190;
  }
}

static void fill(int32_t input[2 * R4K_CHUNK_FRAMES], unsigned block) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const unsigned at = 2 * frame;
    switch (block % 4) {
    case 0:
      input[at] = frame == 0 ? 0x200000 : 0;
      input[at + 1] = frame == 1 ? -0x200000 : 0;
      break;
    case 1: {
      uint32_t n = 1664525u * (block * 8u + frame) + 1013904223u;
      n ^= n >> 13;
      input[at] = (int32_t)(n & 0x1fffff) - 0x100000;
      input[at + 1] = (int32_t)((n >> 9) & 0x1fffff) - 0x100000;
      break;
    }
    default:
      input[at] = 0;
      input[at + 1] = 0;
      break;
    }
  }
}

/* The words a config change may move: the groups whose value changed. */
static bool span_word(unsigned space, uint32_t address, unsigned *index) {
  for (unsigned i = 0; i < r4k_vss4ts_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4ts_coef_spans[i];
    const unsigned words = span->words[R4K_VSS4_TS];
    if (span->space != space || words == 0) {
      continue;
    }
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      const uint32_t base = span->address + lane * span->stride;
      if (address >= base && address - base < words) {
        *index = span->index + lane * words + (address - base);
        return true;
      }
    }
  }
  return false;
}

static int32_t core_x(r4k_vss4ts_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_x_bank(&state->core), address);
}

static int32_t core_y(r4k_vss4ts_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_y_bank(&state->core), address);
}

static void snapshot(r4k_vss4ts_state *state, int32_t x[R4K_VSS4_X_WORDS],
                     int32_t y[R4K_VSS4_Y_WORDS]) {
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    x[address] = core_x(state, address);
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    y[address] = core_y(state, address);
  }
}

static bool snapshot_same(r4k_vss4ts_state *state, const int32_t x[R4K_VSS4_X_WORDS],
                          const int32_t y[R4K_VSS4_Y_WORDS]) {
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    if (core_x(state, address) != x[address]) {
      return false;
    }
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    if (core_y(state, address) != y[address]) {
      return false;
    }
  }
  return true;
}

static bool check_staging(const r4k_vss4ts_config *a, const r4k_vss4ts_config *b) {
  static r4k_vss4ts_state state;
  static int32_t arena[R4K_VSS4_ARENA_WORDS];
  r4k_vss4ts_state_init(&state, a);
  for (unsigned block = 0; block < 64; ++block) {
    int32_t input[2 * R4K_CHUNK_FRAMES];
    fill(input, block);
    int32_t out[2][R4K_CHUNK_FRAMES];
    r4k_vss4ts_process_split(&state, a, input, input + 1, out[0], out[1], R4K_CHUNK_FRAMES);
  }
  memcpy(arena, state.core.x_delay, sizeof arena);
  int32_t x[R4K_VSS4_X_WORDS], y[R4K_VSS4_Y_WORDS];
  snapshot(&state, x, y);

  r4k_vss4ts_config_apply(&state, b);
  if (memcmp(arena, state.core.x_delay, sizeof arena) != 0) {
    fputs("VSS4TS live: staging a config rewrote the delay memory\n", stderr);
    return false;
  }
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    unsigned index = 0;
    const bool named =
        span_word(R4K_VSS4_X_SPACE, address, &index) && a->coef[index] != b->coef[index];
    if (!named && core_x(&state, address) != x[address]) {
      fprintf(stderr, "VSS4TS live: staging moved X:%03x\n", address);
      return false;
    }
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    unsigned index = 0;
    const bool named =
        span_word(R4K_VSS4_Y_SPACE, address, &index) && a->coef[index] != b->coef[index];
    if (!named && core_y(&state, address) != y[address]) {
      fprintf(stderr, "VSS4TS live: staging moved Y:%03x\n", address);
      return false;
    }
  }
  int32_t x2[R4K_VSS4_X_WORDS], y2[R4K_VSS4_Y_WORDS];
  snapshot(&state, x2, y2);
  r4k_vss4ts_config_apply(&state, b);
  if (!snapshot_same(&state, x2, y2) || memcmp(arena, state.core.x_delay, sizeof arena) != 0) {
    fputs("VSS4TS live: staging the same config twice is not the same as once\n", stderr);
    return false;
  }
  return true;
}

/* 2. A config from another rate cannot be staged, so the running kernel keeps
 * the words it was booted with and renders the samples the booted config gives.
 * (A same-rate config in the same call would change them.) */
static bool check_rate_guard(const r4k_vss4ts_config *a, const r4k_vss4ts_config *different_rate) {
  static r4k_vss4ts_state guarded, keep;
  r4k_vss4ts_state_init(&guarded, a);
  r4k_vss4ts_state_init(&keep, a);
  for (unsigned block = 0; block < 128; ++block) {
    int32_t input[2 * R4K_CHUNK_FRAMES];
    fill(input, block);
    int32_t guard_out[2][R4K_CHUNK_FRAMES];
    int32_t keep_out[2][R4K_CHUNK_FRAMES];
    r4k_vss4ts_process_split(&guarded, different_rate, input, input + 1, guard_out[0], guard_out[1],
                             R4K_CHUNK_FRAMES);
    r4k_vss4ts_process_split(&keep, a, input, input + 1, keep_out[0], keep_out[1],
                             R4K_CHUNK_FRAMES);
    if (memcmp(guard_out, keep_out, sizeof guard_out) != 0) {
      fprintf(stderr, "VSS4TS live: a config from another rate reached the kernel at block %u\n",
              block);
      return false;
    }
  }
  if (guarded.applied.sample_rate != a->sample_rate ||
      memcmp(guarded.applied.coef, a->coef, sizeof a->coef) != 0) {
    fputs("VSS4TS live: a config from another rate was recorded as applied\n", stderr);
    return false;
  }
  return true;
}

/* 3. The new words arrive on the chunk boundary: passing the new config on the
 * chunk's first frame or on its last renders the same samples, and the two
 * differ from a state that keeps the old config. */
static bool check_boundary(const r4k_vss4ts_config *a, const r4k_vss4ts_config *b) {
  /* The engine's first output arrives about 515 chunks in (the muted gain pair
   * holds the direct path, so the tank's delay lines speak first), so the change
   * lands well after it. */
  enum { CHANGE = 600, CHANGE_CHUNKS = 720 };
  static r4k_vss4ts_state early, late, plain;
  r4k_vss4ts_state_init(&early, a);
  r4k_vss4ts_state_init(&late, a);
  r4k_vss4ts_state_init(&plain, a);
  bool differ = false;
  for (unsigned block = 0; block < CHANGE_CHUNKS; ++block) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      int32_t input[2 * R4K_CHUNK_FRAMES];
      fill(input, block);
      const int32_t in[2] = {input[2 * frame], input[2 * frame + 1]};
      int32_t early_out[2], late_out[2], plain_out[2];
      const bool change = block >= CHANGE;
      const bool last = frame == R4K_CHUNK_FRAMES - 1;
      r4k_vss4ts_process_frame(&early, change ? b : a, in, early_out);
      r4k_vss4ts_process_frame(&late, change && last ? b : a, in, late_out);
      r4k_vss4ts_process_frame(&plain, a, in, plain_out);
      if (early_out[0] != late_out[0] || early_out[1] != late_out[1]) {
        fprintf(stderr, "VSS4TS live: chunk %u frame %u took the config mid-chunk\n", block, frame);
        return false;
      }
      if (early_out[0] != plain_out[0] || early_out[1] != plain_out[1]) {
        differ = true;
      }
    }
  }
  if (!differ) {
    fputs("VSS4TS live: the new config never reached the kernel\n", stderr);
    return false;
  }
  return true;
}

int main(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    fputs("VSS4TS live: the context refused 48 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  static r4k_vss4ts_config a, b;
  r4k_vss4ts_setup_raw raw;
  setup(&raw);
  if (r4k_vss4ts_setup_config(&context, &raw, &a) != 0) {
    fputs("VSS4TS live: the setup refused the preset\n", stderr);
    return EXIT_FAILURE;
  }
  raw.engine[0].build = 1;
  raw.engine[0].decay = 20000;
  raw.engine[0].pre_delay = 120;
  raw.engine[1].diffuse = -20;
  if (r4k_vss4ts_setup_config(&context, &raw, &b) != 0) {
    fputs("VSS4TS live: the setup refused the second preset\n", stderr);
    return EXIT_FAILURE;
  }
  r4k_context fast;
  if (r4k_context_init(&fast, 96000) != 0) {
    fputs("VSS4TS live: the context refused 96 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  static r4k_vss4ts_config double_rate;
  if (r4k_vss4ts_setup_config(&fast, &raw, &double_rate) != 0) {
    fputs("VSS4TS live: the setup refused 96 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  if (!check_staging(&a, &b) || !check_rate_guard(&a, &double_rate) || !check_boundary(&a, &b)) {
    return EXIT_FAILURE;
  }
  puts("VSS4TS live: a same-rate config stages on the aperture boundary without a reset");
  return EXIT_SUCCESS;
}
