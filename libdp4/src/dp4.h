/* Ensoniq DP/4 native effects: the one header a host includes, and the contract
 * every effect follows. Every header it collects declares its own C linkage, so a
 * host may include one of them directly, or before this one, from C or from C++.
 *
 * An effect X is declared in dp4_X.h and dp4_X_setup.h and has this interface:
 *
 *   dp4_X_setup_config(...)                        knob values to the words X reads
 *   dp4_X_state_init(state, config)                the rest state
 *   dp4_X_process_split(state, config, in_l, in_r, out_l, out_r, frames)
 *   dp4_X_process_f32(state, config, in_l, in_r, out_l, out_r, frames)
 *   dp4_X_process_interleaved(state, config, in, out, frames)
 *   dp4_X_process_frame(state, config, in, out)
 *
 * DP4_PROCESS_DEFINE(X, dp4_X_frame) builds the four process entry points from
 * the effect's frame function. Setup forces every raw value into its firmware
 * descriptor window and returns 0, or -1 for bad input.
 *
 * The rest state is the one the effect settles in after a long silence: delay
 * memory and detectors empty, every smoothed word on the config's.
 *
 * A knob change is a new config: the host reruns the setup and passes the result
 * to the next process call, which applies it the way the device applies a knob
 * turn.
 *
 * Samples are Q15, a signed 16-bit value in an int32_t: bits 15..0 are used and
 * higher bits are ignored, the same as reading a word out of the device. The
 * split and f32 entry points take separate left and right buffers, the
 * interleaved one L,R,L,R..., the frame one a single L,R pair; f32 converts with
 * dp4_convert.h. An output may be its own input, as hosts process in place; no
 * other overlap is allowed. Nothing allocates.
 *
 * Each effect runs at its verified device rate and the host resamples. The
 * library keeps no global state, so different objects may be used from different
 * threads concurrently, but one object must not be written while another thread
 * uses it.
 */
#ifndef DP4_H
#define DP4_H

/* The C library headers come before extern "C" opens. */
#include <stddef.h>
#include <stdint.h>

#include "dp4_device.h"

#ifdef __cplusplus
extern "C" {
#endif

#include "dp4_base.h"
#include "dp4_convert.h"
/* effects:begin (reverse_engineering/gen_umbrella.py) */
#include "dp4_ddl_2u.h"
#include "dp4_ddl_2u_setup.h"
#include "dp4_deesser.h"
#include "dp4_deesser_setup.h"
#include "dp4_dual_delay.h"
#include "dp4_dual_delay_setup.h"
#include "dp4_ducker_gate.h"
#include "dp4_ducker_gate_setup.h"
#include "dp4_eq_chorus_ddl.h"
#include "dp4_eq_chorus_ddl_setup.h"
#include "dp4_eq_compressor.h"
#include "dp4_eq_compressor_setup.h"
#include "dp4_eq_ddl_with_lfo.h"
#include "dp4_eq_ddl_with_lfo_setup.h"
#include "dp4_eq_flanger_ddl.h"
#include "dp4_eq_flanger_ddl_setup.h"
#include "dp4_eq_panner_ddl.h"
#include "dp4_eq_panner_ddl_setup.h"
#include "dp4_eq_tremolo_ddl.h"
#include "dp4_eq_tremolo_ddl_setup.h"
#include "dp4_eq_vibrato_ddl.h"
#include "dp4_eq_vibrato_ddl_setup.h"
#include "dp4_expander.h"
#include "dp4_expander_setup.h"
#include "dp4_fast_pitch_shift.h"
#include "dp4_fast_pitch_shift_setup.h"
#include "dp4_flanger.h"
#include "dp4_flanger_setup.h"
#include "dp4_gated_reverb.h"
#include "dp4_gated_reverb_setup.h"
#include "dp4_guitar_amp1.h"
#include "dp4_guitar_amp1_setup.h"
#include "dp4_guitar_amp2.h"
#include "dp4_guitar_amp2_setup.h"
#include "dp4_guitar_amp3.h"
#include "dp4_guitar_amp3_setup.h"
#include "dp4_hall_reverb.h"
#include "dp4_hall_reverb_setup.h"
#include "dp4_inverse_expander.h"
#include "dp4_inverse_expander_setup.h"
#include "dp4_keyed_expander.h"
#include "dp4_keyed_expander_setup.h"
#include "dp4_large_plate.h"
#include "dp4_large_plate_setup.h"
#include "dp4_large_room_rev.h"
#include "dp4_large_room_rev_setup.h"
#include "dp4_multitap_delay.h"
#include "dp4_multitap_delay_setup.h"
#include "dp4_no_effect.h"
#include "dp4_no_effect_setup.h"
#include "dp4_nonlin_reverb1.h"
#include "dp4_nonlin_reverb1_setup.h"
#include "dp4_nonlin_reverb2.h"
#include "dp4_nonlin_reverb2_setup.h"
#include "dp4_nonlin_reverb3.h"
#include "dp4_nonlin_reverb3_setup.h"
#include "dp4_octave_divider.h"
#include "dp4_octave_divider_setup.h"
#include "dp4_parametric_eq.h"
#include "dp4_parametric_eq_setup.h"
#include "dp4_phaser_ddl.h"
#include "dp4_phaser_ddl_setup.h"
#include "dp4_pitch_shift_2u.h"
#include "dp4_pitch_shift_2u_setup.h"
#include "dp4_pitch_shifter.h"
#include "dp4_pitch_shifter_setup.h"
#include "dp4_pitchshift_ddl.h"
#include "dp4_pitchshift_ddl_setup.h"
#include "dp4_reverse_reverb.h"
#include "dp4_reverse_reverb2.h"
#include "dp4_reverse_reverb2_setup.h"
#include "dp4_reverse_reverb_setup.h"
#include "dp4_ring_modulator.h"
#include "dp4_ring_modulator_setup.h"
#include "dp4_rotating_speaker.h"
#include "dp4_rotating_speaker_setup.h"
#include "dp4_rumble.h"
#include "dp4_rumble_setup.h"
#include "dp4_sine_noise_gen.h"
#include "dp4_sine_noise_gen_setup.h"
#include "dp4_small_plate.h"
#include "dp4_small_plate_setup.h"
#include "dp4_small_room_rev.h"
#include "dp4_small_room_rev_setup.h"
#include "dp4_speaker_cabinet.h"
#include "dp4_speaker_cabinet_setup.h"
#include "dp4_tempo_delay.h"
#include "dp4_tempo_delay_setup.h"
#include "dp4_tunable_speaker.h"
#include "dp4_tunable_speaker_setup.h"
#include "dp4_vanderpol_filter.h"
#include "dp4_vanderpol_filter_setup.h"
#include "dp4_vcf_distortion.h"
#include "dp4_vcf_distortion_setup.h"
#include "dp4_vocoder.h"
#include "dp4_vocoder_setup.h"
#include "dp4_voice_chorus8.h"
#include "dp4_voice_chorus8_setup.h"
/* effects:end */

#ifdef __cplusplus
}
#endif

#endif /* DP4_H */
