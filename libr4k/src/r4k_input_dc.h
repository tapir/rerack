/* The input DC filter every effect runs its two channels through. */
#ifndef R4K_INPUT_DC_H
#define R4K_INPUT_DC_H

#include <stdint.h>

#include "r4k_base.h"

typedef struct {
  int64_t history[R4K_CHANNELS];
} r4k_input_dc_state;

void r4k_input_dc_process(r4k_input_dc_state *state, int32_t coefficient,
                          const int32_t input[R4K_CHANNELS], int32_t output[R4K_CHANNELS]);

#endif /* R4K_INPUT_DC_H */
