/* Bit-exactness of src/dp4_esp_math.h against the ESP arithmetic it reproduces.
 *
 *   test_esp_math
 *
 * Every section pairs hand-computed boundary vectors with a second, independent
 * formulation of the same maths: the add wraps the exact sum and takes C and V
 * from that sum rather than from bit patterns, the subtract compares operands
 * instead of negating, saturation clamps the exact result, MEMSIZ counts the low
 * ones of (v ^ (v + 1)) instead of scanning them, the delay address subtracts the
 * line repeatedly, and DOL divides with a floor correction. The random pass
 * is deterministic and mixes a pool of edge words with raw bit patterns, so a
 * failure is always reproducible.
 */
#include "dp4_esp_core.h"

#include <inttypes.h>
#include <stddef.h>
#include <stdio.h>

#define RANDOM_CASES 200000u
#define SHOWN 5u

static uint32_t random_state = 0x6D2B79F5u;

static uint32_t next_random(void) {
  random_state = random_state * 1664525u + 1013904223u;
  return random_state;
}

/* Boundary words plus raw patterns: every sign and carry edge is hit often, and
 * the raw half covers what the pool misses. */
static const uint32_t k_edge_words[] = {
    0x000000u, 0x000001u, 0x000002u, 0x0000ffu, 0x000100u, 0x007fffu, 0x008000u, 0x00ffffu,
    0x010000u, 0x7ffffeu, 0x7fffffu, 0x800000u, 0x800001u, 0xffff00u, 0xfffffeu, 0xffffffu,
};

static uint32_t random_word(void) {
  uint32_t const count = (uint32_t)(sizeof k_edge_words / sizeof k_edge_words[0]);
  if ((next_random() & 3u) != 0u) {
    return k_edge_words[next_random() % count];
  }
  return dp4_esp_word(next_random());
}

static unsigned report(const char *what, unsigned differing) {
  printf("     %-56s %u differing\n", what, differing);
  return differing;
}

static void show_word(const char *what, uint32_t a, uint32_t b, uint32_t got, uint32_t want) {
  printf("     %s a=%06" PRIx32 " b=%06" PRIx32 " got=%06" PRIx32 " want=%06" PRIx32 "\n", what, a,
         b, got, want);
}

static void show_ccr(const char *what, uint8_t got, uint8_t want) {
  printf("     %s ccr=%02x want %02x\n", what, got, want);
}

/* ---------------------------------------------------------------- 24-bit words */

static unsigned check_word(void) {
  unsigned differing = 0;
  int64_t total = 0;
  for (uint32_t word = 0; word <= DP4_ESP_WORD_MASK; word++) {
    int32_t const signed_word = dp4_esp_sext24(word);
    uint32_t const cleaned = dp4_esp_word(word | 0xff000000u);
    int const out_of_range = signed_word < -0x800000 || signed_word > 0x7fffff;
    int const lost_bits = cleaned != word;
    int const not_round_trip = dp4_esp_word((uint32_t)signed_word) != word;
    total += signed_word;
    if (out_of_range != 0 || lost_bits != 0 || not_round_trip != 0) {
      if (differing < SHOWN) {
        printf("     word %06" PRIx32 " -> %" PRId32 ", cleaned %06" PRIx32 "\n", word, signed_word,
               cleaned);
      }
      differing++;
    }
  }
  /* Sign extension subtracts the range once for each of the 2^23 words with the
   * sign bit set, so the whole pass adds up to -2^23. */
  if (total != -INT64_C(0x800000)) {
    printf("     the sign-extended words sum to %" PRId64 ", not %" PRId64 "\n", total,
           -INT64_C(0x800000));
    differing++;
  }
  return report("sext24 and the 24-bit word, all 2^24 patterns", differing);
}

/* ------------------------------------------------------------ CCR bit setting */

static unsigned check_ccr_set(void) {
  static const struct {
    uint8_t in;
    unsigned flag;
    int set;
    uint8_t want;
  } k_cases[] = {
      {0x00u, DP4_ESP_CC_N, 1, 0x80u},  {0x80u, DP4_ESP_CC_N, 1, 0x80u},
      {0x80u, DP4_ESP_CC_N, 0, 0x00u},  {0xfcu, DP4_ESP_CC_Z, 1, 0xfcu},
      {0xfcu, DP4_ESP_CC_Z, 0, 0xf4u},  {0xffu, DP4_ESP_CC_NOT, 0, 0xfbu},
      {0x04u, DP4_ESP_CC_LT, 1, 0x14u},
  };
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; i++) {
    uint8_t const got = dp4_esp_ccr_set(k_cases[i].in, k_cases[i].flag, k_cases[i].set != 0);
    if (got != k_cases[i].want) {
      if (differing < SHOWN) {
        show_ccr("ccr_set", got, k_cases[i].want);
      }
      differing++;
    }
  }
  return report("ccr_set writes one flag and keeps the rest", differing);
}

/* -------------------------------------------------------------- reference maths */

/* Flags of an add or subtract whose exact result wrapped to `value`. Carry and
 * overflow arrive from the caller's own formulation, the rest follow the result. */
static uint8_t ref_ccr(int64_t value, bool carry, bool overflow, uint8_t ccr) {
  uint8_t out = dp4_esp_ccr_set(ccr, DP4_ESP_CC_C, carry);
  out = dp4_esp_ccr_set(out, DP4_ESP_CC_N, value < 0);
  out = dp4_esp_ccr_set(out, DP4_ESP_CC_Z, value == 0);
  out = dp4_esp_ccr_set(out, DP4_ESP_CC_V, overflow);
  return dp4_esp_ccr_set(out, DP4_ESP_CC_LT, overflow != (value < 0));
}

/* Wrap an exact integer into the 24-bit range by adding or subtracting the
 * range, which is what the ALU's 24-bit result is. */
static int64_t wrap24(int64_t value) {
  while (value > 0x7fffff) {
    value -= INT64_C(0x1000000);
  }
  while (value < -0x800000) {
    value += INT64_C(0x1000000);
  }
  return value;
}

static void ref_add(uint32_t a, uint32_t b, uint8_t ccr, uint32_t *value, uint8_t *flags) {
  int64_t const exact = (int64_t)dp4_esp_sext24(a) + (int64_t)dp4_esp_sext24(b);
  int64_t const wrapped = wrap24(exact);
  bool const carry = dp4_esp_word(a) + dp4_esp_word(b) >= 0x1000000u;
  *value = dp4_esp_word((uint32_t)wrapped);
  *flags = ref_ccr(wrapped, carry, wrapped != exact, ccr);
}

