/* What the process code of every effect shares: the four process entry points
 * built on an effect's frame function. For effect and core sources, not for
 * hosts.
 */
#ifndef H35K_PROCESS_H
#define H35K_PROCESS_H

#include <stddef.h>
#include <stdint.h>

#include "h35k_base.h"
#include "h35k_convert.h"

/* Frames the float entry point converts at a time, through the stack. */
#define H35K_PROCESS_F32_FRAMES 256u

/* Defines h35k_<name>_process_split, _f32, _interleaved and _frame. `frame` is
 * the effect's frame function, called as
 *
 *   frame(h35k_<name>_state *state, const h35k_<name>_config *config,
 *         const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS])
 *
 * It always gets an input pair of its own, so it may write `out` before it has
 * read all of `in`. */
#define H35K_PROCESS_DEFINE(name, frame)                                                           \
  void h35k_##name##_process_split(h35k_##name##_state *state, const h35k_##name##_config *config, \
                                   const int16_t *in_l, const int16_t *in_r, int16_t *out_l,       \
                                   int16_t *out_r, size_t frames) {                                \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int16_t in[H35K_CHANNELS] = {in_l[i], in_r[i]};                                        \
      int16_t out[H35K_CHANNELS];                                                                  \
      frame(state, config, in, out);                                                               \
      out_l[i] = out[0];                                                                           \
      out_r[i] = out[1];                                                                           \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void h35k_##name##_process_f32(h35k_##name##_state *state, const h35k_##name##_config *config,   \
                                 const float *in_l, const float *in_r, float *out_l, float *out_r, \
                                 size_t frames) {                                                  \
    int16_t left[H35K_PROCESS_F32_FRAMES];                                                         \
    int16_t right[H35K_PROCESS_F32_FRAMES];                                                        \
    for (size_t done = 0; done < frames; done += H35K_PROCESS_F32_FRAMES) {                        \
      size_t count = frames - done;                                                                \
      if (count > H35K_PROCESS_F32_FRAMES) {                                                       \
        count = H35K_PROCESS_F32_FRAMES;                                                           \
      }                                                                                            \
      /* Both inputs convert before either output is written: hosts process in place. */           \
      h35k_f32_to_q15(left, in_l + done, count);                                                   \
      h35k_f32_to_q15(right, in_r + done, count);                                                  \
      h35k_##name##_process_split(state, config, left, right, left, right, count);                 \
      h35k_q15_to_f32(out_l + done, left, count);                                                  \
      h35k_q15_to_f32(out_r + done, right, count);                                                 \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void h35k_##name##_process_interleaved(h35k_##name##_state *state,                               \
                                         const h35k_##name##_config *config, const int16_t *in,    \
                                         int16_t *out, size_t frames) {                            \
    for (size_t i = 0; i < frames; i++) {                                                          \
      const int16_t pair[H35K_CHANNELS] = {in[2u * i], in[2u * i + 1u]};                           \
      frame(state, config, pair, out + 2u * i);                                                    \
    }                                                                                              \
  }                                                                                                \
                                                                                                   \
  void h35k_##name##_process_frame(h35k_##name##_state *state, const h35k_##name##_config *config, \
                                   const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {  \
    const int16_t pair[H35K_CHANNELS] = {in[0], in[1]};                                            \
    frame(state, config, pair, out);                                                               \
  }

#endif /* H35K_PROCESS_H */
