/* Shared setup conversions for mod factory|one (122) and mod factory|two
 * (123): the patch bay's amounts, delay words, and LFO and envelope words.
 */
#ifndef H35K_MODFACTORY_DESIGN_H
#define H35K_MODFACTORY_DESIGN_H

#include "h35k_modfactory_core.h"
#include "h35k_tempo.h"

#include <stdint.h>

void h35k_modfactory_design_patch_amounts(h35k_modfactory_core_config *core,
                                          const int mix_amount[8], const int am_amount[2],
                                          const int am_offset[2], const int mod_scale[2]);

unsigned h35k_modfactory_design_decade_index(int value, unsigned thousands);

int h35k_modfactory_design_bpm_ms(int bpm_index, int bpm);

/* The delay word for either tempo path, and, when `result` is not NULL, the delay it
 * runs. `offset` is the frames the effect reads past a multiple of 32. */
int16_t h35k_modfactory_design_delay_word(int ms, int bpm_index, int bpm, double beat_ms,
                                          int max_ms, int offset, h35k_tempo_result *result);

/* The detuner's read distance in samples for either tempo path, held at `max_ms`. */
int16_t h35k_modfactory_design_detune_samples(int ms, int bpm_index, int bpm, double beat_ms,
                                              int max_ms, h35k_tempo_result *result);
int16_t h35k_modfactory_design_delay_depth(int mod, int16_t delay);

/* The LFO rate word for either tempo path, and, when `result` is not NULL, the rate
 * it runs. */
int16_t h35k_modfactory_design_lfo_rate(int freq, int bpm_index, int bpm, double beat_ms,
                                        h35k_tempo_result *result);
int16_t h35k_modfactory_design_lfo_mod(int mod);
int16_t h35k_modfactory_design_lfo_threshold(int db);
void h35k_modfactory_design_lfo_wave(int wave, int16_t *offset, int16_t *mode);

int16_t h35k_modfactory_design_env_time(int ms);
int16_t h35k_modfactory_design_env_threshold(int db);
int16_t h35k_modfactory_design_env_ratio(int ratio);

#endif /* H35K_MODFACTORY_DESIGN_H */
