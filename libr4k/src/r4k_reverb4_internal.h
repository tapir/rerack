/* What the Reverb 4 setup and audio files share with the reference harness and
 * its fixture tests: the host's preset record, the aperture's samples, the
 * machine's word view and the stage entry points a capture drives on its own.
 * Not installed.
 */
#ifndef R4K_REVERB4_INTERNAL_H
#define R4K_REVERB4_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

#include "r4k_reverb4.h"

enum { R4K_REVERB4_PRESET_WORDS = 14 };

/* The fourteen parameter words the host copies out of the preset record, in
 * the firmware's parameter order. */
typedef struct {
  uint16_t words[R4K_REVERB4_PRESET_WORDS];
} r4k_reverb4_preset;

/* Eight stereo frames, [channel][frame]. */
typedef struct {
  int32_t sample[R4K_CHANNELS][R4K_CHUNK_FRAMES];
} r4k_reverb4_signal;

/* The tank call the wet path makes once per two-frame step. NULL halves the
 * pair and returns, which is the gate's other documented behaviour. */
typedef void (*r4k_reverb4_engine)(r4k_reverb4_state *state, int32_t *left, int32_t *right);

/* The word a DSP address names, space in bit 15, as the boot records and the
 * fixtures carry them. The port keeps no word at some addresses, which a boot
 * record then drops and a fixture rebuild leaves out. */
bool r4k_reverb4_word_known(const r4k_reverb4_state *state, uint32_t address);
void r4k_reverb4_word_set(r4k_reverb4_state *state, uint32_t address, int32_t word);
int32_t r4k_reverb4_word_get(const r4k_reverb4_state *state, uint32_t address);

/* Boots the rate's trim and init words, then applies the config's words.
 * state_init calls it after the power-on defaults. */
void r4k_reverb4_state_load(r4k_reverb4_state *state, const r4k_reverb4_config *config);

/* Applies one config's words and records it in the state. */
void r4k_reverb4_config_apply(r4k_reverb4_state *state, const r4k_reverb4_config *config);

void r4k_reverb4_engine_process(r4k_reverb4_state *state, int32_t *left, int32_t *right);

void r4k_reverb4_wet_process(r4k_reverb4_state *state, r4k_reverb4_engine engine,
                             const r4k_reverb4_signal *input, r4k_reverb4_signal *wet,
                             r4k_reverb4_signal *mixed);

/* The mixed block through the live output trims. */
void r4k_reverb4_read(const r4k_reverb4_state *state, r4k_reverb4_signal *output);

/* P:0x863..0x888: the two status rings, from the mixed block the wet path
 * leaves in X:0x700, with the phases advanced. The audio path skips it; a
 * capture that seeds the section's own words drives it after each block. */
void r4k_reverb4_status_process(r4k_reverb4_state *state, int32_t scale);

/* The two status streams the host reads back, one ring of eight words per
 * channel in the order the aperture sends them. A host run writes none of the
 * words the rings' steps ride on, so the mix alone carries them; the interrupt
 * sends them a block after the one that filled X:0x700, so these describe the
 * block the eight-frame delay delivers next. */
void r4k_reverb4_status_read(const r4k_reverb4_state *state,
                             int32_t words[R4K_CHANNELS * R4K_CHUNK_FRAMES]);

#endif /* R4K_REVERB4_INTERNAL_H */
