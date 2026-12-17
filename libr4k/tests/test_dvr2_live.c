/* Live config changes: a same-rate config passed to a running state must land
 * on an eight frame boundary, rewrite only the words a knob moved and leave the
 * tail running. The reference states run the same input with the old config.
 */
#include "r4k_dvr2.h"
#include "r4k_dvr2_internal.h"
#include "r4k_dvr2_setup.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { BLOCKS = 160, SWITCH = 64, TAIL = 96 };

static const r4k_dvr2_setup_raw k_raw_a = {
    .pre_delay = 0,
    .decay = 20,
    .lo_decay = 10,
    .hi_decay = 40,
    .q_scale = 10,
    .hi_cut = 25,
    .input_trans = 1,
    .trim_lo = 1,
    .mod_depth = 100,
};

static const r4k_dvr2_setup_raw k_raw_b = {
    .pre_delay = 100,
    .decay = 45,
    .lo_decay = 18,
    .hi_decay = 60,
    .q_scale = 16,
    .hi_cut = 40,
    .mod_depth = 200,
};

static r4k_dvr2_state diff_state;
static r4k_dvr2_state old_state;
static r4k_dvr2_state copy_state;
static r4k_dvr2_state inplace_state;
static r4k_dvr2_config config_a;
static r4k_dvr2_config config_b;
static r4k_dvr2_config config_copy;
static r4k_dvr2_config config_inplace;
static int32_t audio[BLOCKS][2 * 8];
static int32_t old_audio[BLOCKS][2 * 8];

static uint32_t random_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

static void make_input(unsigned block, uint32_t *seed, int32_t input[2 * 8]) {
  for (unsigned i = 0; i < 2 * 8; ++i) {
    input[i] = 0;
  }
  if (block >= SWITCH) {
    return; /* silence after the switch so the tail is the only signal left */
  }
  if (block == 4) {
    input[0] = 0x400000;
    input[1] = -0x400000;
    return;
  }
  for (unsigned i = 0; i < 2 * 8; ++i) {
    input[i] = ((int32_t)(random_word(seed) & 0xffffffu) ^ 0x800000) - 0x800000;
    input[i] /= 32;
  }
}

static void run(r4k_dvr2_state *state, const r4k_dvr2_config *config, int32_t *out,
                const int32_t *in) {
  r4k_dvr2_process_interleaved(state, config, in, out, 8);
}

static bool equal(const int32_t *a, const int32_t *b) {
  for (unsigned i = 0; i < 2 * 8; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  return true;
}

static r4k_dvr2_state layout_state;
static r4k_dvr2_config config_high;

static r4k_dvr2_state rate_state;
static r4k_dvr2_state rate_reference;
static r4k_dvr2_config config_44;

static bool rate_mismatch(void) {
  r4k_context context;
  if (r4k_context_init(&context, 44100) != 0 ||
      r4k_dvr2_setup_config(&context, &k_raw_b, &config_44) != 0) {
    return false;
  }
  r4k_dvr2_state_init(&rate_state, &config_a);
  r4k_dvr2_state_init(&rate_reference, &config_a);
  for (unsigned block = 0; block < 32; ++block) {
    int32_t input[2 * 8];
    for (unsigned i = 0; i < 2 * 8; ++i) {
      input[i] = ((int32_t)((block * 37u + i * 11u) & 0xffffffu) ^ 0x800000) - 0x800000;
    }
    int32_t got[2 * 8];
    int32_t want[2 * 8];
    run(&rate_state, &config_44, got, input);
    run(&rate_reference, &config_a, want, input);
    if (!equal(got, want)) {
      return false;
    }
  }
  return true;
}

static bool layout_update(void) {
  r4k_dvr2_setup_raw high = k_raw_a;
  high.lo_res = 1;
  if (r4k_dvr2_setup_config(&(r4k_context){0}, &high, &config_high) == 0) {
    return false; /* the zero context must be rejected */
  }
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0 ||
      r4k_dvr2_setup_config(&context, &high, &config_high) != 0) {
    return false;
  }
  r4k_dvr2_state_init(&layout_state, &config_a);
  int32_t input[2 * 8] = {0};
  input[0] = 0x200000;
  int32_t output[2 * 8];
  run(&layout_state, &config_a, output, input);
  run(&layout_state, &config_high, output, input);
  if (r4k_dvr2_bank_read(&layout_state, 0, 0x0a) == 0) {
    return false;
  }
  high.legacy_mode = true;
  if (r4k_dvr2_setup_config(&context, &high, &config_high) != 0) {
    return false;
  }
  const int32_t filter = r4k_dvr2_bank_read(&layout_state, 1, 0x69);
  run(&layout_state, &config_high, output, input);
  if (!layout_state.applied.legacy_mode || r4k_dvr2_bank_read(&layout_state, 1, 0x69) != filter) {
    return false;
  }
  run(&layout_state, &config_a, output, input);
  return !layout_state.applied.legacy_mode;
}

