/* Reverb 4: the tank, the wet path and the eight-frame aperture.
 *
 * The tank transcription, its decimator and its interpolator are here as
 * static helpers; the setup math and the load-phase words are in
 * r4k_reverb4_setup.c. Words are 24-bit values sign-extended in int32_t and
 * the accumulators are the DSP's packed 56-bit A/B.
 */
#include "r4k_reverb4.h"

#include "r4k_dsp_math.h"
#include "r4k_mix.h"
#include "r4k_process.h"
#include "r4k_reverb4_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static int64_t reverb4_mask56(int64_t value) { return value & 0x00ffffffffffffffLL; }

/* 24-bit accumulator reads limit to the 24-bit range and set L on overflow;
 * neither path changes S0/S1, so the data shifter is a pass-through. */
static int32_t reverb4_limit24(int64_t value) { return r4k_store24(r4k_acc56(value)); }

/* A product of two 24-bit words is below 2^47, so the wrap only bites on the
 * sum. */
static int64_t reverb4_mul(int32_t p, int32_t q) {
  return 2 * (int64_t)r4k_s24((uint32_t)p) * r4k_s24((uint32_t)q);
}

static int64_t reverb4_mac(int64_t acc, int32_t p, int32_t q) {
  return reverb4_mask56(acc + reverb4_mul(p, q));
}

/* Convergent rounding at bit 23 leaves the low word in the 56-bit accumulator. */
static int64_t reverb4_round56(int64_t value) { return reverb4_mask56(r4k_round_acc(value)); }

/* Whether `address` lies in the `words` words from `base`. */
static inline bool reverb4_in(uint32_t address, uint32_t base, uint32_t words) {
  return address - base < words;
}

/* The tank moves its words by the DSP addresses its pointers carry, so every
 * access resolves an address into the state's named regions: the delay memory
 * at X:0x180000, the tank's tapes and working words, and the wet path's own
 * words. A NULL says the port keeps no word at that address. Each range is one
 * unsigned compare, since an address below its start wraps to a huge offset.
 * The regions the tank's walks live in are settled at the access and the rest
 * run from the stray helper, which returns the stray word, so the map is
 * written once and a resolved access carries no NULL test. */
static const int32_t *reverb4_xstray(const r4k_reverb4_state *state, uint32_t address) {
  const r4k_reverb4_tank *tank = &state->tank;
  const r4k_reverb4_wet *wet = &state->wet;
  if (reverb4_in(address, 0x781u, 2u)) {
    return &wet->dc_hi[address - 0x781u];
  }
  if (reverb4_in(address, 0x740u, 0x10u)) {
    return &wet->input[(address - 0x740u) / R4K_CHANNELS][(address - 0x740u) % R4K_CHANNELS];
  }
  if (reverb4_in(address, 0x700u, 0x10u)) {
    return &wet->wet[(address - 0x700u) / R4K_CHANNELS][(address - 0x700u) % R4K_CHANNELS];
  }
  if (reverb4_in(address, 0x403u, 0x10u)) {
    return &wet->dry[(address - 0x403u) / R4K_CHANNELS][(address - 0x403u) % R4K_CHANNELS];
  }
  if (address == 0x400u) {
    return &wet->gain_threshold;
  }
  if (address == 0x3ffu) {
    return &wet->gain_speed;
  }
  if (reverb4_in(address, 0x336u, 2u * R4K_REVERB4_INTERPOLATE_TAPS)) {
    const uint32_t offset = address - 0x336u;
    return &wet->interpolate_tap[offset / 2u][offset % 2u];
  }
  if (address == 0x335u) {
    return &wet->interpolate_count;
  }
  if (reverb4_in(address, 0x200u, R4K_REVERB4_DECIMATE_WORDS)) {
    return &wet->decimate[1][address - 0x200u];
  }
  if (reverb4_in(address, 0x100u, R4K_REVERB4_DECIMATE_WORDS)) {
    return &wet->decimate[0][address - 0x100u];
  }
  switch (address) {
  case 0x019u:
    return &wet->gain_cursor;
  case 0x011u:
  case 0x012u:
    return &wet->interpolate_pos[address - 0x011u];
  case 0x00fu:
  case 0x010u:
    return &wet->decimate_pos[address - 0x00fu];
  case 0x00du:
  case 0x00eu:
    return &tank->input[address - 0x00du];
  case 0x00bu:
    return &wet->half_rate;
  default:
    break;
  }
  return &tank->stray;
}

static inline const int32_t *reverb4_xstate(const r4k_reverb4_state *state, uint32_t address) {
  const r4k_reverb4_tank *tank = &state->tank;
  if (R4K_LIKELY(address - 0x2c8u < R4K_REVERB4_WORK_WORDS)) {
    return &tank->work[address - 0x2c8u];
  }
  if (address >= R4K_REVERB4_ARENA_BASE) {
    return &tank->delay[(address - R4K_REVERB4_ARENA_BASE) & (R4K_REVERB4_ARENA_WORDS - 1u)];
  }
  if (address - 0x500u < R4K_REVERB4_BANK_WORDS) {
    return &tank->bank_x[address - 0x500u];
  }
  if (reverb4_in(address, 0x004u, R4K_REVERB4_SLOT_WORDS)) {
    return &tank->slot[address - 0x004u];
  }
  return reverb4_xstray(state, address);
}

/* The port's word view has no stray word: an address it holds none at reads as absent. */
static const int32_t *reverb4_xword(const r4k_reverb4_state *state, uint32_t address) {
  const int32_t *word = reverb4_xstate(state, address);
  return word == &state->tank.stray ? NULL : word;
}

static const int32_t *reverb4_ystray(const r4k_reverb4_state *state, uint32_t address) {
  const r4k_reverb4_tank *tank = &state->tank;
  const r4k_reverb4_wet *wet = &state->wet;
  if (reverb4_in(address, 0x781u, 2u)) {
    return &wet->dc_lo[address - 0x781u];
  }
  if (reverb4_in(address, 0x420u, 4u)) {
    return address < 0x422u ? &wet->peak_in[address - 0x420u] : &wet->peak_mix[address - 0x422u];
  }
  if (reverb4_in(address, 0x400u, 2u * R4K_REVERB4_GAIN_WORDS)) {
    return address < 0x400u + R4K_REVERB4_GAIN_WORDS
               ? &wet->gain_live[address - 0x400u]
               : &wet->gain_target[address - 0x400u - R4K_REVERB4_GAIN_WORDS];
  }
  if (reverb4_in(address, 0x380u, R4K_REVERB4_INTERPOLATE_WORDS)) {
    return &wet->interpolate[1][address - 0x380u];
  }
  if (reverb4_in(address, 0x300u, R4K_REVERB4_INTERPOLATE_WORDS)) {
    return &wet->interpolate[0][address - 0x300u];
  }
  if (reverb4_in(address, 0x1beu, R4K_REVERB4_DECIMATE_TAPS)) {
    return &wet->decimate_tap[address - 0x1beu];
  }
  if (address == 0x1bdu) {
    return &wet->decimate_count;
  }
  switch (address) {
  case 0x009u:
  case 0x00au:
    return &tank->line_pos[address - 0x009u];
  case 0x008u:
    return &tank->scale;
  case 0x005u:
    return &wet->dc_coefficient;
  default:
    break;
  }
  return &tank->stray;
}

