/* Internal helpers for variable-rate output at the DSPs' converter write slots. */
#ifndef H35K_DA_KERNEL_H
#define H35K_DA_KERNEL_H

#include "h35k_da.h"

static inline void h35k_da_edges(h35k_da_voice *voice, unsigned channel, int period, int until,
                                 h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS],
                                 size_t *count) {
  while (voice->next <= until) {
    if (*count < H35K_DA_MAX_CONVERSIONS) {
      conversions[(*count)++] =
          (h35k_da_conversion){(uint16_t)voice->next, (uint8_t)channel, voice->queued};
    }
    voice->held = voice->queued;
    voice->needs_word = 1u;
    voice->next = (int16_t)(voice->next + period);
  }
}

static inline uint16_t h35k_da_publish(h35k_da_voice *voice, unsigned channel, int period, int at,
                                       int16_t word,
                                       h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS],
                                       size_t *count) {
  /* Only edges at or before the slot's preparation deadline request a word. */
  h35k_da_edges(voice, channel, period, at - 48, conversions, count);
  if (voice->needs_word == 0u) {
    return 0u;
  }
  h35k_da_edges(voice, channel, period, at, conversions, count);
  voice->queued = word;
  voice->needs_word = 0u;
  return 1u;
}

#endif /* H35K_DA_KERNEL_H */
