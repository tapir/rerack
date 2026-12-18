#include <limits.h>

/* Two bytes is the smallest delay word. Twenty seconds covers the longest envelope release. */
static int rr_sleep_frames(size_t state_bytes, double rate) {
  double frames = fmax((double)(state_bytes / 2), ceil(20.0 * rate));
  return frames < INT_MAX ? (int)frames : INT_MAX;
}

#define RR_BEAT_0(raw, beat) (void)(beat)
#define RR_BEAT_1(raw, beat) (raw).beat_ms = (beat)
#define RR_ALIGN_0(module)
#define RR_ALIGN_1(module)                                                                         \
  static void rr_##module##_move(void *p, double position) {                                       \
    rr_##module##_instance *x = p;                                                                 \
    module##_align(&x->state, &x->config, position);                                               \
  }
#define RR_CALLBACK_0(module) NULL
#define RR_CALLBACK_1(module) rr_##module##_move

#ifndef RR_PROCESS_F32
#define RR_PROCESS_F32(module, state, config, l, r, out_l, out_r, frames)                          \
  module##_process_f32(state, config, l, r, out_l, out_r, frames)
#endif

#define RR_ENGINE(module, raw_type, setup, beat, alignable, glide, fade)                           \
  typedef struct {                                                                                 \
    module##_config config;                                                                        \
    module##_state state;                                                                          \
  } rr_##module##_instance;                                                                        \
  static int rr_##module##_configure(void *p, const rr_effect *e, unsigned rate,                   \
                                     const int *values, double ms) {                               \
    rr_##module##_instance *x = p;                                                                 \
    if (!x || !e || !e->engine || e->engine->configure != rr_##module##_configure || !values)      \
      return 0;                                                                                    \
    raw_type raw = {0};                                                                            \
    rr_fill(e, values, &raw, sizeof raw);                                                          \
    RR_BEAT_##beat(raw, ms);                                                                       \
    module##_config next = {0};                                                                    \
    setup(module, rate, raw, next);                                                                \
    x->config = next;                                                                              \
    return 1;                                                                                      \
  }                                                                                                \
  static void rr_##module##_reset(void *p) {                                                       \
    rr_##module##_instance *x = p;                                                                 \
    module##_state_init(&x->state, &x->config);                                                    \
  }                                                                                                \
  static void rr_##module##_copy(void *dst, const void *src) {                                     \
    memmove(dst, src, sizeof(rr_##module##_instance));                                             \
  }                                                                                                \
  static void rr_##module##_render(void *p, const float *l, const float *r, float *out_l,          \
                                   float *out_r, size_t frames) {                                  \
    rr_##module##_instance *x = p;                                                                 \
    RR_PROCESS_F32(module, &x->state, &x->config, l, r, out_l, out_r, frames);                     \
  }                                                                                                \
  static int rr_##module##_sleep(double rate) {                                                    \
    return rr_sleep_frames(sizeof(module##_state), rate);                                          \
  }                                                                                                \
  RR_ALIGN_##alignable(module) static const rr_engine rr_##module##_engine = {                     \
      .bytes = sizeof(rr_##module##_instance),                                                     \
      .takesBeat = beat,                                                                           \
      .alignInBeats = RR_BEAT_CLOCK,                                                               \
      .glideSeconds = glide,                                                                       \
      .fadeSeconds = fade,                                                                         \
      .sleepFrames = rr_##module##_sleep,                                                          \
      .configure = rr_##module##_configure,                                                        \
      .reset = rr_##module##_reset,                                                                \
      .copy = rr_##module##_copy,                                                                  \
      .process = rr_##module##_render,                                                             \
      .align = RR_CALLBACK_##alignable(module),                                                    \
  }
