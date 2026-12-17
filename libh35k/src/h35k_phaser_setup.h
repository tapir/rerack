/* Phaser's knobs to its config: the page conversions and the DSP words they
 * send, in the firmware's knob order.
 */
#ifndef H35K_PHASER_SETUP_H
#define H35K_PHASER_SETUP_H

#include "h35k_phaser.h"

#define H35K_PHASER_SETUP_KNOBS(X)                                                                 \
  X(mix, mix, "mix", 0, 100, 100)                                                                  \
  X(feedback, feedback, "feedback", -100, 100, 63)                                                 \
  X(sweep_rate, sweep_rate, "swp rate", 0, 10000, 22)                                              \
  X(env_decay, env_decay, "env rate", 0, 100, 41)                                                  \
  X(adsr_rate, adsr_rate, "adsrrate", 0, 1000, 1000)                                               \
  X(mode, mode, "mode", 0, 2, 0)                                                                   \
  X(sweep_bottom, sweep_bottom, "botmfreq", 0, 1000, 0)                                            \
  X(sweep_top, sweep_top, "top freq", 0, 1000, 1000)                                               \
  X(adsr_attack, adsr_attack, "attack", 0, 10000, 160)                                             \
  X(adsr_decay, adsr_decay, "decay", 0, 10000, 130)                                                \
  X(adsr_sustain, adsr_sustain, "sustain", 0, 1000, 300)                                           \
  X(adsr_release, adsr_release, "release", 0, 10000, 15)                                           \
  X(attack_threshold, attack_threshold, "a thresh", 0, 100, 60)                                    \
  X(release_threshold, release_threshold, "r thresh", 0, 100, 40)                                  \
  X(env_channel, env_channel, "env=ch 1", 0, 1, 0)                                                 \
  X(env_exponential, env_exponential, "env exp", 0, 1, 1)

typedef struct {
  int mix;               /* 0..100 %: dry to wet */
  int feedback;          /* -100..100 % */
  int sweep_rate;        /* 0..10000: hundredths, the ramp's rate (mode 0) */
  int env_decay;         /* 0..100: the envelope follower's decay rate (mode 1) */
  int adsr_rate;         /* 0..1000: scales the ADSR rates (mode 2) */
  int mode;              /* 0..2: sweep, envelope, ADSR */
  int sweep_bottom;      /* 0..1000: the sweep's bottom frequency */
  int sweep_top;         /* 0..1000: the sweep's top frequency */
  int adsr_attack;       /* 0..10000: hundredths */
  int adsr_decay;        /* 0..10000: hundredths */
  int adsr_sustain;      /* 0..1000: tenths of a percent */
  int adsr_release;      /* 0..10000: hundredths */
  int attack_threshold;  /* 0..100 % */
  int release_threshold; /* 0..100 % */
  int env_channel;       /* 0..1: no effect, the envelope follows the left input at both */
  int env_exponential;   /* 0..1: linear, exponential envelope decay */
} h35k_phaser_setup_raw;

int h35k_phaser_setup_config(const h35k_phaser_setup_raw *raw, h35k_phaser_config *config);

#endif /* H35K_PHASER_SETUP_H */
