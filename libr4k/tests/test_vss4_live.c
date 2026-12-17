/* VSS-4 live update: a same-rate config reaches the running kernel on the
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
#include "r4k_vss4_internal.h"
#include "r4k_vss4_setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void setup(r4k_vss4_setup_raw *raw) {
  memset(raw, 0, sizeof *raw);
  raw->decay = 8000;
  raw->df_size = 8;
  raw->early_start = 10;
  raw->pre_delay = 20;
  raw->early_level = -6;
  raw->df_level = -3;
  raw->location = 4;
  raw->position_a = 40;
  raw->position_b = 8;
  raw->early_stop = 100;
  raw->diffuse = 0;
  raw->mod_type = 1;
  raw->mod_depth = 100;
  raw->mod_rate = 0;
  raw->early_lo_color = 0;
  raw->early_hi_color = 0;
  raw->early_reduction = 0;
  raw->reverb_type = 0;
  raw->lo_cut = 10;
  raw->lo_damp = 0;
  raw->hi_cut = 200;
  raw->hi_soften = 0;
  raw->lo_decay = 100;
  raw->lo_mid_decay = 100;
  raw->hi_mid_decay = 100;
  raw->hi_decay = 100;
  raw->lo_xover = 70;
  raw->mid_xover = 120;
  raw->hi_xover = 190;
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

/* The words a config change may move: the groups whose value changed, plus the
 * staged X block and the Y runs the load copies into when a short-filter stage
 * changed. */
static bool span_word(r4k_vss4_image image, unsigned space, uint32_t address, unsigned *index) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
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

static bool stage_changed(const r4k_vss4_config *a, const r4k_vss4_config *b) {
  return memcmp(a->short_stage, b->short_stage, sizeof a->short_stage) != 0 ||
         memcmp(a->trim_stage, b->trim_stage, sizeof a->trim_stage) != 0;
}

static int32_t core_x(r4k_vss4_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_x_bank(&state->core), address);
}

static int32_t core_y(r4k_vss4_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_y_bank(&state->core), address);
}

static void snapshot(r4k_vss4_state *state, int32_t x[R4K_VSS4_X_WORDS],
                     int32_t y[R4K_VSS4_Y_WORDS]) {
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    x[address] = core_x(state, address);
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    y[address] = core_y(state, address);
  }
}

static bool snapshot_same(r4k_vss4_state *state, const int32_t x[R4K_VSS4_X_WORDS],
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

/* The reflection scheduler's job: the section table the tank walks, the
 * schedule it fills, and the job's two handshake words. */
static bool scheduler_word(unsigned space, uint32_t address) {
  return (space == R4K_VSS4_X_SPACE &&
          ((address >= 0x4f && address <= 0x56) || (address >= 0xfe && address <= 0x119))) ||
         (space == R4K_VSS4_Y_SPACE && (address == 8 || address == 0x15f));
}

/* The four tables whose movement restages the scheduler job whole. */
static bool scheduler_table(unsigned index) {
  return index == R4K_VSS4_REFLECT_PHASE || index == R4K_VSS4_REFLECT_DELAY ||
         index == R4K_VSS4_REFLECT_INCREMENT || index == R4K_VSS4_REFLECT_RING;
}

/* The scheduler job runs with every location move, because the design it walks
 * is rebuilt then, and whenever one of its own tables moved. */
static bool scheduler_due(r4k_vss4_image image, const r4k_vss4_config *a,
                          const r4k_vss4_config *b) {
  if (a->location != b->location) {
    return true;
  }
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    for (unsigned lane = 0; scheduler_table(span->index) && words != 0 && lane < span->lanes;
         ++lane) {
      for (unsigned word = 0; word < words; ++word) {
        const unsigned at = span->index + lane * words + word;
        if (a->coef[at] != b->coef[at]) {
          return true;
        }
      }
    }
  }
  return false;
}

/* A location move restages the design whole: the load returns every group to
 * the config, so a word the tank wrote back moves even where it repeats. */
static bool whole_restage(const r4k_vss4_config *a, const r4k_vss4_config *b) {
  return a->location != b->location;
}

