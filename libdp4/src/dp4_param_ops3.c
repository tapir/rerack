/* Group 3 of the parameter VM's ops: the curve, switch and delay-time reads. See
 * dp4_param_ops3.h for the op numbers, the program layouts, the tables and the
 * algorithms that use each one. */

#include "dp4_param_ops3.h"

#include <stddef.h>

#include "dp4_param.h"

static uint16_t be16(const uint8_t *entry) {
  return (uint16_t)(((unsigned)entry[0] << 8) | (unsigned)entry[1]);
}

static uint32_t be24(const uint8_t *entry) {
  return ((uint32_t)entry[0] << 16) | ((uint32_t)entry[1] << 8) | (uint32_t)entry[2];
}

/* $3717: the entry in the word's low two bytes, $E5 cleared. */
uint32_t dp4_param_ops3_table16(const uint8_t *table, uint8_t knob) {
  return be16(table + (2u * (size_t)knob));
}

/* $356e sends a zero knob to $35aa, which holds the entry in the top two bytes with
 * its low byte repeated in $E7, and every other knob into $3717. */
uint32_t dp4_param_ops3_table16_or_full(const uint8_t *table, uint8_t knob) {
  uint32_t const entry = be16(table + (2u * (size_t)knob));

  return (knob == 0u) ? (entry << 8) | (entry & 0xffu) : entry;
}

uint32_t dp4_param_ops3_table16_repeat(const uint8_t *table, uint8_t knob) {
  /* $36f4 and $3727 clamp the index at 35, the built-in limit the encoded value
   * window keeps a real record inside of. */
  uint32_t const entry = be16(table + (2u * (size_t)((knob > 35u) ? 35u : knob)));

  return (entry << 8) | (entry & 0xffu);
}

uint32_t dp4_param_ops3_table24_biased(const uint8_t *table, uint8_t knob) {
  /* $35c1 adds $60 in 8 bits: a signed threshold byte $a0..$00 lands at 0..$60. */
  uint8_t const index = (uint8_t)(knob + 0x60u);

  return be24(table + (3u * (size_t)index));
}

uint32_t dp4_param_ops3_rail(uint8_t knob) {
  /* $37a4 puts $ff in $E6/$E7 and half of it in $E5, or clears all three. */
  return (knob == 0u) ? 0u : 0x7fffffu;
}

uint32_t dp4_param_ops3_scaled_word(uint16_t value, uint8_t hundredths, uint16_t offset) {
  /* $37ca multiplies by $8e and shifts the 24-bit product right twice, and $349f
   * adds the low 16 bits of that to the next byte's hundredths share. */
  uint32_t const scaled = ((uint32_t)0x8eu * (uint32_t)value) >> 2u;
  uint32_t const share = ((uint32_t)0x5bu * (uint32_t)hundredths) >> 8u;
  uint32_t const total = (scaled & 0xffffu) + share + (uint32_t)offset;

  return (total & 0xffffu) << 8u;
}

uint32_t dp4_param_ops3_interp(const uint8_t *table, uint8_t index, uint8_t fraction,
                               uint8_t last_index) {
  const uint8_t *entry;
  uint16_t base_low;
  uint16_t next_low;
  uint32_t word;
  uint8_t high;
  uint8_t mid;
  uint8_t low;
  bool negative;

  if (index > last_index)
    index = last_index;
  entry = table + (3u * (size_t)index);

  /* $362d: the next entry less this one, in 24 bits and then complemented when
   * negative, which is one short of the span's magnitude. */
  base_low = (uint16_t)(((unsigned)entry[1] << 8) | (unsigned)entry[2]);
  next_low = (uint16_t)(((unsigned)entry[4] << 8) | (unsigned)entry[5]);
  high = (uint8_t)((unsigned)entry[3] - (unsigned)entry[0] - (next_low < base_low ? 1u : 0u));
  mid = (uint8_t)(((unsigned)next_low - (unsigned)base_low) >> 8);
  low = (uint8_t)((unsigned)next_low - (unsigned)base_low);
  negative = (high & 0x80u) != 0u;
  if (negative) {
    high = (uint8_t)~high;
    mid = (uint8_t)~mid;
    low = (uint8_t)~low;
  }

  /* $3656..$366b: fraction times the span in three 8x8 products. $3659 stores the
   * low product's high byte in $E7 of the cleared $E6/$E7 pair, so the $3660 add of
   * that pair carries it into the middle byte: the word is the span times the
   * fraction, shifted right eight. */
  {
    uint32_t const span = ((uint32_t)high << 16) | ((uint32_t)mid << 8) | (uint32_t)low;

    word = ((uint32_t)fraction * span) >> 8u;
  }
  if (negative)
    word = ~word & 0xffffffu;

  /* $3688 adds the entry the interpolation started from, in 24 bits. */
  return (word + be24(entry)) & 0xffffffu;
}
