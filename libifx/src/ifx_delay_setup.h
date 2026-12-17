/* Configuration 3's raw knobs and their conversion to the words its message
 * handlers stage. */
#ifndef IFX_DELAY_SETUP_H
#define IFX_DELAY_SETUP_H

#include "ifx_base.h"
#include "ifx_delay.h"

#define IFX_DELAY_SETUP_KNOBS(X)                                                                   \
  X(delay_level, delay_level, "DELAY LVL", 0, 58, 48)                                              \
  X(direct_left, direct_left, "L DIR LVL", 0, 58, 46)                                              \
  X(direct_right, direct_right, "R DIR LVL", 0, 58, 46)                                            \
  X(direct_hush, direct_hush, "DIRECT HUSH", 0, 1, 0)                                              \
  X(analog_direct, analog_direct, "ANALOG DIRECT", 0, 1, 1)                                        \
  X(output_level, output_level, "OUTPUT LEVEL", 0, 100, 100)                                       \
  X(hush, hush, "HUSH I/O", 0, 1, 1)                                                               \
  X(hush_threshold, hush_threshold, "EXP THRESH", 0, 24, 8)                                        \
  X(hush_release, hush_release, "REL RATE", 0, 9, 5)                                               \
  X(delay, delay, "DELAY", 0, 1, 1)                                                                \
  X(mute_type, mute_type, "MUTE TYPE", 0, 2, 0)                                                    \
  X(level1, level1, "LEVEL 1", 0, 58, 58)                                                          \
  X(pan1, pan1, "PAN 1", 0, 100, 0)                                                                \
  X(time1, time1, "DLY TIME1", 0, 150, 75)                                                         \
  X(regen1, regen1, "REGEN 1", 0, 58, 46)                                                          \
  X(level2, level2, "LEVEL 2", 0, 58, 58)                                                          \
  X(pan2, pan2, "PAN 2", 0, 100, 100)                                                              \
  X(time2, time2, "DLY TIME2", 0, 150, 50)                                                         \
  X(regen2, regen2, "REGEN 2", 0, 58, 52)                                                          \
  X(delay_type, delay_type, "D TYPE", 0, 2, 0)                                                     \
  X(hf_damp, hf_damp, "DL HF DAMP", 0, 99, 12)                                                     \
  X(ducker, ducker, "DUCKER", 0, 1, 1)                                                             \
  X(ducker_sensitivity, ducker_sensitivity, "SENSITIVITY", 0, 24, 20)                              \
  X(ducker_attenuation, ducker_attenuation, "ATTENUATION", 0, 58, 19)                              \
  X(ducker_release, ducker_release, "RELEASE RATE", 0, 19, 8)

typedef struct {
  int delay_level;         /* 0..58: DELAY LVL */
  int direct_left;         /* 0..58: L DIR LVL */
  int direct_right;        /* 0..58: R DIR LVL */
  int direct_hush;         /* 0..1: PRE or POST */
  int analog_direct;       /* 0..1: the analog direct path off or on, heard at DIRECT HUSH PRE */
  int output_level;        /* 0..100: OUTPUT LEVEL, percent; 100 passes the output unchanged */
  int hush;                /* 0..1: HUSH I/O */
  int hush_threshold;      /* 0..24: EXP THRESH */
  int hush_release;        /* 0..9: REL RATE */
  int delay;               /* 0..1: DELAY muted or active */
  int mute_type;           /* 0..2: PRE, POST or BOTH */
  int level1;              /* 0..58: LEVEL 1 */
  int pan1;                /* 0..100: PAN 1 */
  int time1;               /* 0..150: DLY TIME 1, 5 ms steps */
  int regen1;              /* 0..58: REGEN 1 */
  int level2;              /* 0..58: LEVEL 2 */
  int pan2;                /* 0..100: PAN 2 */
  int time2;               /* 0..150: DLY TIME 2, 5 ms steps */
  int regen2;              /* 0..58: REGEN 2 */
  int delay_type;          /* 0..2: Stereo, Ping-Pong or 2-Tap */
  int hf_damp;             /* 0..99: DL HF DAMP */
  int ducker;              /* 0..1: DUCKER off or on */
  int ducker_sensitivity;  /* 0..24: SENSITIVITY */
  int ducker_attenuation;  /* 0..58: ATTENUATION */
  int ducker_release;      /* 0..19: RELEASE RATE */
} ifx_delay_setup_raw;

int ifx_delay_setup_config(const ifx_delay_setup_raw *raw, ifx_delay_config *config);

#endif /* IFX_DELAY_SETUP_H */
