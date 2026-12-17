#ifndef H35K_DIGIPLEX_WORDS_H
#define H35K_DIGIPLEX_WORDS_H

#include "h35k_digiplex_core.h"

#define H35K_DIGIPLEX_SETUP_WORDS 50u

static inline void h35k_digiplex_pack_words(const h35k_digiplex_core_params *core,
                                            const int16_t mix_dry[2], const int16_t mix_wet[2],
                                            int16_t *words) {
  unsigned at = 0u;
  for (unsigned i = 0u; i < 3u; i++) {
    words[at++] = core->gain_r[i];
  }
  for (unsigned i = 0u; i < 3u; i++) {
    words[at++] = core->gain_l[i];
  }
  for (unsigned i = 0u; i < 3u; i++) {
    words[at++] = core->feedback[i];
  }
  words[at++] = core->repeat_flag;

  for (unsigned i = 3u; i < 6u; i++) {
    words[at++] = core->gain_r[i];
  }
  for (unsigned i = 3u; i < 6u; i++) {
    words[at++] = core->gain_l[i];
  }
  for (unsigned i = 3u; i < 6u; i++) {
    words[at++] = core->feedback[i];
  }
  words[at++] = core->input_mono;
  words[at++] = core->repeat_flag;

  for (unsigned i = 0u; i < 6u; i++) {
    words[at++] = core->rate[i];
  }
  for (unsigned i = 1u; i < 6u; i++) {
    words[at++] = (int16_t)core->line_offset[i];
  }
  for (unsigned i = 0u; i < 6u; i++) {
    words[at++] = core->base_delay[i];
  }
  for (unsigned i = 0u; i < 6u; i++) {
    words[at++] = core->depth[i];
  }
  for (unsigned i = 0u; i < 6u; i++) {
    words[at++] = core->target[i];
  }

  words[at++] = mix_dry[0];
  words[at++] = mix_wet[0];
  words[at++] = mix_dry[1];
  words[at++] = mix_wet[1];
}

#endif /* H35K_DIGIPLEX_WORDS_H */
