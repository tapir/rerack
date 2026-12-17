/* The diagnostics r4k_check dispatches by name, with and without arguments. */
#ifndef R4K_DIAGNOSTICS_H
#define R4K_DIAGNOSTICS_H

#include "r4k_ambiator.h"

#include <stdbool.h>
#include <stdio.h>

#define R4K_DIAGNOSTIC_VOID(X)                                                                     \
  X(process)                                                                                       \
  X(align)                                                                                         \
  X(panel_bounds)                                                                                  \
  X(ambiator_design_a)                                                                             \
  X(ambiator_design_b)                                                                             \
  X(ambiator_design_c)                                                                             \
  X(nonlin2_params)                                                                                \
  X(reverb4_params)                                                                                \
  X(vss3_params)                                                                                   \
  X(dvr2_live)                                                                                     \
  X(nonlin2_live)                                                                                  \
  X(vss3_live)                                                                                     \
  X(vss4_live)                                                                                     \
  X(vss4ts_live)

#define R4K_DIAGNOSTIC_ARGS(X)                                                                     \
  X(ambiator_params)                                                                               \
  X(dvr2_params)                                                                                   \
  X(vss4_params)                                                                                   \
  X(vss4_long_params)                                                                              \
  X(vss4ts_params)                                                                                 \
  X(convert)                                                                                       \
  X(swf)                                                                                           \
  X(dsp_shared)                                                                                    \
  X(ambiator)                                                                                      \
  X(ambiator_design_writer)                                                                        \
  X(dvr2)                                                                                          \
  X(dvr2_tank)                                                                                     \
  X(nonlin2)                                                                                       \
  X(reverb4)                                                                                       \
  X(reverb4_engine)                                                                                \
  X(vss3)                                                                                          \
  X(vss3_tail)                                                                                     \
  X(vss4)                                                                                          \
  X(vss4_modulation)                                                                               \
  X(vss4_resampler)                                                                                \
  X(vss4ts_tail)                                                                                   \
  X(ambiator_preset)                                                                               \
  X(dvr2_preset)                                                                                   \
  X(nonlin2_preset)                                                                                \
  X(reverb4_preset)                                                                                \
  X(vss3_preset)                                                                                   \
  X(vss4_preset)                                                                                   \
  X(vss4ts_preset)

#define R4K_DIAGNOSTIC_PROTO_VOID(name) int r4k_check_##name(void);
R4K_DIAGNOSTIC_VOID(R4K_DIAGNOSTIC_PROTO_VOID)
#undef R4K_DIAGNOSTIC_PROTO_VOID

#define R4K_DIAGNOSTIC_PROTO_ARGS(name) int r4k_check_##name(int argc, char **argv);
R4K_DIAGNOSTIC_ARGS(R4K_DIAGNOSTIC_PROTO_ARGS)
#undef R4K_DIAGNOSTIC_PROTO_ARGS

int r4k_check_diagnostic(int argc, char **argv);
bool r4k_check_ambiator_layout(FILE *file, const r4k_ambiator_state *state,
                               const r4k_ambiator_config *config);

#endif /* R4K_DIAGNOSTICS_H */