/* The tank keeps its own word in these two groups, so the load's full restage
 * returns them to the config even when their value did not move. */
static bool run_written_restore(unsigned index) {
  return (index >= R4K_VSS4_DIFFUSION && index < R4K_VSS4_DIFFUSION + 14u * 6u) ||
         (index >= R4K_VSS4_MOD_LINE && index < R4K_VSS4_MOD_LINE + 2u * 34u);
}

/* A location change moves the early triples and the tap order together, and the
 * load mutes the two mixer banks and the pre-delay gain around that restage. */
static bool muted_restage(r4k_vss4_image image, const r4k_vss4_config *a,
                          const r4k_vss4_config *b) {
  bool triple = false;
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    for (unsigned lane = 0; words != 0 && lane < span->lanes; ++lane) {
      for (unsigned word = 0; word < words; ++word) {
        const unsigned at = span->index + lane * words + word;
        if (run_written_restore(span->index) || span->index == R4K_VSS4_SHORT_CORNER ||
            span->index == R4K_VSS4_SHORT_LEVEL) {
          triple |= a->coef[at] != b->coef[at];
        }
      }
    }
  }
  const bool plan = a->reflections.count != b->reflections.count ||
                    memcmp(a->reflections.tap, b->reflections.tap,
                           a->reflections.count * sizeof a->reflections.tap[0]) != 0;
  return triple && plan;
}

/* An early level, pre-delay or level-gain edit is the load's level-only path. */
static bool level_only_edit(r4k_vss4_image image, const r4k_vss4_config *a,
                            const r4k_vss4_config *b) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    if (span->index < R4K_VSS4_MOD_INPUT) {
      continue;
    }
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      for (unsigned word = 0; word < words; ++word) {
        const unsigned at = span->index + lane * words + word;
        if (a->coef[at] != b->coef[at]) {
          return false;
        }
      }
    }
  }
  return true;
}