static inline const int32_t *reverb4_ystate(const r4k_reverb4_state *state, uint32_t address) {
  const r4k_reverb4_tank *tank = &state->tank;
  if (R4K_LIKELY(address - 0x100u < R4K_REVERB4_PLAN_WORDS)) {
    return &tank->plan[address - 0x100u];
  }
  if (address - 0x500u < R4K_REVERB4_BANK_WORDS) {
    return &tank->bank_y[address - 0x500u];
  }
  if (address - 0x600u < R4K_REVERB4_FILTER_WORDS) {
    return &tank->filter[address - 0x600u];
  }
  return reverb4_ystray(state, address);
}

/* The tank's line walks at r0 and r6 stay inside the bank at 0x500..0x521, so
 * their accessor tests that word range first and hands everything else back. */
static inline const int32_t *reverb4_xbank(const r4k_reverb4_state *state, uint32_t address) {
  if (R4K_LIKELY(address - 0x500u < R4K_REVERB4_BANK_WORDS)) {
    return &state->tank.bank_x[address - 0x500u];
  }
  return reverb4_xstate(state, address);
}

/* The copier's window stepped targets sit in the delay memory, so their
 * accessor tests the arena first. */
static inline const int32_t *reverb4_xdelay(const r4k_reverb4_state *state, uint32_t address) {
  if (R4K_LIKELY(address >= R4K_REVERB4_ARENA_BASE)) {
    return &state->tank.delay[(address - R4K_REVERB4_ARENA_BASE) & (R4K_REVERB4_ARENA_WORDS - 1u)];
  }
  return reverb4_xstate(state, address);
}

static inline const int32_t *reverb4_ybank(const r4k_reverb4_state *state, uint32_t address) {
  if (R4K_LIKELY(address - 0x500u < R4K_REVERB4_BANK_WORDS)) {
    return &state->tank.bank_y[address - 0x500u];
  }
  return reverb4_ystate(state, address);
}

static const int32_t *reverb4_yword(const r4k_reverb4_state *state, uint32_t address) {
  const int32_t *word = reverb4_ystate(state, address);
  return word == &state->tank.stray ? NULL : word;
}

static const int32_t *reverb4_word(const r4k_reverb4_state *state, uint32_t space,
                                   uint32_t address) {
  return space == 0 ? reverb4_xword(state, address) : reverb4_yword(state, address);
}

/* The map reads only the layout, so it answers a const word; a store turns it
 * back into a slot, which holds because every mapped word lives in the state. */
static inline int32_t *reverb4_slot(r4k_reverb4_state *state, const int32_t *word) {
  return (int32_t *)((char *)state + ((const char *)word - (const char *)state));
}

bool r4k_reverb4_word_known(const r4k_reverb4_state *state, uint32_t address) {
  return reverb4_word(state, address >> 15, address & 0x7fffu) != NULL;
}

void r4k_reverb4_word_set(r4k_reverb4_state *state, uint32_t address, int32_t word) {
  const int32_t *target = reverb4_word(state, address >> 15, address & 0x7fffu);
  if (target != NULL) {
    *reverb4_slot(state, target) = word;
  }
}

int32_t r4k_reverb4_word_get(const r4k_reverb4_state *state, uint32_t address) {
  const int32_t *word = reverb4_word(state, address >> 15, address & 0x7fffu);
  return word != NULL ? *word : 0;
}

#define XM(state, a) (*reverb4_slot((state), reverb4_xstate((state), (a))))
#define YM(state, a) (*reverb4_slot((state), reverb4_ystate((state), (a))))
#define XB(state, a) (*reverb4_slot((state), reverb4_xbank((state), (a))))
#define XD(state, a) (*reverb4_slot((state), reverb4_xdelay((state), (a))))
#define YB(state, a) (*reverb4_slot((state), reverb4_ybank((state), (a))))

/* Direct transcription of the Reverb4 tank engine at P:0x312..0x533. The DSP
 * register file is local to one call; X:0x180000..0x19ffff is the state's
 * delay memory, everything else lives in the tank's named words.
 * shortcut: the entry assumes the caller's r7 is 0x32a and L is clear, which
 * is what the gate/ISR leaves before every tank call. Model the L flag when a
 * caller can enter with it set. */

typedef struct {
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r0, r1, r2, r3, r4, r5, r6, r7;
  uint32_t n0, n1, n2, n3, n6;
  uint32_t sr;
  r4k_reverb4_state *state;
} reverb4_cpu;

static int32_t reverb4_hi24(int64_t v) { return (int32_t)((v >> 24) & 0xffffff); }
static int32_t reverb4_lo24(int64_t v) { return (int32_t)(v & 0xffffff); }
static int64_t reverb4_mulsu(int32_t p, int32_t q) {
  return 2 * (int64_t)r4k_s24((uint32_t)p) * (int64_t)((uint32_t)q & 0xffffffu);
}
static int64_t reverb4_macsu(int64_t a, int32_t p, int32_t q) {
  return reverb4_mask56(a + reverb4_mulsu(p, q));
}
static int64_t reverb4_macsuk(int64_t a, int32_t p, int32_t q, int neg) {
  return reverb4_mask56(a + (neg ? -reverb4_mulsu(p, q) : reverb4_mulsu(p, q)));
}
static int64_t reverb4_dmacss(int64_t a, int32_t p, int32_t q) {
  return (r4k_acc56(a) >> 24) + reverb4_mul(p, q);
}
static int64_t reverb4_asl56(int64_t v, unsigned n) {
  return reverb4_mask56((int64_t)((uint64_t)v << n));
}

/* (Rn)+Nn with m == 0xffffff, where the pointer runs free and the step is one
 * masked add. Every modulo the tank steps is 0xffffff except m0's six-word
 * window and the 0x100 and 0x8000 windows its copiers walk, which take the
 * wrapped move below. */
static inline uint32_t reverb4_step(uint32_t r, int32_t modifier) {
  return ((r & 0xffffffu) + (uint32_t)modifier) & 0xffffffu;
}

/* The buffer instructions' modulo-wrapped move: the window is the smallest
 * power of two that holds the modulo, and the step wraps inside it. The step
 * reduces to one add before the bounds test, whatever its size. */
static inline uint32_t reverb4_step_window(uint32_t r, uint32_t m, int32_t modifier) {
  const uint32_t mask = 0xffffff;
  const uint32_t modulo = m + 1;
  uint32_t spread = modulo - 1;
  spread |= spread >> 1;
  spread |= spread >> 2;
  spread |= spread >> 4;
  spread |= spread >> 8;
  spread |= spread >> 16;
  const uint32_t bufsize = spread + 1;
  const uint32_t bufmask = (0u - bufsize) & mask;
  const uint32_t lobound = r & bufmask;
  const uint32_t hibound = (lobound + modulo - 1) & mask;
  int64_t rr = (int64_t)(int32_t)(r & mask) + modifier;
  if (modifier != (int32_t)modulo && modifier != -(int32_t)bufsize) {
    if (modifier > 0) {
      if (rr > (int64_t)(int32_t)hibound) {
        rr -= (int64_t)(int32_t)modulo;
      }
    } else if (modifier < 0) {
      if (rr < (int64_t)(int32_t)lobound) {
        rr += (int64_t)(int32_t)modulo;
      }
    }
  }
  return (uint32_t)(rr & mask);
}

