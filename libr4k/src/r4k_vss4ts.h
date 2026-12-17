/* Reverb 4000 VSS-4 TS: the two-reverb sibling of VSS-4.
 *
 * The image runs the same lattice, the same delay memory and the same bridge as
 * VSS-4 (r4k_vss4_core.h), but its input is equalized rather than filtered, its
 * two lattice ends are its own, and its tail section leaves the status word the
 * limit flags ride. It is a true-stereo pair of reverbs: each preset record
 * holds a block of knobs per engine, and both engines share one delay memory.
 *
 * A config holds the coefficient values one preset resolves to, grouped by the
 * structure they configure; the load's firmware addresses stay in the private
 * staging path. Setup builds it once per rate, the kernel never allocates and
 * reads no context.
 */
#ifndef R4K_VSS4TS_H
#define R4K_VSS4TS_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"
#include "r4k_vss4_core.h"

enum { R4K_VSS4TS_ENGINES = 2 }; /* the two blocks the image reads */

/* The coefficient values, grouped by the structure each group configures. The
 * index of a group is the first word of its first lane; the private staging
 * table in r4k_vss4ts_setup.c names each group's firmware address. */
enum {
  R4K_VSS4TS_PREDELAY = 0,             /* 2: Y:0x0043/0x0044: one ring position per engine */
  R4K_VSS4TS_DELAY_GROUP = 2,          /* 70: Y:0x0163..: two engines of thirty-five line words */
  R4K_VSS4TS_LENGTH = 72,              /* 7: Y:0x01A9..0x01AF: the line lengths and mode words */
  R4K_VSS4TS_FLAGS = 79,               /* 2: X:0x0008/0x0009: the engines' mode bytes */
  R4K_VSS4TS_DIFFUSION = 81,           /* 84: Y:0x0065..: fourteen lines of six slot words */
  R4K_VSS4TS_DIFFUSION_POLARITY = 165, /* 14: Y:0x0075..: each line's polarity word */
  R4K_VSS4TS_SHELF = 179,              /* 6: Y:0x005F..: two engines of three shelf words */
  R4K_VSS4TS_SHELF_PAIR = 185,         /* 4: Y:0x0159..: one shelf pair per engine */
  R4K_VSS4TS_LINE_FILTER = 189,        /* 140: Y:0x006B..: fourteen lines of ten filter words */
  R4K_VSS4TS_LINE_LEVEL = 329,         /* 6: Y:0x0153..: two engines of three line levels */
  R4K_VSS4TS_COEFS = 335,
};

/* Everything a preset resolves to at one rate. Only setup builds it. */
typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  int32_t coef[R4K_VSS4TS_COEFS];
  int32_t wet[R4K_CHANNELS];
  int32_t dry[R4K_CHANNELS];
} r4k_vss4ts_config;

/* The instance: the shared runtime state and the config last applied. A
 * process call with a different config stages it at the next chunk boundary
 * and leaves the delay memory and every filter state as they were. */
typedef struct {
  r4k_vss4_core_state core;
  r4k_vss4ts_config applied;
} r4k_vss4ts_state;

/* The rest state: the rate's boot words with the config staged and no warm-up,
 * so its delay memory and filters start cleared. A NULL argument or a config
 * for another rate than the four the library runs at leaves the state
 * untouched. */
void r4k_vss4ts_state_init(r4k_vss4ts_state *state, const r4k_vss4ts_config *config);

void r4k_vss4ts_process_split(r4k_vss4ts_state *state, const r4k_vss4ts_config *config,
                              const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                              int32_t *out_r, size_t frames);

void r4k_vss4ts_process_f32(r4k_vss4ts_state *state, const r4k_vss4ts_config *config,
                            const float *in_l, const float *in_r, float *out_l, float *out_r,
                            size_t frames);

void r4k_vss4ts_process_interleaved(r4k_vss4ts_state *state, const r4k_vss4ts_config *config,
                                    const int32_t *in, int32_t *out, size_t frames);

void r4k_vss4ts_process_frame(r4k_vss4ts_state *state, const r4k_vss4ts_config *config,
                              const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

#endif /* R4K_VSS4TS_H */
