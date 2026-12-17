/* Ultra-Tap's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 *
 * The twelve tap delays each take 0..800.0 ms, the panel handler's inline
 * maximum; there is no sum limit. The MIDI path the library follows accepts any
 * sum, while the panel's "OOPS, no delay left" check (1450.0 ms of taps and
 * all-pass delays) is panel-only.
 */
#ifndef H35K_ULTRATAP_SETUP_H
#define H35K_ULTRATAP_SETUP_H

#include "h35k_ultratap.h"

#define H35K_ULTRATAP_SETUP_KNOBS(X)                                                               \
  X(left_mix, left_mix, "left mix", 0, 100, 100)                                                   \
  X(right_mix, right_mix, "right mix", 0, 100, 100)                                                \
  X(length, length, "length", 1, 100, 100)                                                         \
  X(diffusor, diffusor, "diffusor", 0, 100, 0)                                                     \
  X(width, width, "width", -100, 100, 100)                                                         \
  X(stereo, stereo, "stereo/mono", 0, 1, 0)                                                        \
  X(spacing, spacing, "spacing", 0, 6, 0)                                                          \
  X(weights, weights, "weights", 0, 6, 0)                                                          \
  X(pans, pans, "pans", 0, 9, 0)                                                                   \
  X(tap_delay_0, tap_delay[0], "tap delay 1", 0, 8000, 1)                                          \
  X(tap_delay_1, tap_delay[1], "tap delay 2", 0, 8000, 2)                                          \
  X(tap_delay_2, tap_delay[2], "tap delay 3", 0, 8000, 4)                                          \
  X(tap_delay_3, tap_delay[3], "tap delay 4", 0, 8000, 8)                                          \
  X(tap_delay_4, tap_delay[4], "tap delay 5", 0, 8000, 16)                                         \
  X(tap_delay_5, tap_delay[5], "tap delay 6", 0, 8000, 32)                                         \
  X(tap_delay_6, tap_delay[6], "tap delay 7", 0, 8000, 64)                                         \
  X(tap_delay_7, tap_delay[7], "tap delay 8", 0, 8000, 128)                                        \
  X(tap_delay_8, tap_delay[8], "tap delay 9", 0, 8000, 256)                                        \
  X(tap_delay_9, tap_delay[9], "tap delay 10", 0, 8000, 512)                                       \
  X(tap_delay_10, tap_delay[10], "tap delay 11", 0, 8000, 1024)                                    \
  X(tap_delay_11, tap_delay[11], "tap delay 12", 0, 8000, 2048)                                    \
  X(tap_level_0, tap_level[0], "tap level 1", -1000, 1000, 80)                                     \
  X(tap_level_1, tap_level[1], "tap level 2", -1000, 1000, -160)                                   \
  X(tap_level_2, tap_level[2], "tap level 3", -1000, 1000, 240)                                    \
  X(tap_level_3, tap_level[3], "tap level 4", -1000, 1000, -320)                                   \
  X(tap_level_4, tap_level[4], "tap level 5", -1000, 1000, 400)                                    \
  X(tap_level_5, tap_level[5], "tap level 6", -1000, 1000, -480)                                   \
  X(tap_level_6, tap_level[6], "tap level 7", -1000, 1000, 560)                                    \
  X(tap_level_7, tap_level[7], "tap level 8", -1000, 1000, -640)                                   \
  X(tap_level_8, tap_level[8], "tap level 9", -1000, 1000, 720)                                    \
  X(tap_level_9, tap_level[9], "tap level 10", -1000, 1000, -800)                                  \
  X(tap_level_10, tap_level[10], "tap level 11", -1000, 1000, 880)                                 \
  X(tap_level_11, tap_level[11], "tap level 12", -1000, 1000, -960)                                \
  X(pan_0, pan[0], "pan 1", -11, 11, -11)                                                          \
  X(pan_1, pan[1], "pan 2", -11, 11, -9)                                                           \
  X(pan_2, pan[2], "pan 3", -11, 11, -7)                                                           \
  X(pan_3, pan[3], "pan 4", -11, 11, -5)                                                           \
  X(pan_4, pan[4], "pan 5", -11, 11, -3)                                                           \
  X(pan_5, pan[5], "pan 6", -11, 11, -1)                                                           \
  X(pan_6, pan[6], "pan 7", -11, 11, 1)                                                            \
  X(pan_7, pan[7], "pan 8", -11, 11, 3)                                                            \
  X(pan_8, pan[8], "pan 9", -11, 11, 5)                                                            \
  X(pan_9, pan[9], "pan 10", -11, 11, 7)                                                           \
  X(pan_10, pan[10], "pan 11", -11, 11, 9)                                                         \
  X(pan_11, pan[11], "pan 12", -11, 11, 11)                                                        \
  X(allpass_0, allpass[0], "allpass 1", 0, 8000, 1287)                                             \
  X(allpass_1, allpass[1], "allpass 2", 0, 8000, 1413)                                             \
  X(allpass_2, allpass[2], "allpass 3", 0, 8000, 1667)                                             \
  X(allpass_3, allpass[3], "allpass 4", 0, 8000, 1891)                                             \
  X(feedback, feedback, "feedback", -100, 99, 30)                                                  \
  X(fb_tap, fb_tap, "fb tap", 1, 12, 12)

typedef struct {
  int left_mix;      /* 0..100 %: dry to wet */
  int right_mix;     /* 0..100 %: dry to wet */
  int length;        /* 1..100 %: scales every tap delay */
  int diffusor;      /* 0..100 % */
  int width;         /* -100..100 % */
  int stereo;        /* 0..1: stereo, mono */
  int spacing;       /* 0..6: off or six Quickset shapes */
  int weights;       /* 0..6: off or six Quickset shapes */
  int pans;          /* 0..9: off or nine Quickset patterns */
  int tap_delay[12]; /* 0..8000 tenths of ms */
  int tap_level[12]; /* -1000..1000 tenths of a percent */
  int pan[12];       /* -11..11: hard left..hard right */
  int allpass[4];    /* 0..8000 tenths of ms */
  int feedback;      /* -100..99 %, 0 = one repeat, -100 = infinite */
  int fb_tap;        /* 1..12 */
} h35k_ultratap_setup_raw;

int h35k_ultratap_setup_config(const h35k_ultratap_setup_raw *raw, h35k_ultratap_config *config);

#endif /* H35K_ULTRATAP_SETUP_H */
