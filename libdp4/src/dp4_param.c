/* The parameter VM's arithmetic, one function per handler shape. See dp4_param.h
 * for the record and program layouts these decode. */

#include "dp4_param.h"

#include <stddef.h>

unsigned dp4_param_write_step(uint8_t op) { return (unsigned)(op >> 6); }

unsigned dp4_param_mix_record_step(uint8_t op) { return (op & 0x40u) != 0u ? 1u : 0u; }

uint32_t dp4_param_table24(const uint8_t *table, uint8_t knob) {
  const uint8_t *entry = table + (3u * (size_t)knob);

  return ((uint32_t)entry[0] << 16) | ((uint32_t)entry[1] << 8) | (uint32_t)entry[2];
}

static uint16_t be16(const uint8_t *entry) {
  return (uint16_t)(((unsigned)entry[0] << 8) | (unsigned)entry[1]);
}

uint32_t dp4_param_table16_signed(const uint8_t *table, uint8_t knob) {
  bool const negative = (knob & 0x80u) != 0u;
  /* $35cf adds $30 to a negative knob before indexing, so the knob's second half
   * reads further into the same table. */
  uint8_t const index = negative ? (uint8_t)(knob + 0x30u) : knob;
  uint32_t const value = (uint32_t)be16(table + (2u * (size_t)index));

  return negative ? value : value << 8;
}

void dp4_param_gain_words(uint8_t level, uint8_t extra, const dp4_param_gain term[3],
                          uint32_t word[3]) {
  uint8_t const raised = (uint8_t)(level + extra);

  for (unsigned i = 0u; i < 3u; ++i) {
    uint32_t const scale = (i == 0u) ? level : raised;
    /* $37b5 keeps bits 23..8 of (level << 16 | hi << 8 | lo) * level: hi*level
     * plus the carry out of the low byte's product, and $34ee then adds the
     * term's offset in 16 bits. */
    uint32_t const carry = ((uint32_t)term[i].lo * scale) >> 8;
    uint32_t const middle = ((uint32_t)term[i].hi * scale) + carry;

    word[i] = ((middle + (uint32_t)term[i].offset) & 0xffffu) << 8;
  }
}

/* The handlers add in 8 bits and keep the sum only when that add carried, which
 * is base minus the addend's complement clamped at zero: a sum past $ff keeps its
 * low byte, anything else becomes zero. */
static uint8_t mix_subtract(uint8_t base, uint8_t addend) {
  unsigned const sum = (unsigned)base + (unsigned)addend;

  return (sum > 0xffu) ? (uint8_t)sum : 0u;
}

dp4_param_mix dp4_param_mix_step(const uint8_t *curve, dp4_param_mix_record record, uint8_t level,
                                 uint8_t balance) {
  dp4_param_mix out;
  /* $3380: the knob taper of the record's code byte shifts the taper of the
   * knob, and each channel's curve entry shifts that again. */
  uint8_t const base = mix_subtract(dp4_param_tab_2903[level], dp4_param_tab_2903[record.code]);
  uint8_t const first = mix_subtract(base, curve[balance]);
  /* $33bb negates the balance before adding $7f, so a balance past $7f wraps
   * into the far end of the curve. */
  uint8_t const second = mix_subtract(base, curve[(uint8_t)(0x7fu - balance)]);

  out.staged[0] = be16(dp4_param_tab_2983 + (2u * (size_t)first));
  out.staged[1] = be16(dp4_param_tab_2983 + (2u * (size_t)second));
  out.word[0] = (uint32_t)out.staged[0] << 8;
  out.word[1] = (uint32_t)out.staged[1] << 8;
  out.writes_gpr = (record.flags & 0x90u) == 0u;
  return out;
}
