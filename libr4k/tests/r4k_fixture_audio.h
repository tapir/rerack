/* Stereo apertures, the f32 sample conversion and the block check the audio fixtures use. */
#ifndef R4K_FIXTURE_AUDIO_H
#define R4K_FIXTURE_AUDIO_H

#include <stdbool.h>
#include <stdio.h>

#include "r4k_base.h"
#include "r4k_dsp_math.h"

typedef struct {
  const int32_t *left;
  const int32_t *right;
  unsigned stride;
} r4k_test_stereo;

static inline r4k_test_stereo r4k_test_interleaved(const int32_t *words) {
  return (r4k_test_stereo){words, words + 1, 2};
}

static inline r4k_test_stereo r4k_test_planar(const int32_t *left, const int32_t *right) {
  return (r4k_test_stereo){left, right, 1};
}

static inline float r4k_test_f32(int32_t sample) {
  return (float)r4k_s24((uint32_t)sample) * 0x1p-23f;
}

#define R4K_CHECK_F32(name)                                                                        \
  static bool check_f32_chunk(r4k_##name##_state *state, const r4k_##name##_config *config,        \
                              size_t block, r4k_test_stereo input, r4k_test_stereo expected) {     \
    float left[R4K_CHUNK_FRAMES], right[R4K_CHUNK_FRAMES];                                         \
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES; ++i) {                                              \
      left[i] = r4k_test_f32(input.left[i * input.stride]);                                        \
      right[i] = r4k_test_f32(input.right[i * input.stride]);                                      \
    }                                                                                              \
    r4k_##name##_process_f32(state, config, left, right, left, right, 3);                          \
    r4k_##name##_process_f32(state, config, left + 3, right + 3, left + 3, right + 3,              \
                             R4K_CHUNK_FRAMES - 3);                                                \
    for (unsigned i = 0; i < R4K_CHUNK_FRAMES; ++i) {                                              \
      if (left[i] != r4k_test_f32(expected.left[i * expected.stride]) ||                           \
          right[i] != r4k_test_f32(expected.right[i * expected.stride])) {                         \
        fprintf(stderr, #name " host block %zu frame %u differs from DSP aperture\n", block, i);   \
        return false;                                                                              \
      }                                                                                            \
    }                                                                                              \
    return true;                                                                                   \
  }

#endif /* R4K_FIXTURE_AUDIO_H */
