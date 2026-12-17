/* Live config changes: a same-rate config passed to a running state must keep
 * the delay rings running and leave the tail in place. The words the reference
 * writes into DSP memory land on an eight-frame boundary; the words it sends
 * through the DSP command buffer land on the second half of that aperture, and
 * the envelope head one half aperture later. A copied config and an
 * independently built one must produce the same output; a config from another
 * rate is ignored.
 */
#include "r4k_nonlin2.h"
#include "r4k_nonlin2_setup.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { BLOCKS = 320, SWITCH = 64 };

static const r4k_nonlin2_setup_raw k_raw_a = {
    .attack = 0,
    .hold = 90,
    .release = 91,
    .pre_delay = 0,
    .style = 0,
    .diffuse = 100,
    .width = 100,
    .lo_cut = 0,
    .hi_cut = 184,
    .twist_type = 7,
    .twist_ratio = 0,
    .wet_level = 0,
};

static const r4k_nonlin2_setup_raw k_raw_b = {
    .attack = 20,
    .hold = 60,
    .release = 40,
    .pre_delay = 0,
    .style = 0,
    .diffuse = 50,
    .width = 50,
    .lo_cut = 20,
    .hi_cut = 200,
    .twist_type = 7,
    .twist_ratio = 50,
    .wet_level = -6,
};

static r4k_nonlin2_state diff_state;
static r4k_nonlin2_state old_state;
static r4k_nonlin2_state copy_state;
static r4k_nonlin2_state inplace_state;
static r4k_nonlin2_state wet_state;
static r4k_nonlin2_state wet_old_state;
static r4k_nonlin2_state rate_state;
static r4k_nonlin2_state rate_reference;
static r4k_nonlin2_config config_a;
static r4k_nonlin2_config config_b;
static r4k_nonlin2_config config_wet;
static r4k_nonlin2_config config_copy;
static r4k_nonlin2_config config_inplace;
static r4k_nonlin2_config config_44;
static int32_t audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
static int32_t old_audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
static int32_t wet_audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
static int32_t wet_old_audio[BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];

static uint32_t random_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

/* Noise up to and past a config switch, so the switched block carries signal. */
static void noise(uint32_t *seed, unsigned blocks,
                  int32_t signal[][R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  for (unsigned block = 0; block < blocks; ++block) {
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      signal[block][i] = (((int32_t)(random_word(seed) & 0xffffffu) ^ 0x800000) - 0x800000) / 32;
    }
  }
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
    input[R4K_CHANNELS + 1] = -0x400000;
    return;
  }
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
    input[i] = ((int32_t)(random_word(seed) & 0xffffffu) ^ 0x800000) - 0x800000;
    input[i] /= 32;
  }
}

static void run(r4k_nonlin2_state *state, const r4k_nonlin2_config *config, int32_t *out,
                const int32_t *in) {
  r4k_nonlin2_process_interleaved(state, config, in, out, R4K_CHUNK_FRAMES);
}

static bool equal(const int32_t *a, const int32_t *b) {
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
    if (a[i] != b[i]) {
      return false;
    }
  }
  return true;
}

/* The width edit changes the allpass tail words, which the reference stages on
 * the second half of the edit aperture: the first four output frames of the
 * aperture that follows still use the old words, the last four use the new
 * ones. */
static bool width_stages(const r4k_context *context) {
  enum { STAGE_BLOCKS = SWITCH + 8 };
  static r4k_nonlin2_state staged_state;
  static r4k_nonlin2_state reference_state;
  static int32_t input[STAGE_BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
  static int32_t staged[STAGE_BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
  static int32_t reference[STAGE_BLOCKS][R4K_CHUNK_FRAMES * R4K_CHANNELS];
  r4k_nonlin2_setup_raw raw = k_raw_a;
  raw.width = 50;
  r4k_nonlin2_config config_width;
  if (r4k_nonlin2_setup_config(context, &raw, &config_width) != 0) {
    return false;
  }
  r4k_nonlin2_state_init(&staged_state, &config_a);
  r4k_nonlin2_state_init(&reference_state, &config_a);
  uint32_t seed = 0x12345678;
  noise(&seed, STAGE_BLOCKS, input);
  for (unsigned block = 0; block < STAGE_BLOCKS; ++block) {
    run(&staged_state, block < SWITCH ? &config_a : &config_width, staged[block], input[block]);
    run(&reference_state, &config_a, reference[block], input[block]);
    if (block <= SWITCH && !equal(staged[block], reference[block])) {
      fprintf(stderr, "width: the staged words reached block %u early\n", block);
      return false;
    }
  }
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES; ++i) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned at = R4K_CHANNELS * i + channel;
      const bool same = staged[SWITCH + 1][at] == reference[SWITCH + 1][at];
      if (same != (i < R4K_CHUNK_FRAMES / 2)) {
        fprintf(stderr, "width: frame %u of the edit aperture crossed the half boundary\n", i);
        return false;
      }
    }
  }
  return true;
}

/* The envelope head is the second transfer of the envelope node, so it lands one
 * half aperture after the first: the rise and fall words take the new values on
 * the edit aperture and the head on the next one. */
