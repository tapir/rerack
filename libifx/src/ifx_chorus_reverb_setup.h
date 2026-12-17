/* Configuration 0's raw knobs and their conversion to the words its message
 * handlers stage. */
#ifndef IFX_CHORUS_REVERB_SETUP_H
#define IFX_CHORUS_REVERB_SETUP_H

#include "ifx_base.h"
#include "ifx_chorus_reverb.h"

#define IFX_CHORUS_REVERB_SETUP_KNOBS(X)                                                           \
  X(effects_level, effects_level, "EFFECTS LVL", 0, 58, 46)                                        \
  X(direct_left, direct_left, "L DIR LVL", 0, 58, 46)                                              \
  X(direct_right, direct_right, "R DIR LVL", 0, 58, 46)                                            \
  X(direct_hush, direct_hush, "DIRECT HUSH", 0, 1, 0)                                              \
  X(analog_direct, analog_direct, "ANALOG DIRECT", 0, 1, 1)                                        \
  X(output_level, output_level, "OUTPUT LEVEL", 0, 100, 100)                                       \
  X(chorus_level, chorus_level, "CHORUS LVL", 0, 58, 58)                                           \
  X(delay_level, delay_level, "DELAY LVL", 0, 58, 32)                                              \
  X(reverb_level, reverb_level, "REVERB LVL", 0, 58, 58)                                           \
  X(regen_left, regen_left, "REGEN L", 0, 58, 0)                                                   \
  X(regen_right, regen_right, "REGEN R", 0, 58, 41)                                                \
  X(hush, hush, "HUSH I/O", 0, 1, 1)                                                               \
  X(hush_threshold, hush_threshold, "EXP THRESH", 0, 24, 8)                                        \
  X(hush_release, hush_release, "REL RATE", 0, 9, 5)                                               \
  X(level1, level1, "LEVEL 1", 0, 58, 58)                                                          \
  X(pan1, pan1, "PAN 1", 0, 100, 0)                                                                \
  X(delay1, delay1, "DELAY 1", 0, 209, 0)                                                          \
  X(depth1, depth1, "DEPTH 1", 0, 100, 36)                                                         \
  X(rate1, rate1, "RATE 1", 0, 254, 12)                                                            \
  X(level2, level2, "LEVEL 2", 0, 58, 58)                                                          \
  X(pan2, pan2, "PAN 2", 0, 100, 100)                                                              \
  X(delay2, delay2, "DELAY 2", 0, 209, 0)                                                          \
  X(depth2, depth2, "DEPTH 2", 0, 100, 40)                                                         \
  X(rate2, rate2, "RATE 2", 0, 254, 30)                                                            \
  X(level3, level3, "LEVEL 3", 0, 58, 58)                                                          \
  X(pan3, pan3, "PAN 3", 0, 100, 0)                                                                \
  X(delay3, delay3, "DELAY 3", 0, 209, 88)                                                         \
  X(depth3, depth3, "DEPTH 3", 0, 100, 0)                                                          \
  X(rate3, rate3, "RATE 3", 0, 254, 0)                                                             \
  X(level4, level4, "LEVEL 4", 0, 58, 58)                                                          \
  X(pan4, pan4, "PAN 4", 0, 100, 100)                                                              \
  X(delay4, delay4, "DELAY 4", 0, 209, 176)                                                        \
  X(depth4, depth4, "DEPTH 4", 0, 100, 0)                                                          \
  X(rate4, rate4, "RATE 4", 0, 254, 0)                                                             \
  X(ducker, ducker, "DUCKER", 0, 3, 0)                                                             \
  X(ducker_sensitivity, ducker_sensitivity, "SENSITIVITY", 0, 24, 0)                               \
  X(ducker_attenuation, ducker_attenuation, "ATTENUATION", 0, 58, 58)                              \
  X(ducker_release, ducker_release, "RELEASE RATE", 0, 19, 0)                                      \
  X(rev_input, rev_input, "REV INPUT", 0, 1, 1)                                                    \
  X(dir_in_pan, dir_in_pan, "DIR IN PAN", 0, 100, 30)                                              \
  X(mix_dir_dly, mix_dir_dly, "MIX DIR/DLY", 0, 100, 10)                                           \
  X(reverb_decay, reverb_decay, "REV DECAY", 0, 99, 71)                                            \
  X(hf_damp, hf_damp, "RV HF DAMP", 0, 99, 18)

typedef struct {
  int effects_level;      /* 0..58: EFFECTS LVL */
  int direct_left;        /* 0..58: L DIR LVL */
  int direct_right;       /* 0..58: R DIR LVL */
  int direct_hush;        /* 0..1: PRE or POST */
  int analog_direct;      /* 0..1: the analog direct path off or on, heard at DIRECT HUSH PRE */
  int output_level;       /* 0..100: OUTPUT LEVEL, percent; 100 passes the output unchanged */
  int chorus_level;       /* 0..58: CHORUS LVL */
  int delay_level;        /* 0..58: DELAY LVL */
  int reverb_level;       /* 0..58: REVERB LVL */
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
  int ducker;             /* 0..3: Off, Dly, Rev or Both */
  int ducker_sensitivity; /* 0..24: SENSITIVITY */
  int ducker_attenuation; /* 0..58: ATTENUATION */
  int ducker_release;     /* 0..19: RELEASE RATE */
  int rev_input;          /* 0..1: Muted or Active */
  int dir_in_pan;         /* 0..100: DIR IN PAN */
  int mix_dir_dly;        /* 0..100: MIX DIR/DLY */
  int reverb_decay;       /* 0..99: REV DECAY */
  int hf_damp;            /* 0..99: RV HF DAMP */
} ifx_chorus_reverb_setup_raw;

int ifx_chorus_reverb_setup_config(const ifx_chorus_reverb_setup_raw *raw,
                                   ifx_chorus_reverb_config *config);

#endif /* IFX_CHORUS_REVERB_SETUP_H */