static void reverb4_section_a(reverb4_cpu *c, int32_t in_a, int32_t in_b) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0;
  uint32_t r1, r2, r3, r4;
  uint32_t r5, r7;
  r7 = 0x32a;
  r2 = (uint32_t)XM(state, r7);
  r7++;
  r3 = (uint32_t)XM(state, r7);
  r7++;
  r1 = (uint32_t)XM(state, r7);
  r7++;
  r5 = r2;
  r4 = (uint32_t)XM(state, r7);
  r7++;
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)in_a) * R4K_ACC_STEP);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)in_b) * R4K_ACC_STEP);
  x0 = XM(state, r1);
  r1 = reverb4_step(r1, 1);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t old_a1 = reverb4_limit24(a);
    a = reverb4_mul(y0, x0);
    x0 = old_a1;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    x1 = XM(state, r1);
    r1 = reverb4_step(r1, -1);
    a = reverb4_mac(a, y0, x0);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, y0, x0);
      XM(state, r1) = pre;
      r1 = reverb4_step(r1, 1);
    }
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    XM(state, r3) = reverb4_limit24(a);
    r3 = reverb4_step(r3, 1);
  }
  {
    const int32_t old_b1 = reverb4_limit24(b);
    b = reverb4_mul(x1, y0);
    x0 = old_b1;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    b = reverb4_mac(b, y0, x0);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(b);
      b = reverb4_mac(b, y0, x0);
      XM(state, r1) = pre;
      r1 = reverb4_step(r1, 1);
    }
    XM(state, r3) = reverb4_limit24(b);
    r3 = reverb4_step(r3, 1);
  }
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->r1 = r1;
  c->r2 = r2;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->r7 = r7;
  c->a = a;
  c->b = b;
}

static void reverb4_tank_line(reverb4_cpu *c, uint32_t y9, uint32_t off_lo, uint32_t off_hi,
                              uint32_t out, int first) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r2 = c->r2, r4 = c->r4, r6 = c->r6;
  uint32_t r0;
  uint32_t n0 = c->n0, n6 = c->n6;
  r0 = (uint32_t)YM(state, y9);
  if (first) {
    r6 = 0x50e;
    n6 = 0xfffffffc;
    n0 = 0xfffffffd;
  }
  x0 = XM(state, (r2 + off_lo) & 0xffffff);
  y0 = YM(state, (r4 + off_lo) & 0xffffff);
  x1 = XM(state, (r2 + off_hi) & 0xffffff);
  y1 = YM(state, (r4 + off_hi) & 0xffffff);
  a = reverb4_mul(y0, x0);
  a = reverb4_round56(reverb4_mac(a, y1, x1));
  y0 = YM(state, 8);
  x0 = reverb4_lo24(a);
  x1 = reverb4_hi24(a);
  a = reverb4_mulsu(y0, x0);
  a = reverb4_dmacss(a, y0, x1);
  a = reverb4_asl56(a, 7);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  x1 = reverb4_limit24(a);
  y1 = reverb4_lo24(a);
  b = reverb4_mulsu(x0, y1);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  b = reverb4_macsu(b, x0, y0);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  b = reverb4_macsu(b, x0, y0);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  b = reverb4_macsuk(b, x0, y0, 1);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, (int32_t)n6);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, (int32_t)n0);
  b = reverb4_macsuk(b, x0, y0, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  b = reverb4_dmacss(b, x1, y0);
  /* 0x343..0x347. */
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  b = reverb4_mac(b, y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  b = reverb4_mac(b, y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  b = reverb4_mac(b, -y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, -1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  b = reverb4_mac(b, -y0, x0);
  r0 = reverb4_step_window(r0, 5u, -1);
  b = reverb4_asl56(b, 1);
  XB(state, r0) = reverb4_hi24(b);
  YB(state, r0) = reverb4_lo24(b);
  /* 0x34a..0x353. */
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  a = reverb4_mulsu(x0, y0);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  a = reverb4_macsu(a, x0, y0);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  a = reverb4_macsu(a, x0, y0);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, 1);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  a = reverb4_macsuk(a, x0, y0, 1);
  x0 = XB(state, r6);
  r6 = reverb4_step(r6, (int32_t)n6);
  y0 = YB(state, r0);
  r0 = reverb4_step_window(r0, 5u, (int32_t)n0);
  a = reverb4_macsuk(a, x0, y0, 1);
  x0 = reverb4_limit24(b);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  a = reverb4_dmacss(a, x0, y0);
  /* 0x356..0x35a: two positive then two negative tap products. */
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  a = reverb4_mac(a, y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  a = reverb4_mac(a, y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, 1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  a = reverb4_mac(a, y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, -1);
  y0 = YB(state, r6);
  r6 = reverb4_step(r6, 1);
  a = reverb4_mac(a, -y0, x0);
  x0 = XB(state, r0);
  r0 = reverb4_step_window(r0, 5u, -1);
  a = reverb4_mac(a, -y0, x0);
  a = reverb4_asl56(a, 1);
  XB(state, r0) = reverb4_hi24(a);
  YB(state, r0) = reverb4_lo24(a);
  r0 = reverb4_step_window(r0, 5u, 1); /* l:(r0)+ */
  r0 = reverb4_step_window(r0, 5u, 1); /* move (r0)+,r0 */
  x0 = y1;
  XB(state, r0) = x1;
  YB(state, r0) = x0;
  a = reverb4_asl56(a, 3);
  YM(state, y9) = (int32_t)r0;
  XM(state, out) = reverb4_limit24(a);
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r0 = r0;
  c->r2 = r2;
  c->r4 = r4;
  c->r6 = r6;
  c->n0 = n0;
  c->n6 = n6;
  c->a = a;
  c->b = b;
}

static void reverb4_section_d(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r1 = c->r1, r2 = c->r2, r4 = c->r4;
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mul(x1, y0);
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mac(a, y1, x1);
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mac(a, y1, x1);
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  b = reverb4_mul(y1, x1);
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  b = reverb4_mac(b, y1, x1);
  x1 = XM(state, r2);
  r2 = reverb4_step(r2, 1);
  y1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  b = reverb4_mac(b, y1, x1);
  /* The pair's walk fetches on with nothing consuming the words; only the two
   * pointers move. */
  r2 = reverb4_step(r2, 1);
  r4 = reverb4_step(r4, 1);
  r2 = reverb4_step(r2, 1);
  r4 = reverb4_step(r4, 1);
  r2 = reverb4_step(r2, 1);
  r4 = reverb4_step(r4, 1);
  r2 = reverb4_step(r2, 1);
  r4 = reverb4_step(r4, 1);
  x0 = reverb4_limit24(a);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mul(y0, x0);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t old_b = reverb4_limit24(b);
    b = reverb4_mul(y0, x0);
    x0 = old_b;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y0, x0);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    b = reverb4_mac(b, y0, x0);
    x1 = XM(state, r1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  x0 = XM(state, 0x0d);
  y1 = XM(state, 0x0e);
  a = reverb4_mask56(a + (int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
  b = reverb4_mask56(b + (int64_t)r4k_s24((uint32_t)y1) * R4K_ACC_STEP);
  a = reverb4_asl56(a, 1);
  {
    const int32_t pre_a = reverb4_limit24(a);
    b = reverb4_asl56(b, 1);
    XM(state, r2) = pre_a;
    r2 = reverb4_step(r2, 1);
  }
  XM(state, r2) = reverb4_limit24(b);
  r2 = reverb4_step(r2, 1);
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r2 = r2;
  c->r4 = r4;
  c->a = a;
  c->b = b;
}

static void reverb4_section_e(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x1 = c->x1, y0 = c->y0;
  int32_t x0, y1;
  uint32_t r1 = c->r1, r2 = c->r2, r4 = c->r4, r5 = c->r5;
  uint32_t r7 = c->r7;
  uint32_t r3;
  r3 = (uint32_t)XM(state, r7);
  r7 = reverb4_step(r7, 1);
  XM(state, 0x0a) = (int32_t)r7;
  r7 = 0x2ec;
  for (int pass = 0; pass < 2; ++pass) {
    a = reverb4_mul(x1, y0);
    x0 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y0, x0);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, y0, x0);
      XM(state, r1) = pre;
      r1 = reverb4_step(r1, 1);
    }
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r7) = pre;
      r7 = reverb4_step(r7, 1);
    }
    x0 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y1, x1);
    XM(state, r7) = reverb4_limit24(a);
    r7 = reverb4_step(r7, 1);
    XM(state, r5) = reverb4_limit24(a);
    r5 = reverb4_step(r5, 1);
    b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
    r3 = reverb4_step(r3, 1);
    a = reverb4_mul(y0, x0);
    x0 = XM(state, r1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y0, x0);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    XM(state, r1) = reverb4_limit24(a);
    r1 = reverb4_step(r1, 1);
    XM(state, r5) = reverb4_limit24(b);
    r5 = reverb4_step(r5, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r7) = pre;
      r7 = reverb4_step(r7, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    XM(state, r5) = reverb4_limit24(a);
    r5 = reverb4_step(r5, 1);
    b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
    r3 = reverb4_step(r3, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r7) = pre;
      r7 = reverb4_step(r7, 1);
    }
    x0 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y1, x1);
    XM(state, r2) = reverb4_limit24(b);
    r2 = reverb4_step(r2, 1);
    XM(state, r2) = reverb4_limit24(a);
    r2 = reverb4_step(r2, 1);
    XM(state, r7) = reverb4_limit24(a);
    r7 = reverb4_step(r7, 1);
    XM(state, r2) = x0;
    r2 = reverb4_step(r2, 1);
    x1 = XM(state, r1);
  }
  XM(state, 0x07) = (int32_t)r5;
  r7 = (uint32_t)XM(state, 0x0a);
  r5 = (uint32_t)XM(state, r7);
  r7 = reverb4_step(r7, 1);
  x0 = XM(state, r7);
  r7 = reverb4_step(r7, 1);
  XM(state, 0x05) = x0;
  r4 = reverb4_step(r4, -1);
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r2 = r2;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->r7 = r7;
  c->a = a;
  c->b = b;
}

