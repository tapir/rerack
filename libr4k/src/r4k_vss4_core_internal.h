/* The VSS-4 family runtime behind both effects: the private address view into
 * the semantic low regions, the coefficient staging, the wet interrupt, the
 * shared lattice sections and the half-rate filter pair.
 *
 * The instruction translation addresses the image through pointer registers,
 * so it needs a word at an arbitrary firmware address. The view here is the
 * only place that translation happens: each low address lands in one named
 * region of r4k_vss4_core.h, and the two delay memories sit above
 * R4K_VSS4_ARENA_BASE. Hosts see the regions, never an address.
 *
 * Not installed.
 */
#ifndef R4K_VSS4_CORE_INTERNAL_H
#define R4K_VSS4_CORE_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_dsp_math.h"
#include "r4k_swf.h"
#include "r4k_vss4_core.h"

enum {
  R4K_VSS4_LOW_WORDS = 0x800,     /* X and Y:0x000000..0x0007ff, the low words */
  R4K_VSS4_X_WORDS = R4K_VSS4_LOW_WORDS,
  R4K_VSS4_Y_WORDS = R4K_VSS4_LOW_WORDS,
  R4K_VSS4_ARENA_BASE = 0x180000, /* the delay memory's first word */
  R4K_VSS4_IMAGES = R4K_VSS4_TS + 1,
  R4K_VSS4_FRAMES = R4K_CHUNK_FRAMES,
  R4K_VSS4_STREAMS = 4, /* two audio streams and the two status words */
};

/* The status a config build reports: 0, or why a preset cannot be staged. */
enum {
  R4K_VSS4_OK = 0,
  R4K_VSS4_UNSUPPORTED_RATE = 1,
  R4K_VSS4_UNSUPPORTED_POSITION = 2,
  R4K_VSS4_INVALID_TABLES = 4,
};

/* The memory space an emitted word belongs to. */
enum { R4K_VSS4_X_SPACE = 0, R4K_VSS4_Y_SPACE = 1, R4K_VSS4_P_SPACE = 2 };

/* One coefficient group: `lanes` runs of `words` that start at `address` and
 * repeat every `stride` words. A zero word count leaves the group out of that
 * image, which is how the same index serves the single, double and TS layouts.
 * The values themselves live in the config's coef[] at `index`. */
typedef struct {
  uint32_t address;
  uint16_t index;
  uint16_t words[R4K_VSS4_IMAGES]; /* words per lane, by image */
  uint16_t stride;
  uint8_t lanes;
  uint8_t space;
} r4k_vss4_coef_span;

/* One staged word: the space, its address and a 24-bit value. */
typedef void (*r4k_vss4_emit)(void *context, unsigned space, uint32_t address, uint32_t word);

/* The private view: one address in one space. A bank built in the function
 * that uses it is a constant there, so every region is the state plus a fixed
 * offset. */
typedef struct {
  r4k_vss4_core_state *state;
  bool y;
} r4k_vss4_bank;

static inline r4k_vss4_bank r4k_vss4_core_x_bank(r4k_vss4_core_state *state) {
  const r4k_vss4_bank bank = {state, false};
  return bank;
}

static inline r4k_vss4_bank r4k_vss4_core_y_bank(r4k_vss4_core_state *state) {
  const r4k_vss4_bank bank = {state, true};
  return bank;
}

/* The checked bank layout puts an int32_t at every low word offset. */
static inline int32_t *r4k_vss4_low(r4k_vss4_bank bank) {
  return bank.y ? (int32_t *)&bank.state->y : (int32_t *)&bank.state->x;
}

static inline int32_t *r4k_vss4_delay(r4k_vss4_bank bank) {
  return bank.y ? bank.state->y_delay : bank.state->x_delay;
}

/* A word of the image: one low region word, or one delay word above
 * R4K_VSS4_ARENA_BASE. Any other address reads 0 and drops a write. The plain
 * accessors expect a pointer into the low words and the delay ones a pointer
 * into the delay memory; both give the same word for every address. */
static inline int32_t r4k_vss4_load(r4k_vss4_bank bank, uint32_t address) {
  if (R4K_LIKELY(address < R4K_VSS4_LOW_WORDS)) {
    return r4k_vss4_low(bank)[address];
  }
  const uint32_t offset = address - R4K_VSS4_ARENA_BASE;
  return offset < R4K_VSS4_ARENA_WORDS ? r4k_vss4_delay(bank)[offset] : 0;
}

static inline int32_t r4k_vss4_load_delay(r4k_vss4_bank bank, uint32_t address) {
  const uint32_t offset = address - R4K_VSS4_ARENA_BASE;
  if (R4K_LIKELY(offset < R4K_VSS4_ARENA_WORDS)) {
    return r4k_vss4_delay(bank)[offset];
  }
  return address < R4K_VSS4_LOW_WORDS ? r4k_vss4_low(bank)[address] : 0;
}

static inline void r4k_vss4_store(r4k_vss4_bank bank, uint32_t address, int32_t word) {
  if (R4K_LIKELY(address < R4K_VSS4_LOW_WORDS)) {
    r4k_vss4_low(bank)[address] = word;
    return;
  }
  const uint32_t offset = address - R4K_VSS4_ARENA_BASE;
  if (offset < R4K_VSS4_ARENA_WORDS) {
    r4k_vss4_delay(bank)[offset] = word;
  }
}

