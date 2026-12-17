/* Configuration 2's raw knobs and their conversion to the words its message
 * handlers stage. */
#ifndef IFX_REVERB_SETUP_H
#define IFX_REVERB_SETUP_H

#include "ifx_base.h"
#include "ifx_reverb.h"

#define IFX_REVERB_SETUP_KNOBS(X)                                                                  \
  X(reverb_level, reverb_level, "REVERB LVL", 0, 58, 46)                                           \
  X(direct_left, direct_left, "L DIR LVL", 0, 58, 46)                                              \
  X(direct_right, direct_right, "R DIR LVL", 0, 58, 46)                                            \
  X(direct_hush, direct_hush, "DIRECT HUSH", 0, 1, 0)                                              \
  X(analog_direct, analog_direct, "ANALOG DIRECT", 0, 1, 1)                                        \
  X(output_level, output_level, "OUTPUT LEVEL", 0, 100, 100)                                       \
  X(hush, hush, "HUSH I/O", 0, 1, 1)                                                               \
  X(hush_threshold, hush_threshold, "EXP THRESH", 0, 24, 8)                                        \
  X(hush_release, hush_release, "REL RATE", 0, 9, 5)                                               \
  X(reverb_decay, reverb_decay, "REVERB DECAY", 0, 99, 81)                                         \
  X(hf_damp, hf_damp, "RV HF DAMP", 0, 99, 42)                                                     \
  X(low_freq, low_freq, "LOW FREQ", 0, 99, 50)                                                     \
  X(reverb_type, reverb_type, "REV TYPE", 0, 7, 6)                                                 \
  X(dir_in_pan, dir_in_pan, "DIRIN PAN", 0, 100, 49)                                               \
  X(predelay_left, predelay_left, "PREDELAY L", 0, 209, 157)                                       \
  X(predelay_right, predelay_right, "PREDELAY R", 0, 209, 209)                                     \
  X(gate, gate, "GATE", 0, 1, 0)                                                                   \
  X(gate_decay, gate_decay, "GATE DECAY", 0, 31, 0)                                                \
  X(gate_threshold, gate_threshold, "GATE THRESH", 0, 24, 0)                                       \
  X(gate_hold, gate_hold, "HOLD TIME", 0, 99, 0)

typedef struct {
  int reverb_level;     /* 0..58: REVERB LVL */
  int direct_left;      /* 0..58: L DIR LVL */
  int direct_right;     /* 0..58: R DIR LVL */
  int direct_hush;      /* 0..1: PRE or POST */
  int analog_direct;    /* 0..1: the analog direct path off or on, heard at DIRECT HUSH PRE */
  int output_level;     /* 0..100: OUTPUT LEVEL, percent; 100 passes the output unchanged */
  int hush;             /* 0..1: HUSH I/O */
  int hush_threshold;   /* 0..24: EXP THRESH */
  int hush_release;     /* 0..9: REL RATE */
  int reverb_decay;     /* 0..99: REVERB DECAY */
  int hf_damp;          /* 0..99: RV HF DAMP */
  int low_freq;         /* 0..99: LOW FREQ */
  int reverb_type;      /* 0..7: Plate A/B, Room A/B, Hall A/B, Stadium, Dual */
  int dir_in_pan;       /* 0..100: DIRIN PAN, 0 left to 100 right */
  int predelay_left;    /* 0..209: PREDELAY L, 1 ms steps */
  int predelay_right;   /* 0..209: PREDELAY R, 1 ms steps */
  int gate;             /* 0..1: GATE off or on */
  int gate_decay;       /* 0..31: GATE DECAY */
  int gate_threshold;   /* 0..24: GATE THRESH */
  int gate_hold;        /* 0..99: HOLD TIME */
} ifx_reverb_setup_raw;

int ifx_reverb_setup_config(const ifx_reverb_setup_raw *raw, ifx_reverb_config *config);

#endif /* IFX_REVERB_SETUP_H */