static void reverb4_section_f(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r1 = c->r1, r3 = c->r3, r4 = c->r4, r5 = c->r5;
  uint32_t n1;
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
  r3 = reverb4_step(r3, 1);
  y0 = YM(state, r5);
  r5 = reverb4_step(r5, 1);
  x0 = XM(state, r3);
  r3 = reverb4_step(r3, 1);
  {
    const int32_t pre = reverb4_limit24(a);
    a = reverb4_mac(a, y0, x0);
    x0 = pre;
  }
  {
    const int32_t pre = reverb4_limit24(a);
    a = reverb4_mac(a, -y0, x0);
    b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r5);
    r5 = reverb4_step(r5, 1);
    (void)pre;
  }
  x0 = XM(state, r3);
  r3 = reverb4_step(r3, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
  }
  b = reverb4_mac(b, -y0, x0);
  x1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  YM(state, r5) = reverb4_limit24(a);
  r5 = reverb4_step(r5, 1);
  YM(state, r5) = reverb4_limit24(b);
  r5 = reverb4_step(r5, -1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r1)) * R4K_ACC_STEP);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mask56(b + (int64_t)r4k_s24((uint32_t)y0) * R4K_ACC_STEP);
    x0 = pre;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  {
    const uint32_t b1 = ((uint32_t)(b >> 24) & 0xffffff) & (uint32_t)y0;
    b = (b & (int64_t)0xffffff) | ((int64_t)b1 << 24) |
        ((int64_t)((uint64_t)b & 0xff000000000000u));
    a = reverb4_mask56((int64_t)r4k_s24((uint32_t)x1) * R4K_ACC_STEP);
  }
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    a = reverb4_mac(a, y0, x0);
    XM(state, r1) = pre;
    r1 = reverb4_step(r1, 1);
    r5 = reverb4_step(r5, -1);
  }
  XM(state, 0x09) = (int32_t)r1;
  r1 = (uint32_t)reverb4_limit24(a);
  {
    const uint32_t a0 = (uint32_t)(a & 0xffffff);
    a = (a & (int64_t)0xff000000000000u) | ((int64_t)a0 << 24) | (int64_t)a0;
  }
  a = (int64_t)((uint64_t)a >> 1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r1)) * R4K_ACC_STEP);
  r1 = reverb4_step_window(r1, 0xffu, 1);
  y0 = reverb4_limit24(a);
  x0 = YM(state, r1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
    y1 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  b = reverb4_mac(b, -y0, x0);
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r4)) * R4K_ACC_STEP);
  r4 = reverb4_step(r4, 1);
  x0 = reverb4_limit24(b);
  n1 = (uint32_t)YM(state, r4) & 0xffffffu;
  r4 = reverb4_step(r4, 1);
  r1 = reverb4_step_window(r1, 0xffu, (int32_t)n1);
  a = reverb4_mac(a, x0, y1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r1)) * R4K_ACC_STEP);
  r1 = reverb4_step_window(r1, 0xffu, 1);
  x0 = YM(state, r1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
  }
  b = reverb4_mac(b, -y0, x0);
  x0 = reverb4_limit24(b);
  y0 = YM(state, r5);
  r5 = reverb4_step(r5, -1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r4)) * R4K_ACC_STEP);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(a);
    b = reverb4_mac(b, x0, y1);
    x0 = pre;
    y1 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  r1 = (uint32_t)XM(state, 0x05);
  {
    const uint32_t a0 = (uint32_t)(a & 0xffffff);
    a = (a & (int64_t)0xff000000000000u) | ((int64_t)a0 << 24) | (int64_t)a0;
  }
  a = (int64_t)((uint64_t)a >> 1);
  x1 = reverb4_limit24(b);
  {
    const uint32_t b0 = (uint32_t)(b & 0xffffff);
    b = (b & (int64_t)0xff000000000000u) | ((int64_t)b0 << 24) | (int64_t)b0;
  }
  YM(state, r5) = reverb4_limit24(a);
  r5 = reverb4_step(r5, 1);
  b = (int64_t)((uint64_t)b >> 1);
  YM(state, r1) = x0;
  r1 = reverb4_step(r1, 1);
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
  a = reverb4_mask56(a + (int64_t)r4k_s24((uint32_t)y1) * R4K_ACC_STEP);
  YM(state, r5) = reverb4_limit24(b);
  r5 = reverb4_step(r5, 1);
  YM(state, r1) = reverb4_limit24(a);
  r1 = reverb4_step(r1, 1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)x1) * R4K_ACC_STEP);
  b = reverb4_mask56(b + (int64_t)r4k_s24((uint32_t)y1) * R4K_ACC_STEP);
  YM(state, r1) = x1;
  r1 = reverb4_step(r1, 1);
  YM(state, r1) = reverb4_limit24(b);
  r1 = reverb4_step(r1, 1);
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->n1 = n1;
  c->a = a;
  c->b = b;
}

