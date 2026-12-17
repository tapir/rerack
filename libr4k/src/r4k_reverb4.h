/* Reverb 4: the tank at P:0x312..0x533 and the wet path at P:0x621..0x89a.
 *
 * The tank writes the input to a delay line at X:0x180000 and runs it through
 * two diffusers and the recursive lines that give each Reverb type its tail.
 * The wet path blocks the input's DC, filters it for tone, runs the tank
 * once per two-frame step through a decimator and an interpolator at the
 * double rates, then mixes the wet and dry pairs. The mixed block leaves the
 * aperture eight frames later.
 *
 * A config holds every word a setup resolving the knobs stages once, one named
 * group per updater and in the order that updater stages them, plus the Reverb
 * type it was resolved for. Values only, so a copy is a complete config, and a
 * config is specific to the rate it was set up for. A process call with a
 * different config applies it before the block it renders: the gain ramp's
 * words glide, the rest jump. A config that names another type mutes the wet
 * path first, the way the device's effect bind clears the live gain words and
 * their targets before it stages a new type and sets the targets again. The
 * delay memory and every feedback state stay as they were, so the tail survives
 * a knob or type change.
 *
 * The bulk of the state is the tank's delay memory, inline so a copied state is
 * a whole instance. The rest is the tank's own words, split the way the kernel
 * uses them, and the wet path's words. The audio path allocates nothing and
 * reads no context.
 *
 * The wet path also fills the two status rings the aperture hands the host
 * beside the audio: the block's mixed pair through the scale word at Y:0x40c,
 * plus one channel's phase step, which two phases at X:0x401 and X:0x402 keep.
 * They describe the block the eight-frame delay delivers next, because the
 * interrupt sends the words it computed last time.
 */
#ifndef R4K_REVERB4_H
#define R4K_REVERB4_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"

enum {
  /* The machine windows every boot record and fixture addresses. */
  R4K_REVERB4_X_WORDS = 0x800, /* X:0x000000..0x0007ff */
  R4K_REVERB4_Y_WORDS = 0x800, /* Y:0x000000..0x0007ff */

  /* The tank's delay memory, every line's samples. */
  R4K_REVERB4_ARENA_BASE = 0x180000, /* X:0x180000..0x19ffff */
  R4K_REVERB4_ARENA_WORDS = 0x20000,

  /* The tank's line plan: the lengths, the cross terms and the cursors. */
  R4K_REVERB4_PLAN_WORDS = 0xbd, /* Y:0x100..0x1bc */

  /* The lines' all-pass and damping groups, four words each. */
  R4K_REVERB4_FILTER_WORDS = 0x100, /* Y:0x600..0x6ff */

  /* The modulation filter's coefficients, the X bank and the tank's Y copy. */
  R4K_REVERB4_BANK_WORDS = 0x22, /* X: and Y:0x500..0x521 */

  /* The words the tank walks its sections in. */
  R4K_REVERB4_WORK_WORDS = 0x6d, /* X:0x2c8..0x334 */
  R4K_REVERB4_SLOT_WORDS = 7,    /* X:0x004..0x00a */

  /* The decimator's input rings and the taps they run through. */
  R4K_REVERB4_DECIMATE_WORDS = 200, /* X:0x100..0x1c7 and X:0x200..0x2c7 */
  R4K_REVERB4_DECIMATE_TAPS = 150,  /* Y:0x1be..0x253 */

  /* The interpolator's output rings and the two words of each tap. */
  R4K_REVERB4_INTERPOLATE_WORDS = 100, /* Y:0x300..0x363 and Y:0x380..0x3e3 */
  R4K_REVERB4_INTERPOLATE_TAPS = 75,   /* X:0x336..0x3cb */

  /* The gain ramp's live words and its targets, sixteen each. */
  R4K_REVERB4_GAIN_WORDS = 16, /* Y:0x400..0x40f and Y:0x410..0x41f */

  /* The size of each config group. */
  R4K_REVERB4_MODULATION_WORDS = 40,
  R4K_REVERB4_DECAY_WORDS = 12,
  R4K_REVERB4_TAP_WORDS = 26,
  R4K_REVERB4_GAP_WORDS = 30,
  R4K_REVERB4_DIFFUSER_CHAINS = 2,
  R4K_REVERB4_DIFFUSER_STAGES = 9,
  R4K_REVERB4_PRE_DELAY_WORDS = 4,
  R4K_REVERB4_LEVEL_WORDS = 10,
  R4K_REVERB4_DAMPING_WORDS = 6,
  R4K_REVERB4_ENVELOPE_WORDS = 10,
  R4K_REVERB4_RING_WORDS = 22,
};

