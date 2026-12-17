/* The output mixer and the trim every effect's wet and dry words pass. */
#ifndef R4K_MIX_H
#define R4K_MIX_H

#include <stdint.h>

#include "r4k_base.h"

typedef struct {
  int32_t wet[R4K_CHANNELS];
  int32_t dry[R4K_CHANNELS];
} r4k_mix_config;

int32_t r4k_mix_trim(int32_t sample, int32_t coefficient);
void r4k_mix_process(const r4k_mix_config *config, const int32_t wet[R4K_CHANNELS],
                     const int32_t dry[R4K_CHANNELS], int32_t output[R4K_CHANNELS]);

#endif /* R4K_MIX_H */