static bool envelope_stages(const r4k_context *context) {
  static r4k_nonlin2_state state;
  r4k_nonlin2_setup_raw raw = k_raw_a;
  raw.width = 50;
  raw.diffuse = 50;
  raw.twist_ratio = 50;
  r4k_nonlin2_config config;
  if (r4k_nonlin2_setup_config(context, &raw, &config) != 0) {
    return false;
  }
  r4k_nonlin2_state_init(&state, &config_a);
  const int32_t in[R4K_CHANNELS] = {0, 0};
  int32_t out[R4K_CHANNELS];
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    r4k_nonlin2_process_frame(&state, &config_a, in, out);
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    r4k_nonlin2_process_frame(&state, &config, in, out);
  }
  if (state.coef[R4K_NONLIN2_DIFFUSER] != config.coef[R4K_NONLIN2_DIFFUSER] ||
      state.coef[R4K_NONLIN2_LATE_FILTER + 16] != config.coef[R4K_NONLIN2_LATE_FILTER + 16] ||
      state.coef[R4K_NONLIN2_ENVELOPE_RATES] != config_a.coef[R4K_NONLIN2_ENVELOPE_RATES] ||
      state.staged_epoch != 2) {
    fputs("envelope: the first half aperture took the wrong words\n", stderr);
    return false;
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    r4k_nonlin2_process_frame(&state, &config, in, out);
  }
  if (state.coef[R4K_NONLIN2_ENVELOPE_RATES] != config.coef[R4K_NONLIN2_ENVELOPE_RATES] ||
      state.coef[R4K_NONLIN2_ENVELOPE_RATES + 1] != config.coef[R4K_NONLIN2_ENVELOPE_RATES + 1] ||
      state.staged_epoch != 0) {
    fputs("envelope: the second half aperture missed the head\n", stderr);
    return false;
  }
  return true;
}

static bool rate_mismatch(void) {
  r4k_context context;
  if (r4k_context_init(&context, 44100) != 0 ||
      r4k_nonlin2_setup_config(&context, &k_raw_b, &config_44) != 0) {
    return false;
  }
  r4k_nonlin2_state_init(&rate_state, &config_a);
  r4k_nonlin2_state_init(&rate_reference, &config_a);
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

int main(void) {
  r4k_context context;
  if (r4k_context_init(&context, 48000) != 0) {
    return EXIT_FAILURE;
  }
  r4k_nonlin2_setup_raw wet_raw = k_raw_a;
  wet_raw.wet_level = -6;
  if (r4k_nonlin2_setup_config(&context, &k_raw_a, &config_a) != 0 ||
      r4k_nonlin2_setup_config(&context, &k_raw_b, &config_b) != 0 ||
      r4k_nonlin2_setup_config(&context, &wet_raw, &config_wet) != 0) {
    fputs("setup rejected a valid raw\n", stderr);
    return EXIT_FAILURE;
  }
  config_copy = config_a;
  config_inplace = config_a;
  r4k_nonlin2_state_init(&diff_state, &config_a);
  r4k_nonlin2_state_init(&old_state, &config_a);
  r4k_nonlin2_state_init(&copy_state, &config_a);
  r4k_nonlin2_state_init(&inplace_state, &config_a);
  r4k_nonlin2_state_init(&wet_state, &config_a);
  r4k_nonlin2_state_init(&wet_old_state, &config_a);

  uint32_t seed = 0x12345678;
  bool ok = true;
  for (unsigned block = 0; block < BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    make_input(block, &seed, input);

    const r4k_nonlin2_config *next = block < SWITCH ? &config_a : &config_b;
    if (block == SWITCH && r4k_nonlin2_setup_config(&context, &k_raw_b, &config_inplace) != 0) {
      fputs("in-place setup failed\n", stderr);
      return EXIT_FAILURE;
    }
    run(&diff_state, next, audio[block], input);
    run(&old_state, &config_a, old_audio[block], input);
    int32_t copy_audio[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    run(&copy_state, &config_copy, copy_audio, input);
    int32_t inplace_audio[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    run(&inplace_state, block < SWITCH ? &config_a : &config_inplace, inplace_audio, input);
    run(&wet_state, block < SWITCH ? &config_a : &config_wet, wet_audio[block], input);
    run(&wet_old_state, &config_a, wet_old_audio[block], input);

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
  bool wet_differ = false;
  int64_t tail = 0;
  int64_t wet_tail = 0;
  for (unsigned block = SWITCH + 1; block < BLOCKS; ++block) {
    if (!equal(audio[block], old_audio[block])) {
      differ = true;
    }
    if (!equal(wet_audio[block], wet_old_audio[block])) {
      wet_differ = true;
    }
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; ++i) {
      const int64_t sample = audio[block][i];
      tail += sample < 0 ? -sample : sample;
      const int64_t wet_sample = wet_audio[block][i];
      wet_tail += wet_sample < 0 ? -wet_sample : wet_sample;
    }
  }
  for (unsigned block = 0; block <= SWITCH; ++block) {
    if (!equal(wet_audio[block], wet_old_audio[block])) {
      fprintf(stderr, "block %u: the Wet change landed before the boundary\n", block);
      ok = false;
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
  if (!wet_differ) {
    fputs("the Wet change never reached the output\n", stderr);
    ok = false;
  }
  if (wet_tail == 0) {
    fputs("the Wet change cleared the tail\n", stderr);
    ok = false;
  }
  if (!rate_mismatch()) {
    fputs("a config from another rate reached a running state\n", stderr);
    ok = false;
  }
  if (ok && (!width_stages(&context) || !envelope_stages(&context))) {
    ok = false;
  }
  if (ok) {
    puts("NonLin2 live update: boundary, staged half apertures, value compare and tail hold");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
