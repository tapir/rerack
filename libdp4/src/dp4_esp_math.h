/* ESP arithmetic shared by the native kernels: the 24-bit words and CCR flags of
 * the ES5510 ALU and multiplier, the corrected skip condition, MEMSIZ delay and
 * table addressing, and the 16-bit left-justified RAM data interface.
 *
 * A word is the 24 bits of an ESP GPR, ALU result or X/Y/Z bus value, held here
 * in a uint32_t whose bits 31..24 are ignored and cleared by dp4_esp_word().
 * Words are two's complement: 0x800000 is full-scale negative and 0x7fffff
 * full-scale positive. dp4_esp_sext24() is the same bits as a signed integer,
 * the form the core uses for multiplication and shifts.
 *
 * CCR and CMR are their flag bits in a uint8_t, the form MAME's es5510 core
 * keeps internally; the ESP registers read them left-justified in bits 23..16 of
 * a word. LT is not stored by the hardware, it is V ^ N (datasheet §3.3.2), and
 * is part of the word because the core writes it back into CCR.
 *
 * ADD and SUB saturate the way the core does: the add sets V and
 * dp4_esp_saturate() then substitutes the rail that matches the sign of the
 * destination operand A and rewrites N and Z, leaving LT as the add computed it.
 * SUB is an add of the two's-complement negation, so its C is the "no borrow"
 * carry of that form (and is 0 for A - 0). The negation of MIN is MIN, so V
 * and LT for B = MIN come from the true difference instead: A - MIN overflows
 * exactly when A >= 0 (datasheet §3.3.1: a classical saturating subtraction).
 * ADDU and SUBU, whose flags CMP uses, are the same without saturation, and so
 * is DIFF, $7FFFFF - B. ABS negates by one's complement, so ABS(-1)
 * is 0 and ABS(MIN) is MAX. ASL shifts the sign-extended operand and saturates
 * on the shifted value; C is the bit shifted out of position 24-shift.
 *
 * The multiplier computes (C * D) << shift, shift being 1 or 2 from SIGREG bit
 * 22, and adds the accumulator when the MAC bit is set. The accumulator is 48
 * bits plus two guard bits and wraps past them (datasheet §3.4). A result
 * outside [-2^47, 2^47) raises the overflow flag while the sum stays in the
 * guard bits, so a later accumulation can settle back inside the 48 bits; MACH
 * reads the rail until then, otherwise bits 47..24. Preloading the accumulator through MACH/MACL is
 * not modelled: the dependency it creates is unresolved (datasheet §4.3.3 gives the one-step
 * preload, and the SD-1 symptom in MAME issue #16704 is not explained by it).
 *
 * A skippable instruction tests CCR & CMR with the NOT bit of CMR inverting
 * (datasheet §4.2.1). Where the flags come from is what matters: the test must
 * see the CCR that instruction N-1 wrote, for its ALU and for its multiplier
 * phase (§3.3.3, §4.3; MAME issue #16704), so the caller passes the previous
 * step's CCR and CMR.
 *
 * MEMSIZ is decoded as the datasheet defines it: a 1 bit for each unused low
 * address bit, so the count of low ones is the position of the address LSB
 * (section 3.5.2 gives $0000ff for 64K words). That count gives the mask of the
 * in-line address field, the per-pass DBASE step and the shift that turns a
 * masked address into a RAM word index; DP/4 program images write $0000ff.
 * Delay addressing is (DBASE + offset) modulo (DLENGTH + increment) before the
 * mask and shift, as MAME computes it; datasheet §3.5.4 subtracts DLENGTH once
 * instead, which differs once an offset reaches past the line a second time.
 * Table A/B addresses are (base + offset) masked and shifted with no length
 * comparison.
 *
 * DIL is a 16-bit RAM word left justified, so its low 8 bits read back as zero.
 * DOL keeps bits 23..8 and drops the 8 low bits toward negative infinity, not
 * toward zero: the rev 6 silicon read-back in MAME PR #15527 and PR #15537, not
 * the ESP2 magnitude truncation.
 *
 * Every function is pure: no allocation, no global state, no I/O.
 */
#ifndef DP4_ESP_MATH_H
#define DP4_ESP_MATH_H

#include <stdbool.h>
#include <stdint.h>

/* A 24-bit word and its two's-complement edges. */
#define DP4_ESP_WORD_MASK 0x00ffffffu
#define DP4_ESP_WORD_SIGN 0x00800000u
#define DP4_ESP_WORD_MIN 0x00800000u
#define DP4_ESP_WORD_MAX 0x007fffffu

