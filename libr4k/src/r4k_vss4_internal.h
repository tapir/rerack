/* The VSS-4 pieces no host needs: the preset record, its H8 translation, the
 * tank call the reference fixtures drive and the private coefficient staging.
 * Not installed.
 */
#ifndef R4K_VSS4_INTERNAL_H
#define R4K_VSS4_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_vss4.h"
#include "r4k_vss4_core_internal.h"

enum {
  R4K_VSS4_PRESET_WORDS = 33,     /* the VSS-4 preset record */
  R4K_VSS4_PROGRAM_WORDS = 260,   /* worst case tap program text */
  R4K_VSS4_TAIL_WORDS = 36,       /* the generated tail block */
  R4K_VSS4_PAYLOAD_BYTES = 66,    /* the WIZ record's 33 big-endian words */
};

/* The 33 preset words in the host's own order: decay, df_size, early_start,
 * pre_delay, early_level, df_level, dry_level, in_level, out_level, location,
 * list_position, position_a, position_b, early_stop, diffuse, mod_type,
 * mod_depth, mod_rate, early_lo_color, early_hi_color, early_reduction,
 * reverb_type, lo_cut, lo_damp, hi_cut, hi_soften, lo_decay, lo_mid_decay,
 * hi_mid_decay, hi_decay, lo_xover, mid_xover, hi_xover. */
typedef struct {
  uint16_t word[R4K_VSS4_PRESET_WORDS];
} r4k_vss4_preset;

/* The load's staging block: words[0] at X:0x11E, the count at X:0x11F, the
 * remaining words from X:0x120. X:0x0004 names the Y run and X:0x0005 asks the
 * image to copy it. */
enum {
  R4K_VSS4_STAGE_BASE = 0x11e,
  R4K_VSS4_STAGE_COUNT = 0x11f,
  R4K_VSS4_STAGE_DATA = 0x120,
  R4K_VSS4_STAGE_DESTINATION = 0x04,
  R4K_VSS4_STAGE_HANDSHAKE = 0x05,
  R4K_VSS4_STAGE_TAG = 0x120,
};

static inline r4k_vss4_image r4k_vss4_config_image(unsigned sample_rate) {
  return r4k_rate_is_double(sample_rate) ? R4K_VSS4_DOUBLE : R4K_VSS4_SINGLE;
}

/* The staged early-filter rounds: both channels of the single image, the first
 * channel only of the double one. */
static inline unsigned r4k_vss4_short_stages(r4k_vss4_image image) {
  return image == R4K_VSS4_DOUBLE ? R4K_VSS4_SHORT_ROUNDS : R4K_VSS4_SHORT_STAGES;
}

static inline uint32_t r4k_vss4_short_destination(r4k_vss4_image image, unsigned stage) {
  return image == R4K_VSS4_DOUBLE
             ? 0x1e2u + (uint32_t)(R4K_VSS4_SHORT_WORDS * stage)
             : 0x1e6u + (uint32_t)(R4K_VSS4_SHORT_WORDS * (stage % R4K_VSS4_SHORT_ROUNDS)) +
                   0x1eu * (uint32_t)(stage / R4K_VSS4_SHORT_ROUNDS);
}

static inline uint32_t r4k_vss4_trim_destination(r4k_vss4_image image, unsigned channel) {
  return (image == R4K_VSS4_DOUBLE ? 0x207u : 0x22fu) + 2u * (uint32_t)channel;
}

/* The group layout of the single and double images, indexed by r4k_vss4_image.
 * A group's words live in config->coef[] at `index`; this table is the only
 * place the firmware addresses appear. */
extern const r4k_vss4_coef_span r4k_vss4_coef_spans[];
extern const unsigned r4k_vss4_coef_span_count;

/* Decodes a WIZ preset payload into the record's words. */
void r4k_vss4_preset_decode(r4k_vss4_preset *preset, const uint8_t payload[R4K_VSS4_PAYLOAD_BYTES]);

/* Fills in the coefficient values one preset resolves to at one rate and the
 * reflection plan its positions select. Returns R4K_VSS4_OK or the reason it
 * cannot. */
int r4k_vss4_config_build(r4k_vss4_config *config, const r4k_vss4_preset *preset, unsigned hz);

/* Emits the words one config stages, in the load's own order, for the
 * reference replay. The kernel stages the same values through
 * r4k_vss4_config_apply(); this is its write-log mirror. */
void r4k_vss4_config_emit(const r4k_vss4_config *config, r4k_vss4_emit emit, void *context);

/* The words no knob selects: the image's start code, the boot registers, the
 * mixer and crossfeed defaults, the sine table, the diffuse field's ring
 * pointers and the long filter bank. state_init stages them; a config change
 * leaves them alone. */
void r4k_vss4_boot_emit(r4k_vss4_emit emit, void *context, unsigned hz);

/* The reflection scheduler's own words: the section table the tank walks, the
 * schedule it fills, the diffusion flag and the job's handshake. A modulation
 * edit stages them whole; state_init boot stages the same set once. */
void r4k_vss4_scheduler_emit(r4k_vss4_emit emit, void *context, unsigned hz);

/* The long filter bank on its own, the group the reference capture knows. */
void r4k_vss4_long_emit(r4k_vss4_emit emit, void *context, unsigned hz);

/* The firmware's tap order, one byte per descriptor, and the tank program and
 * tail block it generates. Zero when the positions or the tables do not fit. */
unsigned r4k_vss4_taps_build(uint8_t taps[R4K_VSS4_TAPS], const r4k_vss4_preset *preset, bool dual);
unsigned r4k_vss4_program_build(uint32_t words[R4K_VSS4_PROGRAM_WORDS],
                                const uint8_t taps[R4K_VSS4_TAPS], unsigned count,
                                const r4k_vss4_preset *preset);
unsigned r4k_vss4_tail_build(uint32_t words[R4K_VSS4_TAIL_WORDS], uint32_t address);

/* Boots the rate's own words and then the config's, which is what state_init
 * does before it settles. */
void r4k_vss4_state_boot(r4k_vss4_core_state *state, unsigned hz);

/* Stages one config's values and the X:0x11E blocks the load copies into Y,
 * then records it in the state. */
void r4k_vss4_config_apply(r4k_vss4_state *state, const r4k_vss4_config *config);

/* The VSS-4 tank's whole call sequence of one frame, both lattice sections and
 * the reflection stages. A capture drives one aperture block through
 * r4k_vss4_wet_process() with it. */
void r4k_vss4_tank_process(const void *context, r4k_vss4_core_state *state,
                           r4k_vss4_accumulator *accumulator, unsigned frame);

/* The half-rate pair around one tank call: the 200-word input ring and the
 * 100-word output ring of both channels, with the image's own coefficients. A
 * capture drives them on their own. */
void r4k_vss4_decimate(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator);
void r4k_vss4_interpolate(r4k_vss4_core_state *state, const r4k_vss4_accumulator *accumulator,
                          int32_t result[2][2]);

/* The fixed stage between the lattice and the scheduled reflection MACs: the
 * ladder's four-slot block, the reflection array and the scheduler's pointer.
 * A capture drives it on its own. */
void r4k_vss4_reflection_input(r4k_vss4_core_state *state, r4k_vss4_image image,
                               r4k_vss4_tank_registers *registers);

/* The stage between the lattice and the scheduled reflections: the modulation
 * ring and the reflection scheduler's pointers. `sr` is the firmware's status
 * word, which the reference capture checks. */
void r4k_vss4_modulation(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                         uint32_t *sr, r4k_vss4_image image);

#endif /* R4K_VSS4_INTERNAL_H */