static void reverb4_section_g(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r2 = c->r2, r3 = c->r3, r4 = c->r4, r5 = c->r5;
  uint32_t r7 = c->r7;
  uint32_t r1;
  r1 = (uint32_t)XM(state, 0x09);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  x1 = XM(state, r1);
  r1 = reverb4_step(r1, 1);
  x0 = YM(state, r5);
  r5 = reverb4_step(r5, 1);
  a = reverb4_mul(x1, y0);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mac(a, y0, x0);
  x1 = XM(state, r1);
  r1 = reverb4_step(r1, -1);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(a);
    a = reverb4_mac(a, y0, x0);
    XM(state, r1) = pre;
    r1 = reverb4_step(r1, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  x0 = YM(state, r5);
  r5 = reverb4_step(r5, -1);
  b = reverb4_mul(x1, y0);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  b = reverb4_mac(b, y0, x0);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    XM(state, r1) = pre;
    r1 = reverb4_step(r1, 1);
  }
  x1 = reverb4_limit24(a);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  a = reverb4_mask56(a - b);
  r2 = reverb4_step(r2, -1);
  b = reverb4_mask56(b + ((int64_t)r4k_s24((uint32_t)x1) * R4K_ACC_STEP));
  YM(state, r5) = reverb4_limit24(a);
  r5 = reverb4_step(r5, 1);
  YM(state, r5) = reverb4_limit24(b);
  r5 = 0x2f6;
  x0 = XM(state, r7);
  r7 = reverb4_step(r7, 1);
  XM(state, 0x04) = x0;
  x0 = XM(state, r7);
  r7 = reverb4_step(r7, 1);
  XM(state, 0x06) = x0;
  XM(state, 0x08) = (int32_t)r7;
  r7 = (uint32_t)XM(state, 0x07);
  for (int pass = 0; pass < 2; ++pass) {
    x0 = XM(state, r2);
    r2 = reverb4_step(r2, -1);
    a = reverb4_mac(a, y0, x0);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    r2 = reverb4_step(r2, -1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r2);
    r2 = reverb4_step(r2, -1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, x1, y0);
    x1 = reverb4_limit24(a);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mul(x1, y0);
    x0 = XM(state, r1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, y0, x0);
    XM(state, r1) = x1;
    r1 = reverb4_step(r1, 1);
    x0 = XM(state, r1);
    r1 = reverb4_step(r1, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mul(y0, x0);
      x0 = pre;
      y0 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    a = reverb4_mac(a, y0, x0);
    x1 = XM(state, r1);
    r1 = reverb4_step(r1, -1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mul(x1, y0);
      x1 = pre;
      y0 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    a = reverb4_mac(a, y0, x0);
    XM(state, r1) = x1;
    r1 = reverb4_step(r1, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, y0, x0);
      XM(state, r1) = pre;
      r1 = reverb4_step(r1, 1);
      y0 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    a = reverb4_mac(a, x1, y0);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    XM(state, r5) = reverb4_limit24(a);
    r5 = reverb4_step(r5, 1);
    XM(state, r7) = reverb4_limit24(a);
    r7 = reverb4_step(r7, 1);
    a = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, 0x176)) * R4K_ACC_STEP);
  }
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r2 = r2;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->r7 = r7;
  c->a = a;
  c->b = b;
}

static void reverb4_section_h(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  int32_t x0, x1, y0, y1;
  uint32_t r1 = c->r1, r3 = c->r3, r4 = c->r4, r7 = c->r7;
  uint32_t r2, r5;
  uint32_t n1;
  r5 = 0x177;
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
  r3 = reverb4_step(r3, 1);
  y0 = YM(state, r5);
  r5 = reverb4_step(r5, 1);
  x0 = XM(state, r3);
  r3 = reverb4_step(r3, 1);
  {
    const int32_t pre = reverb4_limit24(a);
    a = reverb4_mac(a, y0, x0);
    x0 = pre;
  }
  a = reverb4_mac(a, -y0, x0);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
  r3 = reverb4_step(r3, 1);
  y0 = YM(state, r5);
  r5 = reverb4_step(r5, 1);
  x0 = XM(state, r3);
  r3 = reverb4_step(r3, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
  }
  b = reverb4_mac(b, -y0, x0);
  x1 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mask56(b - a);
    x0 = pre;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  {
    const int32_t pre = reverb4_limit24(b);
    a = reverb4_mask56(a + ((int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP));
    YM(state, r5) = pre;
    r5 = reverb4_step(r5, 1);
  }
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r1)) * R4K_ACC_STEP);
  YM(state, r5) = reverb4_limit24(a);
  r5 = reverb4_step(r5, -1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mask56(b + (int64_t)r4k_s24((uint32_t)y0) * R4K_ACC_STEP);
    x0 = pre;
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  {
    const uint32_t b1 = ((uint32_t)(b >> 24) & 0xffffff) & (uint32_t)y0;
    b = (b & (int64_t)0xffffff) | ((int64_t)b1 << 24) |
        ((int64_t)((uint64_t)b & 0xff000000000000u));
    a = reverb4_mask56((int64_t)r4k_s24((uint32_t)x1) * R4K_ACC_STEP);
  }
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(b);
    a = reverb4_mac(a, y0, x0);
    XM(state, r1) = pre;
    r5 = reverb4_step(r5, -1);
  }
  r1 = (uint32_t)reverb4_limit24(a);
  {
    const uint32_t a0 = (uint32_t)(a & 0xffffff);
    a = (a & (int64_t)0xff000000000000u) | ((int64_t)a0 << 24) | (int64_t)a0;
  }
  a = (int64_t)((uint64_t)a >> 1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r1)) * R4K_ACC_STEP);
  r1 = reverb4_step_window(r1, 0xffu, 1);
  y0 = reverb4_limit24(a);
  x0 = YM(state, r1);
  r1 = reverb4_step_window(r1, 0xffu, -1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
    y1 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  b = reverb4_mac(b, -y0, x0);
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r4)) * R4K_ACC_STEP);
  r4 = reverb4_step(r4, 1);
  x0 = reverb4_limit24(b);
  n1 = (uint32_t)YM(state, r4) & 0xffffffu;
  r4 = reverb4_step(r4, 1);
  r1 = reverb4_step_window(r1, 0xffu, (int32_t)n1);
  a = reverb4_mac(a, x0, y1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r1)) * R4K_ACC_STEP);
  r1 = reverb4_step_window(r1, 0xffu, 1);
  x0 = YM(state, r1);
  {
    const int32_t pre = reverb4_limit24(b);
    b = reverb4_mac(b, y0, x0);
    x0 = pre;
  }
  b = reverb4_mac(b, -y0, x0);
  x0 = reverb4_limit24(b);
  r5 = reverb4_step(r5, -1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r4)) * R4K_ACC_STEP);
  r4 = reverb4_step(r4, 1);
  {
    const int32_t pre = reverb4_limit24(a);
    b = reverb4_mac(b, x0, y1);
    x0 = pre;
    y1 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
  }
  r1 = (uint32_t)XM(state, 0x04);
  {
    const uint32_t a0 = (uint32_t)(a & 0xffffff);
    a = (a & (int64_t)0xff000000000000u) | ((int64_t)a0 << 24) | (int64_t)a0;
  }
  a = (int64_t)((uint64_t)a >> 1);
  x1 = reverb4_limit24(b);
  y0 = YM(state, r4);
  r4 = reverb4_step(r4, 1);
  {
    const uint32_t b0 = (uint32_t)(b & 0xffffff);
    b = (b & (int64_t)0xff000000000000u) | ((int64_t)b0 << 24) | (int64_t)b0;
  }
  YM(state, r5) = reverb4_limit24(a);
  r5 = reverb4_step(r5, 1);
  b = (int64_t)((uint64_t)b >> 1);
  YM(state, r1) = x0;
  r1 = reverb4_step(r1, 1);
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)x0) * R4K_ACC_STEP);
  a = reverb4_mask56(a + (int64_t)r4k_s24((uint32_t)y1) * R4K_ACC_STEP);
  YM(state, r5) = reverb4_limit24(b);
  r5 = reverb4_step(r5, 1);
  YM(state, r1) = reverb4_limit24(a);
  r1 = reverb4_step(r1, 1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)x1) * R4K_ACC_STEP);
  b = reverb4_mask56(b + (int64_t)r4k_s24((uint32_t)y1) * R4K_ACC_STEP);
  YM(state, r1) = x1;
  r1 = reverb4_step(r1, 1);
  YM(state, r1) = reverb4_limit24(b);
  r1 = reverb4_step(r1, 1);
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, r5)) * R4K_ACC_STEP);
  r5 = 0x2fc;
  r2 = (uint32_t)XM(state, 0x06);
  for (int pass = 0; pass < 2; ++pass) {
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r2);
    r2 = reverb4_step(r2, -1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    b = reverb4_mul(x1, y0);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mask56(a + b);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r3);
    r3 = reverb4_step(r3, 1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mask56(a + b);
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mac(a, x1, y0);
      x0 = pre;
      y1 = YM(state, r4);
      r4 = reverb4_step(r4, 1);
    }
    {
      const int32_t pre = reverb4_limit24(a);
      a = reverb4_mask56(-reverb4_mul(y0, x0));
      XM(state, r5) = pre;
      r5 = reverb4_step(r5, 1);
    }
    a = reverb4_mac(a, y1, x1);
    x1 = XM(state, r2);
    r2 = reverb4_step(r2, -1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    a = reverb4_mac(a, x1, y0);
    x0 = XM(state, r2);
    r2 = reverb4_step(r2, -1);
    y0 = YM(state, r4);
    r4 = reverb4_step(r4, 1);
    XM(state, r7) = reverb4_limit24(a);
    r7 = reverb4_step(r7, 1);
    XM(state, r5) = reverb4_limit24(a);
    r5 = reverb4_step(r5, 1);
    a = reverb4_mask56((int64_t)r4k_s24((uint32_t)YM(state, 0x17a)) * R4K_ACC_STEP);
  }
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r2 = r2;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->r7 = r7;
  c->n1 = n1;
  c->a = a;
  c->b = b;
}