/* CCR and CMR flag bits, N C V LT Z, and NOT which only CMR holds. */
#define DP4_ESP_CC_N 0x80u
#define DP4_ESP_CC_C 0x40u
#define DP4_ESP_CC_V 0x20u
#define DP4_ESP_CC_LT 0x10u
#define DP4_ESP_CC_Z 0x08u
#define DP4_ESP_CC_NOT 0x04u
#define DP4_ESP_CC_MASK (DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT | DP4_ESP_CC_Z)

/* SIGREG bit 22 selects the product shift: set is one, clear is two. */
#define DP4_ESP_SIGREG_SHIFT_ONE 0x00400000u

/* The 48-bit accumulator is 2^47 in magnitude, and MACH carries bits 47..24.
 * With the two guard bits the register is 50 bits wide. */
#define DP4_ESP_MAC_LIMIT (INT64_C(1) << 47)
#define DP4_ESP_MAC_BITS 50u
#define DP4_ESP_MAC_SHIFT 24u

static inline uint32_t dp4_esp_word(uint32_t value) { return value & DP4_ESP_WORD_MASK; }

static inline int16_t dp4_esp_sext16(uint32_t value) {
  uint32_t const word = value & 0xffffu;
  return word < 0x8000u ? (int16_t)word : (int16_t)((int32_t)word - 0x10000);
}

static inline int32_t dp4_esp_sext24(uint32_t value) {
  uint32_t const word = dp4_esp_word(value);
  return (word & DP4_ESP_WORD_SIGN) != 0u ? (int32_t)word - 0x1000000 : (int32_t)word;
}

/* `flag` is one of the CCR bits; every other bit of `ccr` is kept. */
static inline uint8_t dp4_esp_ccr_set(uint8_t ccr, unsigned flag, bool set) {
  return set ? (uint8_t)(ccr | flag) : (uint8_t)(ccr & ~flag);
}

typedef struct dp4_esp_result {
  uint32_t value; /* 24-bit word */
  uint8_t ccr;    /* CCR after the operation */
} dp4_esp_result;

/* Two's-complement negation of a 24-bit word, no flags. */
static inline uint32_t dp4_esp_negate(uint32_t value) {
  return dp4_esp_word((dp4_esp_word(value) ^ DP4_ESP_WORD_MASK) + 1u);
}

/* The core tests carry on the raw sum, including sign extension on register reads. */
static inline int32_t dp4_esp_add_raw(int32_t a, int32_t b, uint8_t *flags) {
  uint32_t const a_sign = (uint32_t)a & DP4_ESP_WORD_SIGN;
  uint32_t const b_sign = (uint32_t)b & DP4_ESP_WORD_SIGN;
  uint32_t const sum = (uint32_t)a + (uint32_t)b;
  uint32_t const sum_sign = sum & DP4_ESP_WORD_SIGN;
  bool const overflow = (a_sign == b_sign) && (a_sign != sum_sign);
  bool const negative = sum_sign != 0u;

  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_C, (sum & 0x01000000u) != 0u);
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_N, negative);
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_Z, dp4_esp_word(sum) == 0u);
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_V, overflow);
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_LT, overflow != negative);
  return (int32_t)dp4_esp_word(sum);
}

static inline int32_t dp4_esp_sub_raw(int32_t a, int32_t b, uint8_t *flags) {
  int32_t const sum = dp4_esp_add_raw(a, (int32_t)dp4_esp_negate((uint32_t)b), flags);
  if (dp4_esp_word((uint32_t)b) == DP4_ESP_WORD_MIN) {
    bool const overflow = ((uint32_t)a & DP4_ESP_WORD_SIGN) == 0u;
    *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_V, overflow);
    *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_LT,
                             overflow != (((uint32_t)sum & DP4_ESP_WORD_SIGN) != 0u));
  }
  return sum;
}

static inline dp4_esp_result dp4_esp_add(uint32_t a, uint32_t b, uint8_t ccr) {
  dp4_esp_result out;
  out.value = (uint32_t)dp4_esp_add_raw((int32_t)dp4_esp_word(a), (int32_t)dp4_esp_word(b), &ccr);
  out.ccr = ccr;
  return out;
}

static inline dp4_esp_result dp4_esp_sub(uint32_t a, uint32_t b, uint8_t ccr) {
  dp4_esp_result out;
  out.value = (uint32_t)dp4_esp_sub_raw((int32_t)dp4_esp_word(a), (int32_t)dp4_esp_word(b), &ccr);
  out.ccr = ccr;
  return out;
}

