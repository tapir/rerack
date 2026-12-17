/* Attack, Hold, Release, Pre Delay, Style, Diffuse, Width, Lo Cut, Hi Cut,
 * Twist Type, Twist Ratio, Wet Level and Dry Level to the NonLin2
 * config: the H8 loader at 0x043ae2 and the coefficient designers it calls.
 *
 * The preset payload stores one big-endian word per knob; this module builds
 * the same X and Y words natively at the context's rate.
 */
#ifndef R4K_NONLIN2_SETUP_H
#define R4K_NONLIN2_SETUP_H

#include "r4k_base.h"
#include "r4k_nonlin2.h"

#define R4K_NONLIN2_SETUP_KNOBS(X)                                                                 \
  X(attack, attack, "Attack", 0, 500, 0)                                                           \
  X(hold, hold, "Hold", 10, 500, 90)                                                               \
  X(release, release, "Release", 0, 500, 91)                                                       \
  X(pre_delay, pre_delay, "Pre Delay", 0, 500, 0)                                                  \
  X(style, style, "Style", 0, 19, 0)                                                               \
  X(diffuse, diffuse, "Diffuse", 0, 100, 100)                                                      \
  X(width, width, "Width", 0, 100, 100)                                                            \
  X(lo_cut, lo_cut, "Lo Cut", 0, 160, 0)                                                           \
  X(hi_cut, hi_cut, "Hi Cut", 128, 240, 184)                                                       \
  X(twist_type, twist_type, "Twist Type", 0, 19, 7)                                                \
  X(twist_ratio, twist_ratio, "Twist Ratio", 0, 100, 0)                                            \
  X(wet_level, wet_level, "Wet Level", -100, 0, 0)                                                 \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)

typedef struct {
  /* Attack, Hold and Release take 0..500, 10..500 and 0..500 ms. Attack is
   * then limited to the time Hold and Release leave in the 500 ms budget. */
  int attack;
  int hold;
  int release;
  int pre_delay;   /* 0..500 ms */
  int style;       /* 0..19: the reverb style */
  int diffuse;     /* 0..100 % */
  int width;       /* 0..100 % */
  int lo_cut;      /* 0..160: 20 Hz..2 kHz, 80 steps a decade */
  int hi_cut;      /* 128..240: 794 Hz..20 kHz on the same curve */
  int twist_type;  /* 0..19: the twist character */
  int twist_ratio; /* 0..100 % */
  int wet_level;   /* -100..0: off at -100, half-dB steps from -80 to 0 */
  int dry_level;   /* same level code as Wet Level */
  bool dry_enabled; /* false keeps the dry path muted */
} r4k_nonlin2_setup_raw;

/* 0 on success; -1 for a NULL argument or a context without a rate. Every
 * knob is forced into its descriptor window, the three envelope knobs into the
 * 500 ms they share. */
int r4k_nonlin2_setup_config(const r4k_context *context, const r4k_nonlin2_setup_raw *raw,
                             r4k_nonlin2_config *config);

#endif /* R4K_NONLIN2_SETUP_H */
