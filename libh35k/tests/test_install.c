/* A host built against the installed library alone: h35k.h from the pkg-config
 * include path and libh35k.a. make check-install compiles it as C and as C++.
 */
#include "h35k.h"

#include "h35k_effects.h"

#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
#define TEST_INSTALL_LANGUAGE "C++"
#else
#define TEST_INSTALL_LANGUAGE "C"
#endif

enum { TEST_INSTALL_FRAMES = 512 };

#define TEST_INSTALL_EFFECT(name)                                                                  \
  static int test_##name(void) {                                                                   \
    h35k_##name##_setup_raw raw;                                                                   \
    h35k_##name##_config config;                                                                   \
    h35k_##name##_state state;                                                                     \
    int16_t pair[H35K_CHANNELS] = {0, 0};                                                          \
    float left = 0.0f;                                                                             \
    float right = 0.0f;                                                                            \
    memset(&raw, 0, sizeof raw);                                                                   \
    const h35k_##name##_setup_raw *settings = &raw;                                                \
    if (h35k_##name##_setup_config(settings, &config) != 0) {                                      \
      return 1;                                                                                    \
    }                                                                                              \
    const h35k_##name##_config *params = &config;                                                  \
    h35k_##name##_state_init(&state, params);                                                      \
    h35k_##name##_process_frame(&state, params, pair, pair);                                       \
    h35k_##name##_process_split(&state, params, &pair[0], &pair[1], &pair[0], &pair[1], 1);        \
    h35k_##name##_process_interleaved(&state, params, pair, pair, 1);                              \
    h35k_##name##_process_f32(&state, params, &left, &right, &left, &right, 1);                    \
    return 0;                                                                                      \
  }
H35K_EFFECTS(TEST_INSTALL_EFFECT)
#undef TEST_INSTALL_EFFECT

int main(void) {
  const rr_device *device = h35k_device();
  if (!device || !device->effects || device->effectCount < 1 || !device->format || !device->parse ||
      !device->blend || !device->deviceRate || device->resolutionBits != 16 ||
      device->deviceRate(48000.0) != 44100.0 || device->invertDry != 0)
    return 1;

  for (int i = 0; i < device->effectCount; ++i) {
    const rr_engine *engine = device->effects[i].engine;
    if (!engine || !engine->bytes || !engine->configure || !engine->reset || !engine->copy ||
        !engine->process || !engine->sleepFrames ||
        engine->sleepFrames(device->deviceRate(48000.0)) < 0)
      return 1;
  }

  static int16_t samples[TEST_INSTALL_FRAMES];
  static float floats[TEST_INSTALL_FRAMES];
  samples[0] = 16384;
  h35k_q15_to_f32(floats, samples, TEST_INSTALL_FRAMES);
  h35k_f32_to_q15(samples, floats, TEST_INSTALL_FRAMES);
  int64_t energy = 0;
  for (unsigned i = 0; i < TEST_INSTALL_FRAMES; i++) {
    energy += (int64_t)samples[i] * (int64_t)samples[i];
  }
  int failures = 0;
#define TEST_INSTALL_RUN(name) failures += test_##name();
  H35K_EFFECTS(TEST_INSTALL_RUN)
#undef TEST_INSTALL_RUN
  const int ok = energy > 0 && failures == 0;
  printf("install %-7s %s  effect API, Q15 round trip (%s)\n", TEST_INSTALL_LANGUAGE,
         ok ? "PASS" : "FAIL", h35k_convert_simd());
  return ok ? 0 : 1;
}
