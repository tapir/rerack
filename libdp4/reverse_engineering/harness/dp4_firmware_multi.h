/* The multi-unit half of the recorder's device adapter: the same five operations as
 * tests/dp4_record.h's dp4_firmware_ops, for an effect whose algorithms occupy more
 * than one ESP unit and exchange audio over the board's serial links.
 *
 * reverse_engineering/harness/dp4_firmware.cpp owns the single-unit path; this is a
 * separate translation unit because it drives a chain of cores instead of one. The
 * integration patch makes generic_open() hand units > 1 to these entry points.
 */
#ifndef HARNESS_DP4_FIRMWARE_MULTI_H
#define HARNESS_DP4_FIRMWARE_MULTI_H

#pragma once

#include "dp4_firmware.h"
#include "os_session.h"

struct dp4_multi_unit;

#ifdef __cplusplus
extern "C" {
#endif

/* A fresh instance of a multi-unit effect: the preset recalled onto every unit its
 * class occupies, every knob at the description's default, each unit's writes
 * replayed into its own core, every core released and at rest. NULL on failure,
 * after a message on stderr. */
dp4_multi_unit *dp4_multi_unit_open(const dp4_effect *effect);

int dp4_multi_unit_set_knob(dp4_multi_unit *instance, unsigned knob, int value);
int dp4_multi_unit_words(dp4_multi_unit *instance, int32_t *words);
int dp4_multi_unit_frame(dp4_multi_unit *instance, int32_t left, int32_t right, int32_t *out_left,
                         int32_t *out_right);
void dp4_multi_unit_close(dp4_multi_unit *instance);

/* One knob value as rest_dump stages it, which needs no description: the unit whose
 * value array holds it, the byte offset there, the width and the value. */
struct dp4_knob_value {
  unsigned unit;
  unsigned offset;
  unsigned bytes;
  int value;
};

/* One occupied unit's rest state, for reverse_engineering/harness/rest_dump.cpp. */
struct dp4_multi_rest {
  int unit;    /* the ESP the class put the algorithm on, A = 0 */
  int algorithm;
  int32_t memsiz;
  unsigned char record[0x3c]; /* the unit record's own bytes, header included */
  /* The unit's 34-byte value array as the preset left it, before any knob value was
   * staged: the defaults a unit whose algorithm has no factory preset of its own
   * inherits from the multi-unit preset that loads it. */
  unsigned char values[0x22];
  dp4::esp_state state;
};

/* The recorder's own open() sequence with the description's knob table replaced by a
 * (unit, offset, bytes, value) list: the preset recalled, every occupied unit held,
 * the values staged through the OS's send-all, each unit's writes replayed into a
 * fresh core. `units` is how many the class must occupy, `capacity` what `out` holds;
 * returns the count written, or -1 after a message on stderr. `firmware` names the
 * image directory. */
int dp4_multi_unit_rest(unsigned preset, unsigned preset_class, unsigned units,
                        const char *firmware, const dp4_knob_value *values, unsigned value_count,
                        dp4_multi_rest *out, unsigned capacity);

#ifdef __cplusplus
}
#endif

#endif /* HARNESS_DP4_FIRMWARE_MULTI_H */