static void ref_sub(uint32_t a, uint32_t b, uint8_t ccr, uint32_t *value, uint8_t *flags) {
  int64_t const exact = (int64_t)dp4_esp_sext24(a) - (int64_t)dp4_esp_sext24(b);
  int64_t const wrapped = wrap24(exact);
  uint32_t const raw_a = dp4_esp_word(a);
  uint32_t const raw_b = dp4_esp_word(b);
  *value = dp4_esp_word((uint32_t)wrapped);
  *flags = ref_ccr(wrapped, raw_a >= raw_b, wrapped != exact, ccr);
}

/* The saturating forms clamp the exact result, so they never consult V; only N
 * and Z move to follow the clamp, and the add's C, V and LT stay. */
static void ref_sat(int64_t exact, uint8_t raw_ccr, uint32_t *value, uint8_t *flags) {
  int64_t clamped = exact;
  if (clamped > (int64_t)DP4_ESP_WORD_MAX) {
    clamped = (int64_t)DP4_ESP_WORD_MAX;
  }
  if (clamped < -(int64_t)DP4_ESP_WORD_MIN) {
    clamped = -(int64_t)DP4_ESP_WORD_MIN;
  }
  *value = dp4_esp_word((uint32_t)clamped);
  *flags = dp4_esp_ccr_set(dp4_esp_ccr_set(raw_ccr, DP4_ESP_CC_N, clamped < 0), DP4_ESP_CC_Z,
                           clamped == 0);
}

/* ------------------------------------------------------------- add and subtract */

struct add_case {
  uint32_t a;
  uint32_t b;
  uint32_t value; /* ADDU */
  uint8_t ccr;    /* after ADDU */
  uint32_t sat;   /* ADD */
  uint8_t sat_ccr;
};

/* Worked out by hand from the core's add: the pattern sum sets C from bit 24, V
 * from equal operand signs against the result sign, and LT is V ^ N. */
static const struct add_case k_add_cases[] = {
    {0x000000u, 0x000000u, 0x000000u, DP4_ESP_CC_Z, 0x000000u, DP4_ESP_CC_Z},
    {0x000000u, 0x000001u, 0x000001u, 0x00u, 0x000001u, 0x00u},
    {0x7fffffu, 0x000001u, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V, 0x7fffffu, DP4_ESP_CC_V},
    {0x800000u, 0xffffffu, 0x7fffffu, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT, 0x800000u,
     DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xffffffu, 0x000001u, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_Z, 0x000000u,
     DP4_ESP_CC_C | DP4_ESP_CC_Z},
    {0xffffffu, 0xffffffu, 0xfffffeu, DP4_ESP_CC_C | DP4_ESP_CC_N | DP4_ESP_CC_LT, 0xfffffeu,
     DP4_ESP_CC_C | DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x800000u, 0x800000u, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT | DP4_ESP_CC_Z,
     0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x7fffffu, 0x7fffffu, 0xfffffeu, DP4_ESP_CC_N | DP4_ESP_CC_V, 0x7fffffu, DP4_ESP_CC_V},
    {0x800000u, 0x000000u, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_LT, 0x800000u,
     DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x000000u, 0xffffffu, 0xffffffu, DP4_ESP_CC_N | DP4_ESP_CC_LT, 0xffffffu,
     DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x000001u, 0xffffffu, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_Z, 0x000000u,
     DP4_ESP_CC_C | DP4_ESP_CC_Z},
    {0x400000u, 0x400000u, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V, 0x7fffffu, DP4_ESP_CC_V},
    /* -2^22 twice is exactly full scale, so C is set but V is not. */
    {0xc00000u, 0xc00000u, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_LT, 0x800000u,
     DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_LT},
    {0x7fffffu, 0xffffffu, 0x7ffffeu, DP4_ESP_CC_C, 0x7ffffeu, DP4_ESP_CC_C},
    {0xff123456u, 0x000001u, 0x123457u, 0x00u, 0x123457u, 0x00u},
};

struct sub_case {
  uint32_t a;
  uint32_t b;
  uint32_t value; /* SUBU */
  uint8_t ccr;
  uint32_t sat; /* SUB */
  uint8_t sat_ccr;
};

static const struct sub_case k_sub_cases[] = {
    {0x000000u, 0x000000u, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_Z, 0x000000u,
     DP4_ESP_CC_C | DP4_ESP_CC_Z},
    {0x000005u, 0x000005u, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_Z, 0x000000u,
     DP4_ESP_CC_C | DP4_ESP_CC_Z},
    {0x000000u, 0x000001u, 0xffffffu, DP4_ESP_CC_N | DP4_ESP_CC_LT, 0xffffffu,
     DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x000001u, 0x000000u, 0x000001u, DP4_ESP_CC_C, 0x000001u, DP4_ESP_CC_C},
    {0x800000u, 0x000001u, 0x7fffffu, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT, 0x800000u,
     DP4_ESP_CC_N | DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x7fffffu, 0xffffffu, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V, 0x7fffffu, DP4_ESP_CC_V},
    {0xffffffu, 0x000001u, 0xfffffeu, DP4_ESP_CC_C | DP4_ESP_CC_N | DP4_ESP_CC_LT, 0xfffffeu,
     DP4_ESP_CC_C | DP4_ESP_CC_N | DP4_ESP_CC_LT},
    /* B = MIN: its negation is MIN again, but the difference is exact. */
    {0x000000u, 0x800000u, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V, 0x7fffffu, DP4_ESP_CC_V},
    {0xffffffu, 0x800000u, 0x7fffffu, DP4_ESP_CC_C, 0x7fffffu, DP4_ESP_CC_C},
    {0x800000u, 0x800000u, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_Z, 0x000000u,
     DP4_ESP_CC_C | DP4_ESP_CC_Z},
    {0x123456u, 0x000001u, 0x123455u, DP4_ESP_CC_C, 0x123455u, DP4_ESP_CC_C},
    {0x000001u, 0x123456u, 0xedcbabu, DP4_ESP_CC_N | DP4_ESP_CC_LT, 0xedcbabu,
     DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x000010u, 0x000001u, 0x00000fu, DP4_ESP_CC_C, 0x00000fu, DP4_ESP_CC_C},
};

