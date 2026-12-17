/* Recorder entry points and the firmware side of the fixture framework. The
 * recorder writes <path>.tmp and renames it on success, and prints one summary
 * line. It links against whatever dp4_firmware_ops objects dp4_effects.h lists, so
 * the device emulator is one adapter among others and never a dependency of the
 * framework itself.
 */
#ifndef DP4_RECORD_H
#define DP4_RECORD_H

#include "dp4_effect.h"

typedef struct dp4_firmware dp4_firmware; /* each adapter defines its own struct */

typedef struct {
  const dp4_effect *effect;
  /* A fresh instance with the effect loaded, every knob at its default and the ESP
   * at rest: NULL on failure, after a message on stderr. */
  dp4_firmware *(*open)(void);
  /* One knob turn the device's way: the raw value into the unit's value array,
   * clamped to the parameter's window, then the OS's own parameter code staged
   * again. 0 on success. */
  int (*set_knob)(dp4_firmware *firmware, unsigned knob, int value);
  /* The setup words as the firmware staged them for the knob values applied so
   * far, in the effect's own order. */
  int (*words)(dp4_firmware *firmware, int32_t *words);
  /* One ESP pass on a Q15 input pair, giving that pass's Q15 output pair. */
  int (*frame)(dp4_firmware *firmware, int32_t left, int32_t right, int32_t *out_left,
               int32_t *out_right);
  void (*close)(dp4_firmware *firmware);
} dp4_firmware_ops;

int dp4_record_effect(const dp4_firmware_ops *ops, const char *path);

/* The generic device adapter, implemented once in
 * reverse_engineering/harness/dp4_firmware.cpp: the OS image on the harness board
 * computes the host writes, a fresh ESP core replays them and runs the audio, all of
 * it driven by the dp4_effect description. A per-effect firmware file is one
 * DP4_FIRMWARE_GENERIC line. */
#ifdef __cplusplus
extern "C" {
#endif

dp4_firmware *dp4_firmware_generic_open(const dp4_effect *effect);
int dp4_firmware_generic_set_knob(dp4_firmware *firmware, unsigned knob, int value);
int dp4_firmware_generic_words(dp4_firmware *firmware, int32_t *words);
int dp4_firmware_generic_frame(dp4_firmware *firmware, int32_t left, int32_t right,
                               int32_t *out_left, int32_t *out_right);
void dp4_firmware_generic_close(dp4_firmware *firmware);

#ifdef __cplusplus
}
#endif

/* For an effect whose description object is dp4_effect_<name>: a static open
 * function bound to it and the ops table dp4_record.c links. */
#define DP4_FIRMWARE_GENERIC(name)                                                                 \
  static dp4_firmware *dp4_firmware_##name##_open(void);                                           \
  const dp4_firmware_ops dp4_firmware_##name = {                                                   \
      .effect = &dp4_effect_##name,                                                                \
      .open = dp4_firmware_##name##_open,                                                          \
      .set_knob = dp4_firmware_generic_set_knob,                                                   \
      .words = dp4_firmware_generic_words,                                                         \
      .frame = dp4_firmware_generic_frame,                                                         \
      .close = dp4_firmware_generic_close,                                                         \
  };                                                                                               \
  static dp4_firmware *dp4_firmware_##name##_open(void) {                                          \
    return dp4_firmware_generic_open(&dp4_effect_##name);                                          \
  }

#define DP4_FIRMWARE_DECLARE(name) extern const dp4_firmware_ops dp4_firmware_##name;
DP4_EFFECTS(DP4_FIRMWARE_DECLARE)
#undef DP4_FIRMWARE_DECLARE

#endif /* DP4_RECORD_H */
