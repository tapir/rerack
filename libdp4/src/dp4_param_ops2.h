/* The parameter VM's second opcode group: ops $02 and $1d..$2b.
 *
 * dp4_param.h carries the record and program layout, the write tail at $3217 and
 * the first group of handlers. This header adds the group whose handlers run
 * $3239..$3787, and it keeps to the same contract: every function takes the
 * record bytes and program bytes the handler would read and returns the 24-bit
 * word the handler would leave in $e5/$e6/$e7 for the write tail, or, for the two
 * ops that leave the interpreter, the description of where control goes. Nothing
 * here writes a GPR or touches the unit record.
 *
 * Program layouts this group implements, in bytes after the op byte:
 *
 *   op $02  ($3239)  [target $xxyy]                 2 bytes, no return
 *   op $1d  ($35ee)  [gpr]                          1 byte,  1 write
 *   op $1e  ($3617)  [gpr]                          1 byte,  1 write
 *   op $1f  ($36a1)  [gpr]                          1 byte,  1 write
 *   op $20  ($36c4)  [gpr]                          1 byte,  1 write
 *   op $21  ($35b5)  [gpr]                          1 byte,  1 write
 *   op $22  ($3700)  [gpr]                          1 byte,  1 write
 *   op $23  ($3733)  [gpr]                          1 byte,  1 write
 *   op $24  ($373c)  [gpr]                          1 byte,  1 write
 *   op $25  ($36e1)  [gpr]                          1 byte,  1 write
 *   op $26  ($3745)  [gpr]                          1 byte,  1 write
 *   op $27  ($374e)  [gpr]                          1 byte,  1 write
 *   op $28  ($3757)  [gpr]                          1 byte,  1 write
 *   op $29  ($375f)  [gpr]                          1 byte,  1 write
 *   op $2a  ($3768)  [gpr]                          1 byte,  1 write
 *   op $2b  ($3787)  [count] [count x $xxyy]        data, then no return
 *
 * Which byte of the value array each op reads is the handler's own $fe offset:
 * $1d negates what the last op staged and reads nothing, $20..$26 read $fe,
 * $1e/$1f read $fe and $fe+1, $27/$29 read $fe-1 and $fe, $28/$2a read $fe and
 * $fe+1, and $2b reads $fe alone.
 *
 * The tables these ops index are in dp4_param_tables_ops2.c, generated from bank
 * 9 by gen_param_tables.py. Every function is pure: no allocation, no global
 * state, no I/O.
 */
#ifndef DP4_PARAM_OPS2_H
#define DP4_PARAM_OPS2_H

#include <stdbool.h>
#include <stdint.h>

#include "dp4_param.h"

/* The bank-9 slices this group indexes, at the op's stride. Each is the byte
 * range its handler can reach, which runs past the curve its author wrote where
 * the clamp allows it; see the generator for the extent each one comes from. */
extern const uint8_t dp4_param_ops2_tab_246c[21];
extern const uint8_t dp4_param_ops2_tab_247b[126];
extern const uint8_t dp4_param_ops2_tab_24f3[51];
extern const uint8_t dp4_param_ops2_tab_2537[72];
extern const uint8_t dp4_param_ops2_tab_25c3[87];
extern const uint8_t dp4_param_ops2_tab_25fc[768];
extern const uint8_t dp4_param_ops2_tab_260b[768];
extern const uint8_t dp4_param_ops2_tab_26ad[768];
extern const uint8_t dp4_param_ops2_tab_276a[78];
extern const uint8_t dp4_param_ops2_tab_27b8[78];

/* op $02 ($3239): where the op transfers control. The handler loads the 16-bit
 * address the two program bytes hold and jumps to it with the value pointer, the
 * window and $5020 untouched; $fc stays on the address and the interpreter never
 * reads another op. `target` is one of the ten bank-9 addresses the parameter
 * records carry, listed in dp4_param_ops2.c. */
uint16_t dp4_param_jump_target(uint8_t high, uint8_t low);

/* op $1d ($35ee): the negation of the word the previous op left staged in
 * $e5/$e6/$e7, which the direct page carries from op to op and from program to
 * program, so a $1d that opens a program negates whatever the last parameter pass
 * left there. Alg 1, 2, 3, 12, 13, 17, 20, 22, 27, 29, 38..42, 45, 47, 50, 53
 * use it after an op that writes one half of a coefficient pair. */