static unsigned check_add(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_add_cases / sizeof k_add_cases[0]; i++) {
    struct add_case const *const c = &k_add_cases[i];
    dp4_esp_result const raw = dp4_esp_add(c->a, c->b, 0x00u);
    dp4_esp_result const sat = dp4_esp_add_sat(c->a, c->b, 0x00u);
    if (raw.value != c->value || raw.ccr != c->ccr) {
      if (differing < SHOWN) {
        show_word("ADDU", c->a, c->b, raw.value, c->value);
        show_ccr("ADDU", raw.ccr, c->ccr);
      }
      differing++;
    }
    if (sat.value != c->sat || sat.ccr != c->sat_ccr) {
      if (differing < SHOWN) {
        show_word("ADD", c->a, c->b, sat.value, c->sat);
        show_ccr("ADD", sat.ccr, c->sat_ccr);
      }
      differing++;
    }
  }
  return report("add boundaries and both rails", differing);
}

static unsigned check_sub(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_sub_cases / sizeof k_sub_cases[0]; i++) {
    struct sub_case const *const c = &k_sub_cases[i];
    dp4_esp_result const raw = dp4_esp_sub(c->a, c->b, 0x00u);
    dp4_esp_result const sat = dp4_esp_sub_sat(c->a, c->b, 0x00u);
    if (raw.value != c->value || raw.ccr != c->ccr) {
      if (differing < SHOWN) {
        show_word("SUBU", c->a, c->b, raw.value, c->value);
        show_ccr("SUBU", raw.ccr, c->ccr);
      }
      differing++;
    }
    if (sat.value != c->sat || sat.ccr != c->sat_ccr) {
      if (differing < SHOWN) {
        show_word("SUB", c->a, c->b, sat.value, c->sat);
        show_ccr("SUB", sat.ccr, c->sat_ccr);
      }
      differing++;
    }
  }
  return report("sub boundaries and both rails", differing);
}

static unsigned check_add_raw(void) {
  uint8_t ccr = DP4_ESP_CC_NOT | DP4_ESP_CC_C;
  int32_t const raw = dp4_esp_add_raw(-256, 256, &ccr);
  dp4_esp_result const masked = dp4_esp_add(0xffff00u, 256u, DP4_ESP_CC_NOT);
  return report("carry depends only on the 24-bit operand buses",
                raw != 0 || ccr != masked.ccr || masked.value != 0u ||
                    masked.ccr != (DP4_ESP_CC_NOT | DP4_ESP_CC_C | DP4_ESP_CC_Z));
}

/* The add is commutative, its saturation clamps the exact result, and the bits
 * outside the five flags survive every operation. */
static unsigned check_add_random(void) {
  unsigned differing = 0;
  uint8_t const ccr = DP4_ESP_CC_NOT | 0x03u;
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const a = random_word();
    uint32_t const b = random_word();
    dp4_esp_result const got = dp4_esp_add(a, b, ccr);
    dp4_esp_result const swapped = dp4_esp_add(b, a, ccr);
    dp4_esp_result const sat = dp4_esp_add_sat(a, b, ccr);
    uint32_t want_value = 0;
    uint8_t want_ccr = 0;
    uint32_t want_sat = 0;
    uint8_t want_sat_ccr = 0;
    ref_add(a, b, ccr, &want_value, &want_ccr);
    ref_sat((int64_t)dp4_esp_sext24(a) + (int64_t)dp4_esp_sext24(b), want_ccr, &want_sat,
            &want_sat_ccr);
    if (got.value != want_value || got.ccr != want_ccr || got.value != swapped.value ||
        got.ccr != swapped.ccr) {
      if (differing < SHOWN) {
        show_word("ADDU", a, b, got.value, want_value);
        show_ccr("ADDU", got.ccr, want_ccr);
      }
      differing++;
    }
    if (sat.value != want_sat || sat.ccr != want_sat_ccr) {
      if (differing < SHOWN) {
        show_word("ADD", a, b, sat.value, want_sat);
        show_ccr("ADD", sat.ccr, want_sat_ccr);
      }
      differing++;
    }
  }
  return report("random add, swap and saturation", differing);
}

static unsigned check_sub_random(void) {
  unsigned differing = 0;
  uint8_t const ccr = DP4_ESP_CC_NOT;
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const a = random_word();
    uint32_t const b = random_word();
    dp4_esp_result const got = dp4_esp_sub(a, b, ccr);
    dp4_esp_result const sat = dp4_esp_sub_sat(a, b, ccr);
    dp4_esp_result const zero = dp4_esp_sub(a, a, ccr);
    uint32_t want_value = 0;
    uint8_t want_ccr = 0;
    uint32_t want_sat = 0;
    uint8_t want_sat_ccr = 0;
    ref_sub(a, b, ccr, &want_value, &want_ccr);
    ref_sat((int64_t)dp4_esp_sext24(a) - (int64_t)dp4_esp_sext24(b), want_ccr, &want_sat,
            &want_sat_ccr);
    if (got.value != want_value || got.ccr != want_ccr) {
      if (differing < SHOWN) {
        show_word("SUBU", a, b, got.value, want_value);
        show_ccr("SUBU", got.ccr, want_ccr);
      }
      differing++;
    }
    if (sat.value != want_sat || sat.ccr != want_sat_ccr) {
      if (differing < SHOWN) {
        show_word("SUB", a, b, sat.value, want_sat);
        show_ccr("SUB", sat.ccr, want_sat_ccr);
      }
      differing++;
    }
    /* a - a is zero with no borrow, and negation is exact in both directions. */
    if (zero.value != 0u ||
        (zero.ccr & (DP4_ESP_CC_Z | DP4_ESP_CC_C)) != (DP4_ESP_CC_Z | DP4_ESP_CC_C) ||
        dp4_esp_negate(dp4_esp_negate(a)) != dp4_esp_word(a) ||
        dp4_esp_word((uint32_t)dp4_esp_sext24(dp4_esp_negate(a)) + (uint32_t)dp4_esp_sext24(a)) !=
            0u) {
      if (differing < SHOWN) {
        printf("     a-a for a=%06" PRIx32 " gives %06" PRIx32 " ccr %02x\n", a, zero.value,
               zero.ccr);
      }
      differing++;
    }
  }
  return report("random subtract, rails and double negation", differing);
}

/* ------------------------------------------------------------------------ ABS */

struct abs_case {
  uint32_t b;
  uint32_t value;
  uint8_t ccr;
};

/* Input CCR is N | V | LT: N is cleared, V and LT are kept. */
static const struct abs_case k_abs_cases[] = {
    {0x000000u, 0x000000u, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x000001u, 0x000001u, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xffffffu, 0x000000u, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x800000u, 0x7fffffu, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x00abcdu, 0x00abcdu, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xff000001u, 0x000001u, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x800001u, 0x7ffffeu, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xfffffeu, 0x000001u, DP4_ESP_CC_C | DP4_ESP_CC_V | DP4_ESP_CC_LT},
};

