/* Group 1 of the parameter VM's ops: the value scalers and table reads. See
 * dp4_param_ops1.h for the op numbers, the program layouts and the algorithms that
 * use each one. */

#include "dp4_param_ops1.h"

#include <stddef.h>

#include "dp4_param.h"

static uint16_t be16(const uint8_t *entry) {
  return (uint16_t)(((unsigned)entry[0] << 8) | (unsigned)entry[1]);
}

/* The handlers put the knob in $E5 and leave $E6 and $E7 to the op. */
dp4_param_ops1_step dp4_param_ops1_signed_value(uint8_t knob) {
  dp4_param_ops1_step out = {{(uint32_t)knob << 16, 0u}, 1u};

  /* $325e adds one to the low byte for $80, the one value whose word would
   * otherwise be exactly the negative rail. */
  if (knob == 0x80u)
    out.word[0] |= 1u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_doubled_value(uint8_t knob) {
  uint32_t const doubled = (uint32_t)(uint8_t)(knob << 1);
  dp4_param_ops1_step const out = {{((uint32_t)knob << 16) | (doubled << 8) | doubled, 0u}, 1u};

  return out;
}

dp4_param_ops1_step dp4_param_ops1_negated_doubled_value(uint8_t knob) {
  uint32_t const negated = (uint32_t)(uint8_t)(0u - (unsigned)knob);
  uint32_t const doubled = (uint32_t)(uint8_t)(negated << 1);
  dp4_param_ops1_step const out = {{(negated << 16) | (doubled << 8) | doubled, 0u}, 1u};

  return out;
}

/* $35aa writes the entry's high byte to $E5, its low byte to $E6 and the same low
 * byte to $E7. */
dp4_param_ops1_step dp4_param_ops1_table_2002(uint8_t knob) {
  uint32_t const entry = be16(dp4_param_ops1_tab_2002 + (2u * (size_t)knob));
  dp4_param_ops1_step const out = {{(entry << 8) | (entry & 0xffu), 0u}, 1u};

  return out;
}

dp4_param_ops1_step dp4_param_ops1_table_2366(uint8_t knob) {
  const uint8_t *table = dp4_param_ops1_tab_2366;
  dp4_param_ops1_step out;

  /* $3557 switches to the entry $66 further in from $82 up, and $3717 keeps the
   * word in the low 16 bits while $35aa repeats the low byte in $E7. */
  if (knob < 0x82u) {
    out.word[0] = be16(table + (2u * (size_t)knob));
  } else {
    uint32_t const entry = be16(table + (2u * (size_t)(uint8_t)(knob - 0x66u)));
    out.word[0] = (entry << 8) | (entry & 0xffu);
  }
  out.word[1] = 0u;
  out.count = 1u;
  return out;
}

/* The pair ops add the knob byte to the table base, so `offset` is a byte offset
 * into 2-byte entries, and read the entry there and the one at its complement, which
 * is what $329c's negate-then-subtract-two reaches. */
static dp4_param_ops1_step pair(const uint8_t *table, uint8_t offset) {
  dp4_param_ops1_step out;

  out.word[0] = (uint32_t)be16(table + (size_t)offset) << 8;
  out.word[1] = (uint32_t)be16(table + (size_t)(uint8_t)(0xfeu - offset)) << 8;
  out.count = 2u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_pair_2102(uint8_t knob) {
  return pair(dp4_param_ops1_tab_2102, (uint8_t)(knob << 1));
}

dp4_param_ops1_step dp4_param_ops1_pair_2202(uint8_t knob) {
  return pair(dp4_param_ops1_tab_2202, (uint8_t)((knob + 0x80u) & 0xfeu));
}

dp4_param_ops1_step dp4_param_ops1_pair_2102_centred(uint8_t knob) {
  return pair(dp4_param_ops1_tab_2102, (uint8_t)((knob + 0x80u) & 0xfeu));
}

dp4_param_ops1_step dp4_param_ops1_scaled_pair(uint8_t level, uint8_t index) {
  /* $32ee doubles the 16-bit entry [level] reads and $3300 multiplies by its high
   * byte only, so the word is that byte times the 2-byte entry at the offset the
   * second knob byte picks; the product stays inside the 24 bits $330e writes. */
  uint32_t const doubled =
      ((uint32_t)be16(dp4_param_ops1_tab_2002 + (2u * (size_t)level)) << 1) & 0xffffu;
  uint32_t const factor = doubled >> 8;
  uint8_t const offset = (uint8_t)((index + 0x80u) & 0xfeu);
  dp4_param_ops1_step out;

  out.word[0] = factor * (uint32_t)be16(dp4_param_ops1_tab_2102 + (size_t)offset);
  out.word[1] =
      factor * (uint32_t)be16(dp4_param_ops1_tab_2102 + (size_t)(uint8_t)(0xfeu - offset));
  out.count = 2u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_value_and_complement(uint8_t knob) {
  dp4_param_ops1_step out = dp4_param_ops1_signed_value(knob);

  out.word[1] = (uint32_t)(uint8_t)(0x7fu - knob) << 16;
  out.count = 2u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_negated_value_and_complement(uint8_t knob) {
  dp4_param_ops1_step out = dp4_param_ops1_signed_value(knob);

  out.word[1] = (uint32_t)(uint8_t)(0u - (unsigned)knob) << 16;
  out.count = 2u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_value_and_delta(uint8_t knob, uint8_t limit,
                                                   uint8_t second_gpr) {
  dp4_param_ops1_step out = dp4_param_ops1_signed_value(knob);

  /* $33f5 returns on a zero second GPR byte without consuming it. */
  if (second_gpr != 0u) {
    /* $33fd adds the two bytes and tests the sum's own sign first: a sum of $80 or
     * more is either a signed overflow above $7f, which $3403 clamps to $7f, or a
     * negative sum that is not one, which $3407 zeroes; a sum below $80 passes
     * through, even when it wrapped there from a signed overflow. The handler then
     * subtracts the knob as an unsigned byte. */
    unsigned const wrapped = ((unsigned)knob + (unsigned)limit) & 0xffu;
    int const sum = (int)(int8_t)knob + (int)(int8_t)limit;
    unsigned const saturated = (wrapped < 0x80u) ? wrapped : ((sum > 0x7f) ? 0x7fu : 0u);

    out.word[1] = (uint32_t)(uint8_t)(saturated - (unsigned)knob) << 16;
    out.count = 2u;
  }
  return out;
}

dp4_param_ops1_step dp4_param_ops1_clamped_value(uint8_t knob, uint8_t low, uint8_t high) {
  /* $341c and $3423 compare as signed bytes, lower bound first. */
  int value = (int)(int8_t)knob;
  int const lowest = (int)(int8_t)low;
  int const highest = (int)(int8_t)high;
  dp4_param_ops1_step out;

  if (value < lowest)
    value = lowest;
  if (value > highest)
    value = highest;

  out.word[0] = (uint32_t)(uint8_t)value << 16;
  out.word[1] = (uint32_t)(uint8_t)(0u - (unsigned)(uint8_t)value) << 16;
  out.count = 2u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_scaled_value(uint16_t knob, uint16_t offset) {
  /* $37ca scales the 16-bit knob by $8e and shifts right twice; $3468 keeps the low
   * 16 bits and adds the step's offset to them. */
  uint32_t const scaled = ((uint32_t)knob * 0x8eu) >> 2;
  dp4_param_ops1_step const out = {{(((scaled & 0xffffu) + (uint32_t)offset) & 0xffffu) << 8, 0u},
                                   1u};

  return out;
}

dp4_param_ops1_step dp4_param_ops1_doubled_gain(uint8_t knob, dp4_param_gain term) {
  /* $34d9 loads the knob, doubles it and drops into the $30 gain block, which reads
   * one term and adds nothing to the level of the other two. */
  dp4_param_gain const terms[3] = {term, term, term};
  uint32_t words[3] = {0u, 0u, 0u};
  dp4_param_ops1_step out;

  dp4_param_gain_words((uint8_t)(knob << 1), 0u, terms, words);
  out.word[0] = words[0];
  out.word[1] = 0u;
  out.count = 1u;
  return out;
}

dp4_param_ops1_step dp4_param_ops1_scaled_gain(uint8_t knob, uint16_t scale) {
  /* $3578 adds 8 to the knob, the $37b5 multiply gives the 24-bit product with the
   * step's scale, and the two shifts right of five keep bits 28..5 of it. */
  uint32_t const level = (uint32_t)(uint8_t)(knob + 8u);
  uint32_t const product = level * (uint32_t)scale;
  dp4_param_ops1_step const out = {{(product >> 5) & 0xffffffu, 0u}, 1u};

  return out;
}
