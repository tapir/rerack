/* Configuration 5's raw knobs and their conversion to the words its message
 * handlers stage. */
#ifndef IFX_PITCH_SETUP_H
#define IFX_PITCH_SETUP_H

#include "ifx_base.h"
#include "ifx_pitch.h"

#define IFX_PITCH_SETUP_KNOBS(X)                                                                   \
  X(pitch_level, pitch_level, "PSHIFT LVL", 0, 58, 46)                                             \
  X(direct_left, direct_left, "L DIR LVL", 0, 58, 46)                                              \
  X(direct_right, direct_right, "R DIR LVL", 0, 58, 46)                                            \
  X(direct_hush, direct_hush, "DIRECT HUSH", 0, 1, 0)                                              \
  X(analog_direct, analog_direct, "ANALOG DIRECT", 0, 1, 1)                                        \
  X(output_level, output_level, "OUTPUT LEVEL", 0, 100, 100)                                       \
  X(regen_left, regen_left, "REGEN L", 0, 58, 0)                                                   \
  X(regen_right, regen_right, "REGEN R", 0, 58, 0)                                                 \
  X(hush, hush, "HUSH I/O", 0, 1, 1)                                                               \
  X(hush_threshold, hush_threshold, "EXP THRESH", 0, 24, 8)                                        \
  X(hush_release, hush_release, "REL RATE", 0, 9, 5)                                               \
  X(pitch1, pitch1, "PITCH 1", 0, 180, 85)                                                         \
  X(fine1, fine1, "FINE 1", 0, 40, 20)                                                             \
  X(level1, level1, "LEVEL 1", 0, 58, 58)                                                          \
  X(pan1, pan1, "PAN 1", 0, 100, 25)                                                               \
  X(delay1, delay1, "DELAY 1", 0, 209, 0)                                                          \
  X(pitch2, pitch2, "PITCH 2", 0, 180, 145)                                                        \
  X(fine2, fine2, "FINE 2", 0, 40, 20)                                                             \
  X(level2, level2, "LEVEL 2", 0, 58, 58)                                                          \
  X(pan2, pan2, "PAN 2", 0, 100, 75)                                                               \
  X(delay2, delay2, "DELAY 2", 0, 209, 0)                                                          \
  X(pitch3, pitch3, "PITCH 3", 0, 180, 105)                                                        \
  X(fine3, fine3, "FINE 3", 0, 40, 20)                                                             \
  X(level3, level3, "LEVEL 3", 0, 58, 58)                                                          \
  X(pan3, pan3, "PAN 3", 0, 100, 25)                                                               \
  X(delay3, delay3, "DELAY 3", 0, 209, 0)                                                          \
  X(pitch4, pitch4, "PITCH 4", 0, 180, 145)                                                        \
  X(fine4, fine4, "FINE 4", 0, 40, 36)                                                             \
  X(level4, level4, "LEVEL 4", 0, 58, 58)                                                          \
  X(pan4, pan4, "PAN 4", 0, 100, 75)                                                               \
  X(delay4, delay4, "DELAY 4", 0, 209, 0)

typedef struct {
  int pitch_level;        /* 0..58: PSHIFT LVL */
  int direct_left;        /* 0..58: L DIR LVL */
  int direct_right;       /* 0..58: R DIR LVL */
  int direct_hush;        /* 0..1: PRE or POST */
  int analog_direct;      /* 0..1: the analog direct path off or on, heard at DIRECT HUSH PRE */
  int output_level;       /* 0..100: OUTPUT LEVEL, percent; 100 passes the output unchanged */
  int regen_left;         /* 0..58: REGEN L */
  int regen_right;        /* 0..58: REGEN R */
  int hush;               /* 0..1: HUSH I/O */
  int hush_threshold;     /* 0..24: EXP THRESH */
  int hush_release;       /* 0..9: REL RATE */
  int pitch1;             /* 0..180: PITCH 1, 20-cent steps */
  int fine1;              /* 0..40: FINE 1, 1-cent steps */
  int level1;             /* 0..58: LEVEL 1 */
  int pan1;               /* 0..100: PAN 1 */
  int delay1;             /* 0..209: DELAY 1, 2 ms steps */
  int pitch2;
  int fine2;
  int level2;
  int pan2;
  int delay2;
  int pitch3;
  int fine3;
  int level3;
  int pan3;
  int delay3;
  int pitch4;
  int fine4;
  int level4;
  int pan4;
  int delay4;
} ifx_pitch_setup_raw;

int ifx_pitch_setup_config(const ifx_pitch_setup_raw *raw, ifx_pitch_config *config);

#endif /* IFX_PITCH_SETUP_H */