static void reverb4_section_i(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int32_t x0, x1, y0, y1;
  uint32_t r1, r2, r3, r4;
  uint32_t r5, r7;
  uint32_t n1, n2, n3;
  r7 = (uint32_t)XM(state, 0x08);
  r5 = (uint32_t)XM(state, r7);
  r7 = reverb4_step(r7, 1);
  r4 = (uint32_t)XM(state, r7);
  r7 = reverb4_step(r7, 1);
  r1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  r2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, -1);
  y0 = XM(state, r4);
  r4 = reverb4_step(r4, 1);
  x0 = XM(state, r4);
  r4 = reverb4_step(r4, 1);
  XM(state, r1) = y0;
  r1 = reverb4_step_window(r1, 0x7fffu, 1);
  XM(state, r2) = x0;
  r2 = reverb4_step_window(r2, 0x7fffu, 1);
  r3 = r1;
  x1 = (int32_t)r2;
  YM(state, r5) = (int32_t)r1;
  r5 = reverb4_step(r5, 1);
  YM(state, r5) = (int32_t)r2;
  r5 = reverb4_step(r5, 1);
  r1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  r2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, -1);
  r1 = reverb4_step_window(r1, 0x7fffu, 1);
  r2 = reverb4_step_window(r2, 0x7fffu, 1);
  YM(state, r5) = (int32_t)r1;
  r5 = reverb4_step(r5, 1);
  YM(state, r5) = (int32_t)r2;
  r5 = reverb4_step(r5, 1);
  x0 = (int32_t)r2;
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y0 = XM(state, r4);
  r4 = reverb4_step(r4, 1);
  XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2)) = y0;
  r2 = r1;
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y0 = XM(state, r4);
  r4 = reverb4_step(r4, 1);
  XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2)) = y0;
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  for (int i = 0; i < 7; ++i) {
    y0 = XM(state, r4);
    r4 = reverb4_step(r4, 1);
    XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1)) = y0;
    n1 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
    y0 = XM(state, r4);
    r4 = reverb4_step(r4, 1);
    XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2)) = y0;
    n2 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
  }
  r1 = (uint32_t)x0;
  x0 = (int32_t)r2;
  r2 = r1;
  for (int i = 0; i < 5; ++i) {
    y0 = XM(state, r4);
    r4 = reverb4_step(r4, 1);
    XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1)) = y0;
    n1 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
    y0 = XM(state, r4);
    r4 = reverb4_step(r4, 1);
    XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2)) = y0;
    n2 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
  }
  n3 = n1;
  r1 = (uint32_t)x0;
  x0 = (int32_t)r2;
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  r2 = r1;
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y1 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y1;
  r4 = reverb4_step(r4, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y1 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y1;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  r3 = (uint32_t)x1;
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y1 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y1;
  r4 = reverb4_step(r4, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y1 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y1;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  r3 = (uint32_t)x0;
  y0 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  n3 = n2;
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  y0 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y0 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  n3 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  n1 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  n2 = (uint32_t)YM(state, r5);
  r5 = reverb4_step(r5, 1);
  y0 = XD(state, reverb4_step_window(r3, 0x7fffu, (int32_t)n3));
  XM(state, r4) = y0;
  r4 = reverb4_step(r4, 1);
  for (int i = 0; i < 4; ++i) {
    y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
    XM(state, r4) = y0;
    r4 = reverb4_step(r4, 1);
    n1 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
    y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
    XM(state, r4) = y0;
    r4 = reverb4_step(r4, 1);
    n2 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
  }
  r1 = (uint32_t)x0;
  r2 = r1;
  for (int i = 0; i < 4; ++i) {
    y0 = XD(state, reverb4_step_window(r1, 0x7fffu, (int32_t)n1));
    XM(state, r4) = y0;
    r4 = reverb4_step(r4, 1);
    n1 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
    y0 = XD(state, reverb4_step_window(r2, 0x7fffu, (int32_t)n2));
    XM(state, r4) = y0;
    r4 = reverb4_step(r4, 1);
    n2 = (uint32_t)YM(state, r5);
    r5 = reverb4_step(r5, 1);
  }
  c->x0 = x0;
  c->x1 = x1;
  c->y0 = y0;
  c->y1 = y1;
  c->r1 = r1;
  c->r2 = r2;
  c->r3 = r3;
  c->r4 = r4;
  c->r5 = r5;
  c->r7 = r7;
  c->n1 = n1;
  c->n2 = n2;
  c->n3 = n3;
}

static void reverb4_section_j(reverb4_cpu *c) {
  r4k_reverb4_state *restrict state = c->state;
  int64_t a, b;
  uint32_t r3;
  uint32_t sr = c->sr;
  r3 = 0x2e2;
  a = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
  r3 = reverb4_step(r3, 1);
  b = reverb4_mask56((int64_t)r4k_s24((uint32_t)XM(state, r3)) * R4K_ACC_STEP);
  a = reverb4_asl56(a, 1);
  b = reverb4_asl56(b, 1);
  if (sr & 0x40u) {
    YM(state, 0x07) = (int32_t)sr;
    sr &= ~0x40u;
  }
  c->r3 = r3;
  c->sr = sr;
  c->a = a;
  c->b = b;
}

void r4k_reverb4_engine_process(r4k_reverb4_state *state, int32_t *left, int32_t *right) {
  reverb4_cpu c = {0};
  c.state = state;
  reverb4_section_a(&c, (int32_t)((uint32_t)*left & 0xffffff),
                    (int32_t)((uint32_t)*right & 0xffffff));
  reverb4_tank_line(&c, 9, 7, 8, 0x0d, 1);
  reverb4_tank_line(&c, 0x0a, 6, 9, 0x0e, 0);
  reverb4_section_d(&c);
  reverb4_section_e(&c);
  reverb4_section_f(&c);
  reverb4_section_g(&c);
  reverb4_section_h(&c);
  reverb4_section_i(&c);
  reverb4_section_j(&c);
  /* P:0x52a..0x52d reload the returned pair from X:0x2e2/0x2e3 and double it;
   * P:0x1ec/0x1ed in the ISR stores that A/B as the wet pair. */
  *left = reverb4_limit24(c.a);
  *right = reverb4_limit24(c.b);
}

/* Words keep the DSP's 24-bit sign extension in int32_t. Accumulators are the
 * DSP's 56-bit A/B in int64_t. SM is clear in this image, so MACs never
 * saturate; 24-bit accumulator reads limit as on silicon, and SR rounding is
 * convergent at bit 23, so RND/MACR round there. */
static int64_t reverb4_wet_accumulator(int32_t word) {
  return (int64_t)r4k_s24((uint32_t)word) * R4K_ACC_STEP;
}

static int32_t reverb4_wet_asr24(int32_t word) {
  const uint32_t shifted = ((uint32_t)word >> 1) | (word < 0 ? 0x800000u : 0);
  return r4k_s24(shifted);
}

static int32_t reverb4_wet_magnitude(int32_t word) {
  const int32_t value = r4k_s24((uint32_t)word);
  return value < 0 ? -value : value;
}

static int32_t reverb4_wet_peak(int32_t current, int32_t sample) {
  return reverb4_wet_magnitude(current) <= reverb4_wet_magnitude(sample) ? sample : current;
}

static int64_t reverb4_wet_asr56(int64_t value) {
  return reverb4_mask56(((int64_t)((uint64_t)value << 8)) >> 9);
}

/* Accumulators are packed 56-bit; the compare needs bit 55 as the sign. */
static bool reverb4_wet_magnitude_greater(int64_t value, int32_t word) {
  const int64_t signed_value = r4k_acc56(value);
  const int64_t magnitude_value = signed_value < 0 ? -signed_value : signed_value;
  const int64_t limit = (int64_t)reverb4_wet_magnitude(word) << 24;
  return magnitude_value > limit;
}

/* P:0x889..0x89a: slew-limited copy of the four gain targets at +0x10 into
 * the live ring. The +16 address step is a buffer hop (N == modulo) and the
 * backward hop returns to the live word; m1 wraps the 16-word circle. */
static void reverb4_wet_gain_ramp(r4k_reverb4_state *state) {
  r4k_reverb4_wet *wet = &state->wet;
  unsigned slot = (unsigned)wet->gain_cursor & 0x0fu;
  for (unsigned i = 0; i < 4; ++i) {
    const int32_t speed = wet->gain_speed;
    const int32_t threshold = wet->gain_threshold;
    const int32_t live = wet->gain_live[slot];
    int64_t delta = reverb4_mask56(reverb4_wet_accumulator(wet->gain_target[slot]) -
                                   reverb4_wet_accumulator(live));
    delta = reverb4_wet_asr56(delta);
    if (reverb4_wet_magnitude_greater(delta, threshold)) {
      delta = reverb4_mul(threshold, speed);
    }
    delta = reverb4_mask56(delta << 1);
    wet->gain_live[slot] = reverb4_limit24(reverb4_mask56(reverb4_wet_accumulator(live) + delta));
    slot = (slot + 1) & 0x0fu;
  }
  wet->gain_cursor = (int32_t)slot;
}

static void reverb4_wet_input_filter(r4k_reverb4_state *state, unsigned channel, unsigned frame,
                                     int32_t sample) {
  r4k_reverb4_wet *wet = &state->wet;
  const int32_t coefficient = wet->dc_coefficient;
  const int32_t history = wet->dc_hi[channel];
  int64_t acc = reverb4_mask56(reverb4_wet_accumulator(history) |
                               ((uint32_t)wet->dc_lo[channel] & 0xffffffu));
  acc = reverb4_mac(acc, sample, coefficient);
  acc = reverb4_mac(acc, coefficient, history);
  /* l:(rN) moves the raw 48-bit pair: A1 to X, A0 to Y, no limiting. */
  wet->dc_hi[channel] = r4k_s24((uint32_t)((acc >> 24) & 0xffffff));
  wet->dc_lo[channel] = r4k_s24((uint32_t)(acc & 0xffffff));
  acc = reverb4_mask56(acc + reverb4_wet_accumulator(sample));
  wet->input[frame][channel] = reverb4_limit24(reverb4_round56(acc));
}

static unsigned reverb4_wet_slot(int32_t cursor, unsigned words) {
  return (uint32_t)cursor < words ? (unsigned)cursor : 0u;
}

/* One contiguous run of the ring's taps. Each product is below 2^47 and a run
 * holds at most 150 of them, so no step of the sum leaves 56 bits: the ring may
 * be summed in two runs, in any order, and land on the same accumulator. */
static int64_t reverb4_wet_taps(int64_t acc, const int32_t *word, const int32_t *tap,
                                unsigned count) {
  for (unsigned i = 0; i < count; ++i) {
    acc += reverb4_mul(word[i], tap[i]);
  }
  return acc;
}

static void reverb4_wet_taps_pair(int64_t acc[2], const int32_t *word, const int32_t *tap,
                                  unsigned count) {
  for (unsigned i = 0; i < count; ++i) {
    acc[0] += reverb4_mul(word[i], tap[2u * i]);
    acc[1] += reverb4_mul(word[i], tap[2u * i + 1u]);
  }
}

static int32_t reverb4_wet_decimate(r4k_reverb4_state *state, unsigned channel, unsigned frame) {
  r4k_reverb4_wet *wet = &state->wet;
  unsigned index = reverb4_wet_slot(wet->decimate_pos[channel], R4K_REVERB4_DECIMATE_WORDS);
  for (unsigned phase = 0; phase < 2; ++phase) {
    wet->decimate[channel][index] = wet->input[frame + phase][channel];
    index = r4k_ring_previous(index, R4K_REVERB4_DECIMATE_WORDS);
  }
  wet->decimate_pos[channel] = (int32_t)index;
  const unsigned count = (unsigned)wet->decimate_count < R4K_REVERB4_DECIMATE_TAPS
                             ? (unsigned)wet->decimate_count
                             : R4K_REVERB4_DECIMATE_TAPS;
  const unsigned start = r4k_ring_next(index, R4K_REVERB4_DECIMATE_WORDS);
  const unsigned run = R4K_REVERB4_DECIMATE_WORDS - start;
  const unsigned first = count < run ? count : run;
  const int32_t *ring = wet->decimate[channel];
  int64_t acc = reverb4_wet_taps(0, ring + start, wet->decimate_tap, first);
  if (count > first) {
    acc = reverb4_wet_taps(acc, ring, wet->decimate_tap + first, count - first);
  }
  return reverb4_limit24(reverb4_wet_asr56(acc));
}

static void reverb4_wet_interpolate(r4k_reverb4_state *state, unsigned channel, int32_t sample,
                                    unsigned frame) {
  r4k_reverb4_wet *wet = &state->wet;
  unsigned index = reverb4_wet_slot(wet->interpolate_pos[channel], R4K_REVERB4_INTERPOLATE_WORDS);
  wet->interpolate[channel][index] = sample;
  wet->interpolate_pos[channel] = (int32_t)r4k_ring_previous(index, R4K_REVERB4_INTERPOLATE_WORDS);
  const unsigned count = (unsigned)wet->interpolate_count < R4K_REVERB4_INTERPOLATE_TAPS
                             ? (unsigned)wet->interpolate_count
                             : R4K_REVERB4_INTERPOLATE_TAPS;
  const unsigned run = R4K_REVERB4_INTERPOLATE_WORDS - index;
  const unsigned first = count < run ? count : run;
  const int32_t *ring = wet->interpolate[channel];
  int64_t acc[2] = {0, 0};
  reverb4_wet_taps_pair(acc, ring + index, &wet->interpolate_tap[0][0], first);
  if (count > first) {
    reverb4_wet_taps_pair(acc, ring, &wet->interpolate_tap[first][0], count - first);
  }
  wet->wet[frame][channel] = reverb4_limit24(reverb4_mask56(2 * acc[0]));
  wet->wet[frame + 1][channel] = reverb4_limit24(reverb4_mask56(2 * acc[1]));
}

void r4k_reverb4_wet_process(r4k_reverb4_state *state, r4k_reverb4_engine engine,
                             const r4k_reverb4_signal *input, r4k_reverb4_signal *wet,
                             r4k_reverb4_signal *mixed) {
  r4k_reverb4_wet *words = &state->wet;
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      reverb4_wet_input_filter(state, channel, frame, input->sample[channel][frame]);
    }
  }

  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const int32_t sample = words->input[frame][channel];
      const int64_t filtered =
          reverb4_mac(reverb4_wet_accumulator(sample), sample,
                      words->gain_live[R4K_REVERB4_GAIN_TONE_HISTORY + channel]);
      words->input[frame][channel] = reverb4_limit24(reverb4_round56(filtered));
    }
  }

  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      words->dry[frame][channel] = words->input[frame][channel];
    }
  }

  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    int32_t held = words->peak_in[channel];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      held = reverb4_wet_peak(held, words->input[frame][channel]);
    }
    words->peak_in[channel] = held;
  }

  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const int64_t product = reverb4_mul(-words->gain_live[R4K_REVERB4_GAIN_TONE + channel],
                                          words->input[frame][channel]);
      words->input[frame][channel] = reverb4_limit24(reverb4_round56(product));
    }
  }

  if ((words->half_rate & 1) != 0) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; frame += 2) {
      int32_t left = reverb4_wet_decimate(state, 0, frame);
      int32_t right = reverb4_wet_decimate(state, 1, frame);
      if (engine != NULL) {
        engine(state, &left, &right);
      }
      reverb4_wet_interpolate(state, 0, left, frame);
      reverb4_wet_interpolate(state, 1, right, frame);
    }
  } else {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      int32_t left = reverb4_wet_asr24(words->input[frame][0]);
      int32_t right = reverb4_wet_asr24(words->input[frame][1]);
      if (engine != NULL) {
        engine(state, &left, &right);
      }
      words->wet[frame][0] = left;
      words->wet[frame][1] = right;
    }
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      wet->sample[channel][frame] = words->wet[frame][channel];
    }
  }

  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const int64_t sum =
          reverb4_mask56(-reverb4_mul(words->gain_live[R4K_REVERB4_GAIN_MIX + 2 * channel],
                                      words->wet[frame][channel]) -
                         reverb4_mul(words->gain_live[R4K_REVERB4_GAIN_MIX + 2 * channel + 1],
                                     words->dry[frame][channel]));
      const int32_t output = reverb4_limit24(reverb4_round56(sum));
      mixed->sample[channel][frame] = output;
      words->wet[frame][channel] = output;
    }
  }

  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    int32_t held = words->peak_mix[channel];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      held = reverb4_wet_peak(held, words->wet[frame][channel]);
    }
    words->peak_mix[channel] = held;
  }
  reverb4_wet_gain_ramp(state);
}

