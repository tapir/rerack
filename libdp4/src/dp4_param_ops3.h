/* Group 3 of the parameter VM's ops: the curve, switch and delay-time reads.
 *
 * The DP/4 host turns a knob into ESP GPR words with a bytecode VM in ROM bank 9;
 * dp4_param.h describes the interpreter, the record the steps come from and the
 * write side effect that gives every step its GPR index and window. This header
 * covers ops $2e, $2f, $32, $33 and $34..$39, the ones the delay, filter,
 * expander, sample-and-hold and sine algorithms are built from.
 *
 * None of them reads a unit record, $508d or a scratch byte some earlier step
 * left behind: each word is a function of the value-array bytes at $FE, the step's
 * own operand bytes and one ROM table. They do write the direct page the host's
 * arithmetic lives in - $E5..$E7 always carry the word, and $E8 and $F8..$FB carry
 * the interpolation's sign and operands in $32..$35 - so no other step may keep
 * state there. The step returns the word to write; the caller writes it, at the GPR
 * the step's operand byte names and in the window dp4_param_write_step() gives.
 *
 * Every step writes exactly one word and always consumes its GPR byte, unlike the
 * mix ops $17/$18/$3a/$3b: none of these looks at the record flags.
 *
 * The tables these ops index are in dp4_param_tables_ops3.c, generated from the
 * ROM by gen_param_tables.py.
 *
 * Every function is pure: no allocation, no global state, no I/O.
 */
#ifndef DP4_PARAM_OPS3_H
#define DP4_PARAM_OPS3_H

#include <stdint.h>

#include "dp4_param.h"

/* The bank-9 slices the group 3 handlers index. Entry count and stride are the
 * array size divided by the entry size; a table runs into the next one past the
 * extent its author meant, which is what the ROM does and what the oracle check
 * compares against, and a last short row is padded with the bytes that follow it. */
extern const uint8_t dp4_param_ops3_tab_2364[512]; /* 2-byte entries, big-endian */
extern const uint8_t dp4_param_ops3_tab_2526[32];  /* 3-byte entries, and one past */
extern const uint8_t dp4_param_ops3_tab_2535[80];
extern const uint8_t dp4_param_ops3_tab_2537[512];
extern const uint8_t dp4_param_ops3_tab_257d[80];
extern const uint8_t dp4_param_ops3_tab_2ec1[784]; /* 3-byte entries, and one past */
extern const uint8_t dp4_param_ops3_tab_2f3c[768];

/* op $2e ($3710), 1 operand byte: entry `knob` of $2537 in the word's low two
 * bytes, unclamped, so a knob past the curve's 35 entries reads the table that
 * follows it.
 *
 * Algorithms: 20 InversExpander, 50 Guitar Amp 3, both for ExpndRatio:1. */
uint32_t dp4_param_ops3_table16(const uint8_t *table, uint8_t knob);

/* op $2f ($3563), 1 operand byte: op $2e's word, except that a zero knob takes the
 * handler's other write shape - entry 0 in the top two bytes with its low byte
 * repeated in $E7, which for $2364's $7fff is the full-scale word $7fffff.
 *
 * Algorithms: 24 Phaser - DDL, 38 EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40
 * EQ-Panner-DDL, 47 EQ-Flanger-DDL, all for Sample & Hold Rate. */
uint32_t dp4_param_ops3_table16_or_full(const uint8_t *table, uint8_t knob);

/* op $37 ($36f0) and op $38 ($3723), 1 operand byte: entry `knob` of the curve in
 * the top two bytes of the word with its low byte repeated in $E7, and the knob
 * clamped at 35, one entry past the curve $38 reads.
 *
 * op $37's Q: 14 VCF-Distortion, 57 Octave Divider. op $38's Exp Ratio=1: 19
 * Expander, 58 Keyed Expander. */
uint32_t dp4_param_ops3_table16_repeat(const uint8_t *table, uint8_t knob);

/* op $39 ($35bd), 1 operand byte: the 24-bit entry of $2f3c at knob+$60, wrapping in
 * 8 bits, so a signed knob byte reads the curve it was authored against.
 *
 * ThresholddB in 19 Expander and 58 Keyed Expander. */
uint32_t dp4_param_ops3_table24_biased(const uint8_t *table, uint8_t knob);

/* op $36 ($37a0), 1 operand byte: the on/off word, zero for a zero knob and
 * $7fffff otherwise.
 *
 * Distortion Bypass in 14 VCF-Distortion and 57 Octave Divider, Trigger Mask in 19
 * Expander and 58 Keyed Expander, DDL+LFORight Delay Input in 53 EQ-DDL-withLFO. */
uint32_t dp4_param_ops3_rail(uint8_t knob);

/* op $32 ($348c) and op $33 ($347d), 3 operand bytes: the 16-bit value times $8e
 * over 4, keeping the low 16 bits, plus the value's hundredths byte times $5b
 * over 256, plus the step's 16-bit offset, in the top two bytes of the word. Every
 * term wraps in 16 bits and the low byte of the word stays zero.
 *
 * `value` and `hundredths` are [FE],[FE+1] and [FE+2] for $32, and [FE-2],[FE-1]
 * and [FE] for $33, whose wrapper steps $FE back two bytes: both read 35.5
 * hundredths of the value, the relation the Dual Delay's ms entry needs.
 *
 * Left and Right Input DelayTime in 10 Dual Delay, two steps each. */
uint32_t dp4_param_ops3_scaled_word(uint16_t value, uint8_t hundredths, uint16_t offset);

/* The interpolation the two curve ops share, $3626: the fraction of the way from
 * entry `index` of the curve to the next, 24 bits, where the fraction multiplies
 * the span between the entries.
 *
 * `last_index` is the highest index the calling handler lets through: 5 for op $34
 * ($3606, the Pre-EQ High Pass Cutoff Hz of 14 VCF-Distortion and 57 Octave
 * Divider, reading $2526) and $ff for op $35 ($3695, the Sine/Noise Gen Sine Freq
 * Hz of 29 Sine/Noise Gen, reading $2ec1). The fraction is the value array's
 * second byte; only a 16-bit value interpolates, so the index is its high byte. */
uint32_t dp4_param_ops3_interp(const uint8_t *table, uint8_t index, uint8_t fraction,
                               uint8_t last_index);

#endif /* DP4_PARAM_OPS3_H */
