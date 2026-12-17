/* Live config changes: a same-rate config passed to a running state must land
 * on an eight frame boundary, rewrite only the words a knob moved and leave the
 * tail running. The reference states run the same input with the old config.
 */
#include "r4k_vss3.h"
#include "r4k_vss3_internal.h"
#include "r4k_vss3_setup.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCKS = 160, SWITCH = 64 };

static const r4k_vss3_setup_raw k_raw_a = {
    .decay = 123,
    .rev_delay = 0,
    .lo_cut = 76,
    .lo_damp = 0,
    .hi_cut = 167,
    .hi_soften = 0,
    .lo_decay = 100,
    .lo_mid_decay = 101,
    .hi_mid_decay = 103,
    .hi_decay = 70,
    .lo_xover = 56,
    .mid_xover = 95,
    .hi_xover = 145,
    .diffuse = -12,
    .space_mod_type = 0,
    .space_mod_depth = 0,
    .space_mod_rate = 0,
    .space_mod_width = 0,
    .mod_type = 1,
    .mod_rate = -21,
    .mod_width = 7,
    .hi_color = -1,
    .early_level = 0,
    .reverb_level = 0,
    .early_balance = 0,
    .balance = -8,
    .early_type = 49,
    .pre_delay = 0,
    .reverb_type = 3,
    .early_size = 1,
    .early_position = 3,
    .width = 3,
};

static const r4k_vss3_setup_raw k_raw_b = {
    .decay = 200,
    .rev_delay = 20,
    .lo_cut = 30,
    .lo_damp = -6,
    .hi_cut = 200,
    .hi_soften = 20,
    .lo_decay = 140,
    .lo_mid_decay = 80,
    .hi_mid_decay = 120,
    .hi_decay = 150,
    .lo_xover = 100,
    .mid_xover = 160,
    .hi_xover = 210,
    .diffuse = 25,
    .space_mod_type = 4,
    .space_mod_depth = 30,
    .space_mod_rate = 40,
    .space_mod_width = 50,
    .mod_type = 5,
    .mod_rate = 30,
    .mod_width = 120,
    .hi_color = 20,
    .early_level = -100,
    .reverb_level = 0,
    .early_balance = -20,
    .balance = 10,
    .early_type = 31,
    .pre_delay = 10,
    .reverb_type = 1,
    .early_size = 2,
    .early_position = 5,
    .width = 4,
};

static r4k_vss3_state diff_state;
static r4k_vss3_state old_state;
static r4k_vss3_state copy_state;
static r4k_vss3_state inplace_state;
static r4k_vss3_state aperture_state;
static r4k_vss3_config config_a;
static r4k_vss3_config config_b;
static r4k_vss3_config config_copy;
static r4k_vss3_config config_inplace;
static int32_t audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
static int32_t old_audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];

static uint32_t random_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

static void make_input(unsigned block, uint32_t *seed,
                       int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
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
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
    input[i] = ((int32_t)(random_word(seed) & 0xffffffu) ^ 0x800000) - 0x800000;
    input[i] /= 32;
  }
}

static void run(r4k_vss3_state *state, const r4k_vss3_config *config, int32_t *out,
                const int32_t *in) {
  r4k_vss3_process_interleaved(state, config, in, out, R4K_CHUNK_FRAMES);
}

static bool equal(const int32_t *a, const int32_t *b) {
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  return true;
}

/* The host stream is the aperture the twin reads at the block boundary, so the
 * state hands out the block before the one it just rendered. */
static bool latency_holds(const int32_t *host, const int32_t *input, unsigned block,
                          const r4k_vss3_config *config) {
  int32_t aperture[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES];
  r4k_vss3_aperture_read(&aperture_state, aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      if (host[R4K_CHANNELS * frame + channel] != aperture[channel * R4K_CHUNK_FRAMES + frame]) {
        fprintf(stderr, "block %u: the host stream is not the previous aperture\n", block);
        return false;
      }
    }
  }
  r4k_vss3_audio_block(&aperture_state, config, true, input);
  return true;
}

