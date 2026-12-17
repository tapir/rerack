#ifndef R4K_DSP_H
#define R4K_DSP_H

#include "r4k_dsp_io.h"

#include <dsp56300.h>

typedef struct r4k_dsp r4k_dsp;

r4k_dsp *r4k_dsp_create(const char *path);
void r4k_dsp_destroy(r4k_dsp *dsp);
uint32_t r4k_dsp_read(const r4k_dsp *dsp, Dsp56300MemSpace space, uint32_t address);
void r4k_dsp_write(r4k_dsp *dsp, Dsp56300MemSpace space, uint32_t address, uint32_t word);
int r4k_dsp_boot(r4k_dsp *dsp);
int r4k_dsp_start(r4k_dsp *dsp);
void r4k_dsp_get_state(r4k_dsp *dsp, Dsp56300State *state);
int r4k_dsp_fragment(r4k_dsp *dsp, Dsp56300State *state, uint32_t stop);
int r4k_dsp_block(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_output *output);
int r4k_dsp_set_dry_gains(r4k_dsp *dsp, const uint32_t dry[2], const uint32_t input_trim[2],
                          const uint32_t output_trim[2]);
int r4k_dsp_capture_input(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_input *filtered,
                          r4k_dsp_output *output);
int r4k_dsp_capture_wet(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_input *wet,
                        r4k_dsp_output *output);
int r4k_dsp_capture_mix(r4k_dsp *dsp, const r4k_dsp_input *wet, const r4k_dsp_input *dry,
                        const uint32_t gains[4], r4k_dsp_input *mixed);
int r4k_dsp_capture_ramp(r4k_dsp *dsp, uint32_t live[4], const uint32_t target[4], uint32_t speed,
                         uint32_t threshold);
int r4k_dsp_capture_gain_bank(r4k_dsp *dsp, uint32_t live[16], const uint32_t target[16],
                              uint32_t *next, uint32_t speed, uint32_t threshold);
int r4k_dsp_run_ambiator_ramp(r4k_dsp *dsp);
int r4k_dsp_run_ambiator_decimator(r4k_dsp *dsp);
int r4k_dsp_run_ambiator_interpolator(r4k_dsp *dsp);
int r4k_dsp_run_ambiator_diffuser(r4k_dsp *dsp, uint32_t acc[3]);
int r4k_dsp_run_ambiator_tap_mix(r4k_dsp *dsp);
int r4k_dsp_run_ambiator_filter(r4k_dsp *dsp, uint32_t left, uint32_t right);
int r4k_dsp_run_ambiator_wet(r4k_dsp *dsp);

/* DVR-2's audio ISR around the wet tank: the front end at P:0x0876..P:0x0a06
 * and the wet/dry mixer and output gain at P:0x0a0b..P:0x0ab7. The tank and the
 * status section between them are separate stages. */
int r4k_dsp_run_dvr2_front(r4k_dsp *dsp, const r4k_dsp_input *input, r4k_dsp_output *output);
int r4k_dsp_run_dvr2_tail(r4k_dsp *dsp);

#endif
