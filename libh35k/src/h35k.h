/* H3500 native effects: the one header a host includes, and the contract every
 * effect follows. From C++, include this header rather than the effect headers
 * it collects.
 *
 * An effect X is declared in h35k_X.h and h35k_X_setup.h and has this interface:
 *
 *   h35k_X_setup_config(raw, config)            knob values to the words X reads
 *   h35k_X_state_init(state, config)              the rest state
 *   h35k_X_process_split(state, config, in_l, in_r, out_l, out_r, frames)
 *   h35k_X_process_f32(state, config, in_l, in_r, out_l, out_r, frames)
 *   h35k_X_process_interleaved(state, config, in, out, frames)
 *   h35k_X_process_frame(state, config, in, out)
 *   h35k_X_align(state, config, seconds)          effects with a free-running modulation
 *                                                 source only
 *
 * Effects run at the device's own rate, H35K_DEVICE_RATE, with every time a
 * fixed sample count; a host at another rate resamples to it. Setup forces every
 * raw value into its descriptor window, as the firmware's parameter accessor
 * does, and returns 0, or -1 for a NULL pointer.
 *
 * The rest state is the one the effect settles in after a long silence: delay
 * memory and detectors empty, every smoothed word on the config's.
 *
 * A knob change is a new config: the host reruns the setup and passes the result
 * to the next process call, which applies it the way the device applies a knob
 * turn.
 *
 * An effect whose knobs follow a tempo takes the host's beat in `beat_ms`,
 * milliseconds per beat. A positive, finite beat runs the note exactly, to the
 * nearest word the setup can produce at the device's rate, and holds at the
 * effect's limit; NaN, zero, negative or infinite keeps the device's own tempo
 * knob and its math. h35k_X_tempo(raw, out) then reports what each tempo-driven
 * quantity really runs, and whether a limit held it (h35k_tempo.h).
 *
 * The device's modulation runs free from power-up and has no song position. Effects with
 * a free-running source (Phaser, mod factory|one and |two, String Modeller, Patch
 * Factory's noise, Swept Combs, Swept Reverb) add h35k_X_align(state, config, seconds):
 * it sets every free-running modulation phase to the value it holds `seconds` of device
 * time after the rest state, with the config unchanged, and leaves delay lines, filters,
 * detectors and envelopes as they are. A host calls it when playback starts and after a
 * jump, so a looped section sounds the same on every pass. A call is deterministic and
 * takes microseconds at any position, so the audio thread may make it; a time that is
 * negative or not finite aligns to 0. h35k_align.h has the details, including the one
 * source (Swept Combs and Swept Reverb's random sweeps) that is exact only up to a
 * position.
 *
 * The Shift family (100–104) and Stutter resample their variable-rate D/A
 * output to the device's rate, H35K_RESAMPLE_DELAY frames late with the dry
 * path delayed alike (h35k_da.h). They also provide
 * h35k_X_process_conversions(state, config, in, conversions): one frame's wet
 * D/A words and times, before resampling or Mix. Use it instead of the four
 * audio entry points on an instance; only those entry points advance the
 * output resampler and dry delay.
 *
 * Samples are the device's 16-bit words, Q15 in an int16_t. The split and f32
 * entry points take separate left and right buffers, the interleaved one
 * L,R,L,R..., the frame one a single L,R pair; f32 converts with h35k_convert.h.
 * An output may be its own input, as hosts process in place; no other overlap is
 * allowed. Nothing allocates.
 *
 * The library keeps no global state. Process different states concurrently;
 * do not share a state between concurrent calls or modify a config while a
 * call uses it. Other helpers exposed through the effect headers are internal.
 */
#ifndef H35K_H
#define H35K_H

/* The C library headers come before extern "C" opens. */
#include <stddef.h>
#include <stdint.h>

#include "rr_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#include "h35k_banddelay_setup.h"
#include "h35k_base.h"
#include "h35k_convert.h"
#include "h35k_denseroom_setup.h"
#include "h35k_device.h"
#include "h35k_diatonicshift_setup.h"
#include "h35k_dualdigiplex_setup.h"
#include "h35k_dualshift_setup.h"
#include "h35k_layeredshift_setup.h"
#include "h35k_longdigiplex_setup.h"
#include "h35k_modfactory1_setup.h"
#include "h35k_modfactory2_setup.h"
#include "h35k_multishift_setup.h"
#include "h35k_patchfactory_setup.h"
#include "h35k_phaser_setup.h"
#include "h35k_reverbfactory_setup.h"
#include "h35k_reverseshift_setup.h"
#include "h35k_stereoshift_setup.h"
#include "h35k_stringmodeller_setup.h"
#include "h35k_stutter_setup.h"
#include "h35k_sweptcombs_setup.h"
#include "h35k_sweptreverb_setup.h"
#include "h35k_tempo.h"
#include "h35k_ultratap_setup.h"
#include "h35k_vocoder_setup.h"

#ifdef __cplusplus
}
#endif

#endif /* H35K_H */
