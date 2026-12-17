#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_nonlin2.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_nonlin2_setup.h"
#include "r4k_preset_io.h"

#include <stdlib.h>
#include <string.h>

R4K_CHECK_F32(nonlin2)

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s preset.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return EXIT_FAILURE;
  }
  uint8_t values[R4K_NONLIN2_PAYLOAD_BYTES];
  uint32_t hz = 0;
  bool stress = false;
  static r4k_nonlin2_state state;
  static r4k_nonlin2_state host;
  r4k_context context;
  r4k_nonlin2_setup_raw raw;
  r4k_nonlin2_config config;
  bool ok = r4k_fixture_header(file, R4K_NONLIN2_PRESET_MAGIC) &&
            r4k_preset_read_rate(file, &hz, &stress) &&
            fread(values, 1, sizeof(values), file) == sizeof(values);
  if (ok) {
    r4k_nonlin2_preset preset;
    r4k_nonlin2_params_decode(&preset, values);
    r4k_nonlin2_params_raw(&preset, &raw);
    ok = r4k_context_init(&context, hz) == 0 &&
         r4k_nonlin2_setup_config(&context, &raw, &config) == 0;
    if (ok) {
      r4k_nonlin2_state_init(&state, &config);
      r4k_nonlin2_state_init(&host, &config);
    }
  }
  for (size_t block = 0; ok && block < R4K_PRESET_BLOCKS; ++block) {
    int32_t words[R4K_CHUNK_FRAMES * R4K_CHANNELS] = {0};
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        words[R4K_CHANNELS * frame + channel] = r4k_s24(
            r4k_preset_input_word((uint32_t)(block * R4K_CHUNK_FRAMES + frame), channel, stress));
      }
    }
    int32_t output[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    r4k_nonlin2_process_interleaved(&state, &config, words, output, R4K_CHUNK_FRAMES);
    int32_t expected[R4K_CHANNELS][R4K_CHUNK_FRAMES];
    for (unsigned frame = 0; ok && frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; ok && channel < R4K_CHANNELS; ++channel) {
        const int32_t word = output[R4K_CHANNELS * frame + channel];
        expected[channel][frame] = word;
        const size_t index = 2 * (block * R4K_CHUNK_FRAMES + frame) + channel;
        ok = r4k_fixture_check_word(file, "NonLin2 preset audio", index, (uint32_t)word & 0xffffffu,
                                    0);
      }
    }
    ok = ok && check_f32_chunk(&host, &config, block, r4k_test_interleaved(words),
                               r4k_test_planar(expected[0], expected[1]));
  }
  ok = ok && r4k_fixture_end(file);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: NonLin2 preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 32,768 stereo host frames match (%" PRIu32 " Hz)\n", argv[1], hz);
  return EXIT_SUCCESS;
}
