/* Style, Hi-Cut, Resonance, Mix and Out Level to the Resonance Filter's words:
 * the Filter block's updaters for subtype 3.
 *
 * The activation P:0x091BB1 runs P:0x091F81 (Style and Res), P:0x0921BC (the
 * subtype) and then P:0x09208E with a zero frequency, which takes the Hi-Cut
 * frequency P:0x08F0DF gives and designs the twenty coefficient words
 * gm2_res_design.h describes. The words land at X:0x098928..X:0x09893B.
 *
 *   P:0x09220C  Mix        UI+61 = to_q23(Mix * 0.01), then P:0x08F763's pair
 *   P:0x08F763  Out Level  its gain on both words of that pair
 *
 * Only Style, Hi-Cut and Res change the coefficient words.
 */
#ifndef GM2_RESFILTER_SETUP_H
#define GM2_RESFILTER_SETUP_H

#include "gm2_base.h"
#include "gm2_resfilter.h"

#define GM2_RESFILTER_SETUP_KNOBS(X)                                                               \
  X(style, style, "FIL Style", 0, 1, 1)                                                            \
  X(hi_cut, hi_cut, "FIL HiCut", 18, 57, 37)                                                       \
  X(resonance, resonance, "FIL Res", 0, 100, 100)                                                  \
  X(mix, mix, "FIL \x01\x02\x03", 0, 100, 100)                                                     \
  X(out_level, out_level, "FIL OutLev", -100, 0, 0)

typedef struct {
  int style;     /* 0: 2nd order, 1: 4th order */
  int hi_cut;    /* 18..57: 160 Hz..14 kHz, 20 steps a decade */
  int resonance; /* 0..100 % */
  int mix;       /* 0..100 % wet */
  int out_level; /* -100..0 dB */
} gm2_resfilter_setup_raw;

int gm2_resfilter_setup_config(const gm2_context *context, const gm2_resfilter_setup_raw *raw,
                               gm2_resfilter_config *config);

#endif /* GM2_RESFILTER_SETUP_H */
