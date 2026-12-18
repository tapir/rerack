/* The Intellifex LTD native effects: the one header a host includes, and the
 * contract every effect follows.
 *
 * The DSP sees one mono input and writes a left and a right word: one Q23 input
 * word per sample period (a signed 24-bit value in an int32_t; higher bits are
 * ignored). The split, interleaved and frame entry points take that one word;
 * the float entry point takes one mono float input. The device's two input jacks
 * sum to that one word before the A/D; a host with stereo input combines them.
 * Every effect adds one block of latency:
 * output frame m is the device's output for input frame m - 32, and the first
 * 32 frames are the zero rest output. Effects run at the device's rate,
 * IFX_DEVICE_RATE, with every time a fixed sample count: a host at another
 * rate resamples to it. Setup returns -1 for a NULL pointer. A knob change is
 * a new config passed with the next process call; it applies from the next
 * frame.
 *
 * In the split and float entry points either output may be the input buffer, as
 * hosts process in place. No other overlap is allowed. The interleaved entry
 * point writes L,R pairs and allows no overlap because its output is twice its
 * input. Nothing allocates. The library
 * keeps no global state: different objects may be used from different threads,
 * but one object must not be written while another thread uses it.
 *
 * An effect with a free-running modulation source, the chorus and pitch
 * effects, also has ifx_X_align(state, config, seconds): it sets the source's
 * phases to where state_init with this config and round(seconds *
 * IFX_DEVICE_RATE) frames of silence would leave them, the config unchanged,
 * and touches nothing else, so a looped section can start from the same phase
 * on every pass. The call is deterministic and takes constant time, well under
 * 50 microseconds, at any position: a position gives the same phases whatever
 * the state held before. Only whole blocks count. A position that is negative,
 * not finite or past 12 hours aligns to 0. A read pointer keeps the distance to
 * its write pointer that the stepped run has, wherever the write pointer is
 * now. The pitch grains are exact. A chorus voice's LFO is exact and its sweep
 * within half a word, until its sweep reaches the resync window of a large
 * DEPTH at a slow RATE: the firmware's resets cannot be replayed in constant
 * time, so those words follow the closed form, which ignores them. Reverb and
 * Delay have no such source and no align call.
 */
#ifndef IFX_H
#define IFX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "ifx_base.h"
#include "ifx_chorus8.h"
#include "ifx_chorus8_setup.h"
#include "ifx_chorus_reverb.h"
#include "ifx_chorus_reverb_setup.h"
#include "ifx_convert.h"
#include "ifx_delay.h"
#include "ifx_delay_setup.h"
#include "ifx_device.h"
#include "ifx_pitch.h"
#include "ifx_pitch_reverb.h"
#include "ifx_pitch_reverb_setup.h"
#include "ifx_pitch_setup.h"
#include "ifx_reverb.h"
#include "ifx_reverb_setup.h"

#ifdef __cplusplus
}
#endif

#endif /* IFX_H */
