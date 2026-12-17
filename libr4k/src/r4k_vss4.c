/* Reverb 4000 VSS-4: the tank's own stages on the shared runtime.
 *
 * The comments name the firmware region each stage comes from; the private
 * view maps a DSP address to a word of the named region, so X:0x740 is
 * x.input_ring[0] and X:0x180000 is x_delay[0]. The tank's arithmetic wraps to
 * the 56-bit accumulator and rounds where the image's MACR does, which is not
 * the same rounding as the wet path's MACR: see vss4_wet_macr and
 * vss4_tank_macr in the core.
 */
#include "r4k_vss4_internal.h"

#include <stdbool.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_process.h"

/* Blocks of silence the image runs between the preset load and the first audio
 * block, so a fresh state is the one a settled snapshot holds. */
enum { SETTLE_BLOCKS = 512 };

static inline uint32_t vss4_var_step14(uint32_t address, int32_t n) {
  return (address & ~0x3fffu) | ((address + (uint32_t)n) & 0x3fff);
}
static void vss4_tank_variant(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                              bool dual) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r4k_vss4_tank_head(state, r, false);
  int64_t a = r4k_mac(r->a, r->x1, r->y0);
  int32_t y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_vss4_var_macr(a, y0, r->x0);
  r4k_vss4_store(x, r->r1, r4k_store24(r->b));
  r->r1 = r4k_vss4_var_step(r->r1, 1);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
  int64_t sum = 0;
  for (unsigned tap = 0; tap < 7; ++tap) {
    sum = r4k_acc56(sum + r4k_word_acc(r4k_vss4_load(x, r->r5)));
    if (tap < 6)
      r->r5 = (r->r5 + (uint32_t)r->n5) & 0xffffff;
  }
  r->n1 = -2;
  r->r7 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r->r0 = vss4_var_step14((uint32_t)r4k_vss4_load(x, r->r6) & 0xffffff, 1);
  r->r3 = r->r0;
  r4k_vss4_store(x, r->r6++, (int32_t)r->r0);
  r->n3 = r4k_vss4_load(y, r->r7++);
  r->n0 = r4k_vss4_load(y, r->r7++);
  r->r3 = vss4_var_step14(r->r3, r->n3);
  r->n3 = r4k_vss4_load(y, r->r7++);
  r->n6 = (int32_t)r->r0;
  r->n7 = (int32_t)r->r3;
  int32_t x0 = r4k_vss4_load(x, 0xa), x1 = r4k_store24(r4k_acc56((dual ? 2 : 4) * sum));
  int64_t b = 0;
  int32_t y1 = 0;
  for (unsigned pass = 0; pass < 3; ++pass) {
    a = r4k_word_acc(r4k_vss4_load_delay(x, r->r0));
    r->r0 = vss4_var_step14(r->r0, r->n0);
    y0 = r4k_vss4_load(y, r->r4++);
    a = r4k_vss4_var_macr(a, y0, x0);
    if (pass != 0) {
      r4k_vss4_store_delay(x, r->r3, r4k_store24(b));
      r->r3 = vss4_var_step14(r->r3, 1);
    }
    b = r4k_word_acc(r4k_vss4_load_delay(x, r->r3));
    r->r3 = vss4_var_step14(r->r3, r->n3);
    y1 = r4k_vss4_load(y, r->r4++);
    b = r4k_vss4_var_macr(b, y1, x1);
    if (pass < 2)
      r->n0 = r4k_vss4_load(y, r->r7++);
    const int32_t previous_x0 = x0, previous_x1 = x1;
    x0 = r4k_store24(a);
    x1 = r4k_store24(b);
    if (pass == 0) {
      r4k_vss4_store(x, 0xe, x0);
      r4k_vss4_store(x, 0xf, x1);
    }
    a = r4k_vss4_var_macr(r4k_word_acc(previous_x0), -y0, x0);
    r->n3 = pass < 2 ? r4k_vss4_load(y, r->r7++) : 2;
    b = r4k_vss4_var_macr(r4k_word_acc(previous_x1), -y1, x1);
    r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
    r->r0 = vss4_var_step14(r->r0, 1);
  }
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static inline uint32_t vss4_pre_step(uint32_t vss4_pre_address, int32_t increment) {
  return r4k_modulo_step(vss4_pre_address, increment, 0x7fff);
}

static inline uint32_t vss4_pre_address(r4k_vss4_bank bank, uint32_t at) {
  return (uint32_t)r4k_vss4_load(bank, at) & 0xffffff;
}

static inline int32_t vss4_pre_read_step(r4k_vss4_bank bank, uint32_t *at, int32_t amount) {
  const int32_t word = r4k_vss4_load(bank, *at);
  *at = vss4_pre_step(*at, amount);
  return word;
}

static inline void vss4_pre_write_step(r4k_vss4_bank bank, uint32_t *at, int32_t amount,
                                       int32_t word) {
  r4k_vss4_store(bank, *at, word);
  *at = vss4_pre_step(*at, amount);
}

static inline int64_t vss4_pre_filter_input(r4k_vss4_bank x, r4k_vss4_bank y,
                                            r4k_vss4_tank_registers *r, int32_t input) {
  int64_t a = vss4_pre_address(y, r->r0);
  a = r4k_mac(a, input, r4k_vss4_load(y, r->r4++));
  int32_t x1 = r4k_vss4_load(x, r->r3);
  const int32_t y1 = r4k_vss4_load(y, r->r4++);
  vss4_pre_write_step(x, &r->r3, 1, input);
  a = r4k_mac(a, x1, y1);
  const int32_t y2 = r4k_vss4_load(y, r->r4++);
  x1 = vss4_pre_read_step(x, &r->r3, 1);
  const int32_t y3 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, -x1, y2);
  int32_t x0 = vss4_pre_read_step(x, &r->r3, -1);
  const int32_t y4 = r4k_vss4_load(y, r->r4++);
  int64_t b = r4k_mpy(x1, y3);
  x1 = r4k_store24(a);
  b = r4k_mac(b, x1, y4);
  const int32_t y5 = r4k_vss4_load(y, r->r4++);
  vss4_pre_write_step(y, &r->r0, 1, r4k_s24((uint32_t)a));
  vss4_pre_write_step(x, &r->r3, 2, x1);
  b = r4k_mac(b, -x0, y5);
  a = r4k_mpy(x0, r4k_vss4_load(y, r->r4++));
  x1 = r4k_store24(b);
  a = r4k_mac(a, x1, r4k_vss4_load(y, r->r4++));
  x0 = vss4_pre_read_step(x, &r->r3, -1);
  vss4_pre_write_step(x, &r->r3, 1, x1);
  a = r4k_mac(a, -x0, r4k_vss4_load(y, r->r4++));
  x1 = vss4_pre_read_step(y, &r->r5, -1);
  b = r4k_mpy(x0, r4k_vss4_load(y, r->r4++));
  x0 = r4k_store24(a);
  b = r4k_mac(b, x0, r4k_vss4_load(y, r->r4++));
  vss4_pre_write_step(x, &r->r3, 1, x0);
  return r4k_vss4_var_macr(b, -x1, r4k_vss4_load(y, r->r4++));
}

static inline void vss4_pre_filter_pair(r4k_vss4_bank x, r4k_vss4_bank y,
                                        r4k_vss4_tank_registers *r) {
  const int32_t left = vss4_pre_read_step(x, &r->r1, 1);
  int32_t history = r4k_vss4_load(x, r->r3);
  int64_t a = r4k_mpy(left, r4k_vss4_load(y, r->r4++));
  vss4_pre_write_step(x, &r->r3, 1, left);
  a = r4k_mac(a, history, r4k_vss4_load(y, r->r4++));
  history = vss4_pre_read_step(x, &r->r3, 1);
  a = r4k_vss4_var_macr(a, history, r4k_vss4_load(y, r->r4++));
  const int32_t right = vss4_pre_read_step(x, &r->r1, 1);
  int64_t b = r4k_mpy(right, r4k_vss4_load(y, r->r4++));
  history = vss4_pre_read_step(x, &r->r3, -1);
  b = r4k_mac(b, history, r4k_vss4_load(y, r->r4++));
  vss4_pre_write_step(x, &r->r3, 2, r4k_store24(a));
  history = vss4_pre_read_step(x, &r->r3, -1);
  b = r4k_vss4_var_macr(b, history, r4k_vss4_load(y, r->r4++));
  vss4_pre_write_step(x, &r->r3, 1, right);
  vss4_pre_write_step(x, &r->r3, -2, r4k_store24(b));
}

static void vss4_prelude(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                         r4k_vss4_image image) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r->r6 = 0x41;
  r->r3 = vss4_pre_address(x, r->r6++);
  r->r0 = vss4_pre_address(x, r->r6++);
  r->r4 = vss4_pre_address(x, r->r6++);
  r->r5 = vss4_pre_address(x, r->r6);
  r->n3 = 2;

  const bool dual = image == R4K_VSS4_DOUBLE;
  int32_t left, right;
  if (dual) {
    left = r4k_store24(r->a);
    right = r4k_store24(r->b);
    r4k_vss4_store(x, 6, r4k_store24(r4k_acc56(r->a + r->b) >> 1));
  } else {
    const uint32_t frame = vss4_pre_address(x, 2);
    left = r4k_vss4_load(x, frame);
    right = r4k_vss4_load(x, frame + 1);
    r4k_vss4_store(x, 2, (int32_t)((frame & ~63u) | ((frame + 8) & 63)));
    r4k_vss4_store(x, 6, left);
  }
  r4k_vss4_store(x, 7, right);
  int64_t b = vss4_pre_filter_input(x, y, r, left);
  r4k_vss4_store(x, r->r6, (int32_t)r->r5);
  vss4_pre_write_step(y, &r->r5, 0x8001, r4k_store24(b));
  b = vss4_pre_filter_input(x, y, r, right);
  r4k_vss4_store_delay(y, r->r5, r4k_store24(b));
  r->r4 = r->r5;
  r->r5 = vss4_pre_address(x, r->r6++);
  if (dual) {
    r->r0 = vss4_pre_address(x, r->r6++);
    r->r2 = vss4_pre_address(x, r->r6++);
  } else {
    r->r2 = vss4_pre_address(x, r->r6++);
    r->r0 = vss4_pre_address(x, r->r6++);
  }
  r->r1 = vss4_pre_address(x, r->r6++);
  r->n5 = vss4_pre_read_step(y, &r->r0, 1);
  r->n4 = vss4_pre_read_step(y, &r->r0, 1);
  r->r5 = vss4_pre_step(r->r5, r->n5);
  r->r4 = vss4_pre_step(r->r4, r->n4);
  r->n5 = vss4_pre_read_step(y, &r->r0, 1);
  r->n4 = vss4_pre_read_step(y, &r->r0, 1);
  for (unsigned phase = 0; phase < 2; ++phase) {
    const int32_t p = vss4_pre_read_step(y, &r->r5, r->n5);
    const int32_t q = vss4_pre_read_step(y, &r->r4, r->n4);
    const int32_t c0 = vss4_pre_read_step(x, &r->r2, 1);
    const int32_t c1 = vss4_pre_read_step(x, &r->r2, 1);
    vss4_pre_write_step(x, &r->r1, phase == 0 ? 1 : -1,
                        r4k_store24(r4k_vss4_var_macr(r4k_mpy(p, c0), q, c1)));
  }

  r->r4 = vss4_pre_address(x, r->r6++);
  vss4_pre_filter_pair(x, y, r);
  r->r7 = vss4_pre_address(x, r->r6++);
  r->n2 = r4k_vss4_load(y, r->r7++);
  r->n0 = r4k_vss4_load(y, r->r7++);
  r->r1 = vss4_pre_address(x, r->r6++);
  r->r5 = r->r1;
  r->r0 = vss4_pre_step(vss4_pre_address(x, r->r6), 1);
  r4k_vss4_store(x, r->r6++, (int32_t)r->r0);
  r->r2 = vss4_pre_step(r->r0, r->n2);
  r->n1 = 2;
  r->n5 = 4;
  r->x1 = vss4_pre_read_step(x, &r->r2, 1);
  int32_t y1 = r4k_vss4_load(y, r->r4++);
  int64_t a = r4k_mpy(r->x1, y1);
  const int32_t p = vss4_pre_read_step(x, &r->r2, 1);
  a = r4k_mac(a, p, r4k_vss4_load(y, r->r4++));
  r->x0 = vss4_pre_read_step(x, &r->r0, r->n0);
  r->n0 = r4k_vss4_load(y, r->r7++);
  y1 = r4k_vss4_load(y, r->r4++);
  r->y0 = r4k_store24(a);
  r->a = r4k_mac(a, -r->x0, y1);
  r->b = r4k_vss4_var_macr((int64_t)r->x0 * R4K_ACC_STEP, r->y0, y1);
  r->y1 = r4k_vss4_load(y, r->r4++);
}
enum {
  MOD_SR_C = 1u << 0,
  MOD_SR_V = 1u << 1,
  MOD_SR_Z = 1u << 2,
  MOD_SR_N = 1u << 3,
  MOD_SR_U = 1u << 4,
  MOD_SR_E = 1u << 5,
  MOD_SR_L = 1u << 6,
  MOD_SR_S = 1u << 7,
};

