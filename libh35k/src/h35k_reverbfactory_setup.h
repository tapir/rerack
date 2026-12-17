/* Reverb Factory's knobs to its config: the page conversions and the DSP words
 * they send, in the firmware's knob order.
 */
#ifndef H35K_REVERBFACTORY_SETUP_H
#define H35K_REVERBFACTORY_SETUP_H

#include "h35k_reverbfactory.h"

#define H35K_REVERBFACTORY_SETUP_KNOBS(X)                                                          \
  X(predelay, predelay, "predelay", 0, 500, 30)                                                    \
  X(on_decay, on_decay, "on decay", 0, 74, 20)                                                     \
  X(off_decay, off_decay, "off decay", 0, 74, 20)                                                  \
  X(gate_time, gate_time, "gate time", 0, 250, 3)                                                  \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(on_low_freq, on_low_freq, "on l freq", 0, 3, 1)                                                \
  X(on_low_db, on_low_db, "on low db", -6, 0, 0)                                                   \
  X(on_high_freq, on_high_freq, "on h freq", 0, 3, 2)                                              \
  X(on_high_db, on_high_db, "on hi db", -6, 0, -3)                                                 \
  X(off_low_freq, off_low_freq, "off l freq", 0, 3, 1)                                             \
  X(off_low_db, off_low_db, "off low db", -6, 0, 0)                                                \
  X(off_high_freq, off_high_freq, "off h freq", 0, 3, 2)                                           \
  X(off_high_db, off_high_db, "off hi db", -6, 0, -3)                                              \
  X(speed, speed, "speed", 0, 100, 20)                                                             \
  X(threshold, threshold, "threshold", 1, 100, 30)                                                 \
  X(enable, enable, "enable", 0, 1, 0)                                                             \
  X(delay_0, delay[0], "delay 1", 0, 65535, 1409)                                                  \
  X(delay_1, delay[1], "delay 2", 0, 65535, 1637)                                                  \
  X(delay_2, delay[2], "delay 3", 0, 65535, 1831)                                                  \
  X(delay_3, delay[3], "delay 4", 0, 65535, 2017)                                                  \
  X(delay_4, delay[4], "delay 5", 0, 65535, 2309)                                                  \
  X(delay_5, delay[5], "delay 6", 0, 65535, 2543)

typedef struct {
  int predelay;      /* 0..500 ms */
  int on_decay;      /* 0..74: decay while the gate is open, .1 s up to inf.+5 */
  int off_decay;     /* 0..74: decay while the gate is closed */
  int gate_time;     /* 0..250: 0..25.0 s the gate holds open once the input falls */
  int mix;           /* 0..100 %: dry to wet */
  int on_low_freq;   /* 0..3: 50, 100, 200, 400 Hz */
  int on_low_db;     /* -6..0 dB */
  int on_high_freq;  /* 0..3: 2, 4, 8, 12 kHz */
  int on_high_db;    /* -6..0 dB */
  int off_low_freq;  /* 0..3: 50, 100, 200, 400 Hz */
  int off_low_db;    /* -6..0 dB */
  int off_high_freq; /* 0..3: 2, 4, 8, 12 kHz */
  int off_high_db;   /* -6..0 dB */
  int speed;         /* 0..100: how long the input must pass Threshold */
  int threshold;     /* 1..100 % */
  int enable;        /* 0..1: gate disabled, enabled */
  int delay[6];      /* 0..65535 samples per line; the panel stops at 5000, programs go on */
} h35k_reverbfactory_setup_raw;

int h35k_reverbfactory_setup_config(const h35k_reverbfactory_setup_raw *raw,
                                    h35k_reverbfactory_config *config);

#endif /* H35K_REVERBFACTORY_SETUP_H */
