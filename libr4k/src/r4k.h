/* Reverb 4000 native effects: the one header a host includes, in C or C++.
 *
 * An effect X is declared in r4k_X.h and r4k_X_setup.h:
 *
 *   r4k_X_setup_config(context, raw, config)      knob values to the words X reads
 *   r4k_X_state_init(state, config)               the rest state
 *   r4k_X_process_split(state, config, in_l, in_r, out_l, out_r, frames)
 *   r4k_X_process_f32(state, config, in_l, in_r, out_l, out_r, frames)
 *   r4k_X_process_interleaved(state, config, in, out, frames)
 *   r4k_X_process_frame(state, config, in, out)
 *   r4k_X_align(state, config, seconds)           Reverb 4, VSS-3 and VSS-4 only
 *
 * Setup returns 0 on success or -1 for an invalid context, argument or knob
 * combination; a config is valid only after a 0. The effects run at 44.1, 48,
 * 88.2 and 96 kHz.
 * Initialize the state with a valid config before processing. A config is
 * specific to its rate. To change rates, initialize the state again; running
 * states ignore configs for other rates. For a knob change, pass a new config
 * at the current rate. An edit starts at an eight-frame boundary; staged
 * updates can continue within or across chunks. A NULL config requests no edit.
 *
 * Align moves the modulation to where the state_init rest state holds it after
 * `seconds` of device time, so a host can lock it to the song position when
 * playback starts and after a jump. The other four effects have no align call:
 * Ambiator, NonLin-2 and VSS-4 TS run no modulation that shapes their sound, and
 * DVR-2's modulation is a random walk whose taps never forget a draw.
 *
 * Samples are signed Q23 in bits 23..0 of int32_t. Split and f32 take separate
 * left and right buffers; interleaved takes L,R pairs; frame takes one pair.
 * A buffer can be its own input and output; no other overlap is supported.
 * The aperture latency is eight frames, including at the double rates.
 *
 * Nothing allocates or shares mutable state across instances. Separate
 * instances can run concurrently; don't change a state or its config while
 * another thread uses it. Audio processing never reads the context.
 */
#ifndef R4K_H
#define R4K_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "r4k_base.h"
#include "r4k_convert.h"
#include "r4k_device.h"

#include "r4k_ambiator_setup.h"
#include "r4k_dvr2_setup.h"
#include "r4k_nonlin2_setup.h"
#include "r4k_reverb4_setup.h"
#include "r4k_vss3_setup.h"
#include "r4k_vss4_setup.h"
#include "r4k_vss4ts_setup.h"

#ifdef __cplusplus
}
#endif

#endif /* R4K_H */