static bool check_staging(const r4k_vss4_config *a, const r4k_vss4_config *b) {
  static r4k_vss4_state state;
  static int32_t arena[R4K_VSS4_ARENA_WORDS];
  r4k_vss4_state_init(&state, a);
  for (unsigned block = 0; block < 64; ++block) {
    int32_t input[2 * R4K_CHUNK_FRAMES];
    fill(input, block);
    int32_t out[2][R4K_CHUNK_FRAMES];
    r4k_vss4_process_split(&state, a, input, input + 1, out[0], out[1], R4K_CHUNK_FRAMES);
  }
  memcpy(arena, state.core.x_delay, sizeof arena);
  int32_t x[R4K_VSS4_X_WORDS], y[R4K_VSS4_Y_WORDS];
  snapshot(&state, x, y);

  r4k_vss4_config_apply(&state, b);
  if (memcmp(arena, state.core.x_delay, sizeof arena) != 0) {
    fputs("VSS4 live: staging a config rewrote the delay memory\n", stderr);
    return false;
  }
  const r4k_vss4_image image = r4k_vss4_config_image(b->sample_rate);
  const bool staged = stage_changed(a, b);
  /* The load restarts the image's early-group trigger and its countdown on a
   * level or pre-delay edit; the countdown lives in the image, not the config. */
  const unsigned flag = image == R4K_VSS4_DOUBLE ? 0x18u : 0x10u;
  const bool early_edit = a->coef[R4K_VSS4_LEVEL] != b->coef[R4K_VSS4_LEVEL] ||
                          a->coef[R4K_VSS4_PREDELAY] != b->coef[R4K_VSS4_PREDELAY] ||
                          a->coef[R4K_VSS4_PREDELAY_GAIN] != b->coef[R4K_VSS4_PREDELAY_GAIN];
  const bool whole = whole_restage(a, b);
  const bool scheduler = scheduler_due(image, a, b);
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    if (core_x(&state, address) == x[address]) {
      continue;
    }
    unsigned index = 0;
    const bool named = span_word(image, R4K_VSS4_X_SPACE, address, &index) &&
                       (a->coef[index] != b->coef[index] || whole);
    const bool block =
        staged && (address == R4K_VSS4_STAGE_DESTINATION || address == R4K_VSS4_STAGE_HANDSHAKE ||
                   (address >= R4K_VSS4_STAGE_BASE &&
                    address < R4K_VSS4_STAGE_DATA + R4K_VSS4_SHORT_WORDS - 1));
    const bool group = early_edit && (address == flag || address == flag + 1);
    const bool schedule = scheduler && scheduler_word(R4K_VSS4_X_SPACE, address);
    if (!named && !block && !group && !schedule) {
      fprintf(stderr, "VSS4 live: staging moved X:%03x\n", address);
      return false;
    }
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    if (core_y(&state, address) == y[address]) {
      continue;
    }
    unsigned index = 0;
    const bool named = span_word(image, R4K_VSS4_Y_SPACE, address, &index) &&
                       (a->coef[index] != b->coef[index] || whole);
    const bool restored = span_word(image, R4K_VSS4_Y_SPACE, address, &index) &&
                          !level_only_edit(image, a, b) && run_written_restore(index) &&
                          core_y(&state, address) == b->coef[index];
    const bool block = staged && address >= 0x1e2 && address <= 0x232;
    /* The muted restage silences the live mixer bank and the pre-delay gain, and
     * writes the target bank and the gain back. */
    const bool muted =
        muted_restage(image, a, b) &&
        ((address >= 0x2c0 && address <= 0x2c5) || (address >= 0x2d0 && address <= 0x2d5) ||
         ((address == 0x235 || address == 0x236) && image != R4K_VSS4_DOUBLE));
    const bool schedule = scheduler && scheduler_word(R4K_VSS4_Y_SPACE, address);
    if (!named && !restored && !block && !muted && !schedule) {
      fprintf(stderr, "VSS4 live: staging moved Y:%03x\n", address);
      return false;
    }
  }
  int32_t x2[R4K_VSS4_X_WORDS], y2[R4K_VSS4_Y_WORDS];
  snapshot(&state, x2, y2);
  r4k_vss4_config_apply(&state, b);
  if (!snapshot_same(&state, x2, y2) || memcmp(arena, state.core.x_delay, sizeof arena) != 0) {
    fputs("VSS4 live: staging the same config twice is not the same as once\n", stderr);
    return false;
  }
  return true;
}

/* 2. A config from another rate cannot be staged, so the running kernel keeps
 * the words it was booted with and renders the samples the booted config gives.
 * (A same-rate config in the same call would change them.) */
static bool check_rate_guard(const r4k_vss4_config *a, const r4k_vss4_config *different_rate) {
  static r4k_vss4_state guarded, keep;
  r4k_vss4_state_init(&guarded, a);
  r4k_vss4_state_init(&keep, a);
  for (unsigned block = 0; block < 128; ++block) {
    int32_t input[2 * R4K_CHUNK_FRAMES];
    fill(input, block);
    int32_t guard_out[2][R4K_CHUNK_FRAMES];
    int32_t keep_out[2][R4K_CHUNK_FRAMES];
    r4k_vss4_process_split(&guarded, different_rate, input, input + 1, guard_out[0], guard_out[1],
                           R4K_CHUNK_FRAMES);
    r4k_vss4_process_split(&keep, a, input, input + 1, keep_out[0], keep_out[1], R4K_CHUNK_FRAMES);
    if (memcmp(guard_out, keep_out, sizeof guard_out) != 0) {
      fprintf(stderr, "VSS4 live: a config from another rate reached the kernel at block %u\n",
              block);
      return false;
    }
  }
  if (guarded.applied.sample_rate != a->sample_rate ||
      memcmp(guarded.applied.coef, a->coef, sizeof a->coef) != 0) {
    fputs("VSS4 live: a config from another rate was recorded as applied\n", stderr);
    return false;
  }
  return true;
}

/* 3. The new words arrive on the chunk boundary: passing the new config on the
 * chunk's first frame or on its last renders the same samples, and the two
 * differ from a state that keeps the old config. */
