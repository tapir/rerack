/* Configuration 4's raw knobs and their conversion to the words its message
 * handlers stage. */
#ifndef IFX_CHORUS8_SETUP_H
#define IFX_CHORUS8_SETUP_H

#include "ifx_base.h"
#include "ifx_chorus8.h"

#define IFX_CHORUS8_SETUP_KNOBS(X)                                                                 \
  X(chorus_level, chorus_level, "CHORUS LVL", 0, 58, 44)                                           \
  X(direct_left, direct_left, "L DIR LVL", 0, 58, 42)                                              \
  X(direct_right, direct_right, "R DIR LVL", 0, 58, 42)                                            \
  X(direct_hush, direct_hush, "DIRECT HUSH", 0, 1, 0)                                              \
  X(analog_direct, analog_direct, "ANALOG DIRECT", 0, 1, 1)                                        \
  X(output_level, output_level, "OUTPUT LEVEL", 0, 100, 100)                                       \
  X(regen_left, regen_left, "REGEN L", 0, 58, 0)                                                   \
  X(regen_right, regen_right, "REGEN R", 0, 58, 3)                                                 \
  X(hush, hush, "HUSH I/O", 0, 1, 1)                                                               \
  X(hush_threshold, hush_threshold, "EXP THRESH", 0, 24, 8)                                        \
  X(hush_release, hush_release, "REL RATE", 0, 9, 5)                                               \
  X(level1, level1, "LEVEL 1", 0, 58, 58)                                                          \
  X(pan1, pan1, "PAN 1", 0, 100, 0)                                                                \
  X(delay1, delay1, "DELAY 1", 0, 209, 5)                                                          \
  X(depth1, depth1, "DEPTH 1", 0, 100, 41)                                                         \
  X(rate1, rate1, "RATE 1", 0, 254, 25)                                                            \
  X(level2, level2, "LEVEL 2", 0, 58, 58)                                                          \
  X(pan2, pan2, "PAN 2", 0, 100, 0)                                                                \
  X(delay2, delay2, "DELAY 2", 0, 209, 20)                                                         \
  X(depth2, depth2, "DEPTH 2", 0, 100, 41)                                                         \
  X(rate2, rate2, "RATE 2", 0, 254, 21)                                                            \
  X(level3, level3, "LEVEL 3", 0, 58, 58)                                                          \
  X(pan3, pan3, "PAN 3", 0, 100, 0)                                                                \
  X(delay3, delay3, "DELAY 3", 0, 209, 30)                                                         \
  X(depth3, depth3, "DEPTH 3", 0, 100, 36)                                                         \
  X(rate3, rate3, "RATE 3", 0, 254, 5)                                                             \
  X(level4, level4, "LEVEL 4", 0, 58, 58)                                                          \
  X(pan4, pan4, "PAN 4", 0, 100, 0)                                                                \
  X(delay4, delay4, "DELAY 4", 0, 209, 60)                                                         \
  X(depth4, depth4, "DEPTH 4", 0, 100, 39)                                                         \
  X(rate4, rate4, "RATE 4", 0, 254, 73)                                                            \
  X(level5, level5, "LEVEL 5", 0, 58, 58)                                                          \
  X(pan5, pan5, "PAN 5", 0, 100, 100)                                                              \
  X(delay5, delay5, "DELAY 5", 0, 209, 30)                                                         \
  X(depth5, depth5, "DEPTH 5", 0, 100, 40)                                                         \
  X(rate5, rate5, "RATE 5", 0, 254, 38)                                                            \
  X(level6, level6, "LEVEL 6", 0, 58, 58)                                                          \
  X(pan6, pan6, "PAN 6", 0, 100, 100)                                                              \
  X(delay6, delay6, "DELAY 6", 0, 209, 120)                                                        \
  X(depth6, depth6, "DEPTH 6", 0, 100, 43)                                                         \
  X(rate6, rate6, "RATE 6", 0, 254, 42)                                                            \
  X(level7, level7, "LEVEL 7", 0, 58, 46)                                                          \
  X(pan7, pan7, "PAN 7", 0, 100, 100)                                                              \
  X(delay7, delay7, "DELAY 7", 0, 209, 140)                                                        \
  X(depth7, depth7, "DEPTH 7", 0, 100, 37)                                                         \
  X(rate7, rate7, "RATE 7", 0, 254, 10)                                                            \
  X(level8, level8, "LEVEL 8", 0, 58, 34)                                                          \
  X(pan8, pan8, "PAN 8", 0, 100, 100)                                                              \
  X(delay8, delay8, "DELAY 8", 0, 209, 160)                                                        \
  X(depth8, depth8, "DEPTH 8", 0, 100, 32)                                                         \
  X(rate8, rate8, "RATE 8", 0, 254, 35)

typedef struct {
  int chorus_level;       /* 0..58: CHORUS LVL */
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
  int level1;             /* 0..58: LEVEL 1 */
  int pan1;               /* 0..100: PAN 1 */
  int delay1;             /* 0..209: DELAY 1, 2 ms steps */
  int depth1;             /* 0..100: DEPTH 1 */
  int rate1;              /* 0..254: RATE 1 */
  int level2;
  int pan2;
  int delay2;
  int depth2;
  int rate2;
  int level3;
  int pan3;
  int delay3;
  int depth3;
  int rate3;
  int level4;
  int pan4;
  int delay4;
  int depth4;
  int rate4;
  int level5;
  int pan5;
  int delay5;
  int depth5;
  int rate5;
  int level6;
  int pan6;
  int delay6;
  int depth6;
  int rate6;
  int level7;
  int pan7;
  int delay7;
  int depth7;
  int rate7;
  int level8;
  int pan8;
  int delay8;
  int depth8;
  int rate8;
} ifx_chorus8_setup_raw;

int ifx_chorus8_setup_config(const ifx_chorus8_setup_raw *raw, ifx_chorus8_config *config);

#endif /* IFX_CHORUS8_SETUP_H */
