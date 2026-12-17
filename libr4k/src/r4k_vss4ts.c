/* Reverb 4000 VSS-4 TS: the tank's own lattice ends and tail, the half-rate
 * pair, the interrupt's tank call and the config apply.
 *
 * The shared stages live in r4k_vss4_core.c: the four-tap lattice section, the
 * section head, the seven-tap sum, the bridge and the wet interrupt. The
 * comments name the firmware region each stage comes from; a DSP address is the
 * array index of its space.
 */
#include "r4k_vss4ts.h"

#include <stdbool.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_process.h"
#include "r4k_vss4ts_internal.h"

_Static_assert((int)R4K_VSS4_FRAMES == (int)R4K_CHUNK_FRAMES, "the host block is one kernel block");

static inline uint32_t vss4ts_step_biquad(uint32_t address, int32_t n) {
  return (address & ~3u) | ((address + (uint32_t)n) & 3u);
}

static void vss4ts_equalize_input(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                                  unsigned channel) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int32_t x0 = r4k_vss4_load(x, r->r2);
  int32_t y0 = r->y0;
  int64_t a = (uint32_t)r4k_vss4_load(y, r->r5) & 0xffffff;
  a = r4k_mac(a, y0, x0);
  int32_t x1 = r4k_vss4_load(x, r->r3);
  int32_t y1 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store(x, r->r3, x0);
  r->r3 = r4k_vss4_var_step(r->r3, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, y1, x1);
  x1 = r4k_vss4_load(x, r->r3);
  r->r3 = r4k_vss4_var_step(r->r3, 1);
  y1 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, -x1, y0);
  x0 = r4k_vss4_load(x, r->r3);
  r->r3 = r4k_vss4_var_step(r->r3, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  int64_t b = r4k_mpy(y1, x1);
  x1 = r4k_store24(a);
  y1 = r4k_vss4_load(y, r->r4++);
  b = r4k_mac(b, x1, y0);
  r4k_vss4_store(y, r->r5++, r4k_s24((uint32_t)a));
  b = r4k_mac(b, -x0, y1);
  r4k_vss4_store(x, r->r3, x1);
  r->r3 = r4k_vss4_var_step(r->r3, r->n3);
  y1 = r4k_vss4_load(y, r->r4++);
  a = r4k_mpy(x0, y1);
  x1 = r4k_store24(b);
  y1 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, y1, x1);
  x0 = r4k_vss4_load(x, r->r3);
  r->r3 = r4k_vss4_var_step(r->r3, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store(x, r->r3, x1);
  r->r3 = r4k_vss4_var_step(r->r3, 1);
  a = r4k_mac(a, -y0, x0);
  x1 = r4k_vss4_load_delay(x, r->r0);
  r->r0 = r4k_vss4_var_step(r->r0, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  if (channel == 0) {
    r4k_vss4_store(x, r->r6, (int32_t)r->r0);
  } else {
    r->r7 = r->r0;
  }
  b = r4k_mpy(y0, x0);
  x0 = r4k_store24(a);
  y0 = r4k_vss4_load(y, r->r4++);
  b = r4k_mac(b, y0, x0);
  r4k_vss4_store(x, r->r3, x0);
  r->r3 = r4k_vss4_var_step(r->r3, 1);
  y1 = r4k_vss4_load(y, r->r4++);
  b = r4k_vss4_var_macr(b, -y1, x1);
  y0 = r4k_vss4_load(y, r->r4++);
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static void vss4ts_tank_input(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r->n3 = 2;
  r4k_vss4_store(x, r->r2, r4k_store24(r->a));
  r4k_vss4_store(x, r4k_vss4_var_step(r->r2, 1), r4k_store24(r->b));
  r->r3 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r4 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r5 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r0 = (uint32_t)r4k_vss4_load(x, r->r6) & 0xffffff;
  r->n0 = 0x8001;
  r->y0 = r4k_vss4_load(y, r->r4++);
  vss4ts_equalize_input(state, r, 0);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(r->b));
  r->r0 = r4k_vss4_var_step(r->r0, r->n0);
  r->r2 = r4k_vss4_var_step(r->r2, 1);
  vss4ts_equalize_input(state, r, 1);
}

static void vss4ts_prelattice(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(r->b));
  r->r1 = r->r7;
  r->r0 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r7 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->n0 = r4k_vss4_load(y, r->r5++);
  r->n1 = r4k_vss4_load(y, r->r5++);
  int64_t a = r4k_mpy(r->y0, r4k_vss4_load_delay(x, r4k_vss4_var_step(r->r0, r->n0)));
  int32_t y0 = r4k_vss4_load(y, r->r4++);
  int64_t b = r4k_mpy(y0, r4k_vss4_load_delay(x, r4k_vss4_var_step(r->r1, r->n1)));
  r4k_vss4_store(x, r->r7++, r4k_store24(a));
  r4k_vss4_store(x, r->r7++, r4k_store24(b));

  r->r3 = 0x5c;
  r->n3 = 2;
  r->r4 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r1 = 6;
  int32_t x1 = r4k_vss4_load(x, r->r3);
  y0 = r4k_vss4_load(y, r->r4++);
  int32_t x0 = r4k_vss4_load(x, r->r1++);
  a = r4k_mpy(y0, x0);
  r4k_vss4_store(x, r->r3, x0);
  r->r3 = vss4ts_step_biquad(r->r3, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, x1, y0);
  x0 = r4k_vss4_load(x, r->r3);
  r->r3 = vss4ts_step_biquad(r->r3, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_vss4_var_macr(a, y0, x0);
  x0 = r4k_vss4_load(x, r->r1++);
  y0 = r4k_vss4_load(y, r->r4++);
  r->r7 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  b = r4k_mpy(y0, x0);
  x1 = r4k_vss4_load(x, r->r3);
  r->r3 = vss4ts_step_biquad(r->r3, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  b = r4k_mac(b, x1, y0);
  r4k_vss4_store(x, r->r3, r4k_store24(a));
  r->r3 = vss4ts_step_biquad(r->r3, r->n3);
  y0 = r4k_vss4_load(y, r->r4++);
  x1 = r4k_vss4_load(x, r->r3);
  r->r3 = vss4ts_step_biquad(r->r3, -1);
  b = r4k_vss4_var_macr(b, x1, y0);
  r4k_vss4_store(x, r->r3, x0);
  r->r3 = vss4ts_step_biquad(r->r3, 1);
  r->n2 = r4k_vss4_load(y, r->r7++);
  r4k_vss4_store(x, r->r3, r4k_store24(b));
  r->r3 = vss4ts_step_biquad(r->r3, r->n3);
  r->n0 = r4k_vss4_load(y, r->r7++);

  r->r1 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r5 = r->r1;
  r->r0 = r4k_vss4_var_step((uint32_t)r4k_vss4_load(x, r->r6) & 0xffffff, 1);
  r4k_vss4_store(x, r->r6++, (int32_t)r->r0);
  r->n5 = 4;
  r->n1 = 2;
  r->r2 = r4k_vss4_var_step(r->r0, r->n2);
  x1 = r4k_vss4_load_delay(x, r->r2);
  r->r2 = r4k_vss4_var_step(r->r2, 1);
  int32_t y1 = r4k_vss4_load(y, r->r4++);
  a = r4k_mpy(y1, x1);
  x0 = r4k_vss4_load_delay(x, r->r2);
  r->r2 = r4k_vss4_var_step(r->r2, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, y0, x0);
  x0 = r4k_vss4_load_delay(x, r->r0);
  r->r0 = r4k_vss4_var_step(r->r0, r->n0);
  y0 = r4k_vss4_load(y, r->r4);
  r->n0 = r4k_vss4_load(y, r->r7++);
  b = r4k_word_acc(x0);
  y1 = r4k_vss4_load(y, r->r4++);
  const int32_t pre = r4k_store24(a);
  a = r4k_mac(a, -y0, x0);
  y0 = pre;
  b = r4k_vss4_var_macr(b, y1, y0);
  y1 = r4k_vss4_load(y, r->r4++);
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static void vss4ts_final_lattice(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r4k_vss4_tank_head(state, r, false);
  int64_t a = r4k_mac(r->a, r->x1, r->y0);
  int32_t y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_vss4_var_macr(a, y0, r->x0);
  r4k_vss4_store(x, r->r1, r4k_store24(r->b));
  r->r1 = r4k_vss4_var_step(r->r1, 1);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
  r4k_vss4_store(x, 7, r4k_vss4_tank_sum(state, r, false));
  r->n1 = -2;
  r->r2 = 6;
  r->r7 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r0 = r4k_vss4_var_step((uint32_t)r4k_vss4_load(x, r->r6) & 0xffffff, 1);
  r->r3 = r->r0;
  r4k_vss4_store(x, r->r6++, (int32_t)r->r0);
  r->n3 = r4k_vss4_load(y, r->r7++);
  r->n0 = r4k_vss4_load(y, r->r7++);
  r->r3 = r4k_vss4_var_step(r->r3, r->n3);
  r->n3 = r4k_vss4_load(y, r->r7++);
  int32_t x0 = r4k_vss4_load(x, r->r2++), x1 = r4k_vss4_load(x, r->r2++);
  int64_t b = 0;
  int32_t y1 = 0;
  for (unsigned pass = 0; pass < 3; ++pass) {
    a = r4k_word_acc(r4k_vss4_load_delay(x, r->r0));
    r->r0 = r4k_vss4_var_step(r->r0, r->n0);
    y0 = r4k_vss4_load(y, r->r4++);
    a = r4k_vss4_var_macr(a, y0, x0);
    if (pass != 0) {
      r4k_vss4_store_delay(x, r->r3, r4k_store24(b));
      r->r3 = r4k_vss4_var_step(r->r3, 1);
    }
    b = r4k_word_acc(r4k_vss4_load_delay(x, r->r3));
    r->r3 = r4k_vss4_var_step(r->r3, r->n3);
    y1 = r4k_vss4_load(y, r->r4++);
    b = r4k_vss4_var_macr(b, y1, x1);
    r->n0 = r4k_vss4_load(y, r->r7++);
    const int32_t previous_x0 = x0, previous_x1 = x1;
    x0 = r4k_store24(a);
    x1 = r4k_store24(b);
    if (pass == 0) {
      r4k_vss4_store(x, 0xa, x0);
      r4k_vss4_store(x, 0xb, x1);
    }
    a = r4k_vss4_var_macr(r4k_word_acc(previous_x0), -y0, x0);
    r->n3 = r4k_vss4_load(y, r->r7++);
    b = r4k_vss4_var_macr(r4k_word_acc(previous_x1), -y1, x1);
    r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
    r->r0 = r4k_vss4_var_step(r->r0, 1);
  }
  r->r1 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static void vss4ts_tank_call(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers) {
  uint32_t status = 0xc00000;
  registers->r2 = 0xc;
  registers->r6 = 0x41;
  vss4ts_tank_input(state, registers);
  vss4ts_prelattice(state, registers);
  for (unsigned tap = 0; tap < 3; ++tap) {
    r4k_vss4_tank_block(state, registers);
  }
  r4k_vss4_tank_bridge(state, registers, 6, false);
  for (unsigned tap = 0; tap < 3; ++tap) {
    r4k_vss4_tank_block(state, registers);
  }
  vss4ts_final_lattice(state, registers);
  r4k_vss4ts_tail_block(state, registers, &status);
}
enum {
  TAIL_SR_C = 1u << 0,
  TAIL_SR_V = 1u << 1,
  TAIL_SR_Z = 1u << 2,
  TAIL_SR_N = 1u << 3,
  TAIL_SR_U = 1u << 4,
  TAIL_SR_E = 1u << 5,
  TAIL_SR_L = 1u << 6,
  TAIL_SR_S = 1u << 7,
};

/* The image keeps the data shifter (S0/S1), arithmetic saturation (SM) and
 * rounding mode (RM) clear; these helpers implement only that CCR setup.
 * shortcut: other CCR modes, revisit if another VSS4 image sets them. */

/* The status register inside the section. Every arithmetic instruction
 * rewrites E, U, N and Z, so they are kept as the accumulator that last set
 * them and worked out when the register is read; the other bits are held as
 * they are. The section's first instruction replaces the entry's four. */
typedef struct {
  uint32_t bits;
  int64_t result;
} vss4ts_tail_status;

static inline void vss4ts_tail_nz(vss4ts_tail_status *sr, int64_t acc) { sr->result = acc; }

/* E, U, N and Z from a 56-bit accumulator in the image's no-scaling mode. */
static inline uint32_t vss4ts_tail_flags(const vss4ts_tail_status *sr) {
  const int64_t acc = sr->result;
  const uint32_t ext = (uint32_t)((acc >> 48) & 0xFF);
  const uint32_t mid = (uint32_t)((acc >> 24) & 0xFFFFFF);
  const uint32_t growth = ((ext << 1) | (mid >> 23)) & 0x1FF;
  const uint32_t upper = mid & 0xC00000;
  uint32_t flags = sr->bits & ~(uint32_t)(TAIL_SR_E | TAIL_SR_U | TAIL_SR_N | TAIL_SR_Z);
  if (growth != 0 && growth != 0x1FF) {
    flags |= TAIL_SR_E;
  }
  if (upper == 0 || upper == 0xC00000) {
    flags |= TAIL_SR_U;
  }
  if (((acc >> 55) & 1) != 0) {
    flags |= TAIL_SR_N;
  }
  if ((acc & INT64_C(0x00FFFFFFFFFFFFFF)) == 0) {
    flags |= TAIL_SR_Z;
  }
  return flags;
}

/* A read of a 24-bit register or memory destination.  The extended read
 * clamps outside the 24-bit range and raises L; it also reports whether the
 * clamp happened so the L pair access can pick the low word. */
static inline int32_t vss4ts_tail_read24_full(int64_t acc, vss4ts_tail_status *sr, bool *limited) {
  const uint32_t high = (uint32_t)((acc >> 24) & 0xFFFFFF);
  const uint32_t ext = (uint32_t)((acc >> 48) & 0xFF);
  const bool fits = (ext == 0 && high <= 0x7FFFFFu) || (ext == 0xFF && high >= 0x800000u);
  if ((((high >> 22) ^ (high >> 21)) & 1) != 0) {
    sr->bits |= TAIL_SR_S;
  }
  if (limited != NULL) {
    *limited = !fits;
  }
  if (fits) {
    return r4k_s24((uint32_t)(int32_t)high);
  }
  sr->bits |= TAIL_SR_L;
  return (ext & 0x80u) != 0 ? -0x800000 : 0x7FFFFF;
}

static inline int32_t vss4ts_tail_read24(int64_t acc, vss4ts_tail_status *sr) {
  return vss4ts_tail_read24_full(acc, sr, NULL);
}

/* Every MAC-family result goes through the 56-bit wrap; SM is clear in this
 * image, so nothing saturates. */
static inline uint32_t vss4ts_tail_vl(int64_t product, int64_t acc, int64_t result) {
  const uint32_t overflow =
      (uint32_t)(((product >> 55) ^ (result >> 55)) & ((acc >> 55) ^ (result >> 55))) & 1u;
  return overflow != 0 ? (TAIL_SR_V | TAIL_SR_L) : 0u;
}

static inline int64_t vss4ts_tail_mpy_acc(int32_t x, int32_t y, vss4ts_tail_status *sr) {
  const int64_t result = r4k_acc56(r4k_mpy(x, y));
  sr->bits &= ~(uint32_t)TAIL_SR_V;
  vss4ts_tail_nz(sr, result);
  return result;
}

static inline int64_t vss4ts_tail_mac_acc(int64_t acc, int32_t x, int32_t y,
                                          vss4ts_tail_status *sr) {
  const int64_t product = r4k_mpy(x, y);
  const int64_t result = r4k_acc56(acc + product);
  sr->bits = (sr->bits & ~(uint32_t)TAIL_SR_V) | vss4ts_tail_vl(product, acc, result);
  vss4ts_tail_nz(sr, result);
  return result;
}

static inline int64_t vss4ts_tail_macr_acc(int64_t acc, int32_t x, int32_t y,
                                           vss4ts_tail_status *sr) {
  const int64_t product = r4k_mpy(x, y);
  const int64_t sum = r4k_acc56(acc + product);
  const int64_t result = r4k_round_acc(sum);
  sr->bits = (sr->bits & ~(uint32_t)TAIL_SR_V) | vss4ts_tail_vl(product, acc, result);
  vss4ts_tail_nz(sr, result);
  return result;
}

static inline int64_t vss4ts_tail_asl_acc(int64_t acc, vss4ts_tail_status *sr) {
  const uint32_t carry = (uint32_t)((acc >> 55) & 1);
  const uint32_t overflow = (uint32_t)(((acc >> 55) ^ (acc >> 54)) & 1);
  const int64_t result = r4k_acc56(acc * 2);
  sr->bits = (sr->bits & ~(uint32_t)(TAIL_SR_C | TAIL_SR_V)) | carry |
             (overflow != 0 ? (TAIL_SR_V | TAIL_SR_L) : 0u);
  vss4ts_tail_nz(sr, result);
  return result;
}

/* ADD of a 24-bit source register: the word is sign-extended into A1/B1.
 * C is the carry out of the 56-bit unsigned sum, not of the signed one. */
static inline int64_t vss4ts_tail_add_acc(int64_t acc, int32_t value, vss4ts_tail_status *sr) {
  const int64_t source = (int64_t)value * R4K_ACC_STEP;
  const int64_t result = r4k_acc56(acc + source);
  const uint64_t sum = ((uint64_t)acc & INT64_C(0x00FFFFFFFFFFFFFF)) +
                       ((uint64_t)source & INT64_C(0x00FFFFFFFFFFFFFF));
  const uint32_t carry = (uint32_t)((sum >> 56) & 1);
  const uint32_t overflow =
      (uint32_t)(((source >> 55) ^ (result >> 55)) & ((acc >> 55) ^ (result >> 55))) & 1u;
  sr->bits = (sr->bits & ~(uint32_t)(TAIL_SR_C | TAIL_SR_V)) | carry |
             (overflow != 0 ? (TAIL_SR_V | TAIL_SR_L) : 0u);
  vss4ts_tail_nz(sr, result);
  return result;
}

/* L:(r2) is the X:r2 low word under the Y:r2 high word. */
static inline int64_t vss4ts_tail_long_read(int32_t low, int32_t high) {
  return (int64_t)((uint64_t)((int64_t)low * R4K_ACC_STEP) | ((uint32_t)high & 0xFFFFFFu));
}

void r4k_vss4ts_tail_block(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers,
                           uint32_t *sr) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int64_t a;
  int64_t b = registers->b;
  int32_t x0 = registers->x0;
  int32_t x1 = registers->x1;
  int32_t y0, y1;
  uint32_t r0;
  uint32_t r1 = registers->r1;
  uint32_t r2;
  uint32_t r3 = registers->r3;
  uint32_t r4 = registers->r4;
  uint32_t r5;
  uint32_t r6 = registers->r6;
  int32_t n1 = registers->n1;
  int32_t n5;
  vss4ts_tail_status status = {.bits = *sr};

  if ((r4k_vss4_load(x, 0x0008) & 1) != 0) {
    x0 = r4k_vss4_load(x, 0x000A);
  }
  if ((r4k_vss4_load(x, 0x0009) & 1) != 0) {
    x1 = r4k_vss4_load(x, 0x000B);
  }
  n5 = x1;

  x1 = r4k_vss4_load(x, r1);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  r4k_vss4_store_delay(x, r3, vss4ts_tail_read24(b, &status));

  {
    const int32_t stored = x0;
    a = vss4ts_tail_mpy_acc(y0, x0, &status);
    r4k_vss4_store(x, r1, stored);
    r1 = r4k_vss4_var_step(r1, 1);
    y1 = r4k_vss4_load(y, r4);
    r4 = r4k_vss4_var_step(r4, 1);
  }

  a = vss4ts_tail_mac_acc(a, x1, y0, &status);
  x1 = r4k_vss4_load(x, r1);
  r1 = r4k_vss4_var_step(r1, 1);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  a = vss4ts_tail_macr_acc(a, -y1, x1, &status);
  x0 = r4k_vss4_load(x, r1);
  r1 = r4k_vss4_var_step(r1, 1);
  y1 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  b = vss4ts_tail_mpy_acc(y0, x0, &status);
  x1 = n5;

  b = vss4ts_tail_mac_acc(b, x1, y0, &status);
  x0 = r4k_vss4_load(x, r1);
  r1 = r4k_vss4_var_step(r1, n1);

  {
    const int32_t stored = vss4ts_tail_read24(a, &status);
    b = vss4ts_tail_macr_acc(b, -x0, y1, &status);
    r4k_vss4_store(x, r1, stored);
    r1 = r4k_vss4_var_step(r1, 1);
  }

  r4k_vss4_store(x, r1, x1);
  r1 = r4k_vss4_var_step(r1, 1);

  r4k_vss4_store(x, r1, vss4ts_tail_read24(b, &status));
  r1 = r4k_vss4_var_step(r1, n1);

  x0 = vss4ts_tail_read24(b, &status);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  a = vss4ts_tail_mpy_acc(-y0, x0, &status);
  x0 = r4k_vss4_load(x, r1);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  b = vss4ts_tail_mpy_acc(-y0, x0, &status);
  a = vss4ts_tail_asl_acc(a, &status);
  b = vss4ts_tail_asl_acc(b, &status);

  r4k_vss4_store(x, 0x0007, vss4ts_tail_read24(a, &status));
  r4k_vss4_store(x, 0x0006, vss4ts_tail_read24(b, &status));

  r0 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
  r6 = r4k_vss4_var_step(r6, 1);
  r2 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
  r6 = r4k_vss4_var_step(r6, 1);
  r5 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
  r6 = r4k_vss4_var_step(r6, 1);
  r3 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
  r6 = r4k_vss4_var_step(r6, 1);

  x0 = r4k_vss4_load(x, r0);
  r0 = r4k_vss4_var_step(r0, 1);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  a = vss4ts_tail_long_read(r4k_vss4_load(x, r2), r4k_vss4_load(y, r2));

  a = vss4ts_tail_mac_acc(a, y0, x0, &status);
  x1 = r4k_vss4_load(x, r2);
  y1 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  a = vss4ts_tail_mac_acc(a, y1, x1, &status);

  {
    bool limited;
    const int32_t low = vss4ts_tail_read24_full(a, &status, &limited);
    const int32_t high =
        r4k_s24((uint32_t)(limited ? (low < 0 ? 0 : 0xFFFFFF) : (int32_t)(a & 0xFFFFFF)));
    a = vss4ts_tail_add_acc(a, x0, &status);
    r4k_vss4_store(x, r2, low);
    r4k_vss4_store(y, r2, high);
    r2 = r4k_vss4_var_step(r2, 1);
  }

  x0 = r4k_vss4_load(x, r0);
  r0 = r4k_vss4_var_step(r0, 1);
  y0 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  b = vss4ts_tail_long_read(r4k_vss4_load(x, r2), r4k_vss4_load(y, r2));

  b = vss4ts_tail_mac_acc(b, y0, x0, &status);
  x1 = r4k_vss4_load(x, r2);
  y1 = r4k_vss4_load(y, r4);
  r4 = r4k_vss4_var_step(r4, 1);

  b = vss4ts_tail_mac_acc(b, y1, x1, &status);

  {
    bool limited;
    const int32_t low = vss4ts_tail_read24_full(b, &status, &limited);
    const int32_t high =
        r4k_s24((uint32_t)(limited ? (low < 0 ? 0 : 0xFFFFFF) : (int32_t)(b & 0xFFFFFF)));
    b = vss4ts_tail_add_acc(b, x0, &status);
    r4k_vss4_store(x, r2, low);
    r4k_vss4_store(y, r2, high);
    r2 = r4k_vss4_var_step(r2, 1);
  }

  uint32_t flags = vss4ts_tail_flags(&status);
  if ((flags & TAIL_SR_L) != 0) {
    r4k_vss4_store(y, 0x0007, r4k_s24((uint32_t)(int32_t)flags));
    flags &= ~(uint32_t)TAIL_SR_L;
  }

  registers->a = a;
  registers->b = b;
  registers->x0 = x0;
  registers->x1 = x1;
  registers->y0 = y0;
  registers->y1 = y1;
  registers->r0 = r0;
  registers->r1 = r1;
  registers->r2 = r2;
  registers->r3 = r3;
  registers->r4 = r4;
  registers->r5 = r5;
  registers->r6 = r6;
  registers->n5 = n5;
  *sr = flags;
}

/* The half-rate pair around one tank call: the image's own rings, its direct
 * words and its gains. */

static void vss4ts_decimate(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  const uint32_t pos = (uint32_t)state->x.input_cursor;
  for (unsigned channel = 0; channel < 2; ++channel) {
    int32_t direct[2];
    const int64_t wet = r4k_vss4_fir_down(state, channel, pos, 0x372, direct);
    if (channel == 0) {
      accumulator->a = wet;
      r4k_vss4_store(x, 0x12, r4k_store24(wet));
    } else {
      accumulator->b = wet;
    }
    for (unsigned phase = 0; phase < 2; ++phase) {
      r4k_vss4_store(x, 0x0e + channel * 2 + phase,
                     r4k_store24(-2 * (int64_t)direct[phase] * state->y.tables[channel]));
    }
  }
  state->x.input_cursor = (int32_t)((pos & ~63u) | ((pos + 16) & 63));
}

static void vss4ts_interpolate(r4k_vss4_core_state *state, const r4k_vss4_accumulator *accumulator,
                               int32_t result[2][2]) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  for (unsigned channel = 0; channel < 2; ++channel) {
    int64_t phases[2];
    r4k_vss4_fir_up(state, channel, channel == 0 ? accumulator->a : accumulator->b, 0x5c8, phases);
    for (unsigned phase = 0; phase < 2; ++phase) {
      const int32_t direct = r4k_vss4_load(x, 0x0e + channel * 2 + phase);
      result[channel][phase] = r4k_store24(phases[phase] + (int64_t)direct * R4K_ACC_STEP);
    }
  }
}

/* The interrupt's tank call: at the double rates the pair is halved on even
 * frames, and the interpolator hands both half-rate frames back. */
void r4k_vss4ts_tank_frame(const void *context, r4k_vss4_core_state *state,
                           r4k_vss4_accumulator *accumulator, unsigned frame) {
  (void)context;
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(state);
  if ((r4k_vss4_load(x, 0x13) & 1) != 0) {
    const unsigned phase = frame & 1;
    if (phase == 0) {
      vss4ts_decimate(state, accumulator);
      r4k_vss4_tank_registers regs = {.a = accumulator->a, .b = accumulator->b};
      vss4ts_tank_call(state, &regs);
      const r4k_vss4_accumulator wet = {.a = regs.a, .b = regs.b};
      vss4ts_interpolate(state, &wet, state->interpolated);
    }
    accumulator->a = (int64_t)state->interpolated[0][phase] * R4K_ACC_STEP;
    accumulator->b = (int64_t)state->interpolated[1][phase] * R4K_ACC_STEP;
    return;
  }
  const uint32_t pos = (uint32_t)state->x.input_cursor;
  r4k_vss4_tank_registers regs = {.a = (int64_t)r4k_vss4_load(x, pos) * R4K_ACC_STEP,
                                  .b = (int64_t)r4k_vss4_load(x, pos + 1) * R4K_ACC_STEP};
  state->x.input_cursor = (int32_t)((pos & ~63u) | ((pos + 8) & 63));
  vss4ts_tank_call(state, &regs);
  const int64_t direct_left = 2 * (int64_t)r4k_vss4_load(x, regs.r3) * r4k_vss4_load(y, regs.r5);
  const int64_t direct_right =
      2 * (int64_t)r4k_vss4_load(x, regs.r3 + 1) * r4k_vss4_load(y, regs.r5 + 1);
  accumulator->a = (int64_t)r4k_round_store24(regs.a - direct_left) * R4K_ACC_STEP;
  accumulator->b = (int64_t)r4k_round_store24(regs.b - direct_right) * R4K_ACC_STEP;
}

/* One eight-frame chunk: the aperture returns the chunk before it while this
 * one collects, then the fresh block renders. A changed config is staged on the
 * boundary and leaves the delay memory and every filter state in place. */
static bool vss4ts_same_config(const r4k_vss4ts_config *a, const r4k_vss4ts_config *b) {
  return a->sample_rate == b->sample_rate && memcmp(a->coef, b->coef, sizeof a->coef) == 0 &&
         memcmp(a->wet, b->wet, sizeof a->wet) == 0 && memcmp(a->dry, b->dry, sizeof a->dry) == 0;
}

static void vss4ts_frame(r4k_vss4ts_state *state, const r4k_vss4ts_config *config,
                         const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (!r4k_chunk_frame(&state->core.chunk, in, out)) {
    return;
  }
  /* A config from another rate cannot be staged: the image's layout follows the
   * rate state_init booted. The block then renders with the applied config. */
  if (config != NULL && config->sample_rate == state->applied.sample_rate &&
      !vss4ts_same_config(&state->applied, config)) {
    r4k_vss4ts_config_apply(state, config);
  }
  r4k_vss4_core_render(&state->core, R4K_VSS4_TS, r4k_vss4ts_tank_frame, state,
                       state->core.chunk.in, state->core.chunk.out);
}

/* The load writes only X and Y words; X:0x05's staging handshake belongs to
 * VSS-4 alone, so the values go straight into the image. */
void r4k_vss4ts_config_apply(r4k_vss4ts_state *state, const r4k_vss4ts_config *config) {
  if (state == NULL || config == NULL) {
    return;
  }
  const bool first = state->applied.sample_rate != config->sample_rate;
  r4k_vss4_core_stage(&state->core, config->coef, first ? NULL : state->applied.coef,
                      r4k_vss4ts_coef_spans, r4k_vss4ts_coef_span_count, R4K_VSS4_TS);
  enum { GAIN_LIVE = 0x582, GAIN_TARGET = 0x592 };
  for (unsigned engine = 0; engine < R4K_CHANNELS; ++engine) {
    const unsigned offset = 2 * engine;
    r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, GAIN_TARGET + offset,
                              (uint32_t)config->wet[engine]);
    r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, GAIN_TARGET + offset + 1,
                              (uint32_t)config->dry[engine]);
    if (first) {
      r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, GAIN_LIVE + offset,
                                (uint32_t)config->wet[engine]);
      r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, GAIN_LIVE + offset + 1,
                                (uint32_t)config->dry[engine]);
    }
  }
  state->applied = *config;
}

void r4k_vss4ts_state_init(r4k_vss4ts_state *state, const r4k_vss4ts_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  memset(state, 0, sizeof *state);
  r4k_vss4_wet_init(&state->core, R4K_VSS4_TS);
  r4k_vss4ts_state_boot(&state->core, config->sample_rate);
  r4k_vss4ts_config_apply(state, config);
  int32_t pending[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
  r4k_vss4_wet_pending(&state->core, R4K_VSS4_TS, pending);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    state->core.chunk.out[R4K_CHANNELS * frame] = pending[frame];
    state->core.chunk.out[R4K_CHANNELS * frame + 1] = pending[R4K_VSS4_FRAMES + frame];
  }
}

R4K_PROCESS_DEFINE(vss4ts, vss4ts_frame)
