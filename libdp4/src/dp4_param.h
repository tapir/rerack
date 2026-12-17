/* The DP/4 host's parameter VM: how a knob value becomes the 24-bit words the
 * ESP units run on.
 *
 * The HD6303R OS keeps one 60-byte record per ESP unit. A record names a window
 * (+$24, one of $0800/$0A00/$0C00/$0E00), the unit's 34-byte value array (+$1E)
 * and a list of parameter records (+$09). After a load, $CC08 walks that list
 * and runs each parameter record's program through the interpreter at $CBE2.
 * The interpreter sets $503B to the op byte, points $EE at the window and $FE
 * at the knob value inside the value array, and calls the handler the op number
 * selects from the 61-word table at CPU $319D, ROM bank 9.
 *
 * A program is a byte string; each op consumes the op byte plus the bytes its
 * handler reads. Flags live in the op byte's bits 7..6: the value is 1..3 and
 * the write goes to the window that many $200-byte steps past $EE, so a
 * multi-chip algorithm's knob reaches the next units. Bits 5..0 are the op
 * number, and 0 or anything from $3D ends the program.
 *
 * The handlers read their table pointer, scale and offset from the program
 * bytes, so a decoded call takes those bytes as arguments rather than parsing
 * anything here. The tables themselves come from gen_param_tables.py.
 *
 * Program layouts this module implements, in bytes after the op byte:
 *
 *   op $3c  ($36b3)  [gpr] [table $xxyy]            3 bytes, 1 write
 *   op $1c  ($35c9)  [gpr]                          1 byte,  1 write
 *   op $30  ($34c3)  3 x [gpr] [scale $xxyy] [add $xxyy]
 *                                                   15 bytes, 3 writes
 *   op $31  ($34b4)  as $30, but the knob bytes come from $FE-2 and $FE
 *   op $17  ($335a)  [gpr] [gpr]                    2 bytes, 2 writes
 *   op $18  ($334d)  as $17, but the knob bytes come from $FE-1 and $FE
 *   op $3a  ($3345)  as $17 with the other mix curve
 *   op $3b  ($3338)  as $3a, but the knob bytes come from $FE-1 and $FE
 *
 * The word a write carries is built in the direct page at $E5 (high), $E6 and
 * $E7 (low) and handed to the OS routine $C5A9, which selects GPR B of window
 * X, writes the three bytes and reads them back. Every function here returns
 * that 24-bit word; nothing writes to a GPR.
 *
 * Every function is pure: no allocation, no global state, no I/O.
 */
#ifndef DP4_PARAM_H
#define DP4_PARAM_H

#include <stdbool.h>
#include <stdint.h>

/* A raw knob forced into the range its value byte holds, so a preset's stored byte survives
 * whether or not it lies inside the descriptor window. Both bounds are inclusive. */
static inline int dp4_param_clamp(int value, int low, int high) {
  return value < low ? low : value > high ? high : value;
}

/* The bank-9 slices the handlers index, 256 entries each at the op's stride.
 * Entry count and stride are the array size divided by the entry size; a table
 * runs into the next one past the extent its author meant, which is what the
 * ROM does and what the oracle check compares against. */
extern const uint8_t dp4_param_tab_2302[512]; /* 16-bit entries, big-endian */
extern const uint8_t dp4_param_tab_2803[256];
extern const uint8_t dp4_param_tab_2883[256];
extern const uint8_t dp4_param_tab_2903[256];
extern const uint8_t dp4_param_tab_2983[512]; /* 16-bit entries, big-endian */
extern const uint8_t dp4_param_tab_305f[768]; /* 24-bit entries, high byte first */
extern const uint8_t dp4_param_tab_30e3[768];
extern const uint8_t dp4_param_tab_3143[768];

/* How many $200-byte window steps past the record's own window the op byte sends
 * its GPR writes, 0..3: bits 7..6, the form $3217 decodes before the write. */
unsigned dp4_param_write_step(uint8_t op);

/* The unit record a mix op reads, as one window step: $3365 tests bit 6 alone,
 * so an op that writes the third or fourth unit computes its words from the
 * second unit's record. */
unsigned dp4_param_mix_record_step(uint8_t op);

/* op $3c ($36b3): the 24-bit table entry `knob` selects. `table` is the pointer
 * the program carries, one of the dp4_param_tab_* arrays above. */
uint32_t dp4_param_table24(const uint8_t *table, uint8_t knob);

/* op $1c ($35c9): a 16-bit table entry scaled into the word. A knob below $80
 * takes entry `knob` and puts it in the high half; from $80 up the knob is
 * negative, so it takes entry knob+$30 (wrapping) and puts it in the low half
 * with the sign byte cleared. */
uint32_t dp4_param_table16_signed(const uint8_t *table, uint8_t knob);

/* One term of an op $30/$31 step: a 24-bit multiplier the program carries and
 * the 16-bit offset it adds afterwards. */
typedef struct dp4_param_gain {
  uint8_t hi;      /* program byte +1, the multiplier's middle byte */
  uint8_t lo;      /* program byte +2, its low byte */
  uint16_t offset; /* program bytes +3..+4 */
} dp4_param_gain;

/* op $30 ($34c3) and $31 ($34b4): the three words one step writes. The knob
 * level is `level` for the first, and `level` plus `extra` (byte-wrapping) for
 * the second and third; each is multiplied by its own 24-bit term and the term's
 * offset is added.
 *
 * The word is ((level << 16 | hi << 8 | lo) * level) >> 8 plus the offset: the
 * 16-bit middle of the 24x8 product, in the top two bytes of the word with the
 * low byte clear. */
void dp4_param_gain_words(uint8_t level, uint8_t extra, const dp4_param_gain term[3],
                          uint32_t word[3]);

/* The unit-record bytes the mix ops read: the flags word that decides whether
 * the GPR write happens, and the byte at +$32 that shifts the knob taper. */
typedef struct dp4_param_mix_record {
  uint8_t flags; /* record +$00 */
  uint8_t code;  /* record +$32 */
} dp4_param_mix_record;

/* What one mix step produces. `staged` is the word written to record +$18 for the
 * first channel and to +$14 for the second; `word[0]` goes to the GPR the first
 * program byte names and `word[1]` to the second, in that order. When
 * `writes_gpr` holds, the same two words also go to +$16 and +$12. A suppressed
 * step skips the index bytes with the write, so $FC still points at them. */
typedef struct dp4_param_mix {
  uint16_t staged[2];
  uint32_t word[2];
  bool writes_gpr;
} dp4_param_mix;

/* op $17 ($335a), $18 ($334d), $3a ($3345) and $3b ($3338): the two words a
 * balance step writes. `curve` is the mix curve the op reads, $2803 for $17/$18
 * and $2883 for $3a/$3b; the knob taper and the level table are fixed.
 *
 * `code` shifts the taper: the level index is the taper of `level` less the
 * complement of the taper of `code`, and each channel is then that index less
 * the complement of its curve entry, both clamped at zero by the 8-bit add's
 * carry. `balance` moves between the channels: the first reads the curve at
 * `balance`, the second at $7f minus `balance`. */
dp4_param_mix dp4_param_mix_step(const uint8_t *curve, dp4_param_mix_record record, uint8_t level,
                                 uint8_t balance);

#endif /* DP4_PARAM_H */
