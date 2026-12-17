#include "h35k_shift_design.h"

#include "h35k_fixed_math.h"

#include <stddef.h>

void h35k_shift_design_mix(h35k_shift_core_config *config, unsigned channel, int mix) {
  h35k_mix_codes(h35k_clamp(mix, 0, 100), &config->mix_dry[channel], &config->mix_wet[channel]);
}

void h35k_shift_design_deglitch_delays(h35k_shift_core_config *config, int low_note, int high_note,
                                       int source, int left_delay_ms, int right_delay_ms,
                                       int max_delay_ms) {
  const int low = h35k_clamp(low_note, 0, 46);
  const int high = h35k_clamp(high_note, 0, 4);
  const int src = h35k_clamp(source, 5, 95);
  const int16_t init_splice = h35k_deglitch_setup(low, high, src, &config->deglitch);
  const int16_t step = (int16_t)(h35k_div_u16(0x7FFFu, (uint16_t)init_splice, NULL) + 5u);

  config->low_note = (uint8_t)low;
  config->high_note = (uint8_t)high;
  config->initial_splice[0] = init_splice;
  config->initial_splice[1] = init_splice;
  config->splice_step[0] = step;
  config->splice_step[1] = step;

  const int l_ms = h35k_clamp(left_delay_ms, 0, max_delay_ms);
  const int r_ms = h35k_clamp(right_delay_ms, 0, max_delay_ms);
  if (config->mode == H35K_SHIFT_CORE_MODE_LAYERED) {
    config->stereo_deglitch_both = (uint8_t)(l_ms - r_ms > 10 || r_ms - l_ms > 10);
  }
  const uint16_t right_half =
      (config->mode == H35K_SHIFT_CORE_MODE_DUAL || config->mode == H35K_SHIFT_CORE_MODE_STEREO)
          ? 0x8000u
          : 0u;
  config->deglitch_offset[0] = h35k_deglitch_offset(low, high, l_ms);
  config->deglitch_offset[1] = (uint16_t)(h35k_deglitch_offset(low, high, r_ms) + right_half);

  config->delay_target[0] = h35k_add_i16(init_splice, h35k_mul_u16_lo((int16_t)l_ms, 44));
  config->delay_target[1] = h35k_add_i16(init_splice, h35k_mul_u16_lo((int16_t)r_ms, 44));
}
