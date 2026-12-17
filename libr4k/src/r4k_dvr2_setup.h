#ifndef R4K_DVR2_SETUP_H
#define R4K_DVR2_SETUP_H

#include "r4k_base.h"
#include "r4k_dvr2.h"

#define R4K_DVR2_SETUP_KNOBS(X)                                                                    \
  X(pre_delay, pre_delay, "Pre Delay", 0, 500, 125)                                                \
  X(decay, decay, "Decay", 4, 45, 32)                                                              \
  X(lo_decay, lo_decay, "Lo Decay", 5, 20, 10)                                                     \
  X(hi_decay, hi_decay, "Hi Decay", 25, 67, 67)                                                    \
  X(q_scale, q_scale, "Q Scale", 3, 14, 14)                                                        \
  X(hi_cut, hi_cut, "Hi Cut", 16, 26, 26)                                                          \
  X(input_trans, input_trans, "Input Trans", 0, 1, 0)                                              \
  X(trim_lo, trim_lo, "Trim Lo", 0, 1, 1)                                                          \
  X(mod_depth, mod_depth, "Mod Depth", 0, 200, 30)                                                 \
  X(lo_res, lo_res, "Lo Res", 0, 1, 0)                                                             \
  X(wet_level, wet_level, "Wet Level", -100, 0, 0)                                                 \
  X(dry_level, dry_level, "Dry Level", -100, 0, 0)

/* The knobs in the units the firmware stores. The H8 clamps every preset word
 * to the bounds table at 0xcc160 when a parameter is set, so those bounds are
 * the device's ranges, not the span the factory presets happen to use. */
typedef struct {
  int pre_delay;    /* 0..500 ms */
  int decay;        /* 4..45: 0.1 s units, 0.4..4.5 s */
  int lo_decay;     /* 5..20: 0.1 ratio, 0.5..2.0 */
  int hi_decay;     /* 25..66: 0.01 ratio, 67: Max */
  int q_scale;      /* 3..14: 0.1 units, the allpass scale */
  int hi_cut;       /* 16..26: 500 Hz units, 8..13 kHz */
  int input_trans;  /* 0 off, 1 on */
  int trim_lo;      /* 0 off, 1 on */
  int mod_depth;    /* 0..200 % */
  int lo_res;       /* 0 off, 1 reduced tank resolution plus its noise floor */
  int wet_level;    /* -100..0: off at -100, half-dB steps from -80 to 0 */
  int dry_level;    /* same level code as Wet Level */
  bool dry_enabled; /* false keeps the dry path muted */
  bool legacy_mode; /* select the legacy setup, not the Input Trans knob */
} r4k_dvr2_setup_raw;

/* The host layout: the setup struct followed by the Mode knob's int slot, since
 * the bool legacy_mode holds no knob value. */
typedef struct {
  r4k_dvr2_setup_raw controls;
  int mode;
} r4k_dvr2_setup_raw_int;

/* The setup values for a host layout; Mode 0 selects legacy mode. */
static inline r4k_dvr2_setup_raw r4k_dvr2_setup_raw_int_convert(const r4k_dvr2_setup_raw_int *raw) {
  r4k_dvr2_setup_raw setup = raw->controls;
  setup.legacy_mode = raw->mode == 0;
  return setup;
}

/* 0 on success; -1 for a NULL argument or a context without a rate. Every raw
 * value is clamped once, to the H8 bounds table at 0xcc160.
 * Legacy mode quantizes Decay to 0.4..4.5 s, Lo Decay to 0.5/1/1.5/2,
 * Hi Decay to 0.25/0.33/0.50/Max and Pre Delay to 0/20/40/60 ms. The firmware
 * then fixes Hi Cut at 11 kHz, Q Scale at 1.2, Mod Depth at 100 % and the low
 * resolution layout, so Mod Depth, Lo Res, Hi Cut, Q Scale, Input Trans and
 * Trim Lo follow the preset rather than their raw values. Initialize state
 * again to change mode; processing keeps the previously applied mode. */
int r4k_dvr2_setup_config(const r4k_context *context, const r4k_dvr2_setup_raw *raw,
                          r4k_dvr2_config *config);

#endif /* R4K_DVR2_SETUP_H */