/* Saturation updates N and Z, but preserves the LT computed by the add. */
static inline int32_t dp4_esp_alu_saturate(int32_t value, uint8_t *flags, bool negative) {
  if ((*flags & DP4_ESP_CC_V) == 0u) {
    return value;
  }
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_N, negative);
  *flags = dp4_esp_ccr_set(*flags, DP4_ESP_CC_Z, false);
  return negative ? (int32_t)DP4_ESP_WORD_MIN : (int32_t)DP4_ESP_WORD_MAX;
}

static inline dp4_esp_result dp4_esp_saturate(dp4_esp_result result, uint32_t a) {
  result.value = (uint32_t)dp4_esp_alu_saturate((int32_t)result.value, &result.ccr,
                                                (a & DP4_ESP_WORD_SIGN) != 0u);
  return result;
}

static inline dp4_esp_result dp4_esp_add_sat(uint32_t a, uint32_t b, uint8_t ccr) {
  return dp4_esp_saturate(dp4_esp_add(a, b, ccr), a);
}

static inline dp4_esp_result dp4_esp_sub_sat(uint32_t a, uint32_t b, uint8_t ccr) {
  return dp4_esp_saturate(dp4_esp_sub(a, b, ccr), a);
}

/* ABS: C takes the sign of the operand, N is cleared, Z follows the one's
 * complement result; V and LT are kept. */
static inline dp4_esp_result dp4_esp_abs(uint32_t b, uint8_t ccr) {
  uint32_t const src = dp4_esp_word(b);
  bool const negative = (src & DP4_ESP_WORD_SIGN) != 0u;
  dp4_esp_result out;

  out.value = negative ? (src ^ DP4_ESP_WORD_MASK) : src;
  out.ccr = dp4_esp_ccr_set(ccr, DP4_ESP_CC_N, false);
  out.ccr = dp4_esp_ccr_set(out.ccr, DP4_ESP_CC_C, negative);
  out.ccr = dp4_esp_ccr_set(out.ccr, DP4_ESP_CC_Z, out.value == 0u);
  return out;
}

/* ASL2/ASL8: `shift` is 2 or 8, so the carry is bit 24-shift. C, V, N and Z are
 * written; LT is kept. */
static inline dp4_esp_result dp4_esp_asl(uint32_t b, unsigned shift, uint8_t ccr) {
  uint32_t const src = dp4_esp_word(b);
  /* Signed left shift is undefined for negative operands, so scale instead. */
  int64_t const exact = (int64_t)dp4_esp_sext24(src) * (INT64_C(1) << shift);
  bool const carry = ((src >> (24u - shift)) & 1u) != 0u;
  bool const overflow = exact > (int64_t)DP4_ESP_WORD_MAX || exact < -(int64_t)DP4_ESP_WORD_MIN;
  dp4_esp_result out;

  out.value =
      overflow ? (exact < 0 ? DP4_ESP_WORD_MIN : DP4_ESP_WORD_MAX) : dp4_esp_word((uint32_t)exact);
  out.ccr = dp4_esp_ccr_set(ccr, DP4_ESP_CC_C, carry);
  out.ccr = dp4_esp_ccr_set(out.ccr, DP4_ESP_CC_V, overflow);
  out.ccr = dp4_esp_ccr_set(out.ccr, DP4_ESP_CC_N, (out.value & DP4_ESP_WORD_SIGN) != 0u);
  out.ccr = dp4_esp_ccr_set(out.ccr, DP4_ESP_CC_Z, out.value == 0u);
  return out;
}

/* SIGREG bit 22 to the product shift, 1 or 2. */
static inline unsigned dp4_esp_mac_shift(uint32_t sigreg) {
  return (sigreg & DP4_ESP_SIGREG_SHIFT_ONE) != 0u ? 1u : 2u;
}

/* The accumulator and its overflow flag; the rest state is {0, 0}. */
typedef struct dp4_esp_mac {
  int64_t acc;     /* 50-bit two's complement, sign-extended, past 48 bits while overflowed */
  uint8_t overflow;
} dp4_esp_mac;

/* One multiplier cycle: C and D are 24-bit operands, `shift` is 1 or 2 and
 * `accumulate` is the MAC bit. */
static inline dp4_esp_mac dp4_esp_mac_step(dp4_esp_mac mac, uint32_t c, uint32_t d, unsigned shift,
                                           bool accumulate) {
  int64_t const factor = INT64_C(1) << shift;
  int64_t const product = (int64_t)dp4_esp_sext24(c) * (int64_t)dp4_esp_sext24(d) * factor;
  uint64_t const half = UINT64_C(1) << (DP4_ESP_MAC_BITS - 1u);
  uint64_t const raw = (uint64_t)(accumulate ? mac.acc + product : product);
  /* Wrap to the 50-bit register through unsigned arithmetic. */
  int64_t const sum = (int64_t)((raw + half) & ((half << 1) - 1u)) - (int64_t)half;
  int const overflow = sum < -DP4_ESP_MAC_LIMIT || sum >= DP4_ESP_MAC_LIMIT;
  dp4_esp_mac out;

  out.acc = sum;
  out.overflow = (uint8_t)overflow;
  return out;
}