uint32_t dp4_param_negate(uint32_t staged);

/* ops $1e ($3617) and $1f ($36a1): a 24-bit entry of the $246c or $247b curve,
 * interpolated towards the next entry by `fraction` (the byte at $fe+1). The knob
 * clamps at 5 and $28 respectively. Alg 12, 17, 20, 22, 29, 38..42, 47, 53 read
 * the $246c curve, alg 12, 13, 27, 41, 42, 45, 50 the $247b one. */
uint32_t dp4_param_interp_246c(uint8_t knob, uint8_t fraction);
uint32_t dp4_param_interp_247b(uint8_t knob, uint8_t fraction);

/* op $20 ($36c4): the 24-bit entry of the $24f3 curve the knob selects, clamped
 * at $10. Alg 12, 17, 20, 22, 29, 38..42, 47, 53. */
uint32_t dp4_param_curve_24f3(uint8_t knob);

/* op $21 ($35b5): op $1c's 16-bit $2302 lookup with $30 added to the knob before
 * the sign test, so its first half starts 48 entries in. Alg 7, 8, 12, 13, 17,
 * 19, 20, 22, 27, 29, 38..42, 45, 47, 50, 53, 54, 58. */
uint32_t dp4_param_curve_2302(uint8_t knob);

/* op $22 ($3700): the two-byte entry of the $2537 curve the knob selects, clamped
 * at $23, spread over the word's top two bytes with the entry's low byte
 * repeated in $e7. Alg 17, 41, 42. */
uint32_t dp4_param_curve_2537(uint8_t knob);

/* ops $23 ($3733), $24 ($373c) and $26 ($3745): the 24-bit entry of the $25fc,
 * $260b or $26ad curve the knob selects. None of the three clamps, so a knob past
 * the authored curve reads whatever follows it in bank 9. Alg 14, 17, 19, 20, 41,
 * 42, 57, 58 read $25fc, alg 13, 14, 17, 19, 20, 27, 41, 42, 50, 57, 58 read
 * $260b, and alg 7, 8, 19, 54, 58 read $26ad. */
uint32_t dp4_param_curve_25fc(uint8_t knob);
uint32_t dp4_param_curve_260b(uint8_t knob);
uint32_t dp4_param_curve_26ad(uint8_t knob);

/* op $25 ($36e1): the 24-bit entry of the $25c3 curve the knob selects, clamped
 * at $1c. Alg 12, 13, 27, 41, 42, 45, 50. */
uint32_t dp4_param_curve_25c3(uint8_t knob);

/* ops $27 ($374e), $28 ($3757), $29 ($375f) and $2a ($3768): the $276a or $27b8
 * curve interpolated towards its next entry. `index` is the byte the handler reads
 * first, `fraction` the one after it; together they are a signed offset from
 * entry $0c and a 7-bit weight, so $376e shifts the index down by one for a
 * negative weight, floors the pair at 0, caps the index at $18 with a zero weight
 * and doubles the weight. Alg 26, 36 and 48 read $276a with ops $27 and $28, alg
 * 25 reads $27b8 with $29 and $2a. */
uint32_t dp4_param_interp_276a(uint8_t index, uint8_t fraction);
uint32_t dp4_param_interp_27b8(uint8_t index, uint8_t fraction);

/* What op $2b decides. When the knob is below the program's count the handler
 * clears $5020 (the loader's select-window remap) and jumps to the loader at
 * $c2cf with x on the stream `address`, so $fc stays on the count and the
 * interpreter never runs again. Otherwise it returns with $fc, $5020 and every
 * GPR untouched, and the interpreter then dispatches the count byte itself as an
 * op, which is what the $382c program the Rotating Speaker path builds relies on. */
typedef struct dp4_param_stream {
  bool loads;       /* the knob selected an entry */
  uint16_t address; /* that entry, big-endian, the program's own bytes */
} dp4_param_stream;

/* op $2b ($3787): `count` is the program byte at $fc, `entries` the count 16-bit
 * stream addresses after it. Alg 13, 26, 27, 32..35 and 50 carry one entry per
 * pitch-shift or vocoder band. */
dp4_param_stream dp4_param_select_stream(uint8_t knob, uint8_t count, const uint8_t *entries);

#endif /* DP4_PARAM_OPS2_H */
