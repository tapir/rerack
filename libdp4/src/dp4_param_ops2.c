/* The parameter VM's second opcode group, one function per handler shape. See
 * dp4_param_ops2.h for the program layouts and dp4_param.h for the record the
 * interpreter keeps. */

#include "dp4_param_ops2.h"

#include <stddef.h>

/* The ten bank-9 targets op $02's operand words hold, from the parameter records:
 *
 *   $37e5  Rotating Spkr, the motor level into GPR $b1
 *   $3833  Rotating Spkr, the speed byte into GPR $6c, pair at $fe-3
 *   $383d  the same with the pair at $fe-2
 *   $3847  the same with the pair at $fe-1, then runs the program at $382c
 *   $3872  Tempo Delay, a pitch coefficient into GPR $1f, pair at $fe-3
 *   $3879  the same with the pair at $fe-2
 *   $387f  the same with the pair at $fe-1
 *   $3884  the same with the pair at $fe
 *   $3b3c  3.3 sec DDL 2U, the delay time, a state machine over GPR $39
 *   $3bf6  3.3 sec DDL 2U, a scaled time pair into GPR $1f of two windows
 *
 * Each is a routine in bank 9 that returns to the interpreter rather than a
 * stream the loader walks, so op $02 is a computed call and not $2b's load.
 */
uint16_t dp4_param_jump_target(uint8_t high, uint8_t low) {
  return (uint16_t)(((unsigned)high << 8) | (unsigned)low);
}

uint32_t dp4_param_negate(uint32_t staged) {
  /* $35ee complements $e5, $e6 and $e7 and carries the $e7 add one into the pair
   * above it, which is the negation of the 24-bit word the last op staged. */
  return (~(staged & 0xffffffu) + 1u) & 0xffffffu;
}

static uint32_t read24(const uint8_t *bytes) {
  return ((uint32_t)bytes[0] << 16) | ((uint32_t)bytes[1] << 8) | (uint32_t)bytes[2];
}

static uint16_t read16(const uint8_t *bytes) {
  return (uint16_t)(((unsigned)bytes[0] << 8) | (unsigned)bytes[1]);
}

static uint32_t read_curve(const uint8_t *table, unsigned index) {
  return read24(table + (3u * (size_t)index));
}

static unsigned clamp(unsigned value, unsigned limit) { return (value > limit) ? limit : value; }

/* $3626: the value `fraction` of the way from the entry at `entry` to the one
 * three bytes on. The handler subtracts the two 24-bit entries, complements a
 * falling difference instead of negating it, scales the magnitude by the byte
 * three times to keep a 24-bit product, and adds or complements-and-adds that
 * onto the entry, which makes a falling step land one lower than an exact
 * interpolation. */
static uint32_t interpolate(const uint8_t *entry, uint8_t fraction) {
  uint32_t const from = read24(entry);
  uint32_t const difference = (read24(entry + 3) - from) & 0xffffffu;
  bool const falling = (difference & 0x800000u) != 0u;
  uint32_t const magnitude = falling ? (~difference & 0xffffffu) : difference;
  /* $3654..$366b: three byte products, each added into the 24-bit word below it
   * and each 16-bit add losing its own carry out. */
  uint32_t const low = ((magnitude & 0xffu) * fraction) >> 8;
  uint32_t const middle = (low + (((magnitude >> 8) & 0xffu) * fraction)) & 0xffffu;
  uint32_t const top = ((middle >> 8) + (((magnitude >> 16) & 0xffu) * fraction)) & 0xffffu;
  uint32_t const product = (top << 8) | (middle & 0xffu);

  return (from + (falling ? (~product & 0xffffffu) : product)) & 0xffffffu;
}

uint32_t dp4_param_interp_246c(uint8_t knob, uint8_t fraction) {
  return interpolate(dp4_param_ops2_tab_246c + (3u * (size_t)clamp(knob, 5u)), fraction);
}

uint32_t dp4_param_interp_247b(uint8_t knob, uint8_t fraction) {
  /* $36a5 clamps past the end of the curve to entry 5, not to the last entry. */
  unsigned const index = (knob > 0x28u) ? 5u : (unsigned)knob;

  return interpolate(dp4_param_ops2_tab_247b + (3u * (size_t)index), fraction);
}

uint32_t dp4_param_curve_24f3(uint8_t knob) {
  return read_curve(dp4_param_ops2_tab_24f3, clamp(knob, 0x10u));
}

uint32_t dp4_param_curve_2302(uint8_t knob) {
  return dp4_param_table16_signed(dp4_param_tab_2302, (uint8_t)(knob + 0x30u));
}

uint32_t dp4_param_curve_2537(uint8_t knob) {
  /* $35aa puts the entry's high byte in $e5 and its low byte in both $e6 and
   * $e7. */
  uint32_t const entry = read16(dp4_param_ops2_tab_2537 + (2u * (size_t)clamp(knob, 0x23u)));

  return (entry << 8) | (entry & 0xffu);
}

uint32_t dp4_param_curve_25fc(uint8_t knob) { return read_curve(dp4_param_ops2_tab_25fc, knob); }

uint32_t dp4_param_curve_260b(uint8_t knob) { return read_curve(dp4_param_ops2_tab_260b, knob); }

uint32_t dp4_param_curve_26ad(uint8_t knob) { return read_curve(dp4_param_ops2_tab_26ad, knob); }

uint32_t dp4_param_curve_25c3(uint8_t knob) {
  return read_curve(dp4_param_ops2_tab_25c3, clamp(knob, 0x1cu));
}

/* $376e: a semitone byte and a signed fine byte as a curve index and weight. The
 * index is the semitone plus $0c, so -12..12 selects one of the 25 entries; a
 * negative fine steps the index down and the weight is the fine byte doubled, so
 * -128 lands on the entry below and -1 just under the selected one. A pair that
 * steps below entry 0 starts there, and a semitone of +12 pins entry $18 with no
 * weight at all. */
static unsigned interp_slot(uint8_t index, uint8_t *fraction) {
  unsigned slot = (unsigned)(uint8_t)(index + 0x0cu);
  unsigned weight = *fraction;

  if ((weight & 0x80u) != 0u) {
    slot = (slot - 1u) & 0xffu;
    if ((slot & 0x80u) != 0u) {
      slot = 0u;
      weight = 0u;
    }
  }
  if (slot >= 0x18u) {
    slot = 0x18u;
    weight = 0u;
  }
  *fraction = (uint8_t)(weight << 1);
  return slot;
}

uint32_t dp4_param_interp_276a(uint8_t index, uint8_t fraction) {
  unsigned const slot = interp_slot(index, &fraction);

  return interpolate(dp4_param_ops2_tab_276a + (3u * (size_t)slot), fraction);
}

uint32_t dp4_param_interp_27b8(uint8_t index, uint8_t fraction) {
  unsigned const slot = interp_slot(index, &fraction);

  return interpolate(dp4_param_ops2_tab_27b8 + (3u * (size_t)slot), fraction);
}

dp4_param_stream dp4_param_select_stream(uint8_t knob, uint8_t count, const uint8_t *entries) {
  dp4_param_stream out = {false, 0u};

  if (knob < count) {
    out.loads = true;
    out.address = read16(entries + (2u * (size_t)knob));
  }
  return out;
}
