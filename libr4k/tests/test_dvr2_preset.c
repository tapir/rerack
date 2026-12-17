/* Factory preset replay for the DVR-2 host path. Each fixture carries a rate,
 * the stress flag and the 35 word WIZ payload, which this decodes into the
 * eleven knobs, translates into a config and runs through the block entry point
 * and the public float entry point against the firmware's recorded audio and
 * status words. */
#include "r4k_dsp_math.h"
#include "r4k_dvr2.h"
#include "r4k_dvr2_internal.h"
#include "r4k_dvr2_setup.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"

#include <stdlib.h>

R4K_CHECK_F32(dvr2)

static bool guards(void) {
  r4k_context context;
  r4k_dvr2_setup_raw raw = {0};
  r4k_dvr2_config config = {0};
  return r4k_context_init(&context, 44101) == -1 &&
         r4k_dvr2_setup_config(NULL, &raw, &config) == -1 &&
         r4k_dvr2_setup_config(&context, &raw, &config) == -1 &&
         r4k_dvr2_setup_config(&context, NULL, &config) == -1 &&
         r4k_dvr2_setup_config(&context, &raw, NULL) == -1;
}

static r4k_dvr2_setup_raw setup_from_preset(const r4k_dvr2_params *preset) {
  return (r4k_dvr2_setup_raw){
      .pre_delay = preset->word[14],
      .decay = preset->word[11],
      .lo_decay = preset->word[12],
      .hi_decay = preset->word[13],
      .q_scale = preset->word[32],
      .hi_cut = preset->word[31],
      .wet_level = (int16_t)preset->word[5],
      .input_trans = preset->word[33],
      .trim_lo = preset->word[34],
      .mod_depth = preset->word[15],
      .lo_res = preset->word[16],
      .legacy_mode = preset->word[0] == 0,
  };
}

static bool check(FILE *file, uint32_t *hz) {
  uint8_t values[R4K_DVR2_PAYLOAD_BYTES];
  uint32_t stress;
  if (!r4k_fixture_header(file, R4K_DVR2_PRESET_MAGIC) || !r4k_preset_read_word(file, hz) ||
      !r4k_rate_supported(*hz) || !r4k_preset_read_word(file, &stress) || stress > 1 ||
      fread(values, 1, sizeof(values), file) != sizeof(values)) {
    return false;
  }
  r4k_dvr2_params preset;
  r4k_dvr2_params_decode(&preset, values);
  const r4k_dvr2_setup_raw raw = setup_from_preset(&preset);
  r4k_context context;
  r4k_dvr2_config config;
  static r4k_dvr2_state reference;
  static r4k_dvr2_state host;
  if (r4k_context_init(&context, *hz) != 0 || r4k_dvr2_setup_config(&context, &raw, &config) != 0) {
    return false;
  }
  r4k_dvr2_state_init(&reference, &config);
  r4k_dvr2_state_init(&host, &config);
  for (size_t block = 0; block < R4K_PRESET_BLOCKS; ++block) {
    int32_t input[2 * R4K_CHUNK_FRAMES] = {0};
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < 2; ++channel) {
        input[2 * frame + channel] = r4k_s24(r4k_preset_input_word(
            (uint32_t)block * R4K_CHUNK_FRAMES + frame, channel, stress != 0));
      }
    }
    int32_t output[4 * R4K_CHUNK_FRAMES];
    r4k_dvr2_audio_block(&reference, input, output);
    for (size_t frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (size_t channel = 0; channel < 4; ++channel) {
        const size_t index = 4 * (block * R4K_CHUNK_FRAMES + frame) + channel;
        if (!r4k_fixture_check_word(
                file, "DVR2 preset audio", index,
                (uint32_t)output[channel * R4K_CHUNK_FRAMES + frame] & 0xffffffu, 0)) {
          return false;
        }
      }
    }
    if (!check_f32_chunk(&host, &config, block, r4k_test_interleaved(input),
                         r4k_test_planar(output, output + R4K_CHUNK_FRAMES))) {
      return false;
    }
  }
  static const unsigned refused[] = {32000, 64000};
  for (unsigned i = 0; i < 2; ++i) {
    r4k_context refused_context;
    r4k_dvr2_config refused_config;
    if (r4k_context_init(&refused_context, refused[i]) != -1 ||
        r4k_dvr2_setup_config(&refused_context, &raw, &refused_config) != -1) {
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
    fputs("DVR2 host setup guard failed\n", stderr);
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
    fprintf(stderr, "%s: DVR2 preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 32,768 audio and status frames and the host stream match (%" PRIu32 " Hz)\n", argv[1],
         hz);
  return EXIT_SUCCESS;
}
