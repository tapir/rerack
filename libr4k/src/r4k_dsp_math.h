/* DSP56300 24-bit words and fractional accumulators. */
#ifndef R4K_DSP_MATH_H
#define R4K_DSP_MATH_H

#include <stdint.h>
#include <string.h>

#define R4K_ACC_STEP INT64_C(0x1000000)

/* The condition a translated pointer or accumulator meets on every path the
 * firmware takes; the compiler lays the other path out of line. */
#if defined(__GNUC__)
#define R4K_LIKELY(condition) __builtin_expect(!!(condition), 1)
#else
#define R4K_LIKELY(condition) (condition)
#endif

static inline int r4k_clamp_raw(int raw, int lo, int hi) {
  return raw < lo ? lo : (raw > hi ? hi : raw);
}

static inline int32_t r4k_s24(uint32_t word) {
  return (int32_t)((word & 0xFFFFFFu) ^ 0x800000u) - 0x800000;
}

/* A sum kept unsigned wraps instead of overflowing; this reads it back. */
static inline int64_t r4k_signed64(uint64_t bits) {
  int64_t value;
  memcpy(&value, &bits, sizeof value);
  return value;
}

static inline int64_t r4k_acc56(int64_t value) {
#if (-1 >> 1) == -1
  const uint64_t bits = (uint64_t)value << 8;
  int64_t extended;
  memcpy(&extended, &bits, sizeof extended);
  return extended >> 8;
#else
  return (int64_t)(((uint64_t)value + UINT64_C(0x80000000000000)) & UINT64_C(0xFFFFFFFFFFFFFF)) -
         INT64_C(0x80000000000000);
#endif
}

static inline int64_t r4k_word_acc(int32_t word) { return (int64_t)word * R4K_ACC_STEP; }

/* The fractional product of two words: doubled, as MPY leaves it. */
static inline int64_t r4k_mpy(int32_t s1, int32_t s2) { return 2 * (int64_t)s1 * s2; }

static inline int64_t r4k_mac(int64_t acc, int32_t s1, int32_t s2) {
  return r4k_acc56(acc + r4k_mpy(s1, s2));
}

/* One address register step under a power-of-two modulo of `mask + 1` words.
 * The wrap test sees only the low bits: a step longer than the buffer moves
 * whole buffers linearly and wraps its remainder inside the buffer it lands in. */
static inline uint32_t r4k_modulo_step(uint32_t address, int32_t n, uint32_t mask) {
  const uint32_t low = (address + (uint32_t)n) & mask;
  if (R4K_LIKELY((uint32_t)n + mask <= 2 * mask)) {
    return (address & 0xFFFFFFu & ~mask) | low;
  }
  const uint32_t length = n < 0 ? 0u - (uint32_t)n : (uint32_t)n;
  const uint32_t hop = length & ~mask;
  return (((address & ~mask) + (n < 0 ? 0u - hop : hop)) | low) & 0xFFFFFFu;
}

/* The slot before and after `index` in a ring of `size` slots. */
static inline unsigned r4k_ring_previous(unsigned index, unsigned size) {
  return index == 0 ? size - 1 : index - 1;
}

static inline unsigned r4k_ring_next(unsigned index, unsigned size) {
  return index + 1 == size ? 0 : index + 1;
}

static inline int64_t r4k_floor_step24(int64_t value) {
#if (-1 >> 1) == -1
  return value >> 24;
#else
  const int64_t sign = INT64_C(1) << 39;
  return (int64_t)(((uint64_t)value >> 24) ^ (uint64_t)sign) - sign;
#endif
}

static inline int64_t r4k_limit48(int64_t value) {
  const int64_t low = -INT64_C(0x800000000000);
  const int64_t high = INT64_C(0x7fffffffffff);
  if (value > high) {
    return high;
  }
  return value < low ? low : value;
}

static inline int64_t r4k_round_acc(int64_t value) {
  int64_t biased = value + R4K_ACC_STEP / 2;
  if ((biased & (R4K_ACC_STEP - 1)) == 0) {
    biased &= ~R4K_ACC_STEP;
  }
  return biased & ~(R4K_ACC_STEP - 1);
}

static inline int64_t r4k_round_word(int64_t value) {
  return r4k_floor_step24(r4k_round_acc(value));
}

static inline int32_t r4k_store24(int64_t value) {
  const int64_t word = r4k_floor_step24(value);
  return (int32_t)(word > 0x7fffff ? 0x7fffff : word < -0x800000 ? -0x800000 : word);
}

static inline int32_t r4k_round_store24(int64_t value) { return r4k_store24(r4k_round_acc(value)); }

#endif /* R4K_DSP_MATH_H */
