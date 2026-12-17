/* A recorded Reverb 4 factory preset through the host: the setup and state
 * guards, the four audio entry points against the preset's aperture, a copied
 * state that keeps its own memory, and a config switched mid-stream.
 */
#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_reverb4.h"
#include "r4k_reverb4_internal.h"
#include "r4k_reverb4_setup.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

R4K_CHECK_F32(reverb4)

/* The fixture keeps the fourteen preset words in the firmware's parameter
 * order, which is the setup raw's order, so the public path starts here. */
static void setup_from_words(const uint16_t words[R4K_REVERB4_PRESET_WORDS],
                             r4k_reverb4_setup_raw *raw) {
  raw->decay = (int16_t)words[0];
  raw->pre_delay = (int16_t)words[1];
  raw->diffuse = (int16_t)words[2];
  raw->lo_color = (int16_t)words[3];
  raw->hi_color = (int16_t)words[4];
  raw->hi_factor = (int16_t)words[5];
  raw->tweak = (int16_t)words[6];
  raw->mod_type = (int16_t)words[7];
  raw->mod_rate = (int16_t)words[8];
  raw->mod_depth = (int16_t)words[9];
  raw->early_level = (int16_t)words[10];
  raw->reverb_level = (int16_t)words[11];
  raw->dry_level = -100;
  raw->reverb_type = (int16_t)words[13];
}

/* A copied state owns its delay memory, so rendering the copy leaves the
 * source, including its arena and its applied config, byte for byte. */
