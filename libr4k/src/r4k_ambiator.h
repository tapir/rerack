/* Reverb 4000 Ambiator: the kernel P:0x017D..0x0234 and the setup
 * H8:0x45D18..0x475B8.
 *
 * The Ambiator is a room simulator. Each stereo frame collapses to a mono mid
 * sample that the input filter P:0x0235..0x026E stages into a 524,288-word
 * delay memory. Twelve delay lines read that memory at the distances of one
 * location table row; each line runs its sample through three all-pass
 * diffusers P:0x0277..0x0289 and a four-section filter whose coefficients come
 * from one material row. The thirteen taps, the mid sample and the twelve
 * lines, mix P:0x02A8..0x032A into the stereo wet pair and back into the input
 * filter, so the room feeds itself. The level code then blends the wet pair
 * with the dry input through the input and output trims of the level words.
 *
 * At 88.2 and 96 kHz the kernel runs at half the audio rate: a FIR halves the
 * input P:0x0332..0x0353 and interpolates the wet pair back P:0x0355..0x0386,
 * so the audio latency stays eight frames. A coefficient ramp P:0x01FB..0x022F
 * walks the 401-word bank the setup stages, five words per four frames.
 *
 * The level code stages the wet input drive, a wet Mix word of -1 and dry Mix
 * words of zero, so only the reflections reach the mixer; the input and output
 * trims scale the dry input and the mixed output. An input sample is the
 * signed low 24 bits of an int32_t.
 */
#ifndef R4K_AMBIATOR_H
#define R4K_AMBIATOR_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"
#include "r4k_input_dc.h"
#include "r4k_job.h"

enum {
  R4K_AMBIATOR_TAPS = 13,
  R4K_AMBIATOR_LINES = R4K_AMBIATOR_TAPS - 1,
  R4K_AMBIATOR_LINE_GAINS = 24,
  R4K_AMBIATOR_TAP_MIXES = 7,
  R4K_AMBIATOR_DIFFUSERS = 3,
  R4K_AMBIATOR_FILTER_COEFFICIENTS = 20,
  R4K_AMBIATOR_COEFS = 401,
  R4K_AMBIATOR_ARENA_WORDS = 0x80000,
  R4K_AMBIATOR_ALLPASS_SLOT_WORDS = 0x400,
  R4K_AMBIATOR_DECIMATOR_WORDS = 200,
  R4K_AMBIATOR_INTERPOLATOR_WORDS = 100,
};

/* The positions in coef[], the order the updaters stage them. */
enum {
  R4K_AMBIATOR_COEF_WET_INPUT = 2,  /* X:0x202: the wet input word the level code stages */
  R4K_AMBIATOR_COEF_LINES = 20,     /* X:0x214..: each line's 24 words */
  R4K_AMBIATOR_COEF_TAPS = 308,     /* X:0x334..: seven tap mixes of thirteen words */
};

/* One line's block: four diffuser words, then four cascade sections of five.
 * The last section holds one gain word, so a line's level is its own word. */
enum {
  R4K_AMBIATOR_LINE_LEVEL = 21, /* X:0x229 + 24*line: the fourth section's gain */
};

/* The positions in gain[], the level code's bank. */
enum {
  R4K_AMBIATOR_GAIN_WET_INPUT = 0,   /* the wet input drive, one word a channel */
  R4K_AMBIATOR_GAIN_MIX = 2,         /* the Mix knob's wet and dry pair, in turns */
  R4K_AMBIATOR_GAIN_INPUT_TRIM = 8,  /* the input trim, one word a channel */
  R4K_AMBIATOR_GAIN_OUTPUT_TRIM = 10, /* the output trim, one word a channel */
};

/* One delay range: where it starts in the arena, where its cursor is and how
 * many words it takes before it wraps. */
typedef struct {
  uint32_t cursor;
  uint32_t start;
  uint32_t words;
} r4k_ambiator_delay;

/* One delay line: its three diffusers, its distance from the write point, and
 * its filter's history. */
typedef struct {
  r4k_ambiator_delay allpass[R4K_AMBIATOR_DIFFUSERS];
  uint32_t lag; /* X:0x10D: the line's distance from the write point */
  int32_t x[10];
  int32_t y[10];
} r4k_ambiator_line;

/* The tap mixer's words: six peak followers and the wet pair it leaves. */
typedef struct {
  int32_t peaks[R4K_AMBIATOR_TAP_MIXES - 1]; /* Y:0x00D..0x012 */
  int32_t wet[2];                            /* X:0x007/0x008 */
  int32_t feedback;                           /* X:0x10C: the input filter's last word */
} r4k_ambiator_taps;

