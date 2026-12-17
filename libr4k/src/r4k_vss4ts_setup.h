/* VSS-4 TS setup from two independent engine settings. */
#ifndef R4K_VSS4TS_SETUP_H
#define R4K_VSS4TS_SETUP_H

#include "r4k_base.h"
#include "r4k_vss4ts.h"

typedef struct {
  int reverb_type;  /* 0..7: Natural A, Color A, Natural B, Color B, etc. */
  int build;        /* 0 fast, 1 soft (slow) */
  int decay;        /* 100..20000 ms: the master decay, 0.1..20 s */
  int pre_delay;    /* 0..300 ms */
  int diffuse;      /* -25..25 */
  int lo_cut;       /* 0..80: 1/80-decade steps from 20 Hz, 20..200 Hz */
  int lo_damp;      /* -36..0, raw code */
  int hi_cut;       /* 0..240: 1/80-decade steps from 20 Hz, 20 Hz..20 kHz */
  int hi_soften;    /* -50..50 */
  int lo_decay;     /* 1..250, hundredths of the master decay */
  int lo_mid_decay; /* 1..250 */
  int hi_mid_decay; /* 1..250 */
  int hi_decay;     /* 1..250 */
  int lo_xover;     /* 0..112: 1/80-decade steps from 20 Hz */
  int mid_xover;    /* 80..160 */
  int hi_xover;     /* 112..240 */
  int wet_level;    /* firmware level code -100..0; -100 is off */
  int dry_level;    /* firmware level code -100..0; -100 is off */
} r4k_vss4ts_engine_raw;

#define R4K_VSS4TS_SETUP_KNOBS(X)                                                                  \
  X(engine_0_reverb_type, engine[0].reverb_type, "Reverb Type", 0, 7, 0)                           \
  X(engine_0_build, engine[0].build, "Build", 0, 1, 0)                                             \
  X(engine_0_decay, engine[0].decay, "Decay", 100, 20000, 4000)                                    \
  X(engine_0_pre_delay, engine[0].pre_delay, "Pre Delay", 0, 300, 72)                              \
  X(engine_0_diffuse, engine[0].diffuse, "Diffuse", -25, 25, 0)                                    \
  X(engine_0_lo_cut, engine[0].lo_cut, "Lo Cut", 0, 80, 71)                                        \
  X(engine_0_lo_damp, engine[0].lo_damp, "Lo Damp", -36, 0, -4)                                    \
  X(engine_0_hi_cut, engine[0].hi_cut, "Hi Cut", 0, 240, 193)                                      \
  X(engine_0_hi_soften, engine[0].hi_soften, "Hi Soften", -50, 50, 0)                              \
  X(engine_0_lo_decay, engine[0].lo_decay, "Lo Decay", 1, 250, 104)                                \
  X(engine_0_lo_mid_decay, engine[0].lo_mid_decay, "Lo Mid Decay", 1, 250, 100)                    \
  X(engine_0_hi_mid_decay, engine[0].hi_mid_decay, "Hi Mid Decay", 1, 250, 76)                     \
  X(engine_0_hi_decay, engine[0].hi_decay, "Hi Decay", 1, 250, 82)                                 \
  X(engine_0_lo_xover, engine[0].lo_xover, "Lo Xover", 0, 112, 104)                                \
  X(engine_0_mid_xover, engine[0].mid_xover, "Mid Xover", 80, 160, 160)                            \
  X(engine_0_hi_xover, engine[0].hi_xover, "Hi Xover", 112, 240, 192)                              \
  X(engine_0_wet_level, engine[0].wet_level, "Wet A", -100, 0, 0)                                  \
  X(engine_0_dry_level, engine[0].dry_level, "Dry A", -100, 0, 0)                                  \
  X(engine_1_reverb_type, engine[1].reverb_type, "Reverb Type", 0, 7, 2)                           \
  X(engine_1_build, engine[1].build, "Build", 0, 1, 0)                                             \
  X(engine_1_decay, engine[1].decay, "Decay", 100, 20000, 4000)                                    \
  X(engine_1_pre_delay, engine[1].pre_delay, "Pre Delay", 0, 300, 77)                              \
  X(engine_1_diffuse, engine[1].diffuse, "Diffuse", -25, 25, 0)                                    \
  X(engine_1_lo_cut, engine[1].lo_cut, "Lo Cut", 0, 80, 71)                                        \
  X(engine_1_lo_damp, engine[1].lo_damp, "Lo Damp", -36, 0, -4)                                    \
  X(engine_1_hi_cut, engine[1].hi_cut, "Hi Cut", 0, 240, 193)                                      \
  X(engine_1_hi_soften, engine[1].hi_soften, "Hi Soften", -50, 50, 0)                              \
  X(engine_1_lo_decay, engine[1].lo_decay, "Lo Decay", 1, 250, 104)                                \
  X(engine_1_lo_mid_decay, engine[1].lo_mid_decay, "Lo Mid Decay", 1, 250, 100)                    \
  X(engine_1_hi_mid_decay, engine[1].hi_mid_decay, "Hi Mid Decay", 1, 250, 76)                     \
  X(engine_1_hi_decay, engine[1].hi_decay, "Hi Decay", 1, 250, 82)                                 \
  X(engine_1_lo_xover, engine[1].lo_xover, "Lo Xover", 0, 112, 104)                                \
  X(engine_1_mid_xover, engine[1].mid_xover, "Mid Xover", 80, 160, 160)                            \
  X(engine_1_hi_xover, engine[1].hi_xover, "Hi Xover", 112, 240, 192)                              \
  X(engine_1_wet_level, engine[1].wet_level, "Wet B", -100, 0, 0)                                  \
  X(engine_1_dry_level, engine[1].dry_level, "Dry B", -100, 0, 0)

typedef struct {
  r4k_vss4ts_engine_raw engine[2]; /* Reverb 1 and Reverb 2 */
  bool link;
} r4k_vss4ts_setup_raw;

typedef enum {
  R4K_VSS4TS_LINK_TOGGLE,
  R4K_VSS4TS_LINK_TYPE_BUILD,
  R4K_VSS4TS_LINK_DECAY,
  R4K_VSS4TS_LINK_PRE_DELAY,
  R4K_VSS4TS_LINK_INPUT_TONE,
  R4K_VSS4TS_LINK_DECAY_SHAPE,
  R4K_VSS4TS_LINK_WET,
  R4K_VSS4TS_LINK_DRY,
} r4k_vss4ts_link_edit;

/* Apply the firmware's A-to-B copies after changing the named knob group.
 * Engine is 0 for A or 1 for B; use 0 after changing Link itself. Cold setup
 * preserves the stored A and B values, even if Link was saved on. */
void r4k_vss4ts_setup_apply_link(r4k_vss4ts_setup_raw *raw, unsigned engine,
                                 r4k_vss4ts_link_edit edit);

/* 0 on success; -1 for a NULL argument or a context without a rate. Every
 * knob is forced into its descriptor window. */
int r4k_vss4ts_setup_config(const r4k_context *context, const r4k_vss4ts_setup_raw *raw,
                            r4k_vss4ts_config *config);

#endif /* R4K_VSS4TS_SETUP_H */