/* MACH as an ALU operand: bits 47..24, or the rail of the accumulator's sign
 * while it is overflowed. */
static inline uint32_t dp4_esp_mach(dp4_esp_mac mac) {
  if (mac.overflow != 0u) {
    return mac.acc < 0 ? DP4_ESP_WORD_MIN : DP4_ESP_WORD_MAX;
  }
  return (uint32_t)((uint64_t)mac.acc >> DP4_ESP_MAC_SHIFT) & DP4_ESP_WORD_MASK;
}

/* The skip condition of a skippable instruction (datasheet §4.2.1), given the
 * CCR and CMR it must see. */
static inline bool dp4_esp_skips(uint8_t ccr, uint8_t cmr) {
  bool const satisfied = (ccr & cmr & DP4_ESP_CC_MASK) != 0u;
  return (cmr & DP4_ESP_CC_NOT) != 0u ? !satisfied : satisfied;
}

/* MEMSIZ decoded into the delay address field mask, the DBASE step per program
 * pass, and the shift to a RAM word index. Come from the decode: a non-zero
 * increment is what makes the delay modulo defined. */
typedef struct dp4_esp_memsiz {
  uint32_t mask;      /* bits of the 24-bit address that stay in the line */
  uint32_t increment; /* one RAM location, left justified */
  unsigned shift;     /* address LSB position */
} dp4_esp_memsiz;

static inline dp4_esp_memsiz dp4_esp_memsiz_decode(uint32_t value) {
  uint32_t const word = dp4_esp_word(value);
  dp4_esp_memsiz out;

  out.shift = 0;
  while (((word >> out.shift) & 1u) != 0u) {
    out.shift++;
  }
  out.increment = 1u << out.shift;
  out.mask = DP4_ESP_WORD_MASK & ~(out.increment - 1u);
  return out;
}

/* Delay line address for one RAM cycle: DBASE + offset modulo DLENGTH + 1, all
 * on the address field. Bits below the MEMSIZ LSB (a tap's interpolation
 * fraction, the OS's fill ones) neither carry in nor shorten the line. */
static inline uint32_t dp4_esp_delay_address(uint32_t dbase, uint32_t offset, uint32_t dlength,
                                             dp4_esp_memsiz memsiz) {
  uint32_t const ring = (dp4_esp_word(dlength) >> memsiz.shift) + 1u;
  uint32_t const sum =
      (dp4_esp_word(dbase) >> memsiz.shift) + (dp4_esp_word(offset) >> memsiz.shift);
  return sum % ring;
}

/* Table A or B address for one RAM cycle, on the address field like the delay
 * form; the base is not length-limited, only the sum wraps. */
static inline uint32_t dp4_esp_table_address(uint32_t base, uint32_t offset,
                                             dp4_esp_memsiz memsiz) {
  uint32_t const sum =
      (dp4_esp_word(base) >> memsiz.shift) + (dp4_esp_word(offset) >> memsiz.shift);
  return sum & (DP4_ESP_WORD_MASK >> memsiz.shift);
}

/* DBASE after an END cycle: one RAM location down, reloaded from DLENGTH when it
 * passes zero. */
static inline uint32_t dp4_esp_dbase_step(uint32_t dbase, uint32_t dlength, dp4_esp_memsiz memsiz) {
  uint32_t const current = dp4_esp_word(dbase);
  if (current < memsiz.increment) {
    return dp4_esp_word(dlength);
  }
  return current - memsiz.increment;
}

/* A 16-bit RAM word as the DIL data-path word: left justified. */
static inline uint32_t dp4_esp_dil(uint16_t word) { return (uint32_t)word << 8; }

/* The 16-bit word a DOL store writes, truncating toward negative infinity. */
static inline uint16_t dp4_esp_dol(uint32_t value) {
  uint32_t const word = dp4_esp_word(value);
  /* Sign-extend the top byte so the logical shift is the arithmetic one. */
  uint32_t const extended = (word & DP4_ESP_WORD_SIGN) != 0u ? (word | 0xff000000u) : word;
  return (uint16_t)(extended >> 8);
}

#endif /* DP4_ESP_MATH_H */
