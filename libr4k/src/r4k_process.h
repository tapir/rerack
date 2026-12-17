/* The eight-frame DSP aperture and the entry points built on an effect's frame. */
#ifndef R4K_PROCESS_H
#define R4K_PROCESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"
#include "r4k_convert.h"
#include "r4k_dsp_math.h"

#define R4K_PROCESS_F32_FRAMES 256u

/* Return the previous chunk while collecting the next one. When this returns
 * true, render the fresh output, not the aperture's already delayed output. */
static inline bool r4k_chunk_frame(r4k_chunk *block, const int32_t in[R4K_CHANNELS],
                                   int32_t out[R4K_CHANNELS]) {
  const unsigned i = R4K_CHANNELS * block->pos;
  block->in[i] = r4k_s24((uint32_t)in[0]);
  block->in[i + 1u] = r4k_s24((uint32_t)in[1]);
  out[0] = block->out[i];
  out[1] = block->out[i + 1u];
  if (++block->pos < R4K_CHUNK_FRAMES) {
    return false;
  }
  block->pos = 0;
  return true;
}

/* The frame function always has its own input pair, even for in-place audio. */
#define R4K_PROCESS_DEFINE(name, frame)                                                            \
  void r4k_##name##_process_split(r4k_##name##_state *state, const r4k_##name##_config *config,    \
                                  const int32_t *in_l, const int32_t *in_r, int32_t *out_l,        \
                                  int32_t *out_r, size_t frames) {                                 \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int32_t in[R4K_CHANNELS] = {in_l[i], in_r[i]};                                         \
      int32_t out[R4K_CHANNELS];                                                                   \
      frame(state, config, in, out);                                                               \
      out_l[i] = out[0];                                                                           \
      out_r[i] = out[1];                                                                           \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void r4k_##name##_process_f32(r4k_##name##_state *state, const r4k_##name##_config *config,      \
                                const float *in_l, const float *in_r, float *out_l, float *out_r,  \
                                size_t frames) {                                                   \
    int32_t left[R4K_PROCESS_F32_FRAMES];                                                          \
    int32_t right[R4K_PROCESS_F32_FRAMES];                                                         \
    for (size_t done = 0; done < frames;) {                                                        \
      size_t count = frames - done;                                                                \
      if (count > R4K_PROCESS_F32_FRAMES) {                                                        \
        count = R4K_PROCESS_F32_FRAMES;                                                            \
      }                                                                                            \
      r4k_f32_to_q23(left, in_l + done, count);                                                    \
      r4k_f32_to_q23(right, in_r + done, count);                                                   \
      r4k_##name##_process_split(state, config, left, right, left, right, count);                  \
      r4k_q23_to_f32(out_l + done, left, count);                                                   \
      r4k_q23_to_f32(out_r + done, right, count);                                                  \
      done += count;                                                                               \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void r4k_##name##_process_interleaved(r4k_##name##_state *state,                                 \
                                        const r4k_##name##_config *config, const int32_t *in,      \
                                        int32_t *out, size_t frames) {                             \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int32_t pair[R4K_CHANNELS] = {in[2u * i], in[2u * i + 1u]};                            \
      frame(state, config, pair, out + 2u * i);                                                    \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void r4k_##name##_process_frame(r4k_##name##_state *state, const r4k_##name##_config *config,    \
                                  const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {     \
    const int32_t pair[R4K_CHANNELS] = {in[0], in[1]};                                             \
    frame(state, config, pair, out);                                                               \
  }

#endif /* R4K_PROCESS_H */