/* The positions in gain_live[] and gain_target[] the kernel names. The ramp
 * glides the whole ring, so the tone filter's history shares the ring's slots
 * 8 and 9 with the ramp's words. */
enum {
  R4K_REVERB4_GAIN_TONE = 0,         /* Y:0x400/0x401: the tone filter's gain */
  R4K_REVERB4_GAIN_MIX = 2,          /* Y:0x402..0x405: the Mix words, right then left */
  R4K_REVERB4_GAIN_MUTED = 6,        /* Y:0x400..0x405: what a type change clears */
  R4K_REVERB4_GAIN_TONE_HISTORY = 8, /* Y:0x408/0x409: the tone filter's last sample */
  R4K_REVERB4_GAIN_OUTPUT = 10,      /* Y:0x40a/0x40b: the output trim */
  R4K_REVERB4_GAIN_STATUS = 12,      /* Y:0x40c: the status rings' scale */
};

/* Everything a knob turn resolves to at one rate. Only setup builds it. */
typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  /* The type the setup resolved the words for. Applying a config that names
   * another type to a running state clears the six live gain words the mute
   * covers before it stages, so the wet path ramps back from silence. */
  int reverb_type;
  /* X:0x50e..0x521 and Y:0x50e..0x521: the modulation filter's four coefficient
   * blocks, each block five words in X then five in Y. */
  int32_t modulation[R4K_REVERB4_MODULATION_WORDS];
  /* Y:0x008: the scale word the tank's line filter applies. */
  int32_t scale;
  /* Y:0x110..0x168: the tank's line decays, the first four a run's ends. */
  int32_t decay[R4K_REVERB4_DECAY_WORDS];
  /* Y:0x17f..0x198: each line's length, in the order the tank reads them. */
  int32_t tap[R4K_REVERB4_TAP_WORDS];
  /* Y:0x19a..0x1bc and Y:0x12f..0x15d: each line's distance from the write
   * point. */
  int32_t gap[R4K_REVERB4_GAP_WORDS];
  /* Y:0x117..0x171: each chain's nine diffusers, a gain and its complement. */
  int32_t diffuser[R4K_REVERB4_DIFFUSER_CHAINS][R4K_REVERB4_DIFFUSER_STAGES][2];
  /* Y:0x199..0x1a4: the pre-delay taps, near right and left then far right and
   * left. */
  int32_t pre_delay[R4K_REVERB4_PRE_DELAY_WORDS];
  /* Y:0x106..0x10f: the early and late output words. */
  int32_t level[R4K_REVERB4_LEVEL_WORDS];
  /* Y:0x12b..0x15c: the three damping bands of each line group. */
  int32_t damping[R4K_REVERB4_DAMPING_WORDS];
  /* Y:0x100..0x125: the wet path's two one-pole words and the late level's
   * three, right then left. */
  int32_t envelope[R4K_REVERB4_ENVELOPE_WORDS];
  /* Y:0x133..0x154: the recursive lines' envelope, decay and cross-mix words. */
  int32_t ring[R4K_REVERB4_RING_WORDS];
  int32_t dry;
} r4k_reverb4_config;

/* The tank's own words: the coefficient tapes it sweeps and the working words
 * of its pointer walks. The tank addresses them by the DSP addresses its
 * pointers carry, so the engine resolves each address into one of these. */
typedef struct {
  int32_t delay[R4K_REVERB4_ARENA_WORDS]; /* X:0x180000..0x19ffff */
  int32_t plan[R4K_REVERB4_PLAN_WORDS];   /* Y:0x100: the lengths and cross terms */
  int32_t filter[R4K_REVERB4_FILTER_WORDS]; /* Y:0x600: the line filter groups */
  int32_t bank_x[R4K_REVERB4_BANK_WORDS];   /* X:0x500 */
  int32_t bank_y[R4K_REVERB4_BANK_WORDS];   /* Y:0x500 */
  int32_t work[R4K_REVERB4_WORK_WORDS];     /* X:0x2c8: the walks' working words */
  int32_t slot[R4K_REVERB4_SLOT_WORDS];     /* X:0x004: what a section hands on */
  int32_t input[2];                         /* X:0x00d/0x00e: the pair it renders next */
  int32_t scale;                            /* Y:0x008: the line filter's scale */
  int32_t line_pos[2];                      /* Y:0x009/0x00a: where each line reads next */
  int32_t stray; /* the last resort of an address no Reverb 4 path reads */
} r4k_reverb4_tank;

