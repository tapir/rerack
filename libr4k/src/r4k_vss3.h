/* Reverb 4000 VSS3 (algorithm 4): the H8's preset load and the DSP's eight
 * frame audio interrupt at P:0x07BA..0x0A3E with the tank it calls.
 *
 * A config carries the words the setup staged, one named group per DSP region,
 * plus the modulation schedule and the three masks of the reflection program
 * the preset's voice selects. The state owns the tank's delay memory and every
 * feedback word inline, so a copied state is a whole instance, and state_init
 * boots it from a config and settles it with 512 silent blocks. At 88.2 and
 * 96 kHz the interrupt runs its decimating and interpolating path instead of
 * the single-rate wet kernel.
 *
 * A same-rate update replaces changed coefficients at the next eight-frame
 * boundary without clearing delay history.
 */
#ifndef R4K_VSS3_H
#define R4K_VSS3_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"

enum {
  R4K_VSS3_DELAY_WORDS = 0x20000,
  /* The reflection taps' ramp, speed and stride words above the low banks. */
  R4K_VSS3_TAPS = 14,
};

/* The three program masks the preset's voice selects: bit n says how the nth
 * tap of the tank's 49 tap loop reads its coefficient. */
typedef struct {
  uint64_t use_x;
  uint64_t save;
  uint64_t save_b;
} r4k_vss3_reflection_plan;

enum {
  R4K_VSS3_MODULATION_STEP = 0,
  R4K_VSS3_INPUT_LEVEL = R4K_VSS3_MODULATION_STEP + 1,
  R4K_VSS3_RATE_MODE = R4K_VSS3_INPUT_LEVEL + 2,
  R4K_VSS3_DELAY_LAYOUT = R4K_VSS3_RATE_MODE + 1,
  R4K_VSS3_REFLECTION_CURVE = R4K_VSS3_DELAY_LAYOUT + 28,
  R4K_VSS3_INTERPOLATOR = R4K_VSS3_REFLECTION_CURVE + 56,
  R4K_VSS3_MODULATION_GAIN = R4K_VSS3_INTERPOLATOR + 151,
  R4K_VSS3_CLEAR = R4K_VSS3_MODULATION_GAIN + 64,
  R4K_VSS3_TANK_GEOMETRY = R4K_VSS3_CLEAR + 1,
  R4K_VSS3_POST_DAMPING = R4K_VSS3_TANK_GEOMETRY + 237,
  R4K_VSS3_VOICE_DELAYS = R4K_VSS3_POST_DAMPING + 4,
  R4K_VSS3_LATTICE_CURVE = R4K_VSS3_VOICE_DELAYS + 60,
  R4K_VSS3_TANK_FILTER = R4K_VSS3_LATTICE_CURVE + 56,
  R4K_VSS3_REFLECTION_MATRIX = R4K_VSS3_TANK_FILTER + 31,
  R4K_VSS3_DECIMATOR = R4K_VSS3_REFLECTION_MATRIX + 83,
  R4K_VSS3_MODULATION_SCHEDULE = R4K_VSS3_DECIMATOR + 151,
  R4K_VSS3_OUTPUT_MIXER = R4K_VSS3_MODULATION_SCHEDULE + 64,
  R4K_VSS3_COEFS = R4K_VSS3_OUTPUT_MIXER + 6,
};

typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  int32_t coef[R4K_VSS3_COEFS];
  int32_t ramp[R4K_VSS3_TAPS];  /* Y:0x198001 + 32 n: the tap's phase */
  int32_t speed[R4K_VSS3_TAPS]; /* Y:0x198201 + 32 n: and its step */
  int32_t stride[2];            /* Y:0x1983C1 + 32 n: the late schedule's step */
  r4k_vss3_reflection_plan plan;
  int16_t mod_type;
} r4k_vss3_config;

typedef struct {
  int32_t delay[R4K_CHANNELS][R4K_VSS3_DELAY_WORDS];
  int32_t aperture_control[0x45];
  int32_t delay_layout[0x12f];
  int32_t reflection_curve[0x8c];
  int32_t interpolator_input[0xc8];
  int32_t interpolator_work[0xb8];
  int32_t input_history[0x180];
  int32_t reflection_history[0x180];
  int32_t modulation_gain[0x80];
  int32_t aperture_audio[0x100];
  int32_t input_control[0x41];
  int32_t tank_geometry[0xef];
  int32_t tank_filter[0x147];
  int32_t decimator_work[0x109];
  int32_t resampler_history[0xf0];
  int32_t mixer_history[0x90];
  int32_t modulation_wave[0x180];
  int32_t reflection_schedule[0x100];
  int32_t dc_and_status[0x80];
  int32_t coef[R4K_VSS3_COEFS];
  int32_t ramp[R4K_VSS3_TAPS];
  int32_t speed[R4K_VSS3_TAPS];
  int32_t stride[2];
  r4k_vss3_reflection_plan plan;
  r4k_chunk chunk;
  unsigned sample_rate;
  int16_t applied_mod_type;
  bool cleared;
} r4k_vss3_state;

/* Fills the rest state: the firmware's overlay boot words, the config's
 * coefficients and modulation schedule, the sine table, and 512 settled silent
 * blocks. A NULL argument or a config for another rate than the four the
 * library runs at leaves the state untouched. */
void r4k_vss3_state_init(r4k_vss3_state *state, const r4k_vss3_config *config);

void r4k_vss3_process_split(r4k_vss3_state *state, const r4k_vss3_config *config,
                            const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                            int32_t *out_r, size_t frames);

void r4k_vss3_process_f32(r4k_vss3_state *state, const r4k_vss3_config *config, const float *in_l,
                          const float *in_r, float *out_l, float *out_r, size_t frames);

void r4k_vss3_process_interleaved(r4k_vss3_state *state, const r4k_vss3_config *config,
                                  const int32_t *in, int32_t *out, size_t frames);

void r4k_vss3_process_frame(r4k_vss3_state *state, const r4k_vss3_config *config,
                            const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

/* Moves the sixteen modulation slots, each one's ramp, counter and gain with its
 * step, to where the state_init rest state with this config holds them after
 * `seconds` of device time, round(seconds * rate) frames; a time that is negative
 * or not finite is 0. The delay cursor still picks the slot each call, so the
 * slot visits keep the state's own position in their 32-call cycle, and the tap
 * coefficients a slot's next visit rewrites keep their values until then. A
 * config for another rate than the state runs at changes nothing. */
void r4k_vss3_align(r4k_vss3_state *state, const r4k_vss3_config *config, double seconds);

#endif /* R4K_VSS3_H */
