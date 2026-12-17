/* The VSS-4 TS pieces no host needs: the preset record, its H8 translation,
 * the tank call and tail the reference fixtures drive, and the private
 * coefficient staging. Not installed.
 */
#ifndef R4K_VSS4TS_INTERNAL_H
#define R4K_VSS4TS_INTERNAL_H

#include <stdint.h>

#include "r4k_vss4_core_internal.h"
#include "r4k_vss4ts.h"

enum {
  R4K_VSS4TS_PAYLOAD_BYTES = 0xa2, /* the WIZ record's 81 big-endian words */
  R4K_VSS4TS_PRESET_WORDS = 81,
  R4K_VSS4TS_BLOCK_WORDS = 20, /* one engine's knobs */
};

/* The preset record: four blocks of twenty words, of which the load reads the
 * first two. */
typedef struct {
  uint16_t word[R4K_VSS4TS_PRESET_WORDS];
} r4k_vss4ts_preset;

/* The group layout of the TS image, indexed by r4k_vss4_image. A group's words
 * live in config->coef[] at `index`; this table is the only place the firmware
 * addresses appear. */
extern const r4k_vss4_coef_span r4k_vss4ts_coef_spans[];
extern const unsigned r4k_vss4ts_coef_span_count;

/* Decodes the big-endian payload the WIZ stores at record+0x20. */
void r4k_vss4ts_preset_decode(r4k_vss4ts_preset *preset,
                              const uint8_t payload[R4K_VSS4TS_PAYLOAD_BYTES]);

/* Fills in the coefficient values one preset resolves to at one rate. */
int r4k_vss4ts_config_build(r4k_vss4ts_config *config, const r4k_vss4ts_preset *preset,
                            unsigned hz);

/* The words no knob selects: the image's start words, the system trims, the
 * init tables, the span coefficients, the input band, the reset words, the
 * muted gains and the interpolator. */
void r4k_vss4ts_boot_emit(r4k_vss4_emit emit, void *context, unsigned hz);

/* Boots the state's own words, which is what state_init runs before it applies
 * the config. */
void r4k_vss4ts_state_boot(r4k_vss4_core_state *state, unsigned hz);

/* Stages one config's values and records it in the state. The load stages only
 * Y words here and never asks for VSS-4's X:0x05 handshake. */
void r4k_vss4ts_config_apply(r4k_vss4ts_state *state, const r4k_vss4ts_config *config);

/* The same call as the interrupt makes it: the half-rate pair around the tank
 * at the double rates, and the direct path's subtraction at the full ones. */
void r4k_vss4ts_tank_frame(const void *context, r4k_vss4_core_state *state,
                           r4k_vss4_accumulator *accumulator, unsigned frame);

/* The wet pair's last two sections and the limit flag
 * the status word carries. A capture drives it on its own; the status word is
 * the firmware's SR. */
void r4k_vss4ts_tail_block(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                           uint32_t *sr);

#endif /* R4K_VSS4TS_INTERNAL_H */
