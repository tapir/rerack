#include "r4k_input_dc.h"

#include "r4k_dsp_math.h"

void r4k_input_dc_process(r4k_input_dc_state *state, int32_t coefficient,
                          const int32_t input[R4K_CHANNELS], int32_t output[R4K_CHANNELS]) {
  const int64_t k = 2 * (int64_t)r4k_s24((uint32_t)coefficient);
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const int64_t sample = r4k_s24((uint32_t)input[channel]);
    const int64_t previous = state->history[channel];
    const int64_t filtered = previous + k * sample + k * r4k_floor_step24(previous);
    /* The parallel store sees the integrator before ADD contributes the input to the output. */
    state->history[channel] = r4k_limit48(filtered);
    output[channel] = r4k_round_store24(filtered + R4K_ACC_STEP * sample);
  }
}