void r4k_reverb4_read(const r4k_reverb4_state *state, r4k_reverb4_signal *output) {
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    const int32_t trim = state->wet.gain_live[R4K_REVERB4_GAIN_OUTPUT + channel];
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      output->sample[channel][frame] = r4k_mix_trim(state->wet.wet[frame][channel], trim);
    }
  }
}

/* DSP power-on state from P:0x162..0x1d0 and P:0x5c5: the input filter's
 * coefficient, the fixed gain-ramp words and the tank's first line reads. The
 * ring cursors start at their first slot, which the clear leaves. The boot
 * records and the config's words follow. */
static void reverb4_power_on(r4k_reverb4_state *state) {
  memset(state, 0, sizeof *state);
  state->wet.gain_speed = 0xbac7;       /* X:0x3ff */
  state->wet.gain_threshold = 0xac0000; /* X:0x400 */
  state->wet.dc_coefficient = -0x894;   /* Y:0x005 */
  state->tank.scale = 0x2000;           /* Y:0x008 */
  state->tank.line_pos[0] = 0x500;      /* Y:0x009 */
  state->tank.line_pos[1] = 0x508;      /* Y:0x00a */
}

static bool reverb4_same_config(const r4k_reverb4_config *a, const r4k_reverb4_config *b) {
  return a->sample_rate == b->sample_rate && a->reverb_type == b->reverb_type &&
         a->scale == b->scale && a->dry == b->dry &&
         memcmp(a->modulation, b->modulation, sizeof a->modulation) == 0 &&
         memcmp(a->decay, b->decay, sizeof a->decay) == 0 &&
         memcmp(a->tap, b->tap, sizeof a->tap) == 0 && memcmp(a->gap, b->gap, sizeof a->gap) == 0 &&
         memcmp(a->diffuser, b->diffuser, sizeof a->diffuser) == 0 &&
         memcmp(a->pre_delay, b->pre_delay, sizeof a->pre_delay) == 0 &&
         memcmp(a->level, b->level, sizeof a->level) == 0 &&
         memcmp(a->damping, b->damping, sizeof a->damping) == 0 &&
         memcmp(a->envelope, b->envelope, sizeof a->envelope) == 0 &&
         memcmp(a->ring, b->ring, sizeof a->ring) == 0;
}

