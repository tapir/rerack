/* Shared setup conversions for the H3500 shift family (100..104): Mix MDAC
 * codes, pitch-tracked delay targets and splice step.
 */
#ifndef H35K_SHIFT_DESIGN_H
#define H35K_SHIFT_DESIGN_H

#include "h35k_shift_core.h"

void h35k_shift_design_mix(h35k_shift_core_config *config, unsigned channel, int mix);

void h35k_shift_design_deglitch_delays(h35k_shift_core_config *config, int low_note, int high_note,
                                       int source, int left_delay_ms, int right_delay_ms,
                                       int max_delay_ms);

#endif /* H35K_SHIFT_DESIGN_H */