/* Out-of-range knobs clamp to the same config as the values they clamp to. */
static bool clamp_windows(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    return false;
  }
  const r4k_vss3_setup_raw wild = {
      .decay = 100000,
      .rev_delay = -5,
      .lo_cut = 999,
      .lo_damp = -1000,
      .hi_cut = -1,
      .hi_soften = 999,
      .lo_decay = 0,
      .lo_mid_decay = -1,
      .hi_mid_decay = 300,
      .hi_decay = 100000,
      .lo_xover = -1,
      .mid_xover = 999,
      .hi_xover = 100000,
      .diffuse = -999,
      .space_mod_type = 99,
      .space_mod_depth = 999,
      .space_mod_rate = -999,
      .space_mod_width = 999,
      .mod_type = 99,
      .mod_rate = 999,
      .mod_width = 999,
      .hi_color = 999,
      .early_level = 50,
      .reverb_level = 50,
      .early_balance = 999,
      .balance = -999,
      .early_type = 9999,
      .pre_delay = 999,
      .reverb_type = 9,
      .early_size = 9,
      .early_position = 9,
      .width = 9,
  };
  const r4k_vss3_setup_raw held = {
      .decay = 290,
      .rev_delay = 0,
      .lo_cut = 80,
      .lo_damp = -36,
      .hi_cut = 0,
      .hi_soften = 50,
      .lo_decay = 1,
      .lo_mid_decay = 1,
      .hi_mid_decay = 250,
      .hi_decay = 250,
      .lo_xover = 0,
      .mid_xover = 255,
      .hi_xover = 255,
      .diffuse = -50,
      .space_mod_type = 8,
      .space_mod_depth = 50,
      .space_mod_rate = -100,
      .space_mod_width = 100,
      .mod_type = 6,
      .mod_rate = 100,
      .mod_width = 200,
      .hi_color = 40,
      .early_level = 0,
      .reverb_level = 0,
      .early_balance = 127,
      .balance = -127,
      .early_type = 53,
      .pre_delay = 100,
      .reverb_type = 5,
      .early_size = 2,
      .early_position = 1,
      .width = 3,
  };
  r4k_vss3_config clamped;
  r4k_vss3_config expected;
  if (r4k_vss3_setup_config(&context, &wild, &clamped) != 0 ||
      r4k_vss3_setup_config(&context, &held, &expected) != 0) {
    return false;
  }
  r4k_context narrow;
  r4k_vss3_config rejected;
  if (r4k_context_init(&narrow, 32000) != -1 ||
      r4k_vss3_setup_config(&narrow, &held, &rejected) != -1) {
    return false;
  }
  return memcmp(&clamped, &expected, sizeof(clamped)) == 0;
}

static r4k_vss3_state rate_state;
static r4k_vss3_state rate_reference;
static r4k_vss3_config config_44;

static bool rate_mismatch(void) {
  r4k_context context;
  if (r4k_context_init(&context, 44100) != 0 ||
      r4k_vss3_setup_config(&context, &k_raw_b, &config_44) != 0) {
    return false;
  }
  r4k_vss3_state_init(&rate_state, &config_a);
  r4k_vss3_state_init(&rate_reference, &config_a);
  for (unsigned block = 0; block < 32; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      input[i] = ((int32_t)((block * 37u + i * 11u) & 0xffffffu) ^ 0x800000) - 0x800000;
    }
    int32_t got[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t want[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    run(&rate_state, &config_44, got, input);
    run(&rate_reference, &config_a, want, input);
    if (!equal(got, want)) {
      return false;
    }
  }
  return true;
}

static r4k_vss3_state null_state;
static r4k_vss3_state null_reference;

/* A NULL config holds the applied one, so the tank keeps running. */
static bool null_config(void) {
  r4k_vss3_state_init(&null_state, &config_a);
  r4k_vss3_state_init(&null_reference, &config_a);
  for (unsigned block = 0; block < 32; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      input[i] = ((int32_t)((block * 37u + i * 11u) & 0xffffffu) ^ 0x800000) - 0x800000;
    }
    int32_t got[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t want[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    run(&null_state, NULL, got, input);
    run(&null_reference, &config_a, want, input);
    if (!equal(got, want)) {
      return false;
    }
  }
  return true;
}

int main(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    return EXIT_FAILURE;
  }
  if (r4k_vss3_setup_config(&context, &k_raw_a, &config_a) != 0 ||
      r4k_vss3_setup_config(&context, &k_raw_b, &config_b) != 0) {
    fputs("setup rejected a valid raw\n", stderr);
    return EXIT_FAILURE;
  }
  config_copy = config_a;
  config_inplace = config_a;
  r4k_vss3_state_init(&diff_state, &config_a);
  r4k_vss3_state_init(&old_state, &config_a);
  r4k_vss3_state_init(&copy_state, &config_a);
  r4k_vss3_state_init(&inplace_state, &config_a);
  r4k_vss3_state_init(&aperture_state, &config_a);

  uint32_t seed = 0x12345678;
  bool ok = true;
  for (unsigned block = 0; block < BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    make_input(block, &seed, input);

    const r4k_vss3_config *next = block < SWITCH ? &config_a : &config_b;
    if (block == SWITCH && r4k_vss3_setup_config(&context, &k_raw_b, &config_inplace) != 0) {
      fputs("in-place setup failed\n", stderr);
      return EXIT_FAILURE;
    }
    run(&diff_state, next, audio[block], input);
    run(&old_state, &config_a, old_audio[block], input);
    int32_t copy_audio[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    run(&copy_state, &config_copy, copy_audio, input);
    int32_t inplace_audio[R4K_CHUNK_FRAMES * R4K_CHANNELS];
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
    if (!latency_holds(audio[block], input, block, next)) {
      ok = false;
    }
  }

  bool differ = false;
  int64_t tail = 0;
  for (unsigned block = SWITCH + 1; block < BLOCKS; ++block) {
    if (!equal(audio[block], old_audio[block])) {
      differ = true;
    }
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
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
  if (!clamp_windows()) {
    fputs("out-of-range knobs did not clamp to the descriptor windows\n", stderr);
    ok = false;
  }
  if (!rate_mismatch()) {
    fputs("a config from another rate reached a running state\n", stderr);
    ok = false;
  }
  if (!null_config()) {
    fputs("a NULL config did not hold the applied one\n", stderr);
    ok = false;
  }
  if (ok) {
    puts("VSS3 live update: boundary, value compare, latency and tail hold");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
