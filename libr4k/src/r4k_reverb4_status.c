/* Reverb 4's status section: the two rings the aperture hands the host beside
 * the audio.
 *
 * The public audio path never runs the section. A host run leaves the two words
 * the steps ride on at zero, so the rings carry the mix alone and the getter
 * derives them; a capture that seeds the section's own words drives the whole
 * section per block, as the interrupt does.
 */
#include "r4k_reverb4_internal.h"

#include "r4k_dsp_math.h"

#include <stdint.h>

/* P:0x874..0x875 negate the product, not the coefficient: negating the
 * normal Y:0x40c scale of 0x800000 in 24 bits would leave it unchanged. */
static int32_t reverb4_status_word(int32_t scale, int32_t sample, int64_t carried) {
  const int32_t initial = r4k_round_store24(-r4k_mpy(scale, sample));
  return r4k_store24(r4k_word_acc(initial) + carried);
}

void r4k_reverb4_status_process(r4k_reverb4_state *state, int32_t scale) {
  /* P:0x863..0x888 cross-couples each ring with the other channel's phase step. */
  r4k_reverb4_wet *wet = &state->wet;
  const int32_t feedback = wet->status_feedback;
  /* The bias reaches A0, so it adds as an unsigned word, not a fraction. */
  const int64_t bias = (uint32_t)wet->status_bias & 0xffffffu;
  int32_t step[R4K_CHANNELS][R4K_CHUNK_FRAMES];
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    int32_t phase = wet->status_phase[channel];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      const int32_t previous = phase;
      /* mpy doubles the product and addr halves the sum, so the word keeps the
       * plain product plus the bias. */
      const int64_t summed = (int64_t)feedback * previous + bias;
      phase = r4k_s24((uint32_t)summed & 0xffffffu);
      /* asr halves each end exactly, so subr leaves (phase - previous) / 2. */
      step[channel][frame] = r4k_store24(r4k_word_acc(phase) / 2 - r4k_word_acc(previous) / 2);
    }
    wet->status_phase[channel] = phase;
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const unsigned source = 1u - channel; /* the pairs cross into the other ring */
    const int32_t modulation = wet->status_modulation[source];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      const int64_t carried = r4k_mpy(modulation, step[source][frame]);
      wet->status[channel][frame] = reverb4_status_word(scale, wet->wet[frame][channel], carried);
    }
  }
}

void r4k_reverb4_status_read(const r4k_reverb4_state *state,
                             int32_t words[R4K_CHANNELS * R4K_CHUNK_FRAMES]) {
  const int32_t scale = state->wet.gain_live[R4K_REVERB4_GAIN_STATUS];
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      words[channel * R4K_CHUNK_FRAMES + frame] =
          reverb4_status_word(scale, state->wet.wet[frame][channel], 0);
    }
  }
}
