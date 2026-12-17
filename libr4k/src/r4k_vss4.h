/* Reverb 4000 VSS-4: the audio interrupt P:0x09AF..0x0C1B and the tank it calls.
 *
 * Each stereo frame of the block runs through a DC blocker into an eight-frame
 * word pair at X:0x740. Two taps then scale the pair, and the tank P:0x0331..
 * 0x0B8B walks its two lattice sections and seven line lengths in the delay
 * memory at X/Y:0x180000 over the scheduled early reflections, leaving the
 * tank's sums in the accumulators. A ramped word scales the pair, the mixer
 * blends it with the filtered input, a one-pole feeds the output belt, and the
 * carry pair leaves as the status streams. The belt and the status words reach
 * the host eight frames later.
 *
 * The runtime is r4k_vss4_core.h: the interrupt outside the tank, the lattice
 * sections and the staging of a config's words. A config holds the coefficient
 * values one preset resolves to, grouped by the structure they configure; the
 * load's firmware addresses stay in the private staging path. Setup builds it
 * once per rate; the kernel never allocates and reads no context. At 88.2 and
 * 96 kHz the tank runs at half the audio rate behind the FIR pair, and the
 * latency stays eight frames.
 */
#ifndef R4K_VSS4_H
#define R4K_VSS4_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"
#include "r4k_vss4_core.h"

enum {
  /* The staged early-filter blocks: four rounds per channel, six words each,
   * and the trim block the load stages last. */
  R4K_VSS4_SHORT_ROUNDS = 4,
  R4K_VSS4_SHORT_STAGES = 2 * R4K_VSS4_SHORT_ROUNDS,
  R4K_VSS4_SHORT_WORDS = 6,
  R4K_VSS4_TRIM_WORDS = 2,
};

/* One scheduled reflection: the space its sample comes from and the sum it
 * starts. */
typedef struct {
  uint8_t use_x;
  uint8_t output;
} r4k_vss4_reflection_tap;

typedef struct {
  unsigned count;
  r4k_vss4_reflection_tap tap[R4K_VSS4_TAPS];
} r4k_vss4_reflection_plan;

/* The coefficient values, grouped by the structure each group configures. The
 * index of a group is the first word of its first lane; the private staging
 * table in r4k_vss4_setup.c names each group's firmware address per image. */
enum {
  R4K_VSS4_LEVEL = 0,               /* 2: Y:0x020B/0x020C or Y:0x0233/0x0234: early, reverb */
  R4K_VSS4_PREDELAY = 2,            /* 2: Y:0x01DB/0x01DC: the ring position */
  R4K_VSS4_PREDELAY_GAIN = 4,       /* 2: Y:0x020D or Y:0x0235/0x0236 */
  R4K_VSS4_MOD_INPUT = 6,           /* 24: Y:0x0041..: two channels of twelve diffuser words */
  R4K_VSS4_MOD_LEVEL = 30,          /* 4: X:0x00D0..: the ring's two level words per channel */
  R4K_VSS4_MOD_FLAGS = 34,          /* 2: X:0x000C/0x000D: the two channels' mode bytes */
  R4K_VSS4_MOD_RAMP = 36,           /* 2: Y:0x015D/0x015E: the reverb level ramp */
  R4K_VSS4_MOD_OFFSET = 38,         /* 4: Y:0x005B..: two ring offsets per channel */
  R4K_VSS4_MOD_CURSOR = 42,         /* 7: Y:0x0160..0x0166: the ring's start and three delays */
  R4K_VSS4_MOD_LINE = 49,           /* 68: Y:0x0167..: two channels of thirty-four line words */
  R4K_VSS4_MOD_MIRROR = 117,        /* 14: Y:0x0400/0x0500: seven copies per channel */
  R4K_VSS4_DIFFUSION = 131,         /* 84: Y:0x0065..: fourteen lines of six slot words */
  R4K_VSS4_DIFFUSION_POLARITY = 215,/* 14: Y:0x0075..: each line's polarity word */
  R4K_VSS4_FEEDBACK = 229,          /* 6: Y:0x005F..: two channels of three feedback words */
  R4K_VSS4_FEEDBACK_PAIR = 235,     /* 4: Y:0x0159..: two channels of a feedback pair */
  R4K_VSS4_LINE_FILTER = 239,       /* 140: Y:0x006B..: fourteen lines of ten filter words */
  R4K_VSS4_LINE_LEVEL = 379,        /* 6: Y:0x0153..: two channels of three line levels */
  R4K_VSS4_REFLECT_RING = 385,      /* 14: X:0x0400 or X:0x0500: the modulation ring's copies */
  R4K_VSS4_REFLECT_DELAY = 399,     /* 14: X:0x00D5..: each reflection's delay */
  R4K_VSS4_REFLECT_PHASE = 413,     /* 14: X:0x00D4..: each reflection's phase */
  R4K_VSS4_REFLECT_INCREMENT = 427, /* 14: X:0x00F0..: each reflection's increment */
  R4K_VSS4_WINDOW = 441,            /* 256: Y:0x0600 or Y:0x1B0100: the diffuse field window */
  R4K_VSS4_TAP_OFFSET = 697,        /* 120: Y:0x0237 or Y:0x020E: the reflection tap offsets */
  R4K_VSS4_TAP_GAIN = 817,          /* 120: X and Y:0x043B or 0x053B: the tap gains */
  R4K_VSS4_TANK_POINTER = 937,      /* 2: Y:0x01AD/0x01AE: the tank program and tail addresses */
  R4K_VSS4_SHORT_CORNER = 939,      /* 6: Y:0x01E3 or Y:0x01DF: each channel's corner triple */
  R4K_VSS4_SHORT_LEVEL = 945,       /* 6: Y:0x01FE or Y:0x01FA: each channel's level triple */
  R4K_VSS4_SHORT_WRITER = 951,      /* 12: Y:0x021F or Y:0x01FD: each channel's gain squares */
  R4K_VSS4_SHORT_LENGTH = 963,      /* 6: Y:0x01DD or Y:0x01DC: the output lengths */
  R4K_VSS4_GROUP_FLAG = 969,        /* 1: X:0x0010 or X:0x0018: the image's group trigger */
  R4K_VSS4_COEFS = 970,
};
/* Everything a preset resolves to at one rate. Only setup builds it. The
 * staged early-filter blocks are separate from coef[] because the image copies
 * them into Y through the X:0x11E block instead of reading them in place. */
typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  unsigned location;    /* 0..10: the design row the load's jobs read */
  unsigned df_size;     /* 0..15: the diffusion size the Size knob selects */
  r4k_vss4_reflection_plan reflections;
  int32_t coef[R4K_VSS4_COEFS];
  int32_t short_stage[R4K_VSS4_SHORT_STAGES][R4K_VSS4_SHORT_WORDS];
  int32_t trim_stage[R4K_CHANNELS][R4K_VSS4_TRIM_WORDS];
  int32_t dry;
  int32_t dry_pan[R4K_CHANNELS][R4K_CHANNELS]; /* output by source */
} r4k_vss4_config;

/* A load is idle between configs; otherwise its step counts the apertures it has
 * already used, one per staged block. */
enum { R4K_VSS4_LOAD_IDLE = 0xff };

/* The instance: the shared runtime state and the config last applied. A
 * process call with a different config stages it at the next chunk boundary and
 * leaves the delay memory and every filter state as they were. The load hands
 * its short-filter blocks over one aperture at a time, so a live edit that
 * moves them is still being delivered while the next chunks render. */
typedef struct {
  r4k_vss4_core_state core;
  r4k_vss4_config applied;
  r4k_vss4_config pending; /* the config a load is delivering */
  uint8_t load_step;       /* R4K_VSS4_LOAD_IDLE, or the step just performed */
  uint8_t load_count;      /* short-filter blocks the load still has to hand over */
  uint8_t load_stage[R4K_VSS4_SHORT_STAGES];
  uint8_t load_lane; /* channels whose corner and level triples wait */
  bool load_mute;    /* the restage silences the mixer banks first */
  bool load_all;     /* the restage returns every group, not only the moved ones */
  bool load_scheduler;  /* the reflection scheduler's job is due */
  bool load_diffusion;  /* the diffusion job is due */
  int32_t mixer[6];  /* the target bank boot leaves, for a muted restage */
} r4k_vss4_state;

/* The rest state: the rate's boot words, the config staged, and 512 blocks of
 * silence through the image so its delay memory and filters start settled. A
 * NULL argument or a config for another rate than the four the library runs at
 * leaves the state untouched. */
void r4k_vss4_state_init(r4k_vss4_state *state, const r4k_vss4_config *config);

void r4k_vss4_process_split(r4k_vss4_state *state, const r4k_vss4_config *config,
                            const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                            int32_t *out_r, size_t frames);

void r4k_vss4_process_f32(r4k_vss4_state *state, const r4k_vss4_config *config, const float *in_l,
                          const float *in_r, float *out_l, float *out_r, size_t frames);

void r4k_vss4_process_interleaved(r4k_vss4_state *state, const r4k_vss4_config *config,
                                  const int32_t *in, int32_t *out, size_t frames);

void r4k_vss4_process_frame(r4k_vss4_state *state, const r4k_vss4_config *config,
                            const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

/* Moves the fourteen reflection phases, the call count at Y:8 and the update
 * record to where the state_init rest state with this config holds them after
 * `seconds` of device time, round(seconds * rate) frames; a time that is negative
 * or not finite is 0. The fractional offsets that smooth each phase's steps keep
 * their words and settle onto the new phases within two rounds of the fourteen
 * updates, 1792 tank calls, to within a residue under 128 in their 24-bit words.
 * A config for another rate than the state runs at changes nothing. */
void r4k_vss4_align(r4k_vss4_state *state, const r4k_vss4_config *config, double seconds);

#endif /* R4K_VSS4_H */
