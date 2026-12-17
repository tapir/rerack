#include "r4k_mix.h"

#include "r4k_dsp_math.h"

int32_t r4k_mix_trim(int32_t sample, int32_t coefficient) {
  const int64_t x = r4k_s24((uint32_t)sample);
  return r4k_round_store24(x * (R4K_ACC_STEP + 2 * r4k_s24((uint32_t)coefficient)));
}

void r4k_mix_process(const r4k_mix_config *config, const int32_t wet[R4K_CHANNELS],
                     const int32_t dry[R4K_CHANNELS], int32_t output[R4K_CHANNELS]) {
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const int64_t w = r4k_s24((uint32_t)wet[channel]);
    const int64_t d = r4k_s24((uint32_t)dry[channel]);
    const int64_t wg = r4k_s24((uint32_t)config->wet[channel]);
    const int64_t dg = r4k_s24((uint32_t)config->dry[channel]);
    output[channel] = r4k_round_store24(-2 * (w * wg + d * dg));
  }
}