enum {
  MOD_LINEAR = 0x1000000,
  MOD_POINTER_16K = 0x4000,
  MOD_POINTER_32K = 0x8000,
};

/* The image keeps the data shifter (S0/S1), arithmetic saturation (SM) and
 * rounding mode (RM) clear; these helpers implement only that CCR setup.
 * shortcut: other CCR modes, revisit if another VSS4 image sets them. */

/* The status register inside the section. An arithmetic instruction rewrites
 * E, U, N and Z from its result, and most results are never tested, so the
 * four are kept as that result while `pending` is set and worked out when the
 * register is read. */
typedef struct {
  uint32_t bits;
  int64_t result;
  bool pending;
} vss4_mod_status;

static inline void vss4_mod_nz(vss4_mod_status *sr, int64_t acc) {
  sr->result = acc;
  sr->pending = true;
}

/* The register's bits: E, U, N and Z from a 56-bit accumulator in the
 * no-scaling mode when a result is pending. */
static inline uint32_t vss4_mod_flags(const vss4_mod_status *sr) {
  if (!sr->pending) {
    return sr->bits;
  }
  const int64_t acc = sr->result;
  const uint32_t ext = (uint32_t)((acc >> 48) & 0xFF);
  const uint32_t mid = (uint32_t)((acc >> 24) & 0xFFFFFF);
  const uint32_t growth = ((ext << 1) | (mid >> 23)) & 0x1FF;
  const uint32_t upper = mid & 0xC00000;
  uint32_t flags = sr->bits & ~(uint32_t)(MOD_SR_E | MOD_SR_U | MOD_SR_N | MOD_SR_Z);
  if (growth != 0 && growth != 0x1FF) {
    flags |= MOD_SR_E;
  }
  if (upper == 0 || upper == 0xC00000) {
    flags |= MOD_SR_U;
  }
  if (((acc >> 55) & 1) != 0) {
    flags |= MOD_SR_N;
  }
  if ((acc & INT64_C(0x00FFFFFFFFFFFFFF)) == 0) {
    flags |= MOD_SR_Z;
  }
  return flags;
}

/* An instruction that rewrites only some of the four needs the others as
 * they stand. */
static inline void vss4_mod_set(vss4_mod_status *sr, uint32_t flags) {
  sr->bits = flags;
  sr->pending = false;
}

/* A 24-bit register or memory destination clamps outside the 24-bit range and
 * raises L; the sticky S flag comes from the two accumulator bits the shifter
 * watches. */
static inline int32_t vss4_mod_read24(int64_t acc, vss4_mod_status *sr) {
  const uint32_t high = (uint32_t)((acc >> 24) & 0xFFFFFF);
  const uint32_t ext = (uint32_t)((acc >> 48) & 0xFF);
  if ((((high >> 22) ^ (high >> 21)) & 1) != 0) {
    sr->bits |= MOD_SR_S;
  }
  if ((ext == 0 && high <= 0x7FFFFFu) || (ext == 0xFF && high >= 0x800000u)) {
    return r4k_s24((uint32_t)(int32_t)high);
  }
  sr->bits |= MOD_SR_L;
  return (ext & 0x80u) != 0 ? -0x800000 : 0x7FFFFF;
}

/* MAC overflow sets V and the sticky L; N/Z come from the wrapped result. */
static inline uint32_t vss4_mod_vl(int64_t product, int64_t acc, int64_t result) {
  const uint32_t overflow =
      (uint32_t)(((product >> 55) ^ (result >> 55)) & ((acc >> 55) ^ (result >> 55))) & 1u;
  return overflow != 0 ? (MOD_SR_V | MOD_SR_L) : 0u;
}

static inline int64_t vss4_mod_mpy_acc(int32_t x, int32_t y, vss4_mod_status *sr) {
  const int64_t result = r4k_acc56(r4k_mpy(x, y));
  sr->bits &= ~(uint32_t)MOD_SR_V;
  vss4_mod_nz(sr, result);
  return result;
}

static inline int64_t vss4_mod_mac_acc(int64_t acc, int32_t x, int32_t y, vss4_mod_status *sr) {
  const int64_t product = r4k_mpy(x, y);
  const int64_t result = r4k_acc56(acc + product);
  sr->bits = (sr->bits & ~(uint32_t)MOD_SR_V) | vss4_mod_vl(product, acc, result);
  vss4_mod_nz(sr, result);
  return result;
}

static inline int64_t vss4_mod_macr_acc(int64_t acc, int32_t x, int32_t y, vss4_mod_status *sr) {
  const int64_t product = r4k_mpy(x, y);
  const int64_t sum = r4k_acc56(acc + product);
  const int64_t result = r4k_round_acc(sum);
  sr->bits = (sr->bits & ~(uint32_t)MOD_SR_V) | vss4_mod_vl(product, acc, result);
  vss4_mod_nz(sr, result);
  return result;
}

/* ADD/SUB/CMP with a 24-bit register source sign-extended into A1/B1.  C is
 * the carry (borrow) out of the 56-bit unsigned sum, not the signed one. */
static inline int64_t vss4_mod_addsub_acc(int64_t acc, int32_t value, vss4_mod_status *sr,
                                          bool subtract, bool store) {
  const int64_t source = (int64_t)value * R4K_ACC_STEP;
  const int64_t result = r4k_acc56(subtract ? acc - source : acc + source);
  const uint64_t left = (uint64_t)acc & INT64_C(0x00FFFFFFFFFFFFFF);
  const uint64_t right = (uint64_t)source & INT64_C(0x00FFFFFFFFFFFFFF);
  const uint64_t sum = subtract ? left - right : left + right;
  const uint32_t carry = (uint32_t)((sum >> 56) & 1);
  const uint32_t sign_s = (uint32_t)((source >> 55) & 1);
  const uint32_t sign_d = (uint32_t)((acc >> 55) & 1);
  const uint32_t sign_r = (uint32_t)((result >> 55) & 1);
  const uint32_t overflow =
      subtract ? ((sign_s ^ sign_d) & (sign_r ^ sign_d)) : ((sign_s ^ sign_r) & (sign_d ^ sign_r));
  sr->bits = (sr->bits & ~(uint32_t)(MOD_SR_C | MOD_SR_V)) | carry |
             (overflow != 0 ? (MOD_SR_V | MOD_SR_L) : 0u);
  vss4_mod_nz(sr, result);
  return store ? result : acc;
}

/* ASR #n leaves C at the last bit shifted out, clears V, and does not touch
 * L.  N and Z come from the shifted accumulator. */
static inline int64_t vss4_mod_asr_acc(int64_t acc, unsigned shift, vss4_mod_status *sr) {
  const uint32_t carry = shift == 0 ? 0 : (uint32_t)((acc >> (shift - 1)) & 1);
  const int64_t result = shift == 0 ? acc : r4k_acc56(acc >> shift);
  sr->bits = (sr->bits & ~(uint32_t)(MOD_SR_C | MOD_SR_V)) | carry;
  vss4_mod_nz(sr, result);
  return result;
}

/* ASL #n takes C from the bit shifted past bit 55, and sets V when the
 * shifted field is neither all zero nor all one; L follows V. */
static inline int64_t vss4_mod_asl_acc(int64_t acc, unsigned shift, vss4_mod_status *sr) {
  const uint32_t carry = shift == 0 ? 0 : (uint32_t)((acc >> (56 - shift)) & 1);
  uint32_t overflow = 0;
  if (shift != 0) {
    const uint64_t mask = (UINT64_C(1) << (shift + 1)) - 1u;
    const uint64_t field = ((uint64_t)acc >> (55 - shift)) & mask;
    overflow = field != 0 && field != mask;
  }
  const int64_t result = r4k_acc56((int64_t)((uint64_t)acc << shift));
  sr->bits = (sr->bits & ~(uint32_t)(MOD_SR_C | MOD_SR_V)) | carry |
             (overflow != 0 ? (MOD_SR_V | MOD_SR_L) : 0u);
  vss4_mod_nz(sr, result);
  return result;
}

/* LSR shifts B1 only: B0 and B2 stay, C is the bit shifted out. */
static inline int64_t vss4_mod_lsr_b1(int64_t b, vss4_mod_status *sr) {
  const uint32_t b1 = (uint32_t)((b >> 24) & 0xFFFFFF);
  const uint32_t result = b1 >> 1;
  uint32_t flags =
      (vss4_mod_flags(sr) & ~(uint32_t)(MOD_SR_C | MOD_SR_N | MOD_SR_Z | MOD_SR_V)) | (b1 & 1u);
  if (result == 0) {
    flags |= MOD_SR_Z;
  }
  vss4_mod_set(sr, flags);
  return (b & ~(INT64_C(0xFFFFFF) << 24)) | ((int64_t)result << 24);
}

/* CLR sets Z and U, clears E, N and V, and leaves C, L and S alone. */
static inline int64_t vss4_mod_clr_acc(vss4_mod_status *sr) {
  vss4_mod_set(sr, (vss4_mod_flags(sr) & ~(uint32_t)(MOD_SR_E | MOD_SR_N | MOD_SR_V)) | MOD_SR_U |
                       MOD_SR_Z);
  return 0;
}

/* AND #$7FFFFF,B masks B1 only; logical flags leave E, U, C and L alone. */
static inline int64_t vss4_mod_and_b1(int64_t b, vss4_mod_status *sr) {
  const uint32_t result = (uint32_t)((b >> 24) & 0xFFFFFF) & 0x7FFFFFu;
  uint32_t flags = vss4_mod_flags(sr) & ~(uint32_t)(MOD_SR_V | MOD_SR_N | MOD_SR_Z);
  if (result == 0) {
    flags |= MOD_SR_Z;
  }
  vss4_mod_set(sr, flags);
  return (b & ~(INT64_C(0xFFFFFF) << 24)) | ((int64_t)result << 24);
}

/* M is fixed by the image: 0x3FFF for r0/r3, 0x7FFF for r2/r4/r5 and
 * 0xFFFFFF for r1/r6/r7. */
