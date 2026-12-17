#include <stdio.h>
#include <string.h>

#include "r4k.h"

#define INSTALL_CHECK(name)                                                                        \
  static int check_##name(const r4k_context *context) {                                            \
    static r4k_##name##_state state;                                                               \
    r4k_##name##_setup_raw raw;                                                                    \
    r4k_##name##_config config;                                                                    \
    memset(&raw, 0, sizeof(raw));                                                                  \
    if (r4k_##name##_setup_config(context, &raw, &config) != 0) {                                  \
      fprintf(stderr, #name ": setup rejected the default knob inputs\n");                         \
      return 1;                                                                                    \
    }                                                                                              \
    r4k_##name##_state_init(&state, &config);                                                      \
    int32_t pair[R4K_CHANNELS] = {0, 0};                                                           \
    float left = 0.0f, right = 0.0f;                                                               \
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; frame++) {                                  \
      r4k_##name##_process_frame(&state, &config, pair, pair);                                     \
    }                                                                                              \
    r4k_##name##_process_interleaved(&state, &config, pair, pair, 1);                              \
    r4k_##name##_process_split(&state, &config, &pair[0], &pair[1], &pair[0], &pair[1], 1);        \
    r4k_##name##_process_f32(&state, &config, &left, &right, &left, &right, 1);                    \
    return 0;                                                                                      \
  }

INSTALL_CHECK(dvr2)
INSTALL_CHECK(nonlin2)
INSTALL_CHECK(reverb4)
INSTALL_CHECK(vss3)
INSTALL_CHECK(vss4)
INSTALL_CHECK(vss4ts)

static int check_ambiator(const r4k_context *context) {
  static r4k_ambiator_state state;
  r4k_ambiator_setup_raw raw;
  r4k_ambiator_config config;
  enum { FRAMES = 8192 };
  static float left[FRAMES] = {0.5f};
  static float right[FRAMES] = {-0.25f};
  memset(&raw, 0, sizeof(raw));
  raw.size = 200;
  raw.diffusion = 1;
  raw.material = 2;
  if (r4k_ambiator_setup_config(context, &raw, &config) != 0) {
    return 1;
  }
  r4k_ambiator_state_init(&state, &config);
  r4k_ambiator_process_f32(&state, &config, left, right, left, right, 7);
  r4k_ambiator_process_f32(&state, &config, left + 7, right + 7, left + 7, right + 7, FRAMES - 7);
  float energy = 0.0f;
  for (unsigned i = R4K_LATENCY_FRAMES; i < FRAMES; ++i) {
    energy += left[i] * left[i] + right[i] * right[i];
  }
  printf("Installed Ambiator: %s (%s converter)\n", energy > 0.0f ? "PASS" : "FAIL",
         r4k_convert_simd());
  return energy > 0.0f ? 0 : 1;
}

int main(void) {
  const rr_device *device = r4k_device();
  if (!device || !device->effects || device->effectCount < 1 || !device->format || !device->parse ||
      !device->blend || !device->deviceRate || device->resolutionBits != 24 ||
      device->deviceRate(48000.0) != 48000.0 || device->invertDry != 0)
    return 1;

  for (int i = 0; i < device->effectCount; ++i) {
    const rr_engine *engine = device->effects[i].engine;
    if (!engine || !engine->bytes || !engine->configure || !engine->reset || !engine->copy ||
        !engine->process || !engine->sleepFrames ||
        engine->sleepFrames(device->deviceRate(48000.0)) < 0)
      return 1;
  }

  r4k_context context;
  if (r4k_context_init(&context, 48000u) != 0 || check_ambiator(&context) || check_dvr2(&context) ||
      check_nonlin2(&context) || check_reverb4(&context) || check_vss3(&context) ||
      check_vss4(&context) || check_vss4ts(&context)) {
    return 1;
  }
  r4k_reverb4_align(NULL, NULL, 1.0);
  r4k_vss3_align(NULL, NULL, 1.0);
  r4k_vss4_align(NULL, NULL, 1.0);
  puts("installed r4k.h: all seven effects link and process audio");
  return 0;
}
