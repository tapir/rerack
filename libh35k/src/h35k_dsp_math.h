/* Fixed-point 16-bit Q15 and 32-bit accumulator arithmetic primitives shared
 * by the effects. Every saturating helper clamps to [H35K_DSP_ACC_MIN,
 * H35K_DSP_ACC_MAX]; wrapping helpers wrap modulo 2^32 without undefined
 * signed overflow. The `_ov` variants OR a detected overflow into *ov, which
 * may be NULL.
 */
#ifndef H35K_DSP_MATH_H
#define H35K_DSP_MATH_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { H35K_DSP_ACC_MAX = 0x7FFFFFFF, H35K_DSP_ACC_MIN = -0x7FFFFFFF - 1 };

/* Two's-complement bit conversions without implementation-defined casts. */
static inline int32_t h35k_s32(uint32_t bits) {
  int32_t value;
  memcpy(&value, &bits, sizeof value);
  return value;
}

static inline int16_t h35k_s16(uint16_t bits) {
  int16_t value;
  memcpy(&value, &bits, sizeof value);
  return value;
}

static inline int32_t h35k_add_bits_ov(int32_t acc, uint32_t addend, int saturate, uint8_t *ov) {
#if defined(__GNUC__) || defined(__clang__)
  int32_t sum;
  const int overflow = __builtin_add_overflow(acc, h35k_s32(addend), &sum);
#else
  const int64_t wide = (int64_t)acc + h35k_s32(addend);
  const int32_t sum = h35k_s32((uint32_t)wide);
  const int overflow = wide != sum;
#endif
  if (overflow) {
    if (ov != NULL) {
      *ov |= 1u;
    }
    if (saturate != 0) {
      return acc < 0 ? H35K_DSP_ACC_MIN : H35K_DSP_ACC_MAX;
    }
  }
  return sum;
}

static inline int32_t h35k_sub_bits_ov(int32_t acc, uint32_t subend, int saturate, uint8_t *ov) {
#if defined(__GNUC__) || defined(__clang__)
  int32_t difference;
  const int overflow = __builtin_sub_overflow(acc, h35k_s32(subend), &difference);
#else
  const int64_t wide = (int64_t)acc - h35k_s32(subend);
  const int32_t difference = h35k_s32((uint32_t)wide);
  const int overflow = wide != difference;
#endif
  if (overflow) {
    if (ov != NULL) {
      *ov |= 1u;
    }
    if (saturate != 0) {
      return acc < 0 ? H35K_DSP_ACC_MIN : H35K_DSP_ACC_MAX;
    }
  }
  return difference;
}

/* Signed 16x16->32 multiply; -32768 * -32768 wraps to 0xC0000000 to match the
 * device's 16-bit multiplier hardware. */
static inline int32_t h35k_mul16(int16_t a, int16_t b) {
  const int32_t product = (int32_t)a * (int32_t)b;
  return product == 0x40000000 ? (int32_t)0xC0000000 : product;
}

static inline int32_t h35k_sat_add32(int32_t a, int32_t b) {
  return h35k_add_bits_ov(a, (uint32_t)b, 1, NULL);
}

static inline int32_t h35k_sat_sub32(int32_t a, int32_t b) {
  return h35k_sub_bits_ov(a, (uint32_t)b, 1, NULL);
}

static inline int32_t h35k_sat_add_shift_ov(int32_t acc, int16_t word, unsigned shift,
                                            uint8_t *ov) {
  return h35k_add_bits_ov(acc, (uint32_t)(int32_t)word << (shift & 15u), 1, ov);
}

static inline int32_t h35k_sat_add_shift(int32_t acc, int16_t word, unsigned shift) {
  return h35k_sat_add_shift_ov(acc, word, shift, NULL);
}

static inline int32_t h35k_sat_sub_shift(int32_t acc, int16_t word, unsigned shift) {
  return h35k_sub_bits_ov(acc, (uint32_t)(int32_t)word << (shift & 15u), 1, NULL);
}

static inline int32_t h35k_wrap_add_shift(int32_t acc, int16_t word, unsigned shift) {
  return h35k_add_bits_ov(acc, (uint32_t)(int32_t)word << (shift & 15u), 0, NULL);
}

static inline int32_t h35k_sat_add_u16(int32_t acc, uint16_t word) {
  return h35k_add_bits_ov(acc, (uint32_t)word, 1, NULL);
}

static inline int32_t h35k_sat_sub_u16(int32_t acc, uint16_t word) {
  return h35k_sub_bits_ov(acc, (uint32_t)word, 1, NULL);
}