static inline uint32_t vss4_mod_step(uint32_t pointer, int32_t step, int32_t modulo) {
  if (modulo >= MOD_LINEAR) {
    return (uint32_t)(pointer + (uint32_t)step) & 0xFFFFFFu;
  }
  return r4k_modulo_step(pointer, step, (uint32_t)modulo - 1u);
}

static inline int32_t vss4_mod_load_step(r4k_vss4_bank bank, uint32_t *at, int32_t amount,
                                         int32_t modulo) {
  const int32_t word = r4k_vss4_load(bank, *at);
  *at = vss4_mod_step(*at, amount, modulo);
  return word;
}

static inline void vss4_mod_store_step(r4k_vss4_bank bank, uint32_t *at, int32_t amount,
                                       int32_t modulo, int32_t word) {
  r4k_vss4_store(bank, *at, word);
  *at = vss4_mod_step(*at, amount, modulo);
}

/* A 24-bit register to accumulator: the word sits in A1/B1, the extension
 * follows its sign and the low word is zero. */

void r4k_vss4_modulation(r4k_vss4_core_state *state, r4k_vss4_tank_registers *r, uint32_t *sr,
                         r4k_vss4_image image) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  vss4_mod_status status = {.bits = *sr};
  int64_t a;
  int64_t b = r->b;
  int32_t x0 = r->x0;
  int32_t x1 = r->x1;
  int32_t y0, y1;
  uint32_t r0 = r->r0;
  uint32_t r1 = r->r1;
  uint32_t r2 = r->r2;
  uint32_t r3 = r->r3;
  uint32_t r4 = r->r4;
  uint32_t r5 = r->r5;
  uint32_t r6 = r->r6;
  uint32_t r7 = r->r7;
  int32_t n0 = r->n0;
  int32_t n1 = r->n1;
  int32_t n2 = r->n2;
  int32_t n3 = r->n3;
  int32_t n4 = r->n4;
  int32_t n5;
  int32_t n6 = r->n6;
  int32_t n7 = r->n7;

  if ((r4k_vss4_load(x, 0x000C) & 1) != 0) {
    x0 = r4k_vss4_load(x, 0x000E);
  }
  if ((r4k_vss4_load(x, 0x000D) & 1) != 0) {
    x1 = r4k_vss4_load(x, 0x000F);
  }
  n5 = x1;

  x1 = r4k_vss4_load(x, r1);
  y0 = r4k_vss4_load(y, r4);
  r4 = vss4_mod_step(r4, 1, MOD_POINTER_32K);

  vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, vss4_mod_read24(b, &status));

  {
    const int32_t stored = x0;
    a = vss4_mod_mpy_acc(y0, x0, &status);
    vss4_mod_store_step(x, &r1, 1, MOD_LINEAR, stored);
    y1 = r4k_vss4_load(y, r4);
    r4 = vss4_mod_step(r4, 1, MOD_POINTER_32K);
  }

  a = vss4_mod_mac_acc(a, x1, y0, &status);
  x1 = vss4_mod_load_step(x, &r1, 1, MOD_LINEAR);
  y0 = vss4_mod_load_step(y, &r4, 1, MOD_POINTER_32K);

  a = vss4_mod_macr_acc(a, -y1, x1, &status);
  x0 = vss4_mod_load_step(x, &r1, 1, MOD_LINEAR);
  y1 = vss4_mod_load_step(y, &r4, 1, MOD_POINTER_32K);

  b = vss4_mod_mpy_acc(y0, x0, &status);
  x1 = n5;

  b = vss4_mod_mac_acc(b, x1, y0, &status);
  x0 = r4k_vss4_load(x, r1);
  r1 = vss4_mod_step(r1, n1, MOD_LINEAR);

  {
    const int32_t stored = vss4_mod_read24(a, &status);
    b = vss4_mod_macr_acc(b, -x0, y1, &status);
    vss4_mod_store_step(x, &r1, 1, MOD_LINEAR, stored);
    y0 = vss4_mod_load_step(y, &r4, 1, MOD_POINTER_32K);
  }

  vss4_mod_store_step(x, &r1, 1, MOD_LINEAR, x1);

  {
    const int32_t stored = vss4_mod_read24(b, &status);
    vss4_mod_store_step(x, &r1, 1, MOD_LINEAR, stored);
    y1 = stored;
  }

  x0 = vss4_mod_read24(a, &status);
  a = vss4_mod_mpy_acc(y1, y0, &status);
  y0 = vss4_mod_load_step(y, &r4, 1, MOD_POINTER_32K);

  b = vss4_mod_mpy_acc(y0, x0, &status);

  r4k_vss4_store(x, 0x000B, vss4_mod_read24(a, &status));
  r4k_vss4_store(x, 0x000A, vss4_mod_read24(b, &status));

  if ((status.bits & MOD_SR_L) != 0) {
    r4k_vss4_store(y, 0x0007, r4k_s24((uint32_t)(int32_t)vss4_mod_flags(&status)));
  }

  if ((r4k_vss4_load(y, r4) & 1) != 0) {
    r7 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    r0 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    r3 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    n6 = -3;
    n4 = 0x10;
    n0 = 5;
    n7 = 0x7FFFFF;
    r4 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, n6, MOD_LINEAR);

    for (unsigned phase = 0; phase < 2; ++phase) {
      y1 = vss4_mod_load_step(y, &r7, 1, MOD_LINEAR);
      a = r4k_word_acc(vss4_mod_load_step(x, &r3, 1, MOD_POINTER_16K));
      b = vss4_mod_clr_acc(&status);
      x0 = vss4_mod_load_step(x, &r3, -1, MOD_POINTER_16K);
      a = vss4_mod_addsub_acc(a, x0, &status, false, true);
      vss4_mod_store_step(x, &r3, 2, MOD_POINTER_16K, vss4_mod_read24(a, &status));
      a = vss4_mod_asr_acc(a, 16, &status);
      // cppcheck-suppress badBitmaskCheck -- firmware B1 write after CLR
      b = (b & ~(INT64_C(0xFFFFFF) << 24)) | ((a & 0xFFFFFF) << 24);
      x1 = r4k_s24((uint32_t)(int32_t)((a >> 24) & 0xFFFFFF));
      a = r4k_word_acc(r4k_s24((uint32_t)y1));
      a = vss4_mod_addsub_acc(a, x1, &status, false, true);
      b = vss4_mod_lsr_b1(b, &status);
      /* 0x542 stores A1, not the accumulator: no clamp and no S/L update. */
      vss4_mod_store_step(y, &r0, n0, MOD_POINTER_16K,
                          r4k_s24((uint32_t)(int32_t)((a >> 24) & 0xFFFFFF)));
      a = r4k_word_acc(n7);
      x0 = r4k_s24((uint32_t)(int32_t)((b >> 24) & 0xFFFFFF));
      a = vss4_mod_addsub_acc(a, x0, &status, true, true);
      vss4_mod_store_step(y, &r4, 1, MOD_POINTER_32K, vss4_mod_read24(a, &status));
      vss4_mod_store_step(y, &r4, n4, MOD_POINTER_32K, x0);
      b = r4k_word_acc(r4k_s24((uint32_t)(int32_t)r3));
    }

    x1 = 0x11A;
    vss4_mod_addsub_acc(b, x1, &status, true, false);

    if ((vss4_mod_flags(&status) & MOD_SR_Z) != 0) {
      x0 = 0x00FE;
      y0 = 0x0065;
      x1 = image == R4K_VSS4_DOUBLE ? 0x0500 : 0x0400;
      y1 = 0x0167;
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, x1);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, y1);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, x0);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, y0);
    } else {
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r7);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r0);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r3);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r4);
    }

    r1 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    r3 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    y1 = 1;
    a = r4k_word_acc(r4k_s24((uint32_t)r4k_vss4_load(y, 0x0008)));
    a = vss4_mod_addsub_acc(a, y1, &status, false, true);
    r2 = (uint32_t)r4k_vss4_load(x, r6) & 0xFFFFFFu;
    r6 = vss4_mod_step(r6, 1, MOD_LINEAR);
    {
      const uint32_t carry = (uint32_t)(((a >> 30) & 1)); /* old A1 bit 6 */
      const int64_t high = ((a >> 24) & 0xFFFFFF) & ~INT64_C(0x40);
      a = (a & ~(INT64_C(0xFFFFFF) << 24)) | (high << 24);
      status.bits = (status.bits & ~(uint32_t)MOD_SR_C) | carry;
      r4k_vss4_store(y, 0x0008, r4k_s24((uint32_t)(int32_t)high));
    }
    /* BCLR #6,A1 takes C from the old bit 6; it is set once every 64 calls,
     * when the phase wraps, and the update below then runs. */
    if ((status.bits & MOD_SR_C) != 0) {
      a = r4k_word_acc(image == R4K_VSS4_DOUBLE ? 0x1B0000 : 0x500);
      b = r4k_word_acc(r4k_s24((uint32_t)r4k_vss4_load(x, r1)));
      y0 = r4k_s24((uint32_t)vss4_mod_load_step(x, &r2, 1, MOD_POINTER_32K));
      b = vss4_mod_addsub_acc(b, y0, &status, false, true);
      r7 = (uint32_t)vss4_mod_load_step(x, &r6, n6, MOD_LINEAR) & 0xFFFFFFu;
      b = vss4_mod_and_b1(b, &status);
      {
        const int32_t stored = r4k_s24((uint32_t)(int32_t)((b >> 24) & 0xFFFFFF));
        b = vss4_mod_clr_acc(&status);
        x0 = stored;
      }
      a = vss4_mod_mac_acc(a, 0x100, x0, &status);
      // cppcheck-suppress badBitmaskCheck -- firmware B1 write after CLR
      b = (b & ~(INT64_C(0xFFFFFF) << 24)) | ((a & 0xFFFFFF) << 24);
      r5 = (uint32_t)((a >> 24) & 0xFFFFFF);
      b = vss4_mod_lsr_b1(b, &status);
      vss4_mod_store_step(x, &r1, 1, MOD_LINEAR, x0);
      y1 = r4k_s24((uint32_t)(int32_t)((b >> 24) & 0xFFFFFF));
      b = r4k_word_acc(r4k_s24((uint32_t)vss4_mod_load_step(y, &r5, 1, MOD_POINTER_32K)));
      x1 = r4k_s24((uint32_t)r4k_vss4_load(y, r5));
      {
        const int32_t old = vss4_mod_read24(b, &status);
        b = vss4_mod_mac_acc(b, y1, x1, &status);
        x1 = old;
        b = vss4_mod_mac_acc(b, -y1, x1, &status);
      }
      y0 = r4k_s24((uint32_t)vss4_mod_load_step(x, &r1, 1, MOD_LINEAR));
      {
        const int32_t old = vss4_mod_read24(b, &status);
        b = vss4_mod_clr_acc(&status);
        x0 = old;
      }
      a = vss4_mod_mpy_acc(y0, x0, &status);
      // cppcheck-suppress badBitmaskCheck -- firmware B1 write after CLR
      b = (b & ~(INT64_C(0xFFFFFF) << 24)) | ((a & 0xFFFFFF) << 24);
      x1 = 1;
      if ((vss4_mod_flags(&status) & MOD_SR_N) != 0) {
        a = vss4_mod_addsub_acc(a, x1, &status, true, true);
      }
      b = vss4_mod_lsr_b1(b, &status);
      {
        const int32_t old = r4k_s24((uint32_t)(int32_t)((a >> 24) & 0xFFFFFF));
        (void)vss4_mod_clr_acc(&status);
        y0 = old;
      }
      r5 = image == R4K_VSS4_DOUBLE ? 0x1B0100 : 0x600;
      b = vss4_mod_asr_acc(b, 15, &status);
      a = r4k_word_acc(r4k_s24((uint32_t)(int32_t)(b & 0xFFFFFF)));
      n5 = r4k_s24((uint32_t)(int32_t)((b >> 24) & 0xFFFFFF));
      r5 = vss4_mod_step(r5, n5, MOD_POINTER_32K);
      a = vss4_mod_lsr_b1(a, &status);
      y1 = r4k_s24((uint32_t)(int32_t)((a >> 24) & 0xFFFFFF));
      b = r4k_word_acc(r4k_s24((uint32_t)vss4_mod_load_step(y, &r5, 1, MOD_POINTER_32K)));
      x1 = r4k_s24((uint32_t)r4k_vss4_load(y, r5));
      {
        const int32_t old = vss4_mod_read24(b, &status);
        b = vss4_mod_mac_acc(b, y1, x1, &status);
        x1 = old;
        b = vss4_mod_mac_acc(b, -y1, x1, &status);
      }
      b = vss4_mod_asr_acc(b, 23, &status);
      b = vss4_mod_addsub_acc(b, y0, &status, false, true);
      y0 = r4k_s24((uint32_t)(int32_t)((b >> 24) & 0xFFFFFF));
      b = vss4_mod_asl_acc(b, 16, &status);
      x0 = r4k_s24((uint32_t)vss4_mod_load_step(x, &r3, 1, MOD_POINTER_16K));
      b = vss4_mod_addsub_acc(b, x0, &status, true, true);
      {
        const int32_t stored = vss4_mod_read24(b, &status);
        x0 = 0x400000;
        y1 = stored;
      }
      b = vss4_mod_mpy_acc(x0, y1, &status);
      b = vss4_mod_asr_acc(b, 6, &status);
      {
        const int32_t stored = vss4_mod_read24(b, &status);
        a = vss4_mod_clr_acc(&status);
        vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, stored);
      }
      if ((r4k_vss4_load(x, r7) & 2) == 0) {
        (void)vss4_mod_clr_acc(&status);
        r3 = vss4_mod_step(r3, -n3, MOD_POINTER_16K);
        b = r4k_word_acc(r4k_s24((uint32_t)y0));
        b = vss4_mod_asl_acc(b, 16, &status);
        vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, vss4_mod_read24(b, &status));
        vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, vss4_mod_read24(a, &status));
      }
      if ((vss4_mod_load_step(x, &r7, 1, MOD_LINEAR) & 1) == 0) {
        r3 = vss4_mod_step(r3, -n3, MOD_POINTER_16K);
        vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, vss4_mod_read24(a, &status));
        vss4_mod_store_step(x, &r3, 1, MOD_POINTER_16K, vss4_mod_read24(a, &status));
      }
      r5 = 0x59;
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r1);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r3);
      vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r2);
      vss4_mod_store_step(x, &r6, n6, MOD_LINEAR, (int32_t)r7);
      a = r4k_word_acc(r4k_s24((uint32_t)(int32_t)r3));
      x0 = 0x11A;
      vss4_mod_addsub_acc(a, x0, &status, true, false);
      if ((vss4_mod_flags(&status) & MOD_SR_Z) != 0) {
        r1 = (uint32_t)vss4_mod_load_step(x, &r5, 1, MOD_POINTER_32K) & 0xFFFFFFu;
        r3 = (uint32_t)vss4_mod_load_step(x, &r5, 1, MOD_POINTER_32K) & 0xFFFFFFu;
        r2 = (uint32_t)vss4_mod_load_step(x, &r5, 1, MOD_POINTER_32K) & 0xFFFFFFu;
        r7 = (uint32_t)vss4_mod_load_step(x, &r5, 1, MOD_POINTER_32K) & 0xFFFFFFu;
        vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r1);
        vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r3);
        vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r2);
        vss4_mod_store_step(x, &r6, 1, MOD_LINEAR, (int32_t)r7);
      }
    }
  }

  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
  r->r0 = r0;
  r->r1 = r1;
  r->r2 = r2;
  r->r3 = r3;
  r->r4 = r4;
  r->r5 = r5;
  r->r6 = r6;
  r->r7 = r7;
  r->n0 = n0;
  r->n1 = n1;
  r->n2 = n2;
  r->n3 = n3;
  r->n4 = n4;
  r->n5 = n5;
  r->n6 = n6;
  r->n7 = n7;
  *sr = vss4_mod_flags(&status);
}
enum { WORD_MASK = 0xffffff, WINDOW = 0x7fff };

