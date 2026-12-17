/* A host built against the installed library alone: gm2.h from the pkg-config
 * include path and libgm2.a. make check-install compiles it as C and as C++.
 */
#include <stdio.h>
#include <string.h>

#include "gm2.h"

#ifdef __cplusplus
#define TEST_INSTALL_LANGUAGE "C++"
#else
#define TEST_INSTALL_LANGUAGE "C"
#endif

enum { TEST_INSTALL_FRAMES = 512 };

int main(void) {
  const rr_device *device = gm2_device();
  if (!device || !device->effects || device->effectCount < 1 || !device->format || !device->parse ||
      !device->blend || !device->deviceRate || device->resolutionBits != 24 ||
      device->deviceRate(48000.0) != 48000.0 || device->invertDry != 0)
    return 1;

  for (int i = 0; i < device->effectCount; ++i) {
    const rr_effect *effect = &device->effects[i];
    const int frames =
        strcmp(effect->key, "whammy") == 0 || strcmp(effect->key, "octaver") == 0 ? 882 : 0;
    if (effect->deviceLatency[0] != frames || effect->deviceLatency[1] != frames)
      return 1;
    const rr_engine *engine = device->effects[i].engine;
    if (!engine || !engine->bytes || !engine->configure || !engine->reset || !engine->copy ||
        !engine->process || !engine->sleepFrames ||
        engine->sleepFrames(device->deviceRate(48000.0)) < 0)
      return 1;
  }

  static gm2_reverb_setup_raw raw;
  static gm2_reverb_config config;
  static gm2_reverb_state state;
  static float left[TEST_INSTALL_FRAMES];
  static float right[TEST_INSTALL_FRAMES];
  gm2_context context;
  if (gm2_context_init(&context, 48000u) != 0 ||
      gm2_reverb_setup_config(&context, &raw, &config) != 0) {
    printf("install %-7s FAIL  the setup refused\n", TEST_INSTALL_LANGUAGE);
    return 1;
  }
  gm2_reverb_state_init(&state, &config);
  left[0] = 0.5f;
  gm2_reverb_process_f32(&state, &config, left, right, left, right, TEST_INSTALL_FRAMES);
  float energy = 0.0f;
  for (unsigned i = 0; i < TEST_INSTALL_FRAMES; i++) {
    energy += left[i] * left[i] + right[i] * right[i];
  }
  const int ok = energy > 0.0f;
  printf("install %-7s %s  reverb in place, %s conversion\n", TEST_INSTALL_LANGUAGE,
         ok ? "PASS" : "FAIL", gm2_convert_simd());
  return ok ? 0 : 1;
}