/* One eight-frame chunk: the aperture returns the previous chunk while the
 * block collects, then this renders the fresh one. A changed config is applied
 * on the boundary, before its first block, and leaves the tail in place. */
static void reverb4_frame(r4k_reverb4_state *state, const r4k_reverb4_config *config,
                          const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (!r4k_chunk_frame(&state->chunk, in, out)) {
    return;
  }
  if (config != NULL && config->sample_rate == state->applied.sample_rate &&
      !reverb4_same_config(&state->applied, config)) {
    r4k_reverb4_config_apply(state, config);
  }
  r4k_reverb4_signal input;
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      input.sample[channel][frame] = state->chunk.in[R4K_CHANNELS * frame + channel];
    }
  }
  r4k_reverb4_signal wet;
  r4k_reverb4_signal mixed;
  r4k_reverb4_wet_process(state, r4k_reverb4_engine_process, &input, &wet, &mixed);
  r4k_reverb4_signal fresh;
  r4k_reverb4_read(state, &fresh);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      state->chunk.out[R4K_CHANNELS * frame + channel] = fresh.sample[channel][frame];
    }
  }
}

void r4k_reverb4_state_init(r4k_reverb4_state *state, const r4k_reverb4_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  reverb4_power_on(state);
  r4k_reverb4_state_load(state, config);
  /* The host settles the live gains to their targets after the load. */
  memcpy(state->wet.gain_live, state->wet.gain_target, sizeof state->wet.gain_live);
  r4k_reverb4_signal aperture;
  r4k_reverb4_read(state, &aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      state->chunk.out[R4K_CHANNELS * frame + channel] = aperture.sample[channel][frame];
    }
  }
}

R4K_PROCESS_DEFINE(reverb4, reverb4_frame)