/* A2:A1:A0 is 56 bits; masking in unsigned arithmetic keeps the left shifts and
 * the wrap defined in C17. */

/* A 24-bit register or memory word enters the accumulator at A1. */
static inline int64_t vss4_extend(int32_t word) {
  return (int64_t)r4k_s24((uint32_t)word) * R4K_ACC_STEP;
}

static inline int64_t vss4_rin_mac_neg(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_acc56(accumulator - r4k_mpy(s1, s2));
}

/* MACR rounds at bit 23 and clears A0. */
static inline int64_t vss4_rin_macr(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_round_acc(r4k_mac(accumulator, s1, s2));
}

static inline int64_t vss4_rin_macr_neg(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_round_acc(vss4_rin_mac_neg(accumulator, s1, s2));
}

static inline uint32_t vss4_advance(uint32_t address, int32_t delta, uint32_t mask) {
  if (mask == WORD_MASK) {
    return (address + (uint32_t)delta) & WORD_MASK;
  }
  return r4k_modulo_step(address, delta, mask);
}

static inline uint32_t vss4_rin_step(uint32_t address, int32_t delta) {
  return vss4_advance(address, delta, WINDOW);
}

static inline int32_t vss4_x_word(r4k_vss4_bank x, uint32_t address) {
  return r4k_s24((uint32_t)r4k_vss4_load(x, address));
}

static inline int32_t vss4_y_word(r4k_vss4_bank y, uint32_t address) {
  return r4k_s24((uint32_t)r4k_vss4_load(y, address));
}

static inline int32_t vss4_x_pass(r4k_vss4_bank x, uint32_t *cursor, int32_t delta, uint32_t mask) {
  const int32_t word = vss4_x_word(x, *cursor);
  *cursor = vss4_advance(*cursor, delta, mask);
  return word;
}

static inline int32_t vss4_y_pass(r4k_vss4_bank y, uint32_t *cursor, int32_t delta, uint32_t mask) {
  const int32_t word = vss4_y_word(y, *cursor);
  *cursor = vss4_advance(*cursor, delta, mask);
  return word;
}

/* A0 carries the low 24 bits of A through the double precision vss4_ladder. */
static inline int32_t vss4_a0(int64_t accumulator) {
  return (int32_t)((uint32_t)accumulator & WORD_MASK);
}

static inline int64_t vss4_with_a0(int64_t accumulator, int32_t word) {
  return r4k_acc56(
      (int64_t)(((uint64_t)accumulator & ~(uint64_t)WORD_MASK) | ((uint32_t)word & WORD_MASK)));
}

/* move l:(ea),B takes B1 from X and B0 from Y; B2 follows B1's sign. */
static inline int64_t vss4_long_word(r4k_vss4_bank x, r4k_vss4_bank y, uint32_t address) {
  return r4k_acc56(vss4_extend(vss4_x_word(x, address)) |
                   (int64_t)((uint32_t)vss4_y_word(y, address) & WORD_MASK));
}

static inline void vss4_store_long(r4k_vss4_bank x, r4k_vss4_bank y, uint32_t address,
                                   int64_t value) {
  r4k_vss4_store(x, address, r4k_s24((uint32_t)((uint64_t)value >> 24)));
  r4k_vss4_store(y, address, r4k_s24((uint32_t)value));
}

/* P:0x5D8..0x60F, P:0x61B..0x652 and P:0x6A7..0x6DE are the same four steps of
 * the decimation vss4_ladder. The unrolled program fetches y0 on the clearing clr of
 * the second and fourth vss4_rin_step and on the trailing mpy of the first, third and
 * fourth, so the coefficient stream keeps its order. */
