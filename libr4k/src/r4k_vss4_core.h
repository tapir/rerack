/* The runtime VSS-4 and VSS-4 TS share: the audio interrupt outside the tank,
 * the lattice sections both tanks call, the half-rate filter pair and the
 * coefficient staging.
 *
 * The firmware addresses its memory through computed pointers, so the low
 * words are grouped by the structure they belong to: the interrupt's latches,
 * the tank's descriptors and tables, the diffusion lines, the output filters,
 * the wet bank and the delay memory. The same region can hold a different
 * structure in another image, which the private address view in
 * r4k_vss4_core_internal.h knows; no host needs that mapping, and the
 * translation is the only code that addresses a word.
 *
 * The interrupt P:0x09AF..0x0C1B filters the block's input, scales the pair,
 * runs the tank's eight frames, mixes the tank's sums with the filtered input,
 * feeds the output belt and leaves the carry pair as the status streams. The
 * tank's four lattice calls (block, head, sum, bridge) are the same in both
 * images; each effect supplies the rest of its own tank.
 */
#ifndef R4K_VSS4_CORE_H
#define R4K_VSS4_CORE_H

#include <stdint.h>

#include "r4k_base.h"

enum {
  R4K_VSS4_ARENA_WORDS = 0x80000, /* X and Y:0x180000..0x1fffff */
  R4K_VSS4_TAPS = 120,            /* the reflection plan of a full-rate config */
};

/* The image a state's words are laid out for: the 44.1/48 kHz VSS-4 image, the
 * 88.2/96 kHz one, or the shared VSS-4 TS image. */
typedef enum { R4K_VSS4_SINGLE, R4K_VSS4_DOUBLE, R4K_VSS4_TS } r4k_vss4_image;

/* One of the tank's fourteen lines: the firmware's 17-word record, the two
 * all-pass coefficients with their squares, the four-pole filter and the
 * polarity word. */
typedef struct {
  int32_t slot[6];
  int32_t filter[10];
  int32_t polarity;
} r4k_vss4_line;

/* The low X words, by structure. The interrupt's own latches lead; the rest
 * follow the firmware's layout. A region may hold another structure in another
 * image (see the private view). */
typedef struct {
  int32_t reserved[2];         /* 0x000..0x001 */
  int32_t input_cursor;        /* 0x002: the frame the tank reads */
  int32_t output_cursor;       /* 0x003: the frame the tank writes */
  int32_t stage_destination;   /* 0x004: the Y run a staged block copies to */
  int32_t stage_handshake;     /* 0x005: 0x120 asks for that copy */
  int32_t frame[2];            /* 0x006/0x007: the tank's left and right */
  int32_t control[0x38];       /* 0x008..0x03f: image flags, counts and pointers */
  int32_t descriptors[0x60];   /* 0x040..0x09f: the tank's address tables */
  int32_t modulation[0x40];    /* 0x0a0..0x0df: ring levels, TS interpolator */
  int32_t reflection[0x3e];    /* 0x0e0..0x11d: the reflection ring and schedule */
  int32_t staging[0x62];       /* 0x11e..0x17f: the staged block and the single ramp */
  int32_t program[0x248];      /* 0x180..0x3c7: not used by the low image */
  int32_t resampler[0x38];     /* 0x3c8..0x3ff: the half-rate kernel and clears */
  int32_t ring[0x3b];          /* 0x400..0x43a: the ring copies */
  int32_t
      tap_gain[R4K_VSS4_TAPS]; /* 0x43b..0x4b2: single tap gains; the double bank starts at 0x480 */
  int32_t filter[0x48]; /* 0x4b3..0x4fa: the filter clear pair */
  int32_t ring_high[0x40]; /* 0x4fb..0x53a: the double image's ring copies */
  int32_t tap_gain_high[R4K_VSS4_TAPS / 2]; /* 0x53b..0x576 */
  int32_t filter_high[0x51]; /* 0x577..0x5c7: the double image's clears */
  int32_t tables[0x6f]; /* 0x5c8..0x636: the TS coefficient tables */
  int32_t reserved_high[0x59]; /* 0x637..0x68f */
  int32_t ts_ramp[2]; /* 0x690..0x691: the TS ramp pair */
  int32_t reserved_top[0x6e]; /* 0x692..0x6ff */
  int32_t output_belt[0x40]; /* 0x700..0x73f: the interrupt's output belt */
  int32_t input_ring[0x40]; /* 0x740..0x77f: the input pair's ring */
  int32_t dc[0x80]; /* 0x780..0x7ff: the input DC blocker's history */
} r4k_vss4_x_low;

/* The low Y words, by structure. */
typedef struct {
  int32_t control[0x41]; /* 0x000..0x040: the interrupt's own words */
  int32_t input_filter[0x24]; /* 0x041..0x064: diffusion input, offsets, feedback */
  r4k_vss4_line line[14]; /* 0x065..0x152: the tank's fourteen lines */
  int32_t levels[0x14]; /* 0x153..0x166: line levels, feedback pair, ramp, cursor */
  int32_t modulation_lines[0x46]; /* 0x167..0x1ac: the ring's line tables */
  int32_t output_filter[0x86]; /* 0x1ad..0x232: tank pointers, long bank, short stages */
  int32_t taps[0x8d]; /* 0x233..0x2bf: levels, predelay, tap offsets, lengths */
  int32_t wet[0xb0]; /* 0x2c0..0x36f: the single bank and belt */
  int32_t tables[0x90]; /* 0x370..0x3ff: the TS init tables and reset words */
  int32_t mirror[0x3b]; /* 0x400..0x43a: the ring mirrors */
  int32_t
      tap_gain[R4K_VSS4_TAPS]; /* 0x43b..0x4b2: single tap gains; the double bank starts at 0x480 */
  int32_t filter[0x48]; /* 0x4b3..0x4fa: the filter clear pair */
  int32_t mirror_high[0x40]; /* 0x4fb..0x53a: the double image's mirrors */
  int32_t tap_gain_high[R4K_VSS4_TAPS / 2]; /* 0x53b..0x576 */
  int32_t wet_high[0x59]; /* 0x577..0x5cf: the double and TS banks */
  int32_t tables_high[0x30]; /* 0x5d0..0x5ff: the TS trim and system words */
  int32_t window[0x100]; /* 0x600..0x6ff: the diffuse field window */
  int32_t dc[0x100]; /* 0x700..0x7ff: the input DC blocker's history */
} r4k_vss4_y_low;

/* The instance's image: the low words by structure and the two delay memories.
 * Every offset is relative to its array, so a copied state is an independent
 * instance. */
typedef struct r4k_vss4_core_state {
  r4k_vss4_x_low x;
  r4k_vss4_y_low y;
  int32_t x_delay[R4K_VSS4_ARENA_WORDS];
  int32_t y_delay[R4K_VSS4_ARENA_WORDS];
  int32_t interpolated[R4K_CHANNELS][2]; /* the half-rate wet pair */
  r4k_chunk chunk; /* the host's eight-frame aperture */
  r4k_vss4_image image; /* the layout the words booted for */
} r4k_vss4_core_state;

#endif /* R4K_VSS4_CORE_H */