static bool check_boundary(const r4k_vss4_config *a, const r4k_vss4_config *b) {
  enum { CHANGE = 32 };
  static r4k_vss4_state early, late, plain;
  r4k_vss4_state_init(&early, a);
  r4k_vss4_state_init(&late, a);
  r4k_vss4_state_init(&plain, a);
  bool differ = false;
  /* This edit first changes the output 153 chunks after it is passed. */
  for (unsigned block = 0; block < 256; ++block) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      int32_t input[2 * R4K_CHUNK_FRAMES];
      fill(input, block);
      const int32_t in[2] = {input[2 * frame], input[2 * frame + 1]};
      int32_t early_out[2], late_out[2], plain_out[2];
      const bool change = block >= CHANGE;
      const bool last = frame == R4K_CHUNK_FRAMES - 1;
      r4k_vss4_process_frame(&early, change ? b : a, in, early_out);
      r4k_vss4_process_frame(&late, change && last ? b : a, in, late_out);
      r4k_vss4_process_frame(&plain, a, in, plain_out);
      if (early_out[0] != late_out[0] || early_out[1] != late_out[1]) {
        fprintf(stderr, "VSS4 live: chunk %u frame %u took the config mid-chunk\n", block, frame);
        return false;
      }
      if (early_out[0] != plain_out[0] || early_out[1] != plain_out[1]) {
        differ = true;
      }
    }
  }
  if (!differ) {
    fputs("VSS4 live: the new config never reached the kernel\n", stderr);
    return false;
  }
  return true;
}

static bool check_position_bounds(void) {
  const unsigned rates[] = {44100, 48000, 88200, 96000};
  static r4k_vss4_config a, b;
  for (unsigned i = 0; i < sizeof rates / sizeof *rates; ++i) {
    r4k_context context;
    r4k_vss4_setup_raw raw;
    setup(&raw);
    raw.position_a = 8;
    raw.position_b = 40;
    if (r4k_context_init(&context, rates[i]) != 0 ||
        r4k_vss4_setup_config(&context, &raw, &a) != 0) {
      return false;
    }
    raw.position_a = -1;
    raw.position_b = 63;
    if (r4k_vss4_setup_config(&context, &raw, &b) != 0 || memcmp(&a, &b, sizeof a) != 0) {
      fprintf(stderr, "VSS4: position bounds do not clamp at %u Hz\n", rates[i]);
      return false;
    }
    raw.position_b = 15;
    if (r4k_vss4_setup_config(&context, &raw, &b) != 0 ||
        (memcmp(&a, &b, sizeof a) == 0) != r4k_rate_is_double(rates[i])) {
      fprintf(stderr, "VSS4: unexpected Position B behavior at %u Hz\n", rates[i]);
      return false;
    }
  }
  return true;
}

int main(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    fputs("VSS4 live: the context refused 48 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  static r4k_vss4_config a, b;
  r4k_vss4_setup_raw raw;
  setup(&raw);
  if (r4k_vss4_setup_config(&context, &raw, &a) != 0) {
    fputs("VSS4 live: the setup refused the preset\n", stderr);
    return EXIT_FAILURE;
  }
  raw.df_size = 3;
  raw.location = 2;
  raw.position_a = 12;
  raw.decay = 20000;
  raw.pre_delay = 120;
  if (r4k_vss4_setup_config(&context, &raw, &b) != 0) {
    fputs("VSS4 live: the setup refused the second preset\n", stderr);
    return EXIT_FAILURE;
  }
  r4k_context fast;
  if (r4k_context_init(&fast, 96000) != 0) {
    fputs("VSS4 live: the context refused 96 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  static r4k_vss4_config double_rate;
  if (r4k_vss4_setup_config(&fast, &raw, &double_rate) != 0) {
    fputs("VSS4 live: the setup refused 96 kHz\n", stderr);
    return EXIT_FAILURE;
  }
  if (!check_position_bounds() || !check_staging(&a, &b) || !check_rate_guard(&a, &double_rate) ||
      !check_boundary(&a, &b)) {
    return EXIT_FAILURE;
  }
  puts("VSS4 live: a same-rate config stages on the aperture boundary without a reset");
  return EXIT_SUCCESS;
}