static bool copy_test(const r4k_reverb4_config *config) {
  static r4k_reverb4_state source;
  static r4k_reverb4_state copy;
  static r4k_reverb4_state snapshot;
  r4k_reverb4_state_init(&source, config);
  copy = source;
  snapshot = source;
  int32_t input[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  int32_t output[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  for (unsigned i = 0; i < R4K_CHANNELS * R4K_CHUNK_FRAMES; ++i) {
    input[i] = r4k_s24(0x100000u + 0x1234u * i);
  }
  r4k_reverb4_process_interleaved(&copy, config, input, output, R4K_CHUNK_FRAMES);
  if (memcmp(&snapshot, &source, sizeof source) != 0) {
    fputs("Reverb4 copy wrote through the source state\n", stderr);
    return false;
  }
  return true;
}

static bool guards(void) {
  r4k_context context;
  r4k_reverb4_setup_raw raw = {0};
  r4k_reverb4_config config = {0};
  static r4k_reverb4_state state;
  state = (r4k_reverb4_state){0};
  return r4k_context_init(&context, 32000) == -1 &&
         r4k_reverb4_setup_config(&context, &raw, &config) == -1 &&
         r4k_context_init(&context, 44101) == -1 &&
         r4k_reverb4_setup_config(&context, &raw, &config) == -1 &&
         r4k_reverb4_setup_config(NULL, &raw, &config) == -1 &&
         r4k_reverb4_setup_config(&context, NULL, &config) == -1 &&
         r4k_reverb4_setup_config(&context, &raw, NULL) == -1 &&
         r4k_context_init(&context, 44100) == 0 &&
         r4k_reverb4_setup_config(&context, &raw, &config) == 0 &&
         (r4k_reverb4_state_init(NULL, &config), true) &&
         (r4k_reverb4_state_init(&state, NULL), true);
}

static void render_block(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                         const int32_t in[R4K_CHANNELS * R4K_CHUNK_FRAMES],
                         int32_t out[R4K_CHANNELS * R4K_CHUNK_FRAMES]) {
  r4k_reverb4_process_interleaved(state, config, in, out, R4K_CHUNK_FRAMES);
}

/* A same-rate knob turn takes effect on the eight-frame boundary without
 * starting the tail over: switching through the public process call must match
 * applying the config to the same state by hand, and must differ from leaving
 * the old config in place. The ringing tail has to survive the change. */
static bool live_test(unsigned hz) {
  static r4k_reverb4_state switched;
  static r4k_reverb4_state applied;
  static r4k_reverb4_state held;
  enum { BEFORE = 256, AFTER = 64 };
  r4k_context context;
  r4k_reverb4_setup_raw raw_a = {
      .decay = 120, .pre_delay = 12, .early_level = 0, .reverb_level = 0, .reverb_type = 1};
  r4k_reverb4_setup_raw raw_b = {
      .decay = 40, .pre_delay = 40, .early_level = -12, .reverb_level = -6, .reverb_type = 7};
  r4k_reverb4_config config_a;
  r4k_reverb4_config config_b;
  if (r4k_context_init(&context, hz) != 0 ||
      r4k_reverb4_setup_config(&context, &raw_a, &config_a) != 0 ||
      r4k_reverb4_setup_config(&context, &raw_b, &config_b) != 0) {
    return false;
  }
  r4k_reverb4_state_init(&switched, &config_a);
  r4k_reverb4_state_init(&applied, &config_a);
  r4k_reverb4_state_init(&held, &config_a);
  int32_t input[R4K_CHANNELS * R4K_CHUNK_FRAMES] = {0};
  int32_t out_switched[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  int32_t out_applied[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  int32_t out_held[R4K_CHANNELS * R4K_CHUNK_FRAMES];
  for (unsigned block = 0; block < BEFORE; ++block) {
    input[0] = block == 0 ? 0x100000 : 0;
    input[1] = block == 0 ? 0x100000 : 0;
    render_block(&switched, &config_a, input, out_switched);
    render_block(&applied, &config_a, input, out_applied);
    render_block(&held, &config_a, input, out_held);
    if (memcmp(out_switched, out_held, sizeof out_switched) != 0) {
      fputs("Reverb4 live test: states with one config diverged\n", stderr);
      return false;
    }
  }
  /* applied gets config B by hand at the same boundary the public path uses. */
  r4k_reverb4_config_apply(&applied, &config_b);
  bool tail = false;
  bool differs = false;
  for (unsigned block = 0; block < AFTER; ++block) {
    input[0] = 0;
    input[1] = 0;
    render_block(&switched, &config_b, input, out_switched);
    render_block(&applied, &config_b, input, out_applied);
    render_block(&held, &config_a, input, out_held);
    if (memcmp(out_switched, out_applied, sizeof out_switched) != 0) {
      fprintf(stderr, "Reverb4 live test: public switch differs from apply at block %u\n", block);
      return false;
    }
    if (memcmp(out_switched, out_held, sizeof out_switched) != 0) {
      differs = true;
    }
    for (unsigned i = 0; i < R4K_CHANNELS * R4K_CHUNK_FRAMES; ++i) {
      tail = tail || out_switched[i] != 0;
    }
  }
  unsigned tail_words = 0;
  for (unsigned i = 0; i < R4K_REVERB4_ARENA_WORDS; ++i) {
    tail_words += switched.tank.delay[i] != 0;
  }
  if (!differs || !tail || tail_words == 0) {
    fputs("Reverb4 live test: config was ignored or the tail was reset\n", stderr);
    return false;
  }
  if (memcmp(&switched.applied, &config_b, sizeof config_b) != 0 ||
      memcmp(&held.applied, &config_a, sizeof config_a) != 0) {
    fputs("Reverb4 live test: state did not record the applied config\n", stderr);
    return false;
  }
  return true;
}

static bool check(FILE *file, uint32_t *hz) {
  uint8_t values[R4K_REVERB4_PRESET_WORDS * 2];
  bool stress;
  if (!r4k_fixture_header(file, R4K_REVERB4_PRESET_MAGIC) ||
      !r4k_preset_read_rate(file, hz, &stress) ||
      fread(values, 1, sizeof(values), file) != sizeof(values)) {
    return false;
  }
  uint16_t words[R4K_REVERB4_PRESET_WORDS];
  for (size_t i = 0; i < R4K_REVERB4_PRESET_WORDS; ++i) {
    words[i] = (uint16_t)((uint16_t)values[2 * i] << 8 | values[2 * i + 1]);
  }
  r4k_reverb4_setup_raw raw;
  setup_from_words(words, &raw);
  r4k_context context;
  r4k_reverb4_config config;
  static r4k_reverb4_state host;
  if (r4k_context_init(&context, *hz) != 0 ||
      r4k_reverb4_setup_config(&context, &raw, &config) != 0 || !copy_test(&config)) {
    return false;
  }
  r4k_reverb4_state_init(&host, &config);
  for (size_t block = 0; block < R4K_PRESET_BLOCKS; ++block) {
    r4k_reverb4_signal input = {0};
    r4k_reverb4_signal expected = {0};
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        input.sample[channel][frame] = r4k_s24(
            r4k_preset_input_word((uint32_t)(block * R4K_CHUNK_FRAMES + frame), channel, stress));
      }
    }
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        uint32_t word;
        if (!r4k_preset_read_word(file, &word)) {
          fputs("incomplete Reverb4 preset audio\n", stderr);
          return false;
        }
        expected.sample[channel][frame] = r4k_s24(word);
      }
    }
    if (!check_f32_chunk(&host, &config, block, r4k_test_planar(input.sample[0], input.sample[1]),
                         r4k_test_planar(expected.sample[0], expected.sample[1]))) {
      return false;
    }
  }
  return r4k_fixture_end(file);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s preset.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  if (!guards()) {
    fputs("Reverb4 host setup guard failed\n", stderr);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return EXIT_FAILURE;
  }
  uint32_t hz = 0;
  const bool ok = check(file, &hz);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: Reverb4 preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  if (!live_test(hz)) {
    fprintf(stderr, "%s: Reverb4 live update failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 32,768 stereo aperture frames, host stream and live update match (%" PRIu32 " Hz)\n",
         argv[1], hz);
  return EXIT_SUCCESS;
}