/* High-half add changes bits 31..16 only, saturating only the high half. */
static inline int32_t h35k_add_high_ov(int32_t acc, int16_t word, int saturate, uint8_t *ov) {
  const int16_t old = h35k_s16((uint16_t)((uint32_t)acc >> 16));
#if defined(__GNUC__) || defined(__clang__)
  int16_t sum;
  const int overflow = __builtin_add_overflow(old, word, &sum);
#else
  const int32_t wide = (int32_t)old + word;
  int16_t sum = h35k_s16((uint16_t)wide);
  const int overflow = wide != sum;
#endif
  if (overflow) {
    if (ov != NULL) {
      *ov |= 1u;
    }
    if (saturate != 0) {
      sum = old < 0 ? INT16_MIN : INT16_MAX;
    }
  }
  return h35k_s32(((uint32_t)(uint16_t)sum << 16) | ((uint32_t)acc & 0xFFFFu));
}

static inline int32_t h35k_sat_add_high_ov(int32_t acc, int16_t word, uint8_t *ov) {
  return h35k_add_high_ov(acc, word, 1, ov);
}

static inline int32_t h35k_sat_add_high(int32_t acc, int16_t word) {
  return h35k_add_high_ov(acc, word, 1, NULL);
}

static inline int32_t h35k_sat_sub_high(int32_t acc, int16_t word) {
  return h35k_sub_bits_ov(acc, (uint32_t)(uint16_t)word << 16, 1, NULL);
}

static inline int32_t h35k_mac(int32_t acc, int16_t a, int16_t b) {
  return h35k_sat_add32(acc, h35k_mul16(a, b));
}

static inline int32_t h35k_msub_ov(int32_t acc, int16_t a, int16_t b, uint8_t *ov) {
  return h35k_sub_bits_ov(acc, (uint32_t)h35k_mul16(a, b), 1, ov);
}

static inline int32_t h35k_msub(int32_t acc, int16_t a, int16_t b) {
  return h35k_msub_ov(acc, a, b, NULL);
}

static inline int32_t h35k_acc_from_q15(int16_t word, unsigned shift) {
  return h35k_s32((uint32_t)(int32_t)word << (shift & 15u));
}

static inline int32_t h35k_acc_from_high(int16_t word) {
  return h35k_s32((uint32_t)(uint16_t)word << 16);
}

static inline int16_t h35k_q15_from_acc(int32_t acc, unsigned shift) {
  return h35k_s16((uint16_t)(((uint32_t)acc << (shift & 7u)) >> 16));
}

static inline int16_t h35k_low16(int32_t acc) { return h35k_s16((uint16_t)acc); }

/* The high word of the accumulator doubled, high half first, saturating at each step. */
static inline int16_t h35k_q15_from_acc_doubled(int32_t acc) {
  const int16_t high = h35k_q15_from_acc(acc, 0u);
  const uint16_t low = (uint16_t)acc;

  acc = h35k_sat_add_high(acc, high);
  acc = h35k_sat_add_u16(acc, low);
  return h35k_q15_from_acc(acc, 0u);
}

/* b + fade * (a - b): b at fade 0, a at fade 0x7FFF. */
static inline int16_t h35k_crossfade_ov(int16_t fade, int16_t a, int16_t b, uint8_t *ov) {
  int32_t acc = h35k_mul16(fade, a);
  acc = h35k_msub_ov(acc, fade, b, ov);
  acc = h35k_sat_add_shift_ov(acc, b, 15u, ov);
  return h35k_q15_from_acc(acc, 1u);
}

static inline int16_t h35k_crossfade(int16_t fade, int16_t a, int16_t b) {
  return h35k_crossfade_ov(fade, a, b, NULL);
}

static inline int32_t h35k_sat_abs32(int32_t acc) {
  if (acc >= 0) {
    return acc;
  }
  return acc == H35K_DSP_ACC_MIN ? H35K_DSP_ACC_MAX : h35k_s32(0u - (uint32_t)acc);
}

static inline int32_t h35k_wrap_abs32(int32_t acc) {
  return acc >= 0 ? acc : h35k_s32(0u - (uint32_t)acc);
}

/* Arithmetic shift right, rounding towards minus infinity. */
static inline int64_t h35k_asr64(int64_t value, unsigned shift) {
  // cppcheck-suppress shiftNegativeLHS -- arithmetic shift, defined by GCC and Clang
  return value >> shift;
}

/* SUBC sets sticky OV on the subtraction but ignores saturation mode. */
static inline int32_t h35k_div_step_ov(int32_t acc, int16_t divisor, uint8_t *ov) {
  const uint32_t subend = (uint32_t)(uint16_t)divisor << 15;
  const int32_t difference = h35k_sub_bits_ov(acc, subend, 0, ov);
  if (difference >= 0) {
    return h35k_s32(((uint32_t)difference << 1) + 1u);
  }
  return h35k_s32((uint32_t)acc << 1);
}

static inline int32_t h35k_div_step(int32_t acc, int16_t divisor) {
  return h35k_div_step_ov(acc, divisor, NULL);
}

#endif /* H35K_DSP_MATH_H */
