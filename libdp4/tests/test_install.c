/* A host built against the installed library alone: one effect's own headers, then
 * dp4.h, from the pkg-config include path, and libdp4.a. The effect headers come
 * first so that a declaration missing its C linkage breaks the link here.
 * make check-install compiles it as C and as C++.
 */
#include <stdio.h>

#include "dp4_convert.h"
#include "dp4_deesser.h"
#include "dp4_deesser_setup.h"

#include "dp4.h"

#if DP4_CHANNELS != 2u
#error "a DP/4 frame is a stereo pair"
#endif

#ifdef __cplusplus
#define TEST_INSTALL_LANGUAGE "C++"
#else
#define TEST_INSTALL_LANGUAGE "C"
#endif

enum { TEST_INSTALL_FRAMES = 512 };

/* Calls every entry point the effect headers declare, so the test links the setup,
 * init and four process symbols rather than reading nothing but the umbrella. */
static int effect_path(void) {
  static dp4_context unset = {0}; /* rate_mhz 0: never initialised */
  static dp4_context context = {0};
  static dp4_deesser_setup_raw raw;
  static dp4_deesser_config config;
  static dp4_deesser_state state;
  static int32_t in_l[TEST_INSTALL_FRAMES], in_r[TEST_INSTALL_FRAMES];
  static int32_t out_l[TEST_INSTALL_FRAMES], out_r[TEST_INSTALL_FRAMES];
  static int32_t interleaved[2 * TEST_INSTALL_FRAMES], paired[2 * TEST_INSTALL_FRAMES];
  static float f32_l[TEST_INSTALL_FRAMES], f32_r[TEST_INSTALL_FRAMES];
  static float f32_out_l[TEST_INSTALL_FRAMES], f32_out_r[TEST_INSTALL_FRAMES];

  raw.mix = DP4_DEESSER_MIX_MAX;
  raw.volume = DP4_DEESSER_VOLUME_MAX;
  int ok = dp4_context_init(NULL) == -1;
  ok = (dp4_deesser_setup_config(&unset, &raw, &config) == -1) && ok;
  ok = (dp4_context_init(&context) == 0) && ok;
  ok = (dp4_deesser_setup_config(&context, NULL, &config) == -1) && ok;
  ok = (dp4_deesser_setup_config(&context, &raw, &config) == 0) && ok;
  dp4_deesser_state_init(&state, &config);

  /* A zero-frame call leaves the outputs alone. */
  out_l[0] = 1;
  out_r[0] = 1;
  paired[0] = 1;
  paired[1] = 1;
  dp4_deesser_process_split(&state, &config, in_l, in_r, out_l, out_r, 0);
  dp4_deesser_process_interleaved(&state, &config, interleaved, paired, 0);
  ok = (out_l[0] == 1 && out_r[0] == 1 && paired[0] == 1 && paired[1] == 1) && ok;

  for (unsigned i = 0; i < TEST_INSTALL_FRAMES; i++) {
    in_l[i] = (int32_t)(i & 0xFFu) << 7;
    in_r[i] = -((int32_t)(i & 0xFFu) << 7);
    f32_l[i] = (float)(i & 0xFFu) / 512.0f;
    f32_r[i] = -f32_l[i];
  }
  /* The interleaved and frame calls read the split pair as L,R pairs. */
  for (unsigned i = 0; i < TEST_INSTALL_FRAMES; i++) {
    interleaved[2u * i] = in_l[i];
    interleaved[2u * i + 1u] = in_r[i];
  }
  dp4_deesser_process_split(&state, &config, in_l, in_r, out_l, out_r, TEST_INSTALL_FRAMES);
  dp4_deesser_process_f32(&state, &config, f32_l, f32_r, f32_out_l, f32_out_r, TEST_INSTALL_FRAMES);
  dp4_deesser_process_interleaved(&state, &config, interleaved, paired, TEST_INSTALL_FRAMES);
  dp4_deesser_process_frame(&state, &config, interleaved, paired);
  return ok;
}

int main(void) {
  const rr_device *device = dp4_device();
  if (!device || !device->effects || device->effectCount < 1 || !device->format || !device->parse ||
      !device->blend || !device->deviceRate || device->resolutionBits != 16 ||
      device->deviceRate(48000.0) != 35720.96 || device->invertDry != 0)
    return 1;

  for (int i = 0; i < device->effectCount; ++i) {
    const rr_engine *engine = device->effects[i].engine;
    if (!engine || !engine->bytes || !engine->configure || !engine->reset || !engine->copy ||
        !engine->process || !engine->sleepFrames ||
        engine->sleepFrames(device->deviceRate(48000.0)) < 0)
      return 1;
  }

  static float in[TEST_INSTALL_FRAMES];
  static int32_t q15[TEST_INSTALL_FRAMES];
  static float out[TEST_INSTALL_FRAMES];
  in[0] = 0.5f;
  in[1] = -1.0f;
  in[2] = 0.25f;
  in[3] = -0.25f;
  dp4_f32_to_q15(q15, in, TEST_INSTALL_FRAMES);
  dp4_q15_to_f32(out, q15, TEST_INSTALL_FRAMES);
  int ok = q15[0] == 16384 && q15[1] == -32768 && q15[2] == 8192 && q15[3] == -8192;
  for (unsigned i = 0; i < TEST_INSTALL_FRAMES; i++) {
    if (out[i] != in[i]) {
      ok = 0;
    }
  }
  if (!effect_path()) {
    ok = 0;
  }
  printf("install %-7s %s  q15 round trip, %s conversion, de-esser setup/init/process\n",
         TEST_INSTALL_LANGUAGE, ok ? "PASS" : "FAIL", dp4_convert_simd());
  return ok ? 0 : 1;
}