static unsigned check_abs(void) {
  uint8_t const ccr_in = DP4_ESP_CC_N | DP4_ESP_CC_V | DP4_ESP_CC_LT;
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_abs_cases / sizeof k_abs_cases[0]; i++) {
    struct abs_case const *const c = &k_abs_cases[i];
    dp4_esp_result const got = dp4_esp_abs(c->b, ccr_in);
    if (got.value != c->value || got.ccr != c->ccr) {
      if (differing < SHOWN) {
        show_word("ABS", c->b, 0u, got.value, c->value);
        show_ccr("ABS", got.ccr, c->ccr);
      }
      differing++;
    }
  }
  /* One's complement: a negative operand becomes |b| - 1, never |b|. */
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const b = random_word();
    int64_t const exact = dp4_esp_sext24(b);
    int64_t const magnitude = exact < 0 ? -exact - 1 : exact;
    uint8_t const before = ccr_in | DP4_ESP_CC_Z;
    uint8_t const want_ccr =
        dp4_esp_ccr_set(dp4_esp_ccr_set(before, DP4_ESP_CC_C, exact < 0), DP4_ESP_CC_N, false);
    dp4_esp_result const got = dp4_esp_abs(b, before);
    if (got.value != dp4_esp_word((uint32_t)magnitude) || got.ccr != want_ccr) {
      if (differing < SHOWN) {
        show_word("ABS", b, 0u, got.value, dp4_esp_word((uint32_t)magnitude));
      }
      differing++;
    }
  }
  return report("ABS boundaries and one's complement", differing);
}

/* ------------------------------------------------------------------------ ASL */

struct asl_case {
  uint32_t b;
  unsigned shift;
  uint32_t value;
  uint8_t ccr;
};

static const struct asl_case k_asl_cases[] = {
    {0x000000u, 2, 0x000000u, DP4_ESP_CC_LT | DP4_ESP_CC_Z},
    {0x000001u, 2, 0x000004u, DP4_ESP_CC_LT},
    {0x400000u, 2, 0x7fffffu, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x200000u, 2, 0x7fffffu, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x1fffffu, 2, 0x7ffffcu, DP4_ESP_CC_LT},
    {0xffffffu, 2, 0xfffffcu, DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0xe00000u, 2, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0xdfffffu, 2, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x0000ffu, 8, 0x00ff00u, DP4_ESP_CC_LT},
    {0x007fffu, 8, 0x7fff00u, DP4_ESP_CC_LT},
    {0x008000u, 8, 0x7fffffu, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0x7fffffu, 8, 0x7fffffu, DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xff0000u, 8, 0x800000u, DP4_ESP_CC_N | DP4_ESP_CC_V | DP4_ESP_CC_LT},
    {0xffff00u, 8, 0xff0000u, DP4_ESP_CC_N | DP4_ESP_CC_LT},
    {0x000000u, 8, 0x000000u, DP4_ESP_CC_LT | DP4_ESP_CC_Z},
    {0xff123456u, 2, 0x48d158u, DP4_ESP_CC_LT},
};

static unsigned check_asl(void) {
  uint8_t const ccr_in = DP4_ESP_CC_N | DP4_ESP_CC_V | DP4_ESP_CC_LT;
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_asl_cases / sizeof k_asl_cases[0]; i++) {
    struct asl_case const *const c = &k_asl_cases[i];
    dp4_esp_result const got = dp4_esp_asl(c->b, c->shift, ccr_in);
    if (got.value != c->value || got.ccr != c->ccr) {
      if (differing < SHOWN) {
        show_word("ASL", c->b, c->shift, got.value, c->value);
        show_ccr("ASL", got.ccr, c->ccr);
      }
      differing++;
    }
  }
  /* Outside saturation the shift is an exact multiplication, and saturation
   * never flips the sign of a non-zero operand. */
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const b = random_word();
    unsigned const shift = (next_random() & 1u) != 0u ? 2u : 8u;
    int64_t const exact = (int64_t)dp4_esp_sext24(b) * (INT64_C(1) << shift);
    bool const overflow = exact > (int64_t)DP4_ESP_WORD_MAX || exact < -(int64_t)DP4_ESP_WORD_MIN;
    uint32_t const want_value = overflow ? (exact < 0 ? DP4_ESP_WORD_MIN : DP4_ESP_WORD_MAX)
                                         : dp4_esp_word((uint32_t)exact);
    bool const sign_kept = b == 0u || ((want_value ^ b) & DP4_ESP_WORD_SIGN) == 0u;
    dp4_esp_result const got = dp4_esp_asl(b, shift, ccr_in | DP4_ESP_CC_C);
    if (got.value != want_value || (got.ccr & DP4_ESP_CC_V) != (overflow ? DP4_ESP_CC_V : 0u) ||
        (got.ccr & DP4_ESP_CC_C) == 0u || !sign_kept) {
      if (differing < SHOWN) {
        show_word("ASL", b, shift, got.value, want_value);
      }
      differing++;
    }
  }
  return report("ASL boundaries and random shifts", differing);
}

/* --------------------------------------------------------- multiplier and MACH */

struct mac_case {
  uint32_t c;
  uint32_t d;
  unsigned shift;
  int accumulate;
  int64_t acc_in;
  int64_t acc; /* accumulator after the step, in the guard bits while overflowed */
  uint8_t overflow;
  uint32_t mach;
};