static void vss4_ladder(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int64_t a = r->a;
  int64_t b = r->b;
  int32_t x0 = r->x0;
  int32_t x1 = r->x1;
  int32_t y0 = r->y0;
  int32_t y1 = r->y1;
  static const struct {
    bool clr_reads_y0;
    bool mpy_reads_y0;
  } k_order[4] = {{true, true}, {false, false}, {true, true}, {false, true}};

  for (unsigned slot = 0; slot < 4; ++slot) {
    a = 0;
    x0 = r4k_store24(b);
    if (k_order[slot].clr_reads_y0) {
      y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    }
    a = vss4_with_a0(a, vss4_x_word(x, r->r5));
    a = r4k_mac(a, y0, x0);
    x1 = vss4_x_pass(x, &r->r1, 1, WINDOW);
    y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    a = r4k_mac(a, x1, y0);
    x1 = vss4_x_pass(x, &r->r1, -1, WINDOW);
    y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    a = r4k_mac(a, x1, y0);
    r4k_vss4_store(x, r->r1, x1);
    r->r1 = vss4_rin_step(r->r1, 1);
    r4k_vss4_store(x, r->r1, x0);
    r->r1 = vss4_rin_step(r->r1, 1);
    x1 = vss4_x_pass(x, &r->r1, 1, WINDOW);
    y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    a = r4k_mac(a, x1, y0);
    x1 = vss4_x_pass(x, &r->r1, -1, WINDOW);
    y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    a = r4k_mac(a, x1, y0);
    r4k_vss4_store(x, r->r1, x1);
    r->r1 = vss4_rin_step(r->r1, 1);
    a = r4k_mac(a, x1, y0);
    x1 = r4k_store24(a);
    y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    b = r4k_mpy(x1, y0);
    r4k_vss4_store(x, r->r1, r4k_store24(a));
    r->r1 = vss4_rin_step(r->r1, 1);
    if (k_order[slot].mpy_reads_y0) {
      y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    }
    b = r4k_acc56((int64_t)((uint64_t)b << 4));
    r4k_vss4_store(x, r->r5, r4k_s24((uint32_t)vss4_a0(a)));
    r->r5 = vss4_rin_step(r->r5, 1);
  }

  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

/* P:0x610..0x613, P:0x6DF..0x6E2 and the shorter P:0x653..0x656: the block's
 * output tap. Only the second copy runs without the y:(r7)+,n2 fetch. */
static void vss4_ladder_tap(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                            bool reads_n2) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int32_t x1 = vss4_x_word(x, r->r1);
  int32_t y0 = r->y0;
  const int32_t y1 = r4k_store24(r->b);
  int64_t a = r4k_mpy(y1, y0);
  r4k_vss4_store(x, r->r1, r4k_store24(r->b));
  r->r1 = vss4_rin_step(r->r1, 1);
  y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  a = r4k_mac(a, x1, y0);
  x1 = vss4_x_word(x, r->r1);
  y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->a = vss4_rin_macr_neg(a, x1, y0);
  if (reads_n2) {
    r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
  }
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

void r4k_vss4_reflection_input(r4k_vss4_core_state *state, r4k_vss4_image image,
                               r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const bool dual = image == R4K_VSS4_DOUBLE;

  /* P:0x5B9..0x5C6 / P:0x68B..0x698: the descriptor. X:0x5E..X:0x63 hold the
   * lattice pointer, the Y pointer, the two masks, the arena cursor and n0. */
  r->r6 = 0x005e;
  r->r7 = 0x01db;
  r->r1 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r4 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->n2 = vss4_y_pass(y, &r->r7, 1, WORD_MASK);
  const uint32_t m0 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK) & WORD_MASK;
  uint32_t m2 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK) & WORD_MASK;
  r->r2 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->n0 = vss4_x_word(x, r->r6);
  r->r6 = vss4_advance(r->r6, -1, WORD_MASK);

  /* P:0x5C7..0x5CD / P:0x699..0x69D: the first lattice pair. The half rate
   * image primes A alone and leaves B to the vss4_ladder. */
  r->x0 = vss4_x_pass(x, &r->r1, 1, WINDOW);
  r->y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->a = r4k_mpy(r->y0, r->x0);
  if (!dual) {
    r->x1 = vss4_x_pass(x, &r->r1, 1, WINDOW);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  }
  r->r2 = vss4_advance(r->r2, -1, m2);
  r4k_vss4_store(x, r->r6, (int32_t)r->r2);
  r->r6 = vss4_advance(r->r6, 1, WORD_MASK);
  if (!dual) {
    r->b = r4k_mpy(r->y1, r->x1);
    r->y0 = vss4_y_pass(y, &r->r6, 1, WORD_MASK);
    r4k_vss4_store(x, r->r2, r4k_store24(r->a));
    r4k_vss4_store(y, r->r2, r4k_store24(r->b));
  } else {
    r4k_vss4_store(x, r->r2, r4k_store24(r->a));
    r->y0 = vss4_y_pass(y, &r->r6, 1, WORD_MASK);
  }
  r->r2 = vss4_advance(r->r2, r->n2, m2);

  /* P:0x5CE..0x5D7 / P:0x69E..0x6A6: the four lane pointers and the long word
   * pair the vss4_ladder's input tap reads back. */
  r->r4 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  if (!dual) {
    r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
  }
  r->r3 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r1 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r5 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->x0 = vss4_x_word(x, r->r2);
  r->r2 = vss4_advance(r->r2, r->n2, m2);
  r->y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->b = vss4_long_word(x, y, r->r1);
  r->b = r4k_mac(r->b, r->y0, r->x0);
  r->x1 = vss4_x_word(x, r->r1);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->b = r4k_mac(r->b, r->y1, r->x1);
  r->y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  {
    const int64_t held = r->b;
    r->b = r4k_mac(r->b, r->y0, r->x0);
    vss4_store_long(x, y, r->r1, held);
  }
  r->r1 = vss4_rin_step(r->r1, 1);

  /* shortcut: the vss4_ladder walks m1 = m7 = m0 = 0x7FFF, the window every captured
   * descriptor deposits; vss4_rin_step() bakes that mask in. Revisit if a layout stores a
   * narrower window at X:0x60. */
  vss4_ladder(state, r);
  vss4_ladder_tap(state, r, true);
  if (!dual) {
    r4k_vss4_store(x, r->r1, r4k_store24(r->a));
    r->r1 = vss4_rin_step(r->r1, 1);
    r4k_vss4_store(x, r->r3, r4k_store24(r->a));
    r->r3 = vss4_rin_step(r->r3, 1);
    r->y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    r->b = vss4_long_word(x, y, r->r1);
    r->x0 = vss4_y_word(y, r->r2);
    r->b = r4k_mac(r->b, r->y0, r->x0);
    r->x1 = vss4_x_word(x, r->r1);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    r->b = r4k_mac(r->b, r->y1, r->x1);
    r->y0 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    {
      const int64_t held = r->b;
      r->b = r4k_mac(r->b, r->y0, r->x0);
      vss4_store_long(x, y, r->r1, held);
    }
    r->r1 = vss4_rin_step(r->r1, 1);
    vss4_ladder(state, r);
    vss4_ladder_tap(state, r, false);
  }

  /* P:0x657..0x6A8 / P:0x6E3..0x71A: the reflection array builder, three stages
   * at the half rate and six at the full rate, then the pointer hand over. */
  r->r0 = (uint32_t)vss4_x_word(x, r->r6);
  r4k_vss4_store(x, r->r1, r4k_store24(r->a));
  r->r1 = vss4_rin_step(r->r1, 1);
  r4k_vss4_store(x, r->r3, r4k_store24(r->a));
  r->r3 = vss4_rin_step(r->r3, 1);
  m2 = 0x1fff;
  r->r0 = vss4_advance(r->r0, -1, m0);
  r4k_vss4_store(x, r->r6, (int32_t)r->r0);
  r->r6 = vss4_advance(r->r6, 1, WORD_MASK);
  r->r2 = (uint32_t)vss4_x_word(x, r->r6);
  r->r3 = r->r0;
  r->r2 = vss4_advance(r->r2, 1, m2);
  r4k_vss4_store(x, r->r6, (int32_t)r->r2);
  r->r6 = vss4_advance(r->r6, 1, WORD_MASK);
  r->b = vss4_extend(vss4_x_word(x, r->r5));

  /* P:0x663..0x66B */
  r->x0 = vss4_x_word(x, r->r2);
  r->r2 = vss4_advance(r->r2, r->n2, m2);
  r->y0 = vss4_y_word(y, r->r4);
  r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
  r->a = vss4_extend(r->x0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  {
    const int64_t held = r->b;
    r->b = vss4_rin_mac_neg(r->b, r->y0, r->x0);
    r->y0 = r4k_store24(held);
  }
  r->a = vss4_rin_macr(r->a, r->y1, r->y0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->b = vss4_rin_macr_neg(r->b, r->y1, r->y0);
  r4k_vss4_store(x, r->r0, r->y0);
  r4k_vss4_store(x, r->r2, r4k_store24(r->b));
  r->r2 = vss4_advance(r->r2, 1, m2);
  {
    const int64_t held = r->a;
    r->a = vss4_extend(vss4_x_pass(x, &r->r5, 1, WINDOW));
    r4k_vss4_store(y, r->r0, r4k_store24(held));
  }
  r->r0 = vss4_advance(r->r0, r->n0, m0);

  /* P:0x66C..0x672 */
  r->x0 = vss4_x_word(x, r->r2);
  r->r2 = vss4_advance(r->r2, r->n2, m2);
  r->y0 = vss4_y_word(y, r->r4);
  r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
  r->b = vss4_extend(r->x0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  {
    const int64_t held = r->a;
    r->a = vss4_rin_mac_neg(r->a, r->y0, r->x0);
    r->y0 = r4k_store24(held);
  }
  r->b = vss4_rin_macr(r->b, r->y1, r->y0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->a = vss4_rin_macr_neg(r->a, r->y1, r->y0);
  r4k_vss4_store(x, r->r2, r4k_store24(r->a));
  r->r2 = vss4_advance(r->r2, 1, m2);

  /* P:0x673..0x67A */
  r->x0 = vss4_x_word(x, r->r2);
  r->r2 = vss4_advance(r->r2, r->n2, m2);
  r->y0 = vss4_y_word(y, r->r4);
  r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
  r->a = vss4_extend(r->x0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  {
    const int64_t held = r->b;
    r->b = vss4_rin_mac_neg(r->b, r->y0, r->x0);
    r->y0 = r4k_store24(held);
  }
  r->a = vss4_rin_macr(r->a, r->y1, r->y0);
  r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
  r->b = vss4_rin_macr_neg(r->b, r->y1, r->y0);
  if (!dual) {
    r->y0 = vss4_y_word(y, r->r4);
  }
  r4k_vss4_store(x, r->r0, r4k_store24(r->a));
  r4k_vss4_store(x, r->r2, r4k_store24(r->b));
  r->r2 = vss4_advance(r->r2, 1, m2);

  if (!dual) {
    /* P:0x67B..0x683 */
    r->b = vss4_extend(vss4_x_pass(x, &r->r5, 1, WINDOW));
    r->x0 = vss4_x_word(x, r->r2);
    r->r2 = vss4_advance(r->r2, r->n2, m2);
    r->y0 = vss4_y_word(y, r->r4);
    r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
    r->a = vss4_extend(r->x0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    {
      const int64_t held = r->b;
      r->b = vss4_rin_mac_neg(r->b, r->y0, r->x0);
      r->y0 = r4k_store24(held);
    }
    r->a = vss4_rin_macr(r->a, r->y1, r->y0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    r->b = vss4_rin_macr_neg(r->b, r->y1, r->y0);
    r4k_vss4_store(y, r->r0, r->y0);
    r->r0 = vss4_advance(r->r0, r->n0, m0);
    r4k_vss4_store(x, r->r2, r4k_store24(r->b));
    r->r2 = vss4_advance(r->r2, 1, m2);

    /* P:0x684..0x68C */
    {
      const int64_t held = r->a;
      r->a = vss4_extend(r->y0);
      r->x1 = r4k_store24(held);
    }
    r->x0 = vss4_x_word(x, r->r2);
    r->r2 = vss4_advance(r->r2, r->n2, m2);
    r->y0 = vss4_y_word(y, r->r4);
    r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
    r->b = vss4_extend(r->x0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    {
      const int64_t held = r->a;
      r->a = vss4_rin_mac_neg(r->a, r->y0, r->x0);
      r->y0 = r4k_store24(held);
    }
    r->b = vss4_rin_macr(r->b, r->y1, r->y0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    r->a = vss4_rin_macr_neg(r->a, r->y1, r->y0);
    r4k_vss4_store(x, r->r0, r->x1);
    r4k_vss4_store(x, r->r2, r4k_store24(r->a));
    r->r2 = vss4_advance(r->r2, 1, m2);

    /* P:0x68D..0x694 */
    r->x0 = vss4_x_word(x, r->r2);
    r->r2 = vss4_advance(r->r2, r->n2, m2);
    r->y0 = vss4_y_word(y, r->r4);
    r->n2 = vss4_y_pass(y, &r->r7, 1, WINDOW);
    r->a = vss4_extend(r->x0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    {
      const int64_t held = r->b;
      r->b = vss4_rin_mac_neg(r->b, r->y0, r->x0);
      r->y0 = r4k_store24(held);
    }
    r->a = vss4_rin_macr(r->a, r->y1, r->y0);
    r->y1 = vss4_y_pass(y, &r->r4, 1, WINDOW);
    r->b = vss4_rin_macr_neg(r->b, r->y1, r->y0);
    r->y0 = vss4_y_word(y, r->r4);
    r4k_vss4_store(y, r->r0, r4k_store24(r->a));
    r->r0 = vss4_advance(r->r0, r->n0, m0);
    r4k_vss4_store(x, r->r2, r4k_store24(r->b));
  }

  /* P:0x695..0x6A8 / P:0x707..0x71A: the reflection array pointers. */
  r->r0 = r->r3;
  r->r2 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r4 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r5 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->n0 = vss4_y_pass(y, &r->r5, 1, WINDOW);
  r->n1 = vss4_y_pass(y, &r->r5, 1, WINDOW);
  r->n2 = vss4_y_pass(y, &r->r5, 1, WINDOW);
  r->r3 = (uint32_t)vss4_x_pass(x, &r->r6, 1, WORD_MASK);
  r->r7 = (uint32_t)vss4_y_pass(y, &r->r2, 1, m0);
  r->r1 = r->r0;
  r->r2 = r->r0;
  /* P:0x6A1 / P:0x713 is the one word the host patches, a jmp turned into a nop
   * so the three lane pointers fall through into the reflection array. */
  r->r0 = vss4_advance(r->r0, r->n0, m0);
  r->n0 = vss4_y_pass(y, &r->r5, 1, WINDOW);
  r->r1 = vss4_advance(r->r1, r->n1, m0);
  r->n1 = vss4_y_pass(y, &r->r5, 1, WINDOW);
  r->r2 = vss4_advance(r->r2, r->n2, m0);
  r->n2 = vss4_y_pass(y, &r->r5, 1, WINDOW);
}

static inline uint32_t vss4_refs_address(r4k_vss4_bank bank, uint32_t at) {
  return (uint32_t)r4k_vss4_load(bank, at) & 0xffffff;
}

/* One line's fetch: the delay word and its gain, then the line's position and
 * offset updates. */
static inline void vss4_refs_fetch(r4k_vss4_bank x, r4k_vss4_bank y, r4k_vss4_tank_registers *r,
                                   uint32_t *position, int32_t *offset, bool use_x, bool advance,
                                   bool reload) {
  if (use_x) {
    r->x0 = r4k_vss4_load(x, *position);
    r->y0 = r4k_vss4_load(y, r->r4++);
  } else {
    r->x0 = r4k_vss4_load(x, r->r4++);
    r->y0 = r4k_vss4_load(y, *position);
  }
  if (advance) {
    *position = r4k_vss4_var_step(*position, *offset);
  }
  if (reload) {
    *offset = r4k_vss4_load(y, r->r5++);
  }
}

/* A sum of products wraps to the accumulator's 56 bits once, where it is read:
 * the wrap of each addition only drops bits a later one drops anyway. */
static inline int64_t vss4_refs_wrap(uint64_t sum) { return r4k_acc56(r4k_signed64(sum)); }

/* What the reflection taps share: the gain and offset tables, which R4 and R5
 * walk one word a tap and the tap index therefore addresses, the output
 * pointer and the open sum. */
typedef struct {
  uint32_t gain, next;
  uint32_t r3;
  int32_t x0, y0;
  unsigned output;
  uint64_t sum;
} vss4_refs_walk;

/* Tap `i` on one of the three lines: its product joins the sum of the output
 * the tap belongs to, and a new output stores the one before it. */
static inline void vss4_refs_tap(r4k_vss4_bank x, r4k_vss4_bank y, vss4_refs_walk *walk,
                                 const r4k_vss4_reflection_tap *tap, unsigned i, uint32_t *position,
                                 int32_t *offset, bool advance, bool reload) {
  const uint32_t at = *position;
  if (tap[i].use_x) {
    walk->x0 = r4k_vss4_load_delay(x, at);
    walk->y0 = r4k_vss4_load(y, walk->gain + i);
  } else {
    walk->x0 = r4k_vss4_load(x, walk->gain + i);
    walk->y0 = r4k_vss4_load_delay(y, at);
  }
  if (advance) {
    *position = r4k_vss4_var_step(at, *offset);
  }
  if (reload) {
    *offset = r4k_vss4_load(y, walk->next + i);
  }
  for (const unsigned open = tap[i].output; walk->output < open; ++walk->output) {
    r4k_vss4_store(x, walk->r3++, r4k_store24(vss4_refs_wrap(walk->sum)));
    walk->sum = 0;
  }
  walk->sum += (uint64_t)r4k_mpy(walk->x0, walk->y0);
}

/* The scheduled taps, which the three lines take in turn. A line's last tap
 * leaves its position where it is, and its last two keep their offset. */
static void vss4_reflections(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                             const r4k_vss4_reflection_plan *plan, bool dual) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned count = plan->count;
  if (count < 6 || count > R4K_VSS4_TAPS) {
    return;
  }
  const r4k_vss4_reflection_tap *tap = plan->tap;
  vss4_refs_walk walk = {.gain = r->r4, .next = r->r5, .r3 = r->r3, .x0 = r->x0, .y0 = r->y0};
  uint32_t r0 = r->r0, r1 = r->r1, r2 = r->r2;
  int32_t n0 = r->n0, n1 = r->n1, n2 = r->n2;
  unsigned i = 0;
  for (; i + 3 <= count - 6; i += 3) {
    vss4_refs_tap(x, y, &walk, tap, i, &r0, &n0, true, true);
    vss4_refs_tap(x, y, &walk, tap, i + 1, &r1, &n1, true, true);
    vss4_refs_tap(x, y, &walk, tap, i + 2, &r2, &n2, true, true);
  }
  uint32_t position[3] = {r0, r1, r2};
  int32_t offset[3] = {n0, n1, n2};
  for (; i < count; ++i) {
    vss4_refs_tap(x, y, &walk, tap, i, &position[i % 3], &offset[i % 3], i < count - 3,
                  i < count - 6);
  }
  while (walk.output < 20) {
    r4k_vss4_store(x, walk.r3++, r4k_store24(vss4_refs_wrap(walk.sum)));
    walk.sum = 0;
    ++walk.output;
  }
  uint32_t r4 = walk.gain + count;
  if (dual) {
    walk.x0 = r4k_vss4_load(x, position[0]);
    position[0] = r4k_vss4_var_step(position[0], 1);
    walk.y0 = r4k_vss4_load(y, r4++);
  }
  r->a = vss4_refs_wrap(walk.sum);
  r->x0 = walk.x0;
  r->y0 = walk.y0;
  r->r0 = position[0];
  r->r1 = position[1];
  r->r2 = position[2];
  r->r3 = walk.r3;
  r->r4 = r4;
  r->r5 = walk.next + count - 6;
  r->n0 = offset[0];
  r->n1 = offset[1];
  r->n2 = offset[2];
}

/* One of the seventeen diffusion taps, which close a sum after the eighth and
 * the last. */
static inline void vss4_diffuse_tap(r4k_vss4_bank x, r4k_vss4_bank y, r4k_vss4_tank_registers *r,
                                    unsigned i, uint32_t *position, int32_t *offset) {
  if (i >= 17) {
    return;
  }
  vss4_refs_fetch(x, y, r, position, offset, true, true, true);
  r->a = r4k_mac(r->a, r->x0, r->y0);
  if (i == 7 || i == 16) {
    r4k_vss4_store(x, r->r3++, r4k_store24(r->a));
    r->a = 0;
  }
}

static void vss4_reflection_diffuse(r4k_vss4_core_state *state,
                                    r4k_vss4_tank_registers *restrict r) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r->b = 0;
  r->r2 = vss4_refs_address(x, r->r6++);
  r->r5 = vss4_refs_address(x, r->r6++);
  r->r4 = vss4_refs_address(x, r->r6++);
  r->r3 = vss4_refs_address(x, r->r6++);
  r->r7 = vss4_refs_address(y, r->r2++);
  r->r0 = vss4_refs_address(x, r->r6++);
  r->r1 = r->r0;
  r->r2 = r->r0;
  r->r0 = r4k_vss4_var_step(r->r0, r4k_vss4_load(y, r->r5));
  r->n0 = r4k_vss4_load(y, r->r5 + 3);
  r->r1 = r4k_vss4_var_step(r->r1, r4k_vss4_load(y, r->r5 + 1));
  r->n1 = r4k_vss4_load(y, r->r5 + 4);
  r->r2 = r4k_vss4_var_step(r->r2, r4k_vss4_load(y, r->r5 + 2));
  r->n2 = r4k_vss4_load(y, r->r5 + 5);
  r->r5 += 6;
  for (unsigned i = 0; i < 17; i += 3) {
    vss4_diffuse_tap(x, y, r, i, &r->r0, &r->n0);
    vss4_diffuse_tap(x, y, r, i + 1, &r->r1, &r->n1);
    vss4_diffuse_tap(x, y, r, i + 2, &r->r2, &r->n2);
  }
}

static inline int64_t vss4_correction(r4k_vss4_bank x, r4k_vss4_bank y, r4k_vss4_tank_registers *r,
                                      int32_t input) {
  const int32_t history = r4k_vss4_load(x, r->r2);
  const int64_t old = r4k_word_acc(history) + vss4_refs_address(y, r->r2);
  r->y0 = r4k_vss4_load(y, r->r4++);
  int64_t sum = r4k_mac(old, input, r->y0);
  r->y1 = r4k_vss4_load(y, r->r4++);
  r->x1 = history;
  sum = r4k_mac(sum, history, r->y1);
  if (sum == r4k_limit48(sum)) {
    r4k_vss4_store(x, r->r2, r4k_store24(sum));
    r4k_vss4_store(y, r->r2, r4k_s24((uint32_t)sum));
  } else {
    r4k_vss4_store(x, r->r2, r4k_store24(sum));
    r4k_vss4_store(y, r->r2, sum < 0 ? 0 : -1);
  }
  ++r->r2;
  return r4k_acc56(2 * r4k_acc56(sum + r4k_word_acc(input)));
}

static void vss4_reflection_output(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                                   bool dual) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r->r6 = 0x7c;
  r->r5 = vss4_refs_address(x, r->r6++);
  r->r0 = vss4_refs_address(x, r->r6++);
  int64_t a, b;
  if (dual) {
    r->r6 += 2;
    r->r4 = 0x207;
    a = r4k_mpy(-r4k_vss4_load(y, r->r5++),
                r4k_store24(2 * r4k_word_acc(r4k_vss4_load(x, r->r0++))));
    b = r4k_mpy(-r4k_vss4_load(y, r->r5++),
                r4k_store24(2 * r4k_word_acc(r4k_vss4_load(x, r->r0++))));
  } else {
    r->r3 = vss4_refs_address(x, r->r6++);
    r->r4 = vss4_refs_address(x, r->r6++);
    a = r4k_mpy(-r4k_vss4_load(y, r->r5++), r4k_vss4_load(x, r->r0++));
    const int32_t c = r4k_vss4_load(x, r->r3);
    const int32_t d = r4k_vss4_load(x, r->r3 + 1);
    a = r4k_mac(a, -c, r4k_vss4_load(y, r->r4++));
    a = r4k_vss4_var_macr(a, -d, r4k_vss4_load(y, r->r4++));
    b = r4k_mpy(-r4k_vss4_load(y, r->r5++), r4k_vss4_load(x, r->r0++));
    b = r4k_mac(b, -c, r4k_vss4_load(y, r->r4++));
    b = r4k_vss4_var_macr(b, -d, r4k_vss4_load(y, r->r4++));
    a = r4k_acc56(2 * a);
    b = r4k_acc56(2 * b);
    r->r3 += 2;
  }
  r->r2 = vss4_refs_address(x, r->r6++);
  const int32_t left = r4k_store24(r4k_acc56(a + r4k_word_acc(r4k_vss4_load(x, r->r0++))));
  const int32_t right = r4k_store24(r4k_acc56(b + r4k_word_acc(r4k_vss4_load(x, r->r0++))));
  r->a = vss4_correction(x, y, r, left);
  r->b = vss4_correction(x, y, r, right);
  r->x0 = right;
}

void r4k_vss4_decimate(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  const uint32_t pos = (uint32_t)state->x.input_cursor;
  int32_t direct[2];
  accumulator->a = r4k_vss4_fir_down(state, 0, pos, 0x24a, direct);
  r4k_vss4_store(x, 0x10, direct[0]);
  r4k_vss4_store(x, 0x12, direct[1]);
  accumulator->b = r4k_vss4_fir_down(state, 1, pos, 0x24a, direct);
  r4k_vss4_store(x, 0x11, direct[0]);
  r4k_vss4_store(x, 0x13, direct[1]);
  state->x.input_cursor = (int32_t)((pos & ~63u) | ((pos + 16) & 63));
}

void r4k_vss4_interpolate(r4k_vss4_core_state *state, const r4k_vss4_accumulator *accumulator,
                          int32_t result[2][2]) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  for (unsigned channel = 0; channel < 2; ++channel) {
    int64_t phases[2];
    r4k_vss4_fir_up(state, channel, channel == 0 ? accumulator->a : accumulator->b, 0x3c8, phases);
    for (unsigned phase = 0; phase < 2; ++phase) {
      const unsigned dry = 0x10 + 2 * phase;
      const unsigned gain = 0x203 + 2 * channel;
      const int64_t sum = phases[phase] -
                          2 * (int64_t)r4k_vss4_load(x, dry) * r4k_vss4_load(y, gain) -
                          2 * (int64_t)r4k_vss4_load(x, dry + 1) * r4k_vss4_load(y, gain + 1);
      result[channel][phase] = r4k_store24(2 * r4k_round_acc(sum));
    }
  }
}

/* P:0x0331..0x0B8B: the VSS-4 tank's own call sequence, vss4_prelude to reflection
 * output. The double image runs it on the even frame of each pair. */
static void vss4_tank_call(r4k_vss4_core_state *state, const r4k_vss4_reflection_plan *plan,
                           r4k_vss4_accumulator *accumulator) {
  const r4k_vss4_image image = state->image;
  const bool dual = image == R4K_VSS4_DOUBLE;
  r4k_vss4_tank_registers regs = {.a = accumulator->a, .b = accumulator->b};
  uint32_t status = 0xc00000;
  vss4_prelude(state, &regs, image);
  for (unsigned tap = 0; tap < 3; ++tap) {
    r4k_vss4_tank_block(state, &regs);
  }
  r4k_vss4_tank_bridge(state, &regs, 0xa, dual);
  for (unsigned tap = 0; tap < 3; ++tap) {
    r4k_vss4_tank_block(state, &regs);
  }
  vss4_tank_variant(state, &regs, dual);
  r4k_vss4_modulation(state, &regs, &status, image);
  r4k_vss4_reflection_input(state, image, &regs);
  vss4_reflections(state, &regs, plan, dual);
  vss4_reflection_diffuse(state, &regs);
  vss4_reflection_output(state, &regs, dual);
  accumulator->a = regs.a;
  accumulator->b = regs.b;
}

/* The interrupt's tank call: at the double rates a decimator halves the pair,
 * one tank call gives the wet frame, and the interpolator hands the two
 * half-rate frames back. */
void r4k_vss4_tank_process(const void *context, r4k_vss4_core_state *state,
                           r4k_vss4_accumulator *accumulator, unsigned frame) {
  static const r4k_vss4_reflection_plan empty;
  const r4k_vss4_state *effect = context;
  const r4k_vss4_reflection_plan *plan = effect != NULL ? &effect->applied.reflections : &empty;
  if (state->image == R4K_VSS4_DOUBLE) {
    const unsigned phase = frame & 1;
    if (phase == 0) {
      r4k_vss4_decimate(state, accumulator);
      vss4_tank_call(state, plan, accumulator);
      r4k_vss4_interpolate(state, accumulator, state->interpolated);
    }
    accumulator->a = (int64_t)state->interpolated[0][phase] * R4K_ACC_STEP;
    accumulator->b = (int64_t)state->interpolated[1][phase] * R4K_ACC_STEP;
    return;
  }
  vss4_tank_call(state, plan, accumulator);
}

/* The blocks of silence between the load and the first audio block. */
static void vss4_wet_settle(r4k_vss4_state *state, unsigned blocks) {
  const int32_t silence[2 * R4K_VSS4_FRAMES] = {0};
  int32_t aperture[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
  for (unsigned block = 0; block < blocks; ++block) {
    r4k_vss4_accumulator accumulator = {0};
    r4k_vss4_wet_process(&state->core, state->core.image, r4k_vss4_tank_process, state, silence,
                         aperture, &accumulator);
  }
}

/* One eight-frame chunk: the aperture returns the chunk before it while this
 * one collects, then the fresh block renders. A changed config is staged on the
 * boundary and leaves the delay memory and every filter state in place. */
static bool vss4_same_config(const r4k_vss4_config *a, const r4k_vss4_config *b) {
  return a->sample_rate == b->sample_rate && a->location == b->location &&
         a->df_size == b->df_size && a->reflections.count == b->reflections.count &&
         a->reflections.count <= R4K_VSS4_TAPS &&
         memcmp(a->reflections.tap, b->reflections.tap,
                a->reflections.count * sizeof a->reflections.tap[0]) == 0 &&
         memcmp(a->coef, b->coef, sizeof a->coef) == 0 &&
         memcmp(a->short_stage, b->short_stage, sizeof a->short_stage) == 0 &&
         memcmp(a->trim_stage, b->trim_stage, sizeof a->trim_stage) == 0 && a->dry == b->dry &&
         memcmp(a->dry_pan, b->dry_pan, sizeof a->dry_pan) == 0;
}

static void vss4_load_begin(r4k_vss4_state *state, const r4k_vss4_config *config);
static bool vss4_load_step(r4k_vss4_state *state);

static void vss4_frame(r4k_vss4_state *state, const r4k_vss4_config *config,
                       const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (!r4k_chunk_frame(&state->core.chunk, in, out)) {
    return;
  }
  /* A load keeps handing over one staged block per aperture. A config from
   * another rate cannot be staged: the image's layout follows the rate
   * state_init booted, and the block renders with the applied config. */
  if (state->load_step != R4K_VSS4_LOAD_IDLE) {
    (void)vss4_load_step(state);
  } else if (config != NULL && config->sample_rate == state->applied.sample_rate &&
             !vss4_same_config(&state->applied, config)) {
    vss4_load_begin(state, config);
    (void)vss4_load_step(state);
  }
  r4k_vss4_core_render(&state->core, state->core.image, r4k_vss4_tank_process, state,
                       state->core.chunk.in, state->core.chunk.out);
}

/* The diffusion slots the modulation edit writes with the scheduler job. */
enum { R4K_VSS4_SCHEDULER_SLOTS = 2 };

/* The X:0x11E block: write the staged words, point X:0x0004 at the run and set
 * X:0x0005. The image copies the run into Y at its next group boundary, so a
 * live edit leaves the handshake for the tank to take; a load that hands over
 * several blocks in one aperture copies each before the next overwrites it. */
static void vss4_stage_block(r4k_vss4_state *state, uint32_t x04, const int32_t *words,
                             unsigned count, bool defer) {
  r4k_vss4_core_state *core = &state->core;
  core->x.staging[0] = words[0];
  core->x.staging[1] = (int32_t)count;
  for (unsigned i = 1; i < count; ++i) {
    core->x.staging[1 + i] = words[i];
  }
  core->x.stage_destination = (int32_t)x04;
  core->x.stage_handshake = R4K_VSS4_STAGE_TAG;
  if (!defer) {
    r4k_vss4_core_commit(core);
  }
}

/* The load stages whole groups: a knob that moves one word of a group writes
 * every other word of it too. A word-level difference is not the same thing,
 * because the tank writes back into some groups it also reads (the diffusion
 * slots, the ring lines), so an edit that moves anything past the level block
 * has to return those groups to the config as well. */
static bool vss4_group_changed(const r4k_vss4_coef_span *span, const int32_t *coef,
                               const int32_t *previous, r4k_vss4_image image) {
  const unsigned words = span->words[image];
  for (unsigned lane = 0; words != 0 && lane < span->lanes; ++lane) {
    for (unsigned word = 0; word < words; ++word) {
      const unsigned at = span->index + lane * words + word;
      if (previous == NULL || previous[at] != coef[at]) {
        return true;
      }
    }
  }
  return false;
}

/* The corner and level triples differ per channel, and the load writes each
 * channel's after that channel's staged blocks. */
static bool vss4_group_is_channel_triple(unsigned index) {
  return index == R4K_VSS4_SHORT_CORNER || index == R4K_VSS4_SHORT_LEVEL;
}

/* The reflection scheduler's own tables: the ring's phase, delay and increment
 * groups and the copies the tank walks. One of them moving restages the whole
 * scheduler job, because the tank reads them as a set. */
static bool vss4_group_is_scheduler(unsigned index) {
  return index == R4K_VSS4_REFLECT_PHASE || index == R4K_VSS4_REFLECT_DELAY ||
         index == R4K_VSS4_REFLECT_INCREMENT || index == R4K_VSS4_REFLECT_RING;
}

/* The groups the scheduler job writes beyond its own four tables. */
static bool vss4_group_in_scheduler_job(unsigned index) {
  return vss4_group_is_scheduler(index) || index == R4K_VSS4_MOD_LINE ||
         index == R4K_VSS4_MOD_MIRROR;
}

/* The diffusion job's groups, the Size knob's: the tank's lines and slots, the
 * filters and levels they carry, and the group flag that releases them. */
static bool vss4_group_in_diffusion_job(unsigned index) {
  return index == R4K_VSS4_MOD_FLAGS || index == R4K_VSS4_MOD_LEVEL ||
         index == R4K_VSS4_MOD_OFFSET || index == R4K_VSS4_MOD_RAMP ||
         index == R4K_VSS4_MOD_CURSOR || index == R4K_VSS4_MOD_LINE ||
         index == R4K_VSS4_MOD_MIRROR || index == R4K_VSS4_DIFFUSION ||
         index == R4K_VSS4_DIFFUSION_POLARITY || index == R4K_VSS4_LINE_FILTER ||
         index == R4K_VSS4_LINE_LEVEL || index == R4K_VSS4_GROUP_FLAG;
}

/* Stages every group `in_job` names, whole, from the config. */
static void vss4_stage_job(r4k_vss4_state *state, const r4k_vss4_config *next, r4k_vss4_image image,
                           bool (*in_job)(unsigned)) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    if (span->words[image] != 0 && in_job(span->index)) {
      r4k_vss4_core_stage(&state->core, next->coef, NULL, span, 1, image);
    }
  }
}

/* The words of one span whose index falls in [first, last). */
static bool vss4_span_in_range(const r4k_vss4_coef_span *span, unsigned first, unsigned last) {
  return span->index >= first && span->index < last;
}

static void vss4_stage_lane(r4k_vss4_state *state, const r4k_vss4_config *next,
                            r4k_vss4_image image, unsigned lane) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    if (words == 0 || !vss4_group_is_channel_triple(span->index) || lane >= span->lanes) {
      continue;
    }
    for (unsigned word = 0; word < words; ++word) {
      r4k_vss4_core_stage_state(&state->core, span->space,
                                span->address + lane * span->stride + word,
                                (uint32_t)next->coef[span->index + lane * words + word]);
    }
  }
}

/* The dry words sit outside the wet streams, so the load's mixer pass writes
 * them first rather than with the read-back groups. */
static void vss4_stage_dry(r4k_vss4_state *state, const r4k_vss4_config *next, bool first) {
  const bool dual = r4k_vss4_config_image(next->sample_rate) == R4K_VSS4_DOUBLE;
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(&state->core);
  /* A muted restage silences both mixer banks and writes the whole target bank
   * back at its end, dry gain included. */
  if (!first && state->load_mute) {
    return;
  }
  if (first || state->applied.dry != next->dry) {
    const unsigned mixer = dual ? 0x493 : 0x2d3;
    r4k_vss4_store(y, mixer, next->dry);
    r4k_vss4_store(y, mixer + 2, next->dry);
  }
  if (first || memcmp(state->applied.dry_pan, next->dry_pan, sizeof next->dry_pan) != 0) {
    const unsigned pan = dual ? 0x203 : 0x22b;
    for (unsigned output = 0; output < R4K_CHANNELS; ++output) {
      for (unsigned input = 0; input < R4K_CHANNELS; ++input) {
        r4k_vss4_store(y, pan + 2u * output + input, next->dry_pan[output][input]);
      }
    }
  }
}

/* A location move rebuilds the design, so its restage is a muted one: the load
 * drops both mixer banks to silence first and writes the target bank back at
 * its end, so the image's own ramp fades the wet pair in again. */
static void vss4_mute_mixer(r4k_vss4_state *state, const r4k_vss4_config *next) {
  const bool dual = r4k_vss4_config_image(next->sample_rate) == R4K_VSS4_DOUBLE;
  const unsigned mixer = dual ? 0x493 : 0x2d3;
  const unsigned live = mixer - 0x13;
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(&state->core);
  for (unsigned word = 0; word < 6; ++word) {
    r4k_vss4_store(y, live + word, 0);
    r4k_vss4_store(y, live + 0x10 + word, 0);
  }
  /* The pre-delay gain feeds the tank, so it is silenced with the mixer. */
  const uint32_t gain = dual ? 0x20du : 0x235u;
  r4k_vss4_store(y, gain, 0);
  if (!dual) {
    r4k_vss4_store(y, gain + 1, 0);
  }
}

static void vss4_restore_mixer(r4k_vss4_state *state, const r4k_vss4_config *next) {
  const bool dual = r4k_vss4_config_image(next->sample_rate) == R4K_VSS4_DOUBLE;
  const unsigned mixer = dual ? 0x493 : 0x2d3;
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(&state->core);
  for (unsigned word = 0; word < 6; ++word) {
    const int32_t value = word == 3 || word == 5 ? next->dry : state->mixer[word];
    r4k_vss4_store(y, mixer + 0x10 - 0x13 + word, value);
  }
  const uint32_t gain = dual ? 0x20du : 0x235u;
  r4k_vss4_store(y, gain, next->coef[R4K_VSS4_PREDELAY_GAIN]);
  if (!dual) {
    r4k_vss4_store(y, gain + 1, next->coef[R4K_VSS4_PREDELAY_GAIN + 1]);
  }
}

/* An early level or pre-delay edit also restarts the tank's short-filter clear job. */
static void vss4_stage_trigger(r4k_vss4_state *state, const r4k_vss4_config *next,
                               const int32_t *previous) {
  const bool dual = r4k_vss4_config_image(next->sample_rate) == R4K_VSS4_DOUBLE;
  const unsigned early_words = R4K_VSS4_MOD_INPUT - R4K_VSS4_LEVEL;
  const bool level_moved =
      previous != NULL && memcmp(previous + R4K_VSS4_LEVEL, next->coef + R4K_VSS4_LEVEL,
                                 early_words * sizeof *previous) != 0;
  if (!level_moved && !state->load_mute) {
    return;
  }
  const uint32_t flag = dual ? 0x18u : 0x10u;
  r4k_vss4_core_stage_state(&state->core, R4K_VSS4_X_SPACE, flag, 0x100u);
  r4k_vss4_core_stage_state(&state->core, R4K_VSS4_X_SPACE, flag + 1u, dual ? 0x3000u : 0x5000u);
  r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, 0x1dbu,
                            (uint32_t)next->coef[R4K_VSS4_PREDELAY]);
  if (!dual) {
    r4k_vss4_core_stage_state(&state->core, R4K_VSS4_Y_SPACE, 0x1dcu,
                              (uint32_t)next->coef[R4K_VSS4_PREDELAY + 1]);
  }
}

/* Stages the groups whose index falls in [first, last) and whose value moved.
 * The load writes a group whole, so a word the tank wrote back into also
 * returns to the config's value. */
static void vss4_stage_groups(r4k_vss4_state *state, const r4k_vss4_config *next,
                              const int32_t *previous, r4k_vss4_image image, unsigned first,
                              unsigned last, bool all) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    if (!vss4_span_in_range(span, first, last) || vss4_group_is_channel_triple(span->index)) {
      continue;
    }
    /* The diffuse field's window belongs to the modulation job alone, so a
     * rebuild for another reason returns it only when its own words moved. */
    if ((all && span->index != R4K_VSS4_WINDOW) ||
        vss4_group_changed(span, next->coef, previous, image)) {
      r4k_vss4_core_stage(&state->core, next->coef, NULL, span, 1, image);
    }
  }
}

