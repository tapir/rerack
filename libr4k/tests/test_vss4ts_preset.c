/* Replay of a VSS-4 TS preset render: the kernel's own aperture frames and the
 * host's float stream from the same state must agree with the capture, and a
 * copied state must stay independent of the original's delay memory. */
#include "r4k_dsp_math.h"
#include "r4k_fixture_audio.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4ts_internal.h"
#include "r4k_vss4ts_setup.h"

#include <stdlib.h>
#include <string.h>

/* Blocks that also feed a value copy with silence: the original must stay
 * independent of the copy's delay arenas. */
enum { COPY_BLOCKS = 64 };

R4K_CHECK_F32(vss4ts)

/* The image has eight type rows and reads past them for a ninth, so setup
 * clamps a type outside 0..7 to the end of the row table. */
static bool guards(void) {
  r4k_context context;
  r4k_vss4ts_setup_raw raw = {0};
  r4k_vss4ts_config config = {0};
  r4k_vss4ts_config top = {0};
  r4k_vss4ts_setup_raw edge = {0};
  r4k_vss4ts_setup_raw last = {0};
  edge.engine[0].reverb_type = 9;
  edge.engine[1].lo_damp = -40;
  last.engine[0].reverb_type = 7;
  last.engine[1].lo_damp = -36;
  const bool clamped = r4k_context_init(&context, 48000) == 0 &&
                       r4k_vss4ts_setup_config(&context, &edge, &config) == 0 &&
                       r4k_vss4ts_setup_config(&context, &last, &top) == 0 &&
                       memcmp(&config, &top, sizeof config) == 0;
  return r4k_context_init(&context, 32000) == -1 &&
         r4k_vss4ts_setup_config(&context, &raw, &config) == -1 &&
         r4k_context_init(&context, 44101) == -1 && clamped &&
         r4k_vss4ts_setup_config(NULL, &raw, &config) == -1 &&
         r4k_vss4ts_setup_config(&context, NULL, &config) == -1 &&
         r4k_vss4ts_setup_config(&context, &raw, NULL) == -1;
}

/* Renders the aperture the way the reference capture holds it: the kernel's
 * output streams, eight frames per block. */
static void aperture(r4k_vss4ts_state *state, const int32_t input[2 * R4K_VSS4_FRAMES],
                     int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES]) {
  r4k_vss4_accumulator accumulator = {0, 0};
  r4k_vss4_wet_process(&state->core, R4K_VSS4_TS, r4k_vss4ts_tank_frame, state, input, output,
                       &accumulator);
}

static bool check(FILE *file, uint32_t *hz) {
  uint8_t values[R4K_VSS4TS_PAYLOAD_BYTES];
  bool stress;
  if (!r4k_fixture_header(file, R4K_VSS4TS_PRESET_MAGIC) ||
      !r4k_preset_read_rate(file, hz, &stress) ||
      fread(values, 1, sizeof(values), file) != sizeof(values)) {
    return false;
  }
  r4k_vss4ts_preset preset;
  r4k_vss4ts_preset_decode(&preset, values);
  r4k_vss4ts_config config;
  r4k_context context;
  if (r4k_context_init(&context, *hz) != 0 ||
      r4k_vss4ts_config_build(&config, &preset, *hz) != R4K_VSS4_OK) {
    return false;
  }
  /* Two settled instances of the same preset: one renders the fixture's
   * aperture, the other runs the host's float stream. */
  static r4k_vss4ts_state native, host, copy;
  r4k_vss4ts_state_init(&native, &config);
  r4k_vss4ts_state_init(&host, &config);
  memcpy(&copy, &host, sizeof(copy));
  float silence_l[R4K_CHUNK_FRAMES] = {0}, silence_r[R4K_CHUNK_FRAMES] = {0};
  for (size_t block = 0; block < R4K_PRESET_BLOCKS; ++block) {
    int32_t input[2 * R4K_VSS4_FRAMES] = {0};
    for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      for (unsigned channel = 0; channel < 2; ++channel) {
        input[2 * frame + channel] = r4k_s24(
            r4k_preset_input_word((uint32_t)(block * R4K_VSS4_FRAMES + frame), channel, stress));
      }
    }
    int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
    aperture(&native, input, output);
    for (size_t frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      for (size_t channel = 0; channel < 2; ++channel) {
        const size_t index = 2 * (block * R4K_VSS4_FRAMES + frame) + channel;
        if (!r4k_fixture_check_word(file, "VSS4TS preset audio", index,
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
    if (block < COPY_BLOCKS) {
      r4k_vss4ts_process_f32(&copy, &config, silence_l, silence_r, silence_l, silence_r, 3);
      r4k_vss4ts_process_f32(&copy, &config, silence_l + 3, silence_r + 3, silence_l + 3,
                             silence_r + 3, R4K_CHUNK_FRAMES - 3);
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
    fputs("VSS4TS host setup guard failed\n", stderr);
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
    fprintf(stderr, "%s: VSS4TS preset fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("%s: 32,768 stereo aperture frames and the host stream match (%" PRIu32 " Hz)\n", argv[1],
         hz);
  return EXIT_SUCCESS;
}