static const struct mac_case k_mac_cases[] = {
    {0x000000u, 0x000000u, 2, 0, 0, 0, 0, 0x000000u},
    /* 0x400000 * 0x400000 is 2^44, shifted to 2^46 at MACH's LSB. */
    {0x400000u, 0x400000u, 2, 0, 0, INT64_C(70368744177664), 0, 0x400000u},
    {0x400000u, 0x400000u, 1, 0, 0, INT64_C(35184372088832), 0, 0x200000u},
    /* (2^23 - 1)^2 << 2 and the two exact 48-bit rails. */
    {0x7fffffu, 0x7fffffu, 2, 0, 0, INT64_C(281474909601796), 1, 0x7fffffu},
    {0x800000u, 0x800000u, 2, 0, 0, INT64_C(281474976710656), 1, 0x7fffffu},
    {0x800000u, 0x800000u, 1, 0, 0, INT64_C(140737488355328), 1, 0x7fffffu},
    {0x800000u, 0x7fffffu, 2, 0, 0, -INT64_C(281474943156224), 1, 0x800000u},
    /* -2^47 itself is inside the 48 bits, one less is not. */
    {0x000000u, 0x000000u, 2, 1, -INT64_C(140737488355328), -INT64_C(140737488355328), 0,
     0x800000u},
    {0x000000u, 0x000000u, 2, 1, -INT64_C(140737488355329), -INT64_C(140737488355329), 1,
     0x800000u},
    /* Accumulating brings an overflowed sum back inside the 48 bits. */
    {0x400000u, 0xc00000u, 2, 1, INT64_C(140737488355328), INT64_C(70368744177664), 0, 0x400000u},
    {0x000001u, 0x000001u, 2, 0, 0, 4, 0, 0x000000u},
    {0x400000u, 0x800000u, 1, 1, -INT64_C(70368744177664), -INT64_C(140737488355328), 0, 0x800000u},
    {0xffffffu, 0xffffffu, 2, 0, 0, 4, 0, 0x000000u},
    /* The two guard bits end at 2^49: the sum wraps there. */
    {0x000000u, 0x000000u, 2, 1, INT64_C(562949953421311), INT64_C(562949953421311), 1, 0x7fffffu},
    {0x000001u, 0x000001u, 2, 1, INT64_C(562949953421308), -INT64_C(562949953421312), 1, 0x800000u},
    {0xffffffu, 0x000001u, 2, 1, -INT64_C(562949953421312), INT64_C(562949953421308), 1, 0x7fffffu},
    /* MACH drops the low 24 bits: the floor of a small accumulator. */
    {0x000000u, 0x000000u, 2, 1, INT64_C(0xffffff), INT64_C(0xffffff), 0, 0x000000u},
    {0x000000u, 0x000000u, 2, 1, INT64_C(0x1000000), INT64_C(0x1000000), 0, 0x000001u},
};

static unsigned check_mac(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_mac_cases / sizeof k_mac_cases[0]; i++) {
    struct mac_case const *const c = &k_mac_cases[i];
    dp4_esp_mac const in = {c->acc_in, 0u};
    dp4_esp_mac const got = dp4_esp_mac_step(in, c->c, c->d, c->shift, c->accumulate != 0);
    uint32_t const mach = dp4_esp_mach(got);
    if (got.acc != c->acc || got.overflow != c->overflow || mach != c->mach) {
      if (differing < SHOWN) {
        printf("     MAC %06" PRIx32 " x %06" PRIx32 " << %u + %" PRId64 " -> %" PRId64
               " (%u) mach %06" PRIx32 ", want %" PRId64 " (%u) %06" PRIx32 "\n",
               c->c, c->d, c->shift, c->acc_in, got.acc, (unsigned)got.overflow, mach, c->acc,
               (unsigned)c->overflow, c->mach);
      }
      differing++;
    }
  }
  /* SIGREG bit 22 picks the shift: set is one, clear is two. */
  for (uint32_t i = 0; i < 1000u; i++) {
    uint32_t const sigreg = next_random();
    unsigned const want = (sigreg & DP4_ESP_SIGREG_SHIFT_ONE) != 0u ? 1u : 2u;
    if (dp4_esp_mac_shift(sigreg) != want) {
      if (differing < SHOWN) {
        printf("     SIGREG %06" PRIx32 " gives shift %u, want %u\n", sigreg,
               dp4_esp_mac_shift(sigreg), want);
      }
      differing++;
    }
  }
  return report("multiplier boundaries, rails and MACH", differing);
}

/* Floor of value / 2^24 without shifting a negative value. */
static int64_t ref_floor_shift24(int64_t value) {
  int64_t const unit = INT64_C(1) << 24;
  int64_t quotient = value / unit;
  if (value < 0 && value % unit != 0) {
    quotient -= 1;
  }
  return quotient;
}

static unsigned check_mac_random(void) {
  unsigned differing = 0;
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const c = random_word();
    uint32_t const d = random_word();
    unsigned const shift = (next_random() & 1u) != 0u ? 1u : 2u;
    int const accumulate = (next_random() & 1u) != 0;
    /* Small enough that the exact int64 sum is the whole story. */
    int64_t const acc_in = (int64_t)(next_random() & 0x7fffffffu) - INT64_C(0x40000000);
    int64_t const product =
        (int64_t)dp4_esp_sext24(c) * (int64_t)dp4_esp_sext24(d) * (INT64_C(1) << shift);
    int64_t const want = accumulate != 0 ? acc_in + product : product;
    int const overflow = want < -DP4_ESP_MAC_LIMIT || want >= DP4_ESP_MAC_LIMIT;
    uint32_t const want_mach = overflow != 0 ? (want < 0 ? DP4_ESP_WORD_MIN : DP4_ESP_WORD_MAX)
                                             : dp4_esp_word((uint32_t)ref_floor_shift24(want));
    dp4_esp_mac const in = {acc_in, 0u};
    dp4_esp_mac const got = dp4_esp_mac_step(in, c, d, shift, accumulate != 0);
    dp4_esp_mac const swapped = dp4_esp_mac_step(in, d, c, shift, accumulate != 0);
    dp4_esp_mac const replaced = dp4_esp_mac_step(in, c, d, shift, false);
    int const product_overflow = product < -DP4_ESP_MAC_LIMIT || product >= DP4_ESP_MAC_LIMIT;
    if (got.acc != want || got.overflow != (uint8_t)overflow || dp4_esp_mach(got) != want_mach ||
        got.acc != swapped.acc || got.overflow != swapped.overflow || replaced.acc != product ||
        replaced.overflow != (uint8_t)product_overflow) {
      if (differing < SHOWN) {
        printf("     MAC %06" PRIx32 " x %06" PRIx32 " << %u + %" PRId64 " -> %" PRId64
               " (%u) mach %06" PRIx32 ", want %" PRId64 " (%u) %06" PRIx32 "\n",
               c, d, shift, acc_in, got.acc, (unsigned)got.overflow, dp4_esp_mach(got), want,
               (unsigned)overflow, want_mach);
      }
      differing++;
    }
  }
  return report("random multiplier, floor MACH and operand order", differing);
}

/* ----------------------------------------------------------------------- skip */

/* The datasheet's mask codes are read here as the condition under which a
 * skippable step executes, with NOT inverting it. Its last two rows are named
 * the other way round: mask 0x04 is NOT with no flag, so it skips every step,
 * and mask 0x00 skips none. */
static bool holds_true(uint8_t ccr) {
  (void)ccr;
  return true;
}

static bool holds_false(uint8_t ccr) {
  (void)ccr;
  return false;
}