/* The scheduler job: its four tables and the ring's line table with its
 * mirrors whole, each diffusion line's first two slot words (the rest of the
 * line belongs to the diffusion job), and the section table, schedule and
 * handshake the tank walks. */
static void vss4_stage_scheduler(r4k_vss4_state *state, const r4k_vss4_config *next,
                                 r4k_vss4_image image) {
  vss4_stage_job(state, next, image, vss4_group_in_scheduler_job);
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    if (span->index != R4K_VSS4_DIFFUSION || span->words[image] == 0) {
      continue;
    }
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      for (unsigned word = 0; word < R4K_VSS4_SCHEDULER_SLOTS; ++word) {
        r4k_vss4_core_stage_state(
            &state->core, span->space, span->address + lane * span->stride + word,
            (uint32_t)next->coef[span->index + lane * span->words[image] + word]);
      }
    }
  }
  r4k_vss4_scheduler_emit(r4k_vss4_core_stage_state, &state->core, next->sample_rate);
}

/* The channels whose staged blocks this load hands over: the corner and level
 * triples of a restaged channel follow its blocks. */
static uint8_t vss4_restaged_channels(const r4k_vss4_state *state) {
  uint8_t mask = 0;
  for (unsigned i = 0; i < state->load_count; ++i) {
    mask = (uint8_t)(mask | (1u << (state->load_stage[i] / R4K_VSS4_SHORT_ROUNDS)));
  }
  return mask;
}

