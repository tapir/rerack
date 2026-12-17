#ifndef R4K_DSP_IO_H
#define R4K_DSP_IO_H

#include <stdint.h>

enum { R4K_DSP_CHANNELS = 2, R4K_DSP_FRAMES = 8, R4K_DSP_STREAMS = 4 };

typedef struct {
  uint32_t samples[R4K_DSP_CHANNELS][R4K_DSP_FRAMES];
} r4k_dsp_input;

typedef struct {
  uint32_t samples[R4K_DSP_STREAMS][R4K_DSP_FRAMES];
} r4k_dsp_output;

#endif