static bool low_resolution_wrap(void) {
  r4k_context context;
  r4k_dvr2_setup_raw raw = k_raw_b;
  raw.lo_res = 1;
  if (r4k_context_init(&context, 88200) != 0 ||
      r4k_dvr2_setup_config(&context, &raw, &config_high) != 0) {
    return false;
  }
  r4k_dvr2_state_init(&layout_state, &config_high);
  /* Start four steps from the limit, so the last tank sample lands exactly on it. */
  const int32_t end = r4k_dvr2_bank_read(&layout_state, 1, 0xe8);
  const int32_t stride = r4k_dvr2_bank_read(&layout_state, 1, 0xe9);
  r4k_dvr2_bank_write(&layout_state, 1, 0xe6, end - 4);
  const int32_t input[2 * R4K_CHUNK_FRAMES] = {0};
  int32_t output[2 * R4K_CHUNK_FRAMES];
  run(&layout_state, &config_high, output, input);
  return r4k_dvr2_bank_read(&layout_state, 1, 0xe6) == end - stride;
}

int main(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    return EXIT_FAILURE;
  }
  if (r4k_dvr2_setup_config(&context, &k_raw_a, &config_a) != 0 ||
      r4k_dvr2_setup_config(&context, &k_raw_b, &config_b) != 0) {
    fputs("setup rejected a valid raw\n", stderr);
    return EXIT_FAILURE;
  }
  config_copy = config_a;
  config_inplace = config_a;
  r4k_dvr2_state_init(&diff_state, &config_a);
  r4k_dvr2_state_init(&old_state, &config_a);
  r4k_dvr2_state_init(&copy_state, &config_a);
  r4k_dvr2_state_init(&inplace_state, &config_a);

  uint32_t seed = 0x12345678;
  bool ok = true;
  for (unsigned block = 0; block < BLOCKS; ++block) {
    int32_t input[2 * 8];
    make_input(block, &seed, input);

    const r4k_dvr2_config *next = block < SWITCH ? &config_a : &config_b;
    if (block == SWITCH && r4k_dvr2_setup_config(&context, &k_raw_b, &config_inplace) != 0) {
      fputs("in-place setup failed\n", stderr);
      return EXIT_FAILURE;
    }
    run(&diff_state, next, audio[block], input);
    run(&old_state, &config_a, old_audio[block], input);
    int32_t copy_audio[2 * 8];
    run(&copy_state, &config_copy, copy_audio, input);
    int32_t inplace_audio[2 * 8];
    run(&inplace_state, block < SWITCH ? &config_a : &config_inplace, inplace_audio, input);

    if (!equal(copy_audio, old_audio[block])) {
      fprintf(stderr, "block %u: a copied config changed the output\n", block);
      ok = false;
    }
    if (!equal(inplace_audio, audio[block])) {
      fprintf(stderr, "block %u: an in-place config differs from a new config\n", block);
      ok = false;
    }
    if (block <= SWITCH && !equal(audio[block], old_audio[block])) {
      fprintf(stderr, "block %u: the new config changed the block before the boundary\n", block);
      ok = false;
    }
  }

  bool differ = false;
  int64_t tail = 0;
  for (unsigned block = SWITCH + 1; block < TAIL; ++block) {
    if (!equal(audio[block], old_audio[block])) {
      differ = true;
    }
  }
  for (unsigned block = SWITCH + 1; block < BLOCKS; ++block) {
    for (unsigned i = 0; i < 2 * 8; ++i) {
      const int64_t sample = audio[block][i];
      tail += sample < 0 ? -sample : sample;
    }
  }
  if (!differ) {
    fputs("the new config never reached the output\n", stderr);
    ok = false;
  }
  if (tail == 0) {
    fputs("the switch cleared the tail\n", stderr);
    ok = false;
  }
  if (!layout_update()) {
    fputs("the low resolution layout did not reach the running state\n", stderr);
    ok = false;
  }
  if (!rate_mismatch()) {
    fputs("a config from another rate reached a running state\n", stderr);
    ok = false;
  }
  if (!low_resolution_wrap()) {
    fputs("the low resolution tank pointer did not wrap at equality\n", stderr);
    ok = false;
  }
  if (ok) {
    puts("DVR2 live update: boundary, value compare and tail hold");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