/* Prepares one load: the staged blocks it has to hand over, one per aperture,
 * and the channels whose triples follow them. */
static void vss4_load_begin(r4k_vss4_state *state, const r4k_vss4_config *config) {
  const r4k_vss4_image image = r4k_vss4_config_image(config->sample_rate);
  const bool first = state->applied.sample_rate != config->sample_rate;
  const int32_t *previous = first ? NULL : state->applied.coef;
  const unsigned stages = r4k_vss4_short_stages(image);
  state->pending = *config;
  state->load_step = 0;
  state->load_count = 0;
  /* The load hands over a channel's early filter as a set: its four staged
   * blocks and its two triples follow each other, one aperture per block. */
  bool channel_moved[R4K_CHANNELS] = {false, false};
  for (unsigned stage = 0; stage < stages; ++stage) {
    channel_moved[stage / R4K_VSS4_SHORT_ROUNDS] |=
        first || memcmp(state->applied.short_stage[stage], config->short_stage[stage],
                        sizeof config->short_stage[stage]) != 0;
  }
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    for (unsigned lane = 0; words != 0 && lane < span->lanes && lane < R4K_CHANNELS; ++lane) {
      for (unsigned word = 0; vss4_group_is_channel_triple(span->index) && word < words; ++word) {
        const unsigned at = span->index + lane * words + word;
        channel_moved[lane] |= first || previous[at] != config->coef[at];
      }
    }
  }
  for (unsigned stage = 0; stage < stages; ++stage) {
    if (channel_moved[stage / R4K_VSS4_SHORT_ROUNDS]) {
      state->load_stage[state->load_count++] = (uint8_t)stage;
    }
  }
  /* A location move swaps the design whole: the load silences the mixer banks,
   * restages every group and leaves the image to fade the wet pair back in. */
  state->load_all = !first && state->applied.location != config->location;
  state->load_mute = state->load_all;
  /* A location move rebuilds the design, the scheduler job included, even
   * where the scheduler's own four tables happen to repeat. */
  state->load_scheduler = state->load_all;
  for (unsigned i = 0; !first && i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    state->load_scheduler |= vss4_group_is_scheduler(span->index) &&
                             vss4_group_changed(span, config->coef, previous, image);
  }
  state->load_diffusion = !first && state->applied.df_size != config->df_size;
  state->load_lane = state->load_count != 0 ? vss4_restaged_channels(state) : 0;
  for (unsigned channel = 0; first && channel < R4K_CHANNELS; ++channel) {
    state->load_lane |= (uint8_t)(1u << channel);
  }
}