static bool holds_eq(uint8_t ccr) { return (ccr & DP4_ESP_CC_Z) != 0u; }
static bool holds_ne(uint8_t ccr) { return (ccr & DP4_ESP_CC_Z) == 0u; }
static bool holds_neg(uint8_t ccr) { return (ccr & DP4_ESP_CC_N) != 0u; }
static bool holds_pos(uint8_t ccr) { return (ccr & DP4_ESP_CC_N) == 0u; }
static bool holds_ov(uint8_t ccr) { return (ccr & DP4_ESP_CC_V) != 0u; }
static bool holds_ovc(uint8_t ccr) { return (ccr & DP4_ESP_CC_V) == 0u; }
static bool holds_lo(uint8_t ccr) { return (ccr & DP4_ESP_CC_C) != 0u; }
static bool holds_hs(uint8_t ccr) { return (ccr & DP4_ESP_CC_C) == 0u; }
static bool holds_ls(uint8_t ccr) { return (ccr & (DP4_ESP_CC_C | DP4_ESP_CC_Z)) != 0u; }
static bool holds_hi(uint8_t ccr) { return (ccr & (DP4_ESP_CC_C | DP4_ESP_CC_Z)) == 0u; }
static bool holds_lt(uint8_t ccr) { return (ccr & DP4_ESP_CC_LT) != 0u; }
static bool holds_gte(uint8_t ccr) { return (ccr & DP4_ESP_CC_LT) == 0u; }
static bool holds_lte(uint8_t ccr) { return (ccr & (DP4_ESP_CC_LT | DP4_ESP_CC_Z)) != 0u; }
static bool holds_gt(uint8_t ccr) { return (ccr & (DP4_ESP_CC_LT | DP4_ESP_CC_Z)) == 0u; }

struct skip_case {
  const char *name;
  uint8_t cmr;
  bool (*holds)(uint8_t ccr);
};

static const struct skip_case k_skip_cases[] = {
    {"EQ", 0x0cu, holds_eq},
    {"NEQ", 0x08u, holds_ne},
    {"NEG", 0x84u, holds_neg},
    {"POS", 0x80u, holds_pos},
    {"OV", 0x24u, holds_ov},
    {"OVC", 0x20u, holds_ovc},
    {"LO", 0x44u, holds_lo},
    {"HS", 0x40u, holds_hs},
    {"LS", 0x4cu, holds_ls},
    {"HI", 0x48u, holds_hi},
    {"LT", 0x14u, holds_lt},
    {"GTE", 0x10u, holds_gte},
    {"LTE", 0x1cu, holds_lte},
    {"GT", 0x18u, holds_gt},
    {"skip always", 0x04u, holds_false},
    {"skip never", 0x00u, holds_true},
};

static unsigned check_skip(void) {
  unsigned differing = 0;
  /* Every CCR byte: flag bits the mask does not name, and the NOT bit in CCR
   * itself, must have no effect. Flipping NOT in CMR must flip the decision. */
  for (unsigned byte = 0; byte < 256u; byte++) {
    uint8_t const ccr = (uint8_t)byte;
    for (size_t i = 0; i < sizeof k_skip_cases / sizeof k_skip_cases[0]; i++) {
      struct skip_case const *const c = &k_skip_cases[i];
      bool const want = !c->holds(ccr);
      if (dp4_esp_skips(ccr, c->cmr) != want ||
          dp4_esp_skips(ccr, (uint8_t)(c->cmr ^ DP4_ESP_CC_NOT)) == want) {
        if (differing < SHOWN) {
          printf("     %s ccr=%02x cmr=%02x skips=%d want %d\n", c->name, ccr, c->cmr,
                 (int)dp4_esp_skips(ccr, c->cmr), (int)want);
        }
        differing++;
      }
    }
  }
  return report("the datasheet's 16 masks over every CCR byte", differing);
}

/* -------------------------------------------------------------------- MEMSIZ */

struct memsiz_case {
  uint32_t value;
  unsigned shift;
  uint32_t mask;
  uint32_t increment;
};

static const struct memsiz_case k_memsiz_cases[] = {
    {0x000000u, 0, 0xffffffu, 0x0000001u},
    {0x000001u, 1, 0xfffffeu, 0x0000002u},
    {0x000002u, 0, 0xffffffu, 0x0000001u}, /* low bit clear: no address bit */
    {0x000003u, 2, 0xfffffcu, 0x0000004u},
    {0x000007u, 3, 0xfffff8u, 0x0000008u},
    {0x00000fu, 4, 0xfffff0u, 0x0000010u},
    {0x00001fu, 5, 0xffffe0u, 0x0000020u},
    {0x00003fu, 6, 0xffffc0u, 0x0000040u},
    {0x00007fu, 7, 0xffff80u, 0x0000080u},
    {0x0000ffu, 8, 0xffff00u, 0x0000100u}, /* DP/4 program images */
    {0x0001ffu, 9, 0xfffe00u, 0x0000200u},
    {0x0003ffu, 10, 0xfffc00u, 0x0000400u},
    {0x0007ffu, 11, 0xfff800u, 0x0000800u},
    {0x0000feu, 0, 0xffffffu, 0x0000001u},
    {0x0000fdu, 1, 0xfffffeu, 0x0000002u},
    {0x00ffffu, 16, 0xff0000u, 0x0010000u}, /* 8 address bits */
    {0x01ffffu, 17, 0xfe0000u, 0x0020000u},
    {0xff0000u, 0, 0xffffffu, 0x0000001u},
    {0xff00ffu, 8, 0xffff00u, 0x0000100u}, /* bits above 23 are ignored */
    {0x7fffffu, 23, 0x800000u, 0x0800000u},
    {0xffffffu, 24, 0x000000u, 0x1000000u},
};

static unsigned check_memsiz(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_memsiz_cases / sizeof k_memsiz_cases[0]; i++) {
    struct memsiz_case const *const c = &k_memsiz_cases[i];
    dp4_esp_memsiz const got = dp4_esp_memsiz_decode(c->value);
    if (got.shift != c->shift || got.mask != c->mask || got.increment != c->increment) {
      if (differing < SHOWN) {
        printf("     MEMSIZ %06" PRIx32 " -> shift %u mask %06" PRIx32 " increment %06" PRIx32
               ", want %u %06" PRIx32 " %06" PRIx32 "\n",
               c->value, got.shift, got.mask, got.increment, c->shift, c->mask, c->increment);
      }
      differing++;
    }
  }
  /* v ^ (v + 1) is a run of ones one bit longer than the run of low ones in v,
   * so counting them through that difference is an independent count. */
  for (uint32_t value = 0; value <= DP4_ESP_WORD_MASK; value++) {
    uint32_t bits = (value ^ (value + 1u)) >> 1;
    unsigned want = 0;
    while (bits != 0u) {
      bits &= bits - 1u;
      want++;
    }
    dp4_esp_memsiz const got = dp4_esp_memsiz_decode(value);
    if (got.shift != want || got.increment != 1u << want ||
        got.mask != (DP4_ESP_WORD_MASK & ~((1u << want) - 1u))) {
      if (differing < SHOWN) {
        printf("     MEMSIZ %06" PRIx32 " -> shift %u, want %u\n", value, got.shift, want);
      }
      differing++;
    }
  }
  return report("MEMSIZ vectors and all 2^24 decodes", differing);
}

