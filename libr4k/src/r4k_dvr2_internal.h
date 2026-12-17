/* The DVR-2 pieces no host needs: the WIZ preset decoder and its H8
 * translation, the transport used by the reference harness, and the staged
 * entry points the reference fixtures check word for word. Not installed.
 */
#ifndef R4K_DVR2_INTERNAL_H
#define R4K_DVR2_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_dvr2.h"

enum {
  R4K_DVR2_PAYLOAD_BYTES = 70,
  R4K_DVR2_PARAM_WORDS = 35,
  R4K_DVR2_RAMP_WORDS = 2048,
  R4K_DVR2_IMPULSE_48K_WORDS = 110,
  R4K_DVR2_IMPULSE_44K_WORDS = 150,
  R4K_DVR2_STARTUP_BLOCKS = 8,
};

/* The preset payload as stored in the WIZ: 35 big-endian 16-bit words. */
typedef struct {
  uint16_t word[R4K_DVR2_PARAM_WORDS];
  /* Word 16 selects the tank layout. High resolution leaves the firmware's
   * `add x0,b` at P:0x034e, points P:0x03a0 at 0x02099e and zeroes the four
   * 0x0a6180 filter descriptors; the normal layout patches 0x034e to
   * `move x0,b`, keeps 0x56e100 and runs the four descriptors. */
  bool low_resolution;
  bool dry_enabled;
} r4k_dvr2_params;

/* The firmware's fixed coefficient tables are built in, so the module is
 * self-contained. A caller that has the tables from another source can pass
 * them here to override the built-ins; pass NULL to use the built-ins. */
typedef struct {
  const int32_t *ramp;        /* 2048 Q23 words for X:0x1a1000 */
  const int32_t *impulse_48k; /* 110 Q23 words for Y:0x153 / X:0x1c8 */
  const int32_t *impulse_44k; /* 150 Q23 words */
} r4k_dvr2_tables;

typedef void (*r4k_dvr2_emit)(void *context, int space, uint32_t address, uint32_t word);

/* One run of staged firmware words: where the translation writes them and
 * where they sit in the config. The setup walks the seventeen runs once per
 * emitted word; the last write to an address wins. */
typedef struct {
  uint16_t address;
  uint16_t index;
  uint16_t words;
  bool y;
} r4k_dvr2_coef_span;

enum { R4K_DVR2_COEF_SPANS = 17 };
extern const r4k_dvr2_coef_span r4k_dvr2_coef_spans[R4K_DVR2_COEF_SPANS];

enum {
  R4K_DVR2_OK = 0,
  R4K_DVR2_UNSUPPORTED_RATE = 1, /* not one of 44100, 48000, 88200, 96000 */
  R4K_DVR2_INVALID_ARGUMENT = 2,
};

/* The 2048 Q23 words the modulation reads from the arena at X:0x1a1000. */
extern const int32_t r4k_dvr2_ramp_table[R4K_DVR2_RAMP_WORDS];

void r4k_dvr2_params_decode(r4k_dvr2_params *params, const uint8_t payload[R4K_DVR2_PAYLOAD_BYTES]);

/* Emit DSP setup for a preset into X (0), Y (1) and P (2). An unsupported
 * rate returns R4K_DVR2_UNSUPPORTED_RATE before anything is emitted. */
int r4k_dvr2_params_configure(const r4k_dvr2_params *params, unsigned hz,
                              const r4k_dvr2_tables *tables, r4k_dvr2_emit emit, void *context);

/* The reference fixtures hold the firmware's whole low banks. These map a
 * firmware word onto the state group, so a dump can be replayed and compared
 * without exposing the groups themselves. A word the port does not model is
 * not mapped. */
bool r4k_dvr2_bank_mapped(const r4k_dvr2_state *state, int space, uint32_t address);
int32_t r4k_dvr2_bank_read(const r4k_dvr2_state *state, int space, uint32_t address);
void r4k_dvr2_bank_write(r4k_dvr2_state *state, int space, uint32_t address, int32_t word);

/* The register file the tank, reflection, delay and output sections hand to
 * one another. */
typedef struct {
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r0, r1, r2, r3, r4, r5, r6, r7;
  int32_t n0, n1, n2, n3, n4, n5, n6, n7;
  uint32_t m0, m1, m2, m3, m4, m5, m6, m7;
} r4k_dvr2_late_registers;

/* The tank sections, broken out for the live-state fixtures. */
void r4k_dvr2_tank_interpolate(r4k_dvr2_state *state, uint32_t r1, uint32_t r2, uint32_t r5);
void r4k_dvr2_tank_ramp(r4k_dvr2_state *state, uint32_t r2, uint32_t r5, uint32_t r7);
void r4k_dvr2_tank_prologue(r4k_dvr2_state *state, bool low_resolution);
void r4k_dvr2_tank_prologue_regs(r4k_dvr2_state *state, r4k_dvr2_late_registers *registers,
                                 bool low_resolution);
void r4k_dvr2_tank_lattice(r4k_dvr2_state *state, r4k_dvr2_late_registers *registers);

/* The boot words and the staged front end, mixer and status sections. */
void r4k_dvr2_reset(r4k_dvr2_state *state);
void r4k_dvr2_input(r4k_dvr2_state *state, const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                    int32_t output[R4K_CHANNELS * R4K_CHUNK_FRAMES]);
void r4k_dvr2_output(r4k_dvr2_state *state);
void r4k_dvr2_output_read(const r4k_dvr2_state *state,
                          int32_t output[R4K_CHANNELS * R4K_CHUNK_FRAMES]);
void r4k_dvr2_status(r4k_dvr2_state *state);

/* One eight frame block through the wet engine: two audio streams and the two
 * status streams the fixtures record. */
void r4k_dvr2_audio_block(r4k_dvr2_state *state,
                          const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                          int32_t output[4 * R4K_CHUNK_FRAMES]);

#endif /* R4K_DVR2_INTERNAL_H */
