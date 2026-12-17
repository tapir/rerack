/* Decay, DF Size, Early Start, Pre Delay, Early Level, DF Level, Location,
 * Positions A and B, Early Stop, Diffuse, Modulation Type, Depth and Rate, the
 * two Early Colors, Early Reduction, Reverb Type, Lo Cut, Lo Damp, Hi Cut, Hi
 * Soften, the four decay multipliers and the three crossovers to the words
 * VSS-4's load stages.
 *
 * Dry Level and Dry Pan go through the mixer rather than the reverb load.
 * In Level, Out Level and List Position stay with the host.
 *
 * Decay ratios are hundredths of the master decay. The crossover codes
 * use 1/80-decade steps from 20 Hz.
 */
#ifndef R4K_VSS4_SETUP_H
#define R4K_VSS4_SETUP_H

#include "r4k_base.h"
#include "r4k_vss4.h"

#define R4K_VSS4_SETUP_KNOBS(X)                                                                    \
  X(decay, decay, "Decay", 100, 20000, 1200)                                                       \
  X(df_size, df_size, "DF Size", 0, 15, 12)                                                        \
  X(early_start, early_start, "Early Start", 0, 100, 0)                                            \
  X(pre_delay, pre_delay, "Pre Delay", 0, 300, 2)                                                  \
  X(early_level, early_level, "Early Level", -100, 0, 0)                                           \
  X(df_level, df_level, "DF Level", -100, 0, -2)                                                   \
  X(location, location, "Location", 0, 10, 7)                                                      \
  X(position_a, position_a, "Position A", 8, 40, 40)                                               \
  X(position_b, position_b, "Position B", 8, 40, 8)                                                \
  X(early_stop, early_stop, "Early Stop", 0, 100, 100)                                             \
  X(diffuse, diffuse, "Diffuse", -25, 25, 18)                                                      \
  X(mod_type, mod_type, "Mod Type", 0, 9, 4)                                                       \
  X(mod_depth, mod_depth, "Mod Depth", 0, 200, 200)                                                \
  X(mod_rate, mod_rate, "Mod Rate", -50, 50, 10)                                                   \
  X(early_lo_color, early_lo_color, "Early Lo Color", -50, 50, 7)                                  \
  X(early_hi_color, early_hi_color, "Early Hi Color", -50, 50, -3)                                 \
  X(early_reduction, early_reduction, "Early Reduction", 0, 100, 0)                                \
  X(reverb_type, reverb_type, "Reverb Type", 0, 1, 0)                                              \
  X(lo_cut, lo_cut, "Lo Cut", 0, 80, 0)                                                            \
  X(lo_damp, lo_damp, "Lo Damp", -36, 0, 0)                                                        \
  X(hi_cut, hi_cut, "Hi Cut", 0, 240, 168)                                                         \
  X(hi_soften, hi_soften, "Hi Soften", -50, 50, -7)                                                \
  X(lo_decay, lo_decay, "Lo Decay", 1, 250, 103)                                                   \
  X(lo_mid_decay, lo_mid_decay, "Lo Mid Decay", 1, 250, 134)                                       \
  X(hi_mid_decay, hi_mid_decay, "Hi Mid Decay", 1, 250, 83)                                        \
  X(hi_decay, hi_decay, "Hi Decay", 1, 250, 48)                                                    \
  X(lo_xover, lo_xover, "Lo Xover", 0, 112, 88)                                                    \
  X(mid_xover, mid_xover, "Mid Xover", 80, 160, 137)                                               \
  X(hi_xover, hi_xover, "Hi Xover", 112, 240, 184)                                                 \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)

typedef struct {
  int decay;           /* 100..20000 ms: the master decay, 0.1..20 s */
  int df_size;         /* 0..15: the diffuse field's size */
  int early_start;     /* 0..100 percent: inclusive start of the early reflections */
  int pre_delay;       /* 0..300 ms */
  int early_level;     /* -100..0 dB, -100 is off */
  int df_level;        /* -100..0 dB, -100 is off */
  int location;        /* 0..10: the row of the location tables */
  int position_a;      /* 8..40: left source position, resolved by Location */
  int position_b;      /* 8..40: right source position, unused at 88.2 and 96 kHz */
  int early_stop;      /* 0..100 percent: exclusive end of the early reflections */
  int diffuse;         /* -25..25 */
  int mod_type;        /* 0..9: the reflection modulation's profile */
  int mod_depth;       /* 0..200 percent of the profile's depth */
  int mod_rate;        /* -50..50: the profile's rate, 0 is 1.0 */
  int early_lo_color;  /* -50..50 */
  int early_hi_color;  /* -50..50 */
  int early_reduction; /* 0..100 percent: high orders removed */
  int reverb_type;     /* 0 natural, 1 colored */
  int lo_cut;          /* 0..80: 1/80-decade steps from 20 Hz, 20..200 Hz */
  int lo_damp;         /* -36..0 in half-dB steps */
  int hi_cut;          /* 0..240: 1/80-decade steps from 20 Hz, 20 Hz..20 kHz */
  int hi_soften;       /* -50..50 */
  int lo_decay;        /* 1..250, hundredths of the master decay */
  int lo_mid_decay;    /* 1..250 */
  int hi_mid_decay;    /* 1..250 */
  int hi_decay;        /* 1..250 */
  int lo_xover;        /* 0..112: 1/80-decade steps from 20 Hz */
  int mid_xover;       /* 80..160 */
  int hi_xover;        /* 112..240 */
  int dry_level;       /* -100..0: off at -100, half-dB steps from -80 to 0 */
  bool dry_enabled;    /* false keeps the dry path muted */
  bool dry_pan;        /* route dry input through the source positions */
} r4k_vss4_setup_raw;

/* The host layout: the setup struct followed by the Dry Pan knob's int slot,
 * since the bool dry_pan holds no knob value. */
typedef struct {
  r4k_vss4_setup_raw controls;
  int dry_pan;
} r4k_vss4_setup_raw_int;

/* The setup values for a host layout; a nonzero Dry Pan routes the dry input
 * through the source positions. */
static inline r4k_vss4_setup_raw r4k_vss4_setup_raw_int_convert(const r4k_vss4_setup_raw_int *raw) {
  r4k_vss4_setup_raw setup = raw->controls;
  setup.dry_pan = raw->dry_pan != 0;
  return setup;
}

/* 0 on success; -1 for a NULL argument or a context without a rate. Every
 * knob is forced into its descriptor window. A position the location's table
 * cannot resolve also fails the build. */
int r4k_vss4_setup_config(const r4k_context *context, const r4k_vss4_setup_raw *raw,
                          r4k_vss4_config *config);

#endif /* R4K_VSS4_SETUP_H */