/* The wet path's words: the rings it carries a block in, the rate halves'
 * filters, the gain ramp and the input filter. */
typedef struct {
  int32_t input[R4K_CHUNK_FRAMES][R4K_CHANNELS]; /* X:0x740 */
  int32_t dry[R4K_CHUNK_FRAMES][R4K_CHANNELS];   /* X:0x403 */
  int32_t wet[R4K_CHUNK_FRAMES][R4K_CHANNELS];   /* X:0x700 */
  int32_t decimate[R4K_CHANNELS][R4K_REVERB4_DECIMATE_WORDS];       /* X:0x100 and X:0x200 */
  int32_t interpolate[R4K_CHANNELS][R4K_REVERB4_INTERPOLATE_WORDS]; /* Y:0x300 and Y:0x380 */
  int32_t decimate_count;                            /* Y:0x1bd */
  int32_t decimate_tap[R4K_REVERB4_DECIMATE_TAPS];    /* Y:0x1be */
  int32_t interpolate_count;                          /* X:0x335 */
  int32_t interpolate_tap[R4K_REVERB4_INTERPOLATE_TAPS][2]; /* X:0x336 */
  int32_t decimate_pos[R4K_CHANNELS];    /* X:0x00f/0x010: the ring's cursor, a slot */
  int32_t interpolate_pos[R4K_CHANNELS]; /* X:0x011/0x012 */
  int32_t gain_live[R4K_REVERB4_GAIN_WORDS];   /* Y:0x400: the ramp's words */
  int32_t gain_target[R4K_REVERB4_GAIN_WORDS]; /* Y:0x410: and where they settle */
  int32_t gain_speed;                          /* X:0x3ff */
  int32_t gain_threshold;                      /* X:0x400 */
  int32_t gain_cursor;                         /* X:0x019: the live slot the ramp walks next */
  int32_t peak_in[R4K_CHANNELS];               /* Y:0x420/0x421 */
  int32_t peak_mix[R4K_CHANNELS];              /* Y:0x422/0x423 */
  int32_t dc_coefficient;                      /* Y:0x005: the input filter's coefficient */
  int32_t dc_hi[R4K_CHANNELS];                 /* X:0x781/0x782 */
  int32_t dc_lo[R4K_CHANNELS];                 /* Y:0x781/0x782 */
  int32_t half_rate;                           /* X:0x00b: the decimator's branch */
  int32_t status[R4K_CHANNELS][R4K_CHUNK_FRAMES]; /* Y:0x424 and Y:0x42c: the host's rings */
  int32_t status_phase[R4K_CHANNELS];             /* X:0x401/0x402: each ring's phase */
  int32_t status_feedback;                        /* Y:0x434: the phase step's feedback */
  int32_t status_bias;                            /* Y:0x435: the word the step adds */
  int32_t status_modulation[R4K_CHANNELS];        /* Y:0x436/0x437: the rings' cross terms */
} r4k_reverb4_wet;

typedef struct {
  r4k_reverb4_tank tank;
  r4k_reverb4_wet wet;
  r4k_reverb4_config applied;
  r4k_chunk chunk;
} r4k_reverb4_state;

/* Starts the tank with its delay memory empty, boots the rate's trim and init
 * words and stages the config's words with the live gains settled on their
 * targets. A NULL argument or a config for another rate than the four the
 * library runs at leaves the state untouched. */
void r4k_reverb4_state_init(r4k_reverb4_state *state, const r4k_reverb4_config *config);

void r4k_reverb4_process_split(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                               const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                               int32_t *out_r, size_t frames);

void r4k_reverb4_process_f32(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                             const float *in_l, const float *in_r, float *out_l, float *out_r,
                             size_t frames);

void r4k_reverb4_process_interleaved(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                                     const int32_t *in, int32_t *out, size_t frames);

void r4k_reverb4_process_frame(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                               const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

/* Moves the two modulation phases to where the state_init rest state with this
 * config holds them after `seconds` of device time, round(seconds * rate)
 * frames; a time that is negative or not finite is 0. Every other word keeps its
 * value. A config for another rate than the state runs at changes nothing. */
void r4k_reverb4_align(r4k_reverb4_state *state, const r4k_reverb4_config *config, double seconds);

#endif /* R4K_REVERB4_H */
