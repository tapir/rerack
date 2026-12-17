/* Reverb 4 setup from raw knob values and the selected Reverb Type. */
#ifndef R4K_REVERB4_SETUP_H
#define R4K_REVERB4_SETUP_H

#include "r4k_base.h"
#include "r4k_reverb4.h"

#define R4K_REVERB4_SETUP_KNOBS(X)                                                                 \
  X(decay, decay, "Decay", 1, 290, 126)                                                            \
  X(pre_delay, pre_delay, "Pre Delay", 0, 150, 20)                                                 \
  X(diffuse, diffuse, "Diffuse", -50, 50, 0)                                                       \
  X(lo_color, lo_color, "Lo Color", -50, 50, -3)                                                   \
  X(hi_color, hi_color, "Hi Color", -50, 50, -16)                                                  \
  X(hi_factor, hi_factor, "Hi Factor", -25, 25, -10)                                               \
  X(tweak, tweak, "Tweak", -25, 25, 0)                                                             \
  X(mod_type, mod_type, "Mod Type", 0, 2, 1)                                                       \
  X(mod_rate, mod_rate, "Mod Rate", -25, 25, 0)                                                    \
  X(mod_depth, mod_depth, "Mod Depth", -25, 25, 0)                                                 \
  X(early_level, early_level, "Early Level", -100, 0, -20)                                         \
  X(reverb_level, reverb_level, "Reverb Level", -100, 0, 0)                                        \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)                                                 \
  X(reverb_type, reverb_type, "Reverb Type", 0, 13, 1)

typedef struct {
  int decay;        /* 1..290: master decay */
  int pre_delay;    /* 0..150 ms */
  int diffuse;      /* -50..50 */
  int lo_color;     /* -50..50 */
  int hi_color;     /* -50..50 */
  int hi_factor;    /* -25..25 */
  int tweak;        /* -25..25 */
  int mod_type;     /* 0..2 */
  int mod_rate;     /* -25..25 */
  int mod_depth;    /* -25..25 */
  int early_level;  /* -100..0 dB */
  int reverb_level; /* -100..0 dB */
  int dry_level;    /* firmware level code -100..0; -100 is off */
  int reverb_type;  /* 0..13 */
} r4k_reverb4_setup_raw;

/* The window a RevType offers its Decay, Pre Delay and modulation Type: what
 * the device's effect bind accepts for the three knobs. */
typedef struct {
  int decay_min;
  int decay_max;
  int pre_delay_min;
  int pre_delay_max;
  int mod_type_min;
  int mod_type_max;
} r4k_reverb4_window;

/* 0 on success; -1 for a NULL argument or a context without a rate. Every
 * knob is forced into its descriptor window. Decay, Pre Delay and the
 * modulation Type keep the stored words even when they fall outside the
 * window their type offers, which is the word set a preset load stages; use
 * r4k_reverb4_setup_type_clamp for the type windows the effect bind applies. */
int r4k_reverb4_setup_config(const r4k_context *context, const r4k_reverb4_setup_raw *raw,
                             r4k_reverb4_config *config);

/* The three windows the type offers. False for a NULL argument or a type
 * outside 0..13. */
bool r4k_reverb4_setup_window(int reverb_type, r4k_reverb4_window *window);

/* The type half of the device's effect bind: resolves the type, then forces
 * Decay, Pre Delay and the modulation Type into its window. setup_config
 * already applies the panel windows to every knob. 0 on success; -1 for a
 * NULL argument. */
int r4k_reverb4_setup_type_clamp(r4k_reverb4_setup_raw *raw);

#endif /* R4K_REVERB4_SETUP_H */
