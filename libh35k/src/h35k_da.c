#include "h35k_da.h"

#include "h35k_fixed_math.h"

#include <string.h>

void h35k_da_output_init(h35k_da_output *output) {
  memset(output, 0, sizeof *output);
  for (unsigned channel = 0; channel < H35K_CHANNELS; channel++) {
    h35k_resample_init(&output->converter[channel]);
  }
}

void h35k_da_sort(h35k_da_conversion *conversions, size_t count) {
  for (size_t i = 1u; i < count; i++) {
    const h35k_da_conversion item = conversions[i];
    size_t j = i;
    while (j > 0u && (conversions[j - 1u].eighth > item.eighth ||
                      (conversions[j - 1u].eighth == item.eighth &&
                       conversions[j - 1u].channel > item.channel))) {
      conversions[j] = conversions[j - 1u];
      j--;
    }
    conversions[j] = item;
  }
}

void h35k_da_output_frame(h35k_da_output *output, const h35k_da_conversion *conversions,
                          size_t count, const int16_t in[H35K_CHANNELS],
                          const int16_t wet_code[H35K_CHANNELS],
                          const int16_t dry_code[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  for (size_t i = 0; i < count; i++) {
    h35k_resample_write(&output->converter[conversions[i].channel & 1u], conversions[i].eighth,
                        conversions[i].word);
  }
  for (unsigned channel = 0; channel < H35K_CHANNELS; channel++) {
    const int16_t wet = h35k_resample_frame(&output->converter[channel]);
    const int16_t dry = output->dry[output->head][channel];
    output->dry[output->head][channel] = in[channel];
    out[channel] = h35k_mix_sample(wet, dry, wet_code[channel], dry_code[channel]);
  }
  output->head = (output->head + 1u) % H35K_RESAMPLE_DELAY;
}
