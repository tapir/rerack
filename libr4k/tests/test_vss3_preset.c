#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss3.h"
#include "r4k_vss3_internal.h"
#include "r4k_vss3_setup.h"

#include <inttypes.h>
#include <string.h>

R4K_CHECK_F32(vss3)

static bool guards(void) {
  r4k_context context;
  r4k_vss3_setup_raw raw = {0};
  r4k_vss3_config config;
  return r4k_context_init(&context, 44101) == -1 &&
         r4k_vss3_setup_config(NULL, &raw, &config) == -1 &&
         r4k_vss3_setup_config(&context, &raw, &config) == -1 &&
         r4k_vss3_setup_config(&context, NULL, &config) == -1 &&
         r4k_vss3_setup_config(&context, &raw, NULL) == -1;
}

/* The value block's knobs back into the setup's fields. */
static r4k_vss3_setup_raw setup_from_preset(const r4k_vss3_params *preset) {
  return (r4k_vss3_setup_raw){
      .decay = preset->word[0x08 / 2],
      .rev_delay = preset->word[0x0a / 2],
      .lo_cut = preset->word[0x0c / 2],
      .lo_damp = preset->word[0x0e / 2],
      .hi_cut = preset->word[0x10 / 2],
      .hi_soften = preset->word[0x12 / 2],
      .lo_decay = preset->word[0x14 / 2],
      .lo_mid_decay = preset->word[0x16 / 2],
      .hi_mid_decay = preset->word[0x18 / 2],
      .hi_decay = preset->word[0x1a / 2],
      .lo_xover = preset->word[0x1c / 2],
      .mid_xover = preset->word[0x1e / 2],
      .hi_xover = preset->word[0x20 / 2],
      .diffuse = preset->word[0x22 / 2],
      .space_mod_type = preset->word[0x26 / 2],
      .space_mod_depth = preset->word[0x28 / 2],
      .space_mod_rate = preset->word[0x2a / 2],
      .space_mod_width = preset->word[0x2c / 2],
      .mod_type = preset->word[0x2e / 2],
      .mod_rate = preset->word[0x30 / 2],
      .mod_width = preset->word[0x32 / 2],
      .hi_color = preset->word[0x34 / 2],
      .early_level = preset->word[0x36 / 2],
      .reverb_level = preset->word[0x38 / 2],
      .early_balance = preset->word[0x3a / 2],
      .balance = preset->word[0x3c / 2],
      .early_type = preset->word[0x3e / 2],
      .pre_delay = preset->word[0x40 / 2],
      .reverb_type = preset->word[0x42 / 2],
      .early_size = preset->word[0x48 / 2],
      .early_position = preset->word[0x62 / 2],
      .width = preset->word[0x64 / 2],
  };
}

/* A state a host copied must render into its own delay memory, not the memory of
 * the state it was copied from. */
static bool check_copy(const r4k_vss3_state *source, const r4k_vss3_config *config) {
  static r4k_vss3_state duplicate;
  static int32_t x_snapshot[R4K_VSS3_DELAY_WORDS];
  static int32_t y_snapshot[R4K_VSS3_DELAY_WORDS];
  memcpy(&duplicate, source, sizeof(duplicate));
  memcpy(x_snapshot, source->delay[0], sizeof(x_snapshot));
  memcpy(y_snapshot, source->delay[1], sizeof(y_snapshot));
  for (unsigned block = 0; block < 32; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    int32_t output[R4K_CHUNK_FRAMES * R4K_CHANNELS];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        input[R4K_CHANNELS * frame + channel] =
            r4k_s24(r4k_preset_input_word(block * R4K_CHUNK_FRAMES + frame, channel, true));
      }
    }
    r4k_vss3_process_interleaved(&duplicate, config, input, output, R4K_CHUNK_FRAMES);
  }
  if (memcmp(x_snapshot, source->delay[0], sizeof(x_snapshot)) != 0 ||
      memcmp(y_snapshot, source->delay[1], sizeof(y_snapshot)) != 0) {
    fputs("a copied state rendered into its source's delay memory\n", stderr);
    return false;
  }
  /* The copy must have used its own delay memory for the check above to mean
   * anything. */
  return memcmp(x_snapshot, duplicate.delay[0], sizeof(x_snapshot)) != 0 ||
         memcmp(y_snapshot, duplicate.delay[1], sizeof(y_snapshot)) != 0;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s preset.u24be\n", argv[0]);
    return 2;
  }
  if (!guards()) {
    fputs("VSS3 host setup guard failed\n", stderr);
    return 1;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return 2;
  }
  uint8_t values[R4K_VSS3_VALUE_BYTES];
  uint32_t hz = 0;
  uint32_t stress = 0;
  if (!r4k_fixture_header(file, R4K_VSS3_PRESET_MAGIC) || !r4k_preset_read_word(file, &hz) ||
      !r4k_preset_read_word(file, &stress) || stress > 1 ||
      fread(values, 1, sizeof(values), file) != sizeof(values)) {
    fprintf(stderr, "%s: malformed preset capture\n", argv[1]);
    fclose(file);
    return 1;
  }
  r4k_vss3_params preset;
  r4k_vss3_params_decode(&preset, values);
  const r4k_vss3_setup_raw raw = setup_from_preset(&preset);
  r4k_context context;
  r4k_vss3_config config;
  static r4k_vss3_state state;
  static r4k_vss3_state host;
  if (r4k_context_init(&context, hz) != 0 || r4k_vss3_setup_config(&context, &raw, &config) != 0) {
    fprintf(stderr, "%s: host setup failed\n", argv[1]);
    fclose(file);
    return 1;
  }
  r4k_vss3_state_init(&state, &config);
  r4k_vss3_state_init(&host, &config);
  bool ok = true;
  for (size_t block = 0; ok && block < R4K_PRESET_BLOCKS; ++block) {
    int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS] = {0};
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
        input[R4K_CHANNELS * frame + channel] = r4k_s24(r4k_preset_input_word(
            (uint32_t)(block * R4K_CHUNK_FRAMES + frame), channel, stress != 0));
      }
    }
    int32_t aperture[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES];
    r4k_vss3_aperture_read(&state, aperture);
    r4k_vss3_audio_block(&state, &config, true, input);
    for (size_t frame = 0; ok && frame < R4K_CHUNK_FRAMES; ++frame) {
      for (size_t channel = 0; ok && channel < R4K_VSS3_STREAMS; ++channel) {
        const size_t index = (block * R4K_CHUNK_FRAMES + frame) * R4K_VSS3_STREAMS + channel;
        ok = r4k_fixture_check_word(
            file, "aperture", index,
            (uint32_t)aperture[channel * R4K_CHUNK_FRAMES + frame] & 0xffffffu, 0);
      }
    }
    ok = ok && check_f32_chunk(&host, &config, block, r4k_test_interleaved(input),
                               r4k_test_planar(aperture, aperture + R4K_CHUNK_FRAMES));
  }
  ok = ok && r4k_fixture_end(file) && check_copy(&host, &config);
  if (fclose(file) != 0 || !ok) {
    return 1;
  }
  printf("%s: 32,768 audio and status frames and the host stream match (%" PRIu32 " Hz)\n", argv[1],
         hz);
  return 0;
}
