/* Every effect the test system covers, in report order: dp4_effect_<name> in
 * tests/effect_<name>.c, dp4_firmware_<name> in tests/firmware_<name>.c, and the
 * fixture tests/fixtures/<name>.bin.
 *
 * Recording any of them needs the firmware recorder
 * (reverse_engineering/harness/Makefile, target dp4-record-fw), which replays the
 * OS itself: the framework's own selftest and every ported algorithm alike.
 */
#ifndef DP4_EFFECTS_H
#define DP4_EFFECTS_H

#define DP4_EFFECTS(X)                                                                             \
  X(no_effect)                                                                                     \
  X(selftest)                                                                                      \
  X(hall_reverb)                                                                                   \
  X(large_room_rev)                                                                                \
  X(small_room_rev)                                                                                \
  X(nonlin_reverb1)                                                                                \
  X(large_plate)                                                                                   \
  X(small_plate)                                                                                   \
  X(gated_reverb)                                                                                  \
  X(reverse_reverb)                                                                                \
  X(multitap_delay)                                                                                \
  X(dual_delay)                                                                                    \
  X(parametric_eq)                                                                                 \
  X(vcf_distortion)                                                                                \
  X(speaker_cabinet)                                                                               \
  X(eq_compressor)                                                                                 \
  X(expander)                                                                                      \
  X(inverse_expander)                                                                              \
  X(voice_chorus8)                                                                                 \
  X(eq_chorus_ddl)                                                                                 \
  X(flanger)                                                                                       \
  X(phaser_ddl)                                                                                    \
  X(pitchshift_ddl)                                                                                \
  X(vanderpol_filter)                                                                              \
  X(sine_noise_gen)                                                                                \
  X(eq_tremolo_ddl)                                                                                \
  X(eq_vibrato_ddl)                                                                                \
  X(eq_panner_ddl)                                                                                 \
  X(deesser)                                                                                       \
  X(tunable_speaker)                                                                               \
  X(nonlin_reverb2)                                                                                \
  X(eq_flanger_ddl)                                                                                \
  X(eq_ddl_with_lfo)                                                                               \
  X(reverse_reverb2)                                                                               \
  X(rumble)                                                                                        \
  X(ddl_2u)                                                                                        \
  X(pitch_shift_2u)                                                                                \
  X(vocoder)                                                                                       \
  X(nonlin_reverb3)                                                                                \
  X(guitar_amp1)                                                                                   \
  X(guitar_amp2)                                                                                   \
  X(guitar_amp3)                                                                                   \
  X(ducker_gate)                                                                                   \
  X(ring_modulator)                                                                                \
  X(octave_divider)                                                                                \
  X(keyed_expander)                                                                                \
  X(tempo_delay)                                                                                   \
  X(rotating_speaker)                                                                              \
  X(pitch_shifter)                                                                                 \
  X(fast_pitch_shift)

/* The effects that have an align call (dp4_<name>_align), each described in
 * tests/effect_<name>.c with DP4_EFFECT_ALIGN. */
#define DP4_ALIGNS(X)                                                                              \
  X(hall_reverb)                                                                                   \
  X(large_room_rev)                                                                                \
  X(small_room_rev)                                                                                \
  X(voice_chorus8)                                                                                 \
  X(eq_chorus_ddl)                                                                                 \
  X(flanger)                                                                                       \
  X(phaser_ddl)                                                                                    \
  X(pitchshift_ddl)                                                                                \
  X(eq_tremolo_ddl)                                                                                \
  X(eq_vibrato_ddl)                                                                                \
  X(eq_panner_ddl)                                                                                 \
  X(eq_flanger_ddl)                                                                                \
  X(eq_ddl_with_lfo)                                                                               \
  X(rotating_speaker)

#endif /* DP4_EFFECTS_H */