static inline void r4k_vss4_store_delay(r4k_vss4_bank bank, uint32_t address, int32_t word) {
  const uint32_t offset = address - R4K_VSS4_ARENA_BASE;
  if (R4K_LIKELY(offset < R4K_VSS4_ARENA_WORDS)) {
    r4k_vss4_delay(bank)[offset] = word;
  } else if (address < R4K_VSS4_LOW_WORDS) {
    r4k_vss4_low(bank)[address] = word;
  }
}

static inline int32_t *r4k_vss4_slot(r4k_vss4_bank bank, uint32_t address) {
  if (address < R4K_VSS4_LOW_WORDS) {
    return r4k_vss4_low(bank) + address;
  }
  const uint32_t offset = address - R4K_VSS4_ARENA_BASE;
  return offset < R4K_VSS4_ARENA_WORDS ? r4k_vss4_delay(bank) + offset : NULL;
}

/* The accumulator pair the interrupt keeps across stages. */
typedef struct {
  int64_t a;
  int64_t b;
} r4k_vss4_accumulator;

/* 0x12802: 10^(decibels / 20), the level-to-gain step both loads use. */
static inline float r4k_vss4_level_gain(float decibels) {
  return r4k_swf_pow(10.0f, r4k_swf_mul(decibels, 0x1.99999ap-5f));
}

/* The load's min(max(value, low), high): a low bound that wins over a NaN. */
static inline float r4k_vss4_clamp(float value, float low, float high) {
  if (!(value > low)) {
    return low;
  }
  return value > high ? high : value;
}

/* Register values retained between the tank's lattice sections. */
typedef struct {
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r0, r1, r2, r3, r4, r5, r6, r7;
  int32_t n0, n1, n2, n3, n4, n5, n6, n7;
} r4k_vss4_tank_registers;

/* Per-frame reverb stage: the effect's own tank on the shared image. `context`
 * is the effect state that registered it. */
typedef void (*r4k_vss4_tank)(const void *context, r4k_vss4_core_state *state,
                              r4k_vss4_accumulator *accumulator, unsigned frame);

/* The tank sections' 24-bit rounding and modulo steps, shared by the lattice
 * head and the VSS-4 variants. */
static inline int64_t r4k_vss4_var_macr(int64_t acc, int32_t a, int32_t b) {
  return r4k_acc56(r4k_round_acc(r4k_mac(acc, a, b)));
}

/* One address register update under M=0x7FFF, the delay memory's 0x8000-word
 * windows. */
static inline uint32_t r4k_vss4_var_step(uint32_t address, int32_t n) {
  return r4k_modulo_step(address, n, 0x7fff);
}

/* Stages one config word into the image, as the boot words go in. Program
 * memory is not staged. */
void r4k_vss4_core_stage_state(void *context, unsigned space, uint32_t address, uint32_t word);

/* Stages every active span's words from `coef` into the image. With `previous`
 * set, only the words whose value changed are written, so a live knob edit
 * leaves the rest of the image as the runtime left it. */
void r4k_vss4_core_stage(r4k_vss4_core_state *state, const int32_t *coef, const int32_t *previous,
                         const r4k_vss4_coef_span *spans, unsigned count, r4k_vss4_image image);

/* The X:0x05 handshake: copy the block staged at X:0x11e to Y:0x0004's address. */
void r4k_vss4_core_commit(r4k_vss4_core_state *state);

/* The image's own start words: the pointer pair the interrupt reads back, the
 * delay cursors and the two constants the carry pair starts from. */
void r4k_vss4_wet_init(r4k_vss4_core_state *state, r4k_vss4_image image);

/* The interrupt outside the tank: the block's input filter, the pair's two
 * scales, the tank's eight frames, the mixer, the output belt, the carry pair
 * and the coefficient ramp. `tank` may be NULL, which stores the incoming
 * accumulators instead of a tank result. */
void r4k_vss4_wet_process(r4k_vss4_core_state *state, r4k_vss4_image image, r4k_vss4_tank tank,
                          const void *tank_context, const int32_t input[2 * R4K_VSS4_FRAMES],
                          int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES],
                          r4k_vss4_accumulator *accumulator);

/* The belt and the status words the last block left, in the aperture's order:
 * streams 0 and 1 the wet pair, 2 and 3 what the carry pair reports. */
void r4k_vss4_wet_pending(r4k_vss4_core_state *state, r4k_vss4_image image,
                          int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES]);

/* One block through the interrupt and the tank, then the belt the last block
 * left: the host's eight frames in and the wet pair out. */
void r4k_vss4_core_render(r4k_vss4_core_state *state, r4k_vss4_image image, r4k_vss4_tank tank,
                          const void *tank_context, const int32_t input[2 * R4K_VSS4_FRAMES],
                          int32_t output[R4K_CHANNELS * R4K_VSS4_FRAMES]);

/* The lattice both effects run: four taps of the seven-line tank, the section
 * head the variant stages share, their seven-tap sum and the bridge between the
 * two lattice sections. */
void r4k_vss4_tank_block(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers);
void r4k_vss4_tank_head(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                        bool advance_taps);
int32_t r4k_vss4_tank_sum(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                          bool dual);
void r4k_vss4_tank_bridge(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                          uint32_t output, bool dual);

/* The half-rate rings: the 200-word input ring and the 100-word output ring of
 * one channel. `direct` and `phases` are the two frames the pair carries. */
int64_t r4k_vss4_fir_down(r4k_vss4_core_state *state, unsigned channel, uint32_t pos, unsigned taps,
                          int32_t direct[2]);
void r4k_vss4_fir_up(r4k_vss4_core_state *state, unsigned channel, int64_t wet, unsigned taps,
                     int64_t phases[2]);

#endif /* R4K_VSS4_CORE_INTERNAL_H */