/* -------------------------------------------------------- delay and tables */

struct address_case {
  uint32_t base;   /* DBASE, or ABASE/BBASE for the table form */
  uint32_t offset; /* the offset GPR */
  uint32_t dlength;
  uint32_t memsiz;
  uint32_t delay; /* delay line address */
  uint32_t table; /* table A/B address */
};

static const struct address_case k_address_cases[] = {
    {0x000000u, 0x000000u, 0xffffffu, 0x0000ffu, 0x0000u, 0x0000u},
    {0x000000u, 0x000100u, 0xffffffu, 0x0000ffu, 0x0001u, 0x0001u},
    {0x000000u, 0x000080u, 0xffffffu, 0x0000ffu, 0x0000u, 0x0000u},
    {0xffffffu, 0x000100u, 0xffffffu, 0x0000ffu, 0x0000u, 0x0000u},
    {0x000100u, 0xffffffu, 0xffffffu, 0x0000ffu, 0x0000u, 0x0000u},
    {0xffff00u, 0x000000u, 0xffffffu, 0x0000ffu, 0xffffu, 0xffffu},
    {0xffff00u, 0x000200u, 0xffffffu, 0x0000ffu, 0x0001u, 0x0001u},
    {0x000200u, 0xffff00u, 0xffffffu, 0x0000ffu, 0x0001u, 0x0001u},
    {0x0000ffu, 0x000180u, 0xffffffu, 0x0000ffu, 0x0001u, 0x0001u},
    {0xffffffu, 0x0001f0u, 0xffffffu, 0x0000ffu, 0x0000u, 0x0000u},
    {0x12340fu, 0x0002f8u, 0xffffffu, 0x0000ffu, 0x1236u, 0x1236u},
    {0x000100u, 0x000100u, 0x0000ffu, 0x0000ffu, 0x0000u, 0x0002u},
    {0x010000u, 0x000000u, 0xffffffu, 0x00ffffu, 0x0001u, 0x0001u},
    {0x100000u, 0x000000u, 0xffffffu, 0x00ffffu, 0x0010u, 0x0010u},
    {0x010000u, 0xff0000u, 0xffffffu, 0x00ffffu, 0x0000u, 0x0000u},
    {0x000000u, 0xfffffdu, 0xffffffu, 0x000003u, 0x3fffffu, 0x3fffffu},
    {0x010000u, 0x020000u, 0xffffffu, 0x00ffffu, 0x0003u, 0x0003u},
};

static unsigned check_address(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_address_cases / sizeof k_address_cases[0]; i++) {
    struct address_case const *const c = &k_address_cases[i];
    dp4_esp_memsiz const memsiz = dp4_esp_memsiz_decode(c->memsiz);
    uint32_t const delay = dp4_esp_delay_address(c->base, c->offset, c->dlength, memsiz);
    uint32_t const table = dp4_esp_table_address(c->base, c->offset, memsiz);
    if (delay != c->delay || table != c->table) {
      if (differing < SHOWN) {
        printf("     base %06" PRIx32 " offset %06" PRIx32 " dlength %06" PRIx32
               " MEMSIZ %06" PRIx32 ": delay %06" PRIx32 " table %06" PRIx32 ", want %06" PRIx32
               " %06" PRIx32 "\n",
               c->base, c->offset, c->dlength, c->memsiz, delay, table, c->delay, c->table);
      }
      differing++;
    }
  }
  /* Small lines keep the repeated-subtraction reference short. */
  for (uint32_t i = 0; i < RANDOM_CASES / 8u; i++) {
    dp4_esp_memsiz const memsiz = dp4_esp_memsiz_decode(0x0000ffu);
    uint32_t const dlength = (next_random() & 0xffu) * 0x100u + 0xffu;
    uint32_t const span = (dlength >> 8) + 1u;
    uint32_t const base = random_word();
    uint32_t const offset = random_word();
    uint32_t const sum = (dp4_esp_word(base) >> 8) + (dp4_esp_word(offset) >> 8);
    uint32_t remainder = sum;
    while (remainder >= span) {
      remainder -= span;
    }
    uint32_t const want_delay = remainder;
    uint32_t const want_table = sum & 0xffffu;
    uint32_t const got_delay = dp4_esp_delay_address(base, offset, dlength, memsiz);
    uint32_t const got_table = dp4_esp_table_address(base, offset, memsiz);
    /* A masked address can only reach the bits the mask keeps. */
    if (got_delay != want_delay || got_table != want_table ||
        got_delay > (DP4_ESP_WORD_MASK >> memsiz.shift) ||
        got_table > (DP4_ESP_WORD_MASK >> memsiz.shift)) {
      if (differing < SHOWN) {
        printf("     base %06" PRIx32 " offset %06" PRIx32 " dlength %06" PRIx32
               ": delay %06" PRIx32 " (want %06" PRIx32 ") table %06" PRIx32 " (want %06" PRIx32
               ")\n",
               base, offset, dlength, got_delay, want_delay, got_table, want_table);
      }
      differing++;
    }
  }
  return report("delay and table addresses", differing);
}

struct dbase_case {
  uint32_t dbase;
  uint32_t dlength;
  uint32_t memsiz;
  uint32_t next;
};

static const struct dbase_case k_dbase_cases[] = {
    {0x000100u, 0xffffffu, 0x0000ffu, 0x000000u},
    {0x0000ffu, 0xffffffu, 0x0000ffu, 0xffffffu},
    {0xffffffu, 0xffffffu, 0x0000ffu, 0xfffeffu},
    {0x000000u, 0xffffffu, 0x0000ffu, 0xffffffu},
    {0x010000u, 0xffffffu, 0x00ffffu, 0x000000u},
    {0x00ffffu, 0xffffffu, 0x00ffffu, 0xffffffu},
    /* A one-word line can only ever hold DLENGTH. */
    {0xffffffu, 0xffffffu, 0xffffffu, 0xffffffu},
    {0x7fffffu, 0x123456u, 0xffffffu, 0x123456u},
};

