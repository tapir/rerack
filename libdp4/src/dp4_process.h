/* What the process code of every effect shares: the four process entry points
 * built on an effect's frame function. For effect and core sources, not for
 * hosts.
 */
#ifndef DP4_PROCESS_H
#define DP4_PROCESS_H

#include <stddef.h>
#include <stdint.h>

#include "dp4_base.h"
#include "dp4_convert.h"

/* Frames the float entry point converts at a time, through the stack. */
#define DP4_PROCESS_F32_FRAMES 256u

/* Defines dp4_<name>_process_split, _f32, _interleaved and _frame. `frame` is
 * the effect's frame function, called as
 *
 *   frame(dp4_<name>_state *state, const dp4_<name>_config *config,
 *         const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS])
 *
 * It always gets an input pair of its own, so it may write `out` before it has
 * read all of `in`. */
#define DP4_PROCESS_DEFINE(name, frame)                                                            \
  void dp4_##name##_process_split(dp4_##name##_state *state, const dp4_##name##_config *config,    \
                                  const int32_t *in_l, const int32_t *in_r, int32_t *out_l,        \
                                  int32_t *out_r, size_t frames) {                                 \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int32_t in[DP4_CHANNELS] = {in_l[i], in_r[i]};                                         \
      int32_t out[DP4_CHANNELS];                                                                   \
      frame(state, config, in, out);                                                               \
      out_l[i] = out[0];                                                                           \
      out_r[i] = out[1];                                                                           \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void dp4_##name##_process_f32(dp4_##name##_state *state, const dp4_##name##_config *config,      \
                                const float *in_l, const float *in_r, float *out_l, float *out_r,  \
                                size_t frames) {                                                   \
    int32_t left[DP4_PROCESS_F32_FRAMES];                                                          \
    int32_t right[DP4_PROCESS_F32_FRAMES];                                                         \
    for (size_t done = 0; done < frames; done += DP4_PROCESS_F32_FRAMES) {                         \
      size_t count = frames - done;                                                                \
      if (count > DP4_PROCESS_F32_FRAMES) {                                                        \
        count = DP4_PROCESS_F32_FRAMES;                                                            \
      }                                                                                            \
      /* Both inputs convert before either output is written: hosts process in place. */           \
      dp4_f32_to_q15(left, in_l + done, count);                                                    \
      dp4_f32_to_q15(right, in_r + done, count);                                                   \
      dp4_##name##_process_split(state, config, left, right, left, right, count);                  \
      dp4_q15_to_f32(out_l + done, left, count);                                                   \
      dp4_q15_to_f32(out_r + done, right, count);                                                  \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void dp4_##name##_process_interleaved(dp4_##name##_state *state,                                 \
                                        const dp4_##name##_config *config, const int32_t *in,      \
                                        int32_t *out, size_t frames) {                             \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int32_t pair[DP4_CHANNELS] = {in[2u * i], in[2u * i + 1u]};                            \
      frame(state, config, pair, out + 2u * i);                                                    \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void dp4_##name##_process_frame(dp4_##name##_state *state, const dp4_##name##_config *config,    \
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {     \
    const int32_t pair[DP4_CHANNELS] = {in[0], in[1]};                                             \
    frame(state, config, pair, out);                                                               \
  }

#endif /* DP4_PROCESS_H */
