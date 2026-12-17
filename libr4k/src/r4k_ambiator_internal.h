/* What the Ambiator's two translation units and the reference tests share: the
 * setup's write list and its math, and the kernel's stage routines.
 * Not installed.
 */
#ifndef R4K_AMBIATOR_INTERNAL_H
#define R4K_AMBIATOR_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_ambiator.h"

enum {
  /* The coefficient ramp steps this many words per four-frame wet call. */
  R4K_AMBIATOR_RAMP_STEP = 5,
  /* A wet call renders four frames, interleaved L,R. */
  R4K_AMBIATOR_WET_WORDS = 8,
  /* H8:0x475b8 fades the line levels at this ramp and threshold, H8:0x4767a
   * polls every five audible blocks until the live level reaches the third. */
  R4K_AMBIATOR_FADE_SPEED = 0x1e8480,
  R4K_AMBIATOR_FADE_THRESHOLD = 0x00000a,
  R4K_AMBIATOR_FADE_LEVEL = 0xa3d7,
  /* H8:0x479cc lifts the levels to this word before H8:0x47a24 restores 0x400000. */
  R4K_AMBIATOR_PRE_GAIN = 0x0ccccc,
  R4K_AMBIATOR_FADE_POLL_BLOCKS = 5,
  /* Where the input filter's delay starts, after the twelve lines' slots. */
  R4K_AMBIATOR_INPUT_START = R4K_AMBIATOR_LINES * R4K_AMBIATOR_DIFFUSERS *
      R4K_AMBIATOR_ALLPASS_SLOT_WORDS,

  /* The nine signed 16-bit preset words at payload offset 0x20. */
  R4K_AMBIATOR_PARAM_SIZE = 0,      /* 50..200 is 0.5..2.0, 100 is 1.0 */
  R4K_AMBIATOR_PARAM_SHADE = 1,     /* -30..30 */
  R4K_AMBIATOR_PARAM_DRY_LEVEL = 2,
  R4K_AMBIATOR_PARAM_WET_LEVEL = 3,
  R4K_AMBIATOR_PARAM_DIFFUSION = 4, /* 0 off, 1 normal, 2 metal, 3 smooth */
  R4K_AMBIATOR_PARAM_LOCATION = 5,  /* 0..8, the row of the lag table */
  R4K_AMBIATOR_PARAM_MATERIAL = 6,  /* 0..5, the row of the coefficient tables */
  R4K_AMBIATOR_PARAM_POSITION = 7,
  R4K_AMBIATOR_PARAM_COUNT = 9,
  R4K_AMBIATOR_LOCATIONS = 9,

  /* The space byte the bridge takes in r6; dsp56300.h numbers the same spaces. */
  R4K_AMBIATOR_SPACE_X = 2,
  R4K_AMBIATOR_SPACE_Y = 4,
  /* Room for the longest sequence r4k_ambiator_setup_emit writes: the 425
   * words of a single rate plus the half-rate FIR at 88.2 kHz. */
  R4K_AMBIATOR_SETUP_WORDS = 726,
};

/* The nine preset words as the reference harness feeds them. sample_rate is the
 * kernel rate, not the aperture rate: for 88.2 or 96 kHz audio, set half_rate
 * and pass 44100 or 48000 respectively. */
typedef struct {
  int16_t value[R4K_AMBIATOR_PARAM_COUNT];
  unsigned sample_rate;
  bool half_rate;
} r4k_ambiator_params;

typedef struct {
  uint8_t space;
  uint16_t address;
  uint32_t word;
} r4k_ambiator_write;

/* The input filter's last block: the word it wrote and the address it wrote. */
typedef struct {
  int32_t address;
  int32_t sample;
} r4k_ambiator_filter_output;

/* Emits the setup's whole write list in firmware order: the ramp, the gain
 * slots, the delay geometry, the material coefficients of every line, the
 * diffusion lengths, the tap mixes and the half-rate FIR. The init pass and
 * the load pass stage the FIR twice; one pass lands the same words, so this
 * emits it once. value[] carries the effective knobs: DRY_LEVEL is -100 while
 * the system Kill Dry switch is on. writes needs R4K_AMBIATOR_SETUP_WORDS
 * entries. */
size_t r4k_ambiator_setup_emit(const r4k_ambiator_params *params, r4k_ambiator_write *writes);

/* The setup's filter designs, H8:0x20DEE, H8:0x20348 and H8:0x2125A, and the line
 * writer that folds a material row and the Shade and Diffusion knobs into one
 * line's 18 coefficient words. They validate nothing and cannot fail. */
void r4k_ambiator_design_a(float rate, float freq, float gain, unsigned order, float out[5]);
void r4k_ambiator_design_b(float rate, float freq, float gain, float quality, unsigned order,
                           float out[5]);
void r4k_ambiator_design_c(float rate, float freq, float gain, float quality, unsigned order,
                           float out[5]);
bool r4k_ambiator_line_coefficients(unsigned location, unsigned line, int shade, bool diffuse,
                                    const float gain_db[3], const float staged[15],
                                    int32_t output[18]);

/* The kernel's stage routines, for the reference fixtures. */
void r4k_ambiator_ramp_advance(int32_t live[R4K_AMBIATOR_COEFS], uint16_t *next,
                               const int32_t target[R4K_AMBIATOR_COEFS], int32_t speed,
                               int32_t threshold);
bool r4k_ambiator_fir_for_rate(unsigned hz, const int32_t **taps, size_t *count);
int32_t r4k_ambiator_decimate(int32_t history[R4K_AMBIATOR_DECIMATOR_WORDS], unsigned *next,
                              const int32_t input[4], const int32_t *taps, size_t count);
void r4k_ambiator_interpolate(int32_t history[R4K_CHANNELS][R4K_AMBIATOR_INTERPOLATOR_WORDS],
                              unsigned *next, const int32_t wet[2], const int32_t *taps,
                              size_t count, int32_t output[4]);
int64_t r4k_ambiator_diffuse(int32_t tap, const int32_t coefficients[4],
                             int32_t *const delay[R4K_AMBIATOR_DIFFUSERS]);
void r4k_ambiator_mix_taps(r4k_ambiator_taps *state, const int32_t taps[R4K_AMBIATOR_TAPS],
                           const int32_t gains[R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES]);
void r4k_ambiator_filter_init(r4k_ambiator_filter *state, int32_t base, int32_t span);
r4k_ambiator_filter_output
r4k_ambiator_filter_process(r4k_ambiator_filter *state,
                            const int32_t coef[R4K_AMBIATOR_FILTER_COEFFICIENTS], int32_t left,
                            int32_t right);
void r4k_ambiator_wet_block(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                            const int32_t input[R4K_AMBIATOR_WET_WORDS],
                            int32_t output[R4K_AMBIATOR_WET_WORDS]);

/* The two status streams the aperture returns beside the audio pair, in the
 * aperture's order: the last block's mix before the output trim, one word a
 * frame, left stream first. Y:0x5A4..0x5AB and Y:0x5AC..0x5B3. */
void r4k_ambiator_pending(const r4k_ambiator_state *state, int32_t status[2 * R4K_CHUNK_FRAMES]);

#endif /* R4K_AMBIATOR_INTERNAL_H */