static unsigned check_dbase(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_dbase_cases / sizeof k_dbase_cases[0]; i++) {
    struct dbase_case const *const c = &k_dbase_cases[i];
    dp4_esp_memsiz const memsiz = dp4_esp_memsiz_decode(c->memsiz);
    uint32_t const got = dp4_esp_dbase_step(c->dbase, c->dlength, memsiz);
    if (got != c->next) {
      if (differing < SHOWN) {
        printf("     DBASE %06" PRIx32 " with MEMSIZ %06" PRIx32 " -> %06" PRIx32
               ", want %06" PRIx32 "\n",
               c->dbase, c->memsiz, got, c->next);
      }
      differing++;
    }
  }
  /* One full cycle of a DP/4 line: a step per program pass, every value one
   * increment below DLENGTH plus a multiple of the increment, and the same value
   * again after the whole line. */
  {
    dp4_esp_memsiz const memsiz = dp4_esp_memsiz_decode(0x0000ffu);
    uint32_t dbase = 0xffffffu;
    uint32_t const passes = 0x10000u;
    int out_of_line = 0;
    for (uint32_t pass = 0; pass < passes; pass++) {
      dbase = dp4_esp_dbase_step(dbase, 0xffffffu, memsiz);
      if (dbase > 0xffffffu || (0xffffffu - dbase) % memsiz.increment != 0u) {
        out_of_line = 1;
      }
    }
    if (out_of_line != 0 || dbase != 0xffffffu) {
      printf("     a DP/4 line does not cycle back after %" PRIu32 " passes, ends at %06" PRIx32
             "\n",
             passes, dbase);
      differing++;
    }
  }
  return report("DBASE step and a whole delay line cycle", differing);
}

/* -------------------------------------------------------------------- DIL/DOL */

struct dword_case {
  uint16_t word;
  uint32_t dil;
};

static const struct dword_case k_dil_cases[] = {
    {0x0000u, 0x000000u}, {0x0001u, 0x000100u}, {0x00ffu, 0x00ff00u}, {0x0100u, 0x010000u},
    {0x7fffu, 0x7fff00u}, {0x8000u, 0x800000u}, {0xffffu, 0xffff00u},
};

struct dol_case {
  uint32_t value;
  uint16_t word;
};

/* The negative cases are the floor: truncation toward zero would store 0xff01,
 * 0x8001 and one 0x0100 step up from the values below. */
static const struct dol_case k_dol_cases[] = {
    {0x000000u, 0x0000u},   {0x0000ffu, 0x0000u}, {0x000100u, 0x0001u}, {0x0001ffu, 0x0001u},
    {0x7fffffu, 0x7fffu},   {0x800000u, 0x8000u}, {0x800001u, 0x8000u}, {0xff0000u, 0xff00u},
    {0xff00ffu, 0xff00u},   {0xffff00u, 0xffffu}, {0xfffffeu, 0xffffu}, {0xffffffu, 0xffffu},
    {0xff123456u, 0x1234u}, {0x00abcdu, 0x00abu},
};

static unsigned check_dwords(void) {
  unsigned differing = 0;
  for (size_t i = 0; i < sizeof k_dil_cases / sizeof k_dil_cases[0]; i++) {
    uint32_t const got = dp4_esp_dil(k_dil_cases[i].word);
    if (got != k_dil_cases[i].dil) {
      if (differing < SHOWN) {
        printf("     DIL %04x -> %06" PRIx32 ", want %06" PRIx32 "\n", k_dil_cases[i].word, got,
               k_dil_cases[i].dil);
      }
      differing++;
    }
  }
  for (size_t i = 0; i < sizeof k_dol_cases / sizeof k_dol_cases[0]; i++) {
    uint16_t const got = dp4_esp_dol(k_dol_cases[i].value);
    if (got != k_dol_cases[i].word) {
      if (differing < SHOWN) {
        printf("     DOL %06" PRIx32 " -> %04x, want %04x\n", k_dol_cases[i].value, got,
               k_dol_cases[i].word);
      }
      differing++;
    }
  }
  /* Every 16-bit word survives DIL -> DOL unchanged. */
  for (uint32_t word = 0; word <= 0xffffu; word++) {
    uint16_t const back = dp4_esp_dol(dp4_esp_dil((uint16_t)word));
    if (back != (uint16_t)word) {
      if (differing < SHOWN) {
        printf("     word %04" PRIx32 " comes back as %04x\n", word, back);
      }
      differing++;
    }
  }
  /* Floor, not truncation: what the store leaves in memory never exceeds the
   * value, and the loss is less than one RAM word. */
  for (uint32_t i = 0; i < RANDOM_CASES; i++) {
    uint32_t const value = random_word();
    int64_t const exact = dp4_esp_sext24(value);
    int64_t const stored = dp4_esp_sext24(dp4_esp_dil(dp4_esp_dol(value)));
    int64_t const want =
        exact < 0 && exact % 256 != 0 ? (exact / 256 - 1) * 256 : (exact / 256) * 256;
    if (stored != want || stored > exact || exact - stored >= 256) {
      if (differing < SHOWN) {
        printf("     DOL %06" PRIx32 " stores %" PRId64 ", want %" PRId64 "\n", value, stored,
               want);
      }
      differing++;
    }
  }
  return report("DIL/DOL boundaries, round trip and floor", differing);
}

static unsigned check_dol_fifo(void) {
  dp4_esp_state st = {0};
  int16_t delay[3] = {0};
  dp4_esp_dol_push(&st, 0x123400);
  dp4_esp_ram_finish(&st, (dp4_esp_ram_cycle){0, 1, 0}, delay);
  dp4_esp_ram_finish(&st, (dp4_esp_ram_cycle){1, 1, 0}, delay);
  dp4_esp_dol_push(&st, 0x456700);
  dp4_esp_ram_finish(&st, (dp4_esp_ram_cycle){0, 2, 0}, delay);
  dp4_esp_ram_finish(&st, (dp4_esp_ram_cycle){2, 1, 0}, delay);
  return report("empty DOL repeats the last word after a store or dump",
                delay[0] != 0x1234 || delay[1] != 0x1234 || delay[2] != 0x4567);
}

int main(void) {
  unsigned differing = 0;
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("ESP arithmetic checks\n");
  differing += check_word();
  differing += check_ccr_set();
  differing += check_add();
  differing += check_add_raw();
  differing += check_sub();
  differing += check_add_random();
  differing += check_sub_random();
  differing += check_abs();
  differing += check_asl();
  differing += check_mac();
  differing += check_mac_random();
  differing += check_skip();
  differing += check_memsiz();
  differing += check_address();
  differing += check_dbase();
  differing += check_dwords();
  differing += check_dol_fifo();
  printf("esp-math        %s\n", differing == 0 ? "PASS" : "FAIL");
  return differing == 0 ? 0 : 1;
}