/* The input filter's words: X:0x100..0x10C, Y:0x100..0x10B and the peak word
 * at Y:0x00C. x[0] and x[1] are the delay cursor's step and limit, y[0] and
 * y[1] its cursor and wrap span; the rest is filter history. */
typedef struct {
  int32_t x[13];
  int32_t y[12];
  int32_t hold;
} r4k_ambiator_filter;

/* A config holds every word a setup resolving the knobs stages once: the
 * coefficient bank the ramp glides through, the level code's gain words, the
 * delay geometry, the ramp and gain steps, the input DC filter's coefficient
 * and the half-rate FIR. Values only, so a copy is a complete config, and a
 * config is specific to the rate it was set up for. */
typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  int32_t coef[R4K_AMBIATOR_COEFS];
  int32_t gain[R4K_JOB_GAIN_WORDS];
  int32_t fir[R4K_AMBIATOR_DECIMATOR_WORDS];
  uint32_t lag[R4K_AMBIATOR_LINES];
  uint32_t allpass[R4K_AMBIATOR_LINES][R4K_AMBIATOR_DIFFUSERS];
  int32_t ramp_speed;     /* X:0x00A */
  int32_t ramp_threshold; /* X:0x00B */
  int32_t gain_speed;
  int32_t gain_threshold;
  int32_t dc_coefficient;
  unsigned fir_count;
  unsigned half_rate;
} r4k_ambiator_config;

/* H8:0x475b8 holds a Diffusion change: the line levels fade to zero while the
 * lengths wait, land, hold, and only then lift to 0x0ccccc and the config's own
 * words. A config that arrives during the wait replaces the staged one; one that
 * leaves the lengths alone lands on the boundary and ends the wait. */
typedef enum {
  R4K_AMBIATOR_STAGE_NONE,     /* the config's words are live */
  R4K_AMBIATOR_STAGE_FADE,     /* levels target zero, ramp fast, lengths held */
  R4K_AMBIATOR_STAGE_RESIZE,   /* lengths landed, levels still zero */
  R4K_AMBIATOR_STAGE_PRE_GAIN, /* levels target 0x0ccccc */
} r4k_ambiator_stage;

/* The instance: the delay memory, the live words the coefficient and gain
 * ramps glide, the staged replacement a transition is holding back, the
 * half-rate FIR history and the eight-frame aperture. Every arena offset is
 * relative to the start of arena[], so a copied state is an independent
 * instance. */
typedef struct {
  int32_t arena[R4K_AMBIATOR_ARENA_WORDS]; /* Y:0x180000..0x1FFFFF */
  uint32_t input_start;                     /* X:0x10E: where the input filter's delay starts */
  r4k_ambiator_filter input;
  r4k_ambiator_line lines[R4K_AMBIATOR_LINES];
  r4k_ambiator_taps mix;
  int32_t coef[R4K_AMBIATOR_COEFS]; /* the live words, gliding to the config's */
  uint8_t fade_tick;                /* audible blocks until the next poll or sleep ends */
  r4k_ambiator_stage stage;
  uint16_t coef_next;               /* Y:0x00B: the coefficient ramp's cursor */
  r4k_job_gains gains;
  int32_t decimator[R4K_AMBIATOR_DECIMATOR_WORDS]; /* X:0x400..0x4C7 */
  unsigned decimator_pos;                          /* X:0x00C */
  int32_t interpolator[R4K_CHANNELS][R4K_AMBIATOR_INTERPOLATOR_WORDS]; /* Y:0x480/0x500 */
  unsigned interpolator_pos;                                          /* X:0x00D */
  r4k_input_dc_state dc;
  r4k_ambiator_config applied;
  r4k_chunk chunk;
  int32_t status[R4K_CHUNK_FRAMES * R4K_CHANNELS]; /* Y:0x5A4/0x5AC: the last mix, frame-major */
} r4k_ambiator_state;

/* Fills the rest state: filters and detectors empty, the coefficient and gain
 * words settled on the config's, the delay cursors on their slots. A NULL
 * argument or a config for another rate than the four the library runs at
 * leaves the state untouched. */
void r4k_ambiator_state_init(r4k_ambiator_state *state, const r4k_ambiator_config *config);

void r4k_ambiator_process_split(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                                const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                                int32_t *out_r, size_t frames);

void r4k_ambiator_process_f32(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                              const float *in_l, const float *in_r, float *out_l, float *out_r,
                              size_t frames);

void r4k_ambiator_process_interleaved(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                                      const int32_t *in, int32_t *out, size_t frames);

void r4k_ambiator_process_frame(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                                const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

#endif /* R4K_AMBIATOR_H */
