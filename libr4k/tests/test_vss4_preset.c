/* Replay of a VSS-4 preset render: the kernel's own aperture frames and the
 * host's float stream from the same state must agree with the capture, and a
 * copied state must stay independent of the original's delay memory. */
#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4_internal.h"
#include "r4k_vss4_setup.h"

#include <stdlib.h>
#include <string.h>

R4K_CHECK_F32(vss4)

/* A knob outside its window is forced into it, as the firmware's own accessor
 * does, so a position past the table's last slot still resolves. */
static bool guards(void) {
  r4k_context context;
  r4k_vss4_setup_raw raw = {0};
  r4k_vss4_config config = {0};
  r4k_vss4_setup_raw edge = {0};
  edge.position_a = 64;
  edge.location = 11;
  const bool clamped = r4k_context_init(&context, 48000) == 0 &&
                       r4k_vss4_setup_config(&context, &edge, &config) == 0;
  return r4k_context_init(&context, 32000) == -1 &&
         r4k_vss4_setup_config(&context, &raw, &config) == -1 &&
         r4k_context_init(&context, 44101) == -1 && clamped &&
         r4k_vss4_setup_config(NULL, &raw, &config) == -1 &&
         r4k_vss4_setup_config(&context, NULL, &config) == -1 &&
         r4k_vss4_setup_config(&context, &raw, NULL) == -1;
}

/* Renders the aperture the way the reference capture holds it: the kernel's
 * output streams, eight frames per block. */
static void aperture(r4k_vss4_state *state, const int32_t input[2 * R4K_VSS4_FRAMES],
                     int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES]) {
  r4k_vss4_accumulator accumulator = {0, 0};
  const r4k_vss4_image image =
      state->applied.sample_rate > 48000 ? R4K_VSS4_DOUBLE : R4K_VSS4_SINGLE;
  r4k_vss4_wet_process(&state->core, image, r4k_vss4_tank_process, state, input, output,
                       &accumulator);
}

static bool check_copy(const r4k_vss4_state *host, const r4k_vss4_state *reference,
                       const r4k_vss4_config *config) {
  static r4k_vss4_state copy;
  memcpy(&copy, host, sizeof copy);
  for (unsigned frame = 0; frame < 64 * R4K_CHUNK_FRAMES; ++frame) {
    int32_t pair[2] = {r4k_s24(r4k_preset_input_word(frame, 0, true)),
                       r4k_s24(r4k_preset_input_word(frame, 1, true))};
    r4k_vss4_process_frame(&copy, config, pair, pair);
  }
  const size_t bytes = sizeof host->core.x_delay;
  return memcmp(host->core.x_delay, reference->core.x_delay, bytes) == 0 &&
         memcmp(host->core.y_delay, reference->core.y_delay, bytes) == 0 &&
         (memcmp(copy.core.x_delay, host->core.x_delay, bytes) != 0 ||
          memcmp(copy.core.y_delay, host->core.y_delay, bytes) != 0);
}

static bool check(FILE *file, uint32_t *hz) {
  uint8_t values[R4K_VSS4_PAYLOAD_BYTES];
  uint32_t stress;
  if (!r4k_fixture_header(file, R4K_VSS4_PRESET_MAGIC) || !r4k_preset_read_word(file, hz) ||
      (*hz != 44100 && *hz != 48000 && *hz != 88200 && *hz != 96000) ||
      !r4k_preset_read_word(file, &stress) || stress > 1 ||
      fread(values, 1, sizeof(values), file) != sizeof(values)) {
    return false;
  }
  r4k_vss4_preset preset;
  r4k_vss4_preset_decode(&preset, values);
  r4k_vss4_config config;
  r4k_context context;
  if (r4k_context_init(&context, *hz) != 0 ||
      r4k_vss4_config_build(&config, &preset, *hz) != R4K_VSS4_OK) {
    return false;
  }
  /* Two settled instances of the same preset: one renders the fixture's
   * aperture, the other runs the host's float stream. */
  static r4k_vss4_state native, host;
  r4k_vss4_state_init(&native, &config);
  r4k_vss4_state_init(&host, &config);
  for (size_t block = 0; block < R4K_PRESET_BLOCKS; ++block) {
    int32_t input[2 * R4K_VSS4_FRAMES] = {0};
    for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < 2; ++channel) {
        input[2 * frame + channel] = r4k_s24(r4k_preset_input_word(
            (uint32_t)(block * R4K_VSS4_FRAMES + frame), channel, stress != 0));
      }
    }
    int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
    aperture(&native, input, output);
    for (size_t frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      for (size_t channel = 0; channel < R4K_VSS4_STREAMS; ++channel) {
        const size_t index = R4K_VSS4_STREAMS * (block * R4K_VSS4_FRAMES + frame) + channel;
        if (!r4k_fixture_check_word(file, "VSS4 preset audio", index,
                                    (uint32_t)output[channel * R4K_VSS4_FRAMES + frame] & 0xffffffu,
                                    0)) {
          return false;
        }
      }
    }
    if (!check_f32_chunk(&host, &config, block, r4k_test_interleaved(input),
                         r4k_test_planar(output, output + R4K_VSS4_FRAMES))) {
      return false;
    }
  }
  if (!check_copy(&host, &native, &config)) {
    fputs("VSS4 copied state did not render independently\n", stderr);
    return false;
  }
  return r4k_fixture_end(file);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s preset.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  if (!guards()) {
    fputs("VSS4 host setup guard failed\n", stderr);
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
    fprintf(stderr, "%s: VSS4 preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 32,768 audio and status frames and the host stream match (%" PRIu32 " Hz)\n", argv[1],
         hz);
  return EXIT_SUCCESS;
}