/* One aperture of a load: the level groups and the first staged block, then one
 * block per aperture, then everything the tank reads back. True when the load
 * has delivered its last word. */
static bool vss4_load_step(r4k_vss4_state *state) {
  const r4k_vss4_config *next = &state->pending;
  const r4k_vss4_image image = r4k_vss4_config_image(next->sample_rate);
  const bool first = state->applied.sample_rate != next->sample_rate;
  const int32_t *previous = first ? NULL : state->applied.coef;
  if (state->load_step == 0) {
    vss4_stage_groups(state, next, previous, image, 0, R4K_VSS4_MOD_INPUT, state->load_all);
    vss4_stage_dry(state, next, first);
    if (state->load_mute) {
      vss4_mute_mixer(state, next);
    }
    vss4_stage_trigger(state, next, previous);
  } else if (state->load_step < state->load_count &&
             state->load_stage[state->load_step] == R4K_VSS4_SHORT_ROUNDS) {
    /* The first channel-1 block: channel 0's triples precede it in the load. */
    vss4_stage_lane(state, next, image, 0);
    state->load_lane = (uint8_t)(state->load_lane & ~1u);
  }
  if (state->load_step < state->load_count) {
    const unsigned stage = state->load_stage[state->load_step];
    vss4_stage_block(state, r4k_vss4_short_destination(image, stage), next->short_stage[stage],
                     R4K_VSS4_SHORT_WORDS, !first);
    ++state->load_step;
    return false;
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    if ((state->load_lane & (1u << channel)) != 0) {
      vss4_stage_lane(state, next, image, channel);
      state->load_lane = (uint8_t)(state->load_lane & ~(1u << channel));
    }
  }
  if (state->load_mute) {
    vss4_restore_mixer(state, next);
    vss4_stage_trigger(state, next, NULL);
    state->load_mute = false;
  }
  if (state->load_scheduler) {
    vss4_stage_scheduler(state, next, image);
    state->load_scheduler = false;
  }
  if (state->load_diffusion) {
    vss4_stage_job(state, next, image, vss4_group_in_diffusion_job);
    state->load_diffusion = false;
  }
  vss4_stage_groups(state, next, previous, image, R4K_VSS4_MOD_INPUT, R4K_VSS4_COEFS,
                    state->load_all);
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    if (first || memcmp(state->applied.trim_stage[channel], next->trim_stage[channel],
                        sizeof next->trim_stage[channel]) != 0) {
      vss4_stage_block(state, r4k_vss4_trim_destination(image, channel), next->trim_stage[channel],
                       R4K_VSS4_TRIM_WORDS, false);
    }
  }
  state->applied = *next;
  state->load_step = R4K_VSS4_LOAD_IDLE;
  return true;
}

void r4k_vss4_config_apply(r4k_vss4_state *state, const r4k_vss4_config *config) {
  if (state == NULL || config == NULL) {
    return;
  }
  vss4_load_begin(state, config);
  while (!vss4_load_step(state)) {
  }
}

void r4k_vss4_state_init(r4k_vss4_state *state, const r4k_vss4_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  memset(state, 0, sizeof *state);
  r4k_vss4_wet_init(&state->core, r4k_vss4_config_image(config->sample_rate));
  state->load_step = R4K_VSS4_LOAD_IDLE;
  r4k_vss4_state_boot(&state->core, config->sample_rate);
  /* The target mixer bank as boot leaves it: a muted restage restores this set
   * with the config's dry gain in the two gain words. */
  {
    const bool dual = r4k_vss4_config_image(config->sample_rate) == R4K_VSS4_DOUBLE;
    const unsigned target = (dual ? 0x493u : 0x2d3u) - 3u;
    const r4k_vss4_bank y = r4k_vss4_core_y_bank(&state->core);
    for (unsigned word = 0; word < 6; ++word) {
      state->mixer[word] = r4k_vss4_load(y, target + word);
    }
  }
  r4k_vss4_config_apply(state, config);
  vss4_wet_settle(state, SETTLE_BLOCKS);
  int32_t pending[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
  r4k_vss4_wet_pending(&state->core, state->core.image, pending);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    state->core.chunk.out[R4K_CHANNELS * frame] = pending[frame];
    state->core.chunk.out[R4K_CHANNELS * frame + 1] = pending[R4K_VSS4_FRAMES + frame];
  }
}

R4K_PROCESS_DEFINE(vss4, vss4_frame)
