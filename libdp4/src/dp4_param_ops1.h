/* Group 1 of the parameter VM's ops: the value scalers and table reads.
 *
 * The DP/4 host turns a knob into ESP GPR words with a bytecode VM in ROM bank 9;
 * dp4_param.h describes the interpreter, the record the steps come from and the
 * write side effect that gives every step its GPR index and window. This header
 * covers ops $04..$12, $15, $19 and $1a, the ones the reverbs, delays, chorus,
 * flanger, phaser and pitch algorithms are built from: 18 ops in 16 handlers,
 * because $0c/$0d and $10/$11 differ only in which value-array byte they read.
 *
 * None of them reads a unit record, a global or a program variable: each word is
 * a function of the knob byte, the step's own operand bytes and one ROM table.
 * They only write the direct-page scratch the multiply at $37b5 and the table
 * reads use, so no state has to be modelled or carried between steps. The step
 * returns the words to write; the caller writes them, at the GPRs the step's
 * operand bytes name and in the window dp4_param_write_step() gives.
 *
 * One step writes one or two words. Two only happens when the op has two GPR
 * operand bytes, or, for $10/$11, when the byte that would name the second GPR is
 * not zero: the handler tests that byte and returns without consuming it, so a
 * zero there ends the step and the count is 1.
 *
 * The tables these ops index are in dp4_param_tables_ops1.c, generated from the
 * ROM by gen_param_tables.py.
 *
 * Every function is pure: no allocation, no global state, no I/O.
 */
#ifndef DP4_PARAM_OPS1_H
#define DP4_PARAM_OPS1_H

#include <stdbool.h>
#include <stdint.h>

#include "dp4_param.h"

/* The bank-9 slices the group 1 handlers index, 256 entries of 2 bytes each. */
extern const uint8_t dp4_param_ops1_tab_2002[512];
extern const uint8_t dp4_param_ops1_tab_2102[512];
extern const uint8_t dp4_param_ops1_tab_2202[512];
extern const uint8_t dp4_param_ops1_tab_2366[512];

/* What one program step writes: `word[0]` goes to the first GPR the step names and
 * `word[1]`, when `count` is 2, to the second. */
typedef struct dp4_param_ops1_step {
  uint32_t word[2];
  unsigned count;
} dp4_param_ops1_step;

/* op $04 ($3253), 1 operand byte: the knob as a signed byte in the top of the
 * word, with the one value that would land exactly on the negative rail bumped to
 * $800001. `$E6` stays zero.
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 4 NonLin Reverb1,
 * 5 Large Plate, 6 Small Plate, 7 Gated Reverb, 8 Reverse Reverb, 13 Guitar Amp 1,
 * 14 VCF-Distortion, 16 Rotating Spkr, 24 Phaser - DDL, 25 PitchShift-DDL, 27
 * Guitar Amp 2, 32 Vocoder Low, 33 Vocoder Mid1, 34 Vocoder Mid2, 35 Vocoder High,
 * 38 EQ-Tremolo-DDL, 40 EQ-Panner-DDL, 46 NonLin Reverb2, 47 EQ-Flanger-DDL, 53
 * EQ-DDL-withLFO, 54 ReverseReverb2, 57 Octave Divider, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_signed_value(uint8_t knob);

/* op $05 ($3268), 1 operand byte: the knob in the top byte and twice the knob, as
 * an 8-bit wrap, in the other two.
 *
 * Algorithms: 10 Dual Delay, 16 Rotating Spkr, 22 EQ-Chorus-DDL, 24 Phaser - DDL,
 * 38 EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40 EQ-Panner-DDL, 47 EQ-Flanger-DDL, 53
 * EQ-DDL-withLFO. */
dp4_param_ops1_step dp4_param_ops1_doubled_value(uint8_t knob);

/* op $06 ($326e), 1 operand byte: $05 with the knob negated first.
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 4 NonLin Reverb1,
 * 9 MultiTap Delay, 10 Dual Delay, 11 Tempo Delay, 21 8 Voice Chorus, 22
 * EQ-Chorus-DDL, 38 EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40 EQ-Panner-DDL, 43 3.3 sec
 * DDL 2U, 46 NonLin Reverb2, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_negated_doubled_value(uint8_t knob);

/* op $07 ($35a3), 1 operand byte: entry `knob` of $2002, high byte in $E5, low byte
 * in both $E6 and $E7.
 *
 * Algorithms: 4 NonLin Reverb1, 9 MultiTap Delay, 13 Guitar Amp 1, 14
 * VCF-Distortion, 16 Rotating Spkr, 22 EQ-Chorus-DDL, 25 PitchShift-DDL, 27 Guitar
 * Amp 2, 32 Vocoder Low, 33 Vocoder Mid1, 34 Vocoder Mid2, 35 Vocoder High, 38
 * EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40 EQ-Panner-DDL, 46 NonLin Reverb2, 47
 * EQ-Flanger-DDL, 50 Guitar Amp 3, 53 EQ-DDL-withLFO, 57 Octave Divider, 59 NonLin
 * Reverb3. */
dp4_param_ops1_step dp4_param_ops1_table_2002(uint8_t knob);

/* op $08 ($3550), 1 operand byte: entry `knob` of $2366 in the low 16 bits below
 * $82, and from $82 up entry knob-$66 with its low byte repeated in $E7.
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 22 EQ-Chorus-DDL,
 * 23 Flanger, 24 Phaser - DDL, 26 PitchShifter, 36 Pitch Shift 2U, 38
 * EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40 EQ-Panner-DDL, 47 EQ-Flanger-DDL, 48
 * FastPitchShift, 53 EQ-DDL-withLFO. */
dp4_param_ops1_step dp4_param_ops1_table_2366(uint8_t knob);

/* op $09 ($3287), 2 operand bytes: two entries of $2102, the ones 2·knob and
 * 254-2·knob bytes into the table, each left-justified in its word.
 *
 * Algorithms: 21 8 Voice Chorus, 25 PitchShift-DDL, 29 Sine/Noise Gen, 42 Ducker /
 * Gate, 58 Keyed Expander. */
dp4_param_ops1_step dp4_param_ops1_pair_2102(uint8_t knob);

/* op $0a ($32ad), 2 operand bytes: op $09's two reads with table $2202.
 *
 * Algorithms: 4 NonLin Reverb1, 5 Large Plate, 6 Small Plate, 7 Gated Reverb, 46
 * NonLin Reverb2, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_pair_2202(uint8_t knob);

/* op $0b ($327d), 2 operand bytes: op $09's two reads at (knob + $80) rounded down
 * to even, as a byte offset into the table, instead of 2·knob.
 *
 * Algorithms: 9 MultiTap Delay, 10 Dual Delay, 11 Tempo Delay, 43 3.3 sec DDL 2U. */
dp4_param_ops1_step dp4_param_ops1_pair_2102_centred(uint8_t knob);

/* op $0c ($32e3) and op $0d ($32d6), 2 operand bytes: both entries scaled by the
 * high byte of twice the entry `level` reads from $2002. `level` is [FE] for $0c and
 * [FE-1] for $0d; `index` is the other byte of the pair.
 *
 * Algorithms: 25 PitchShift-DDL, 26 PitchShifter, 36 Pitch Shift 2U, 48
 * FastPitchShift. */
dp4_param_ops1_step dp4_param_ops1_scaled_pair(uint8_t level, uint8_t index);

/* op $0e ($352b), 2 operand bytes: op $04's word, then $7f minus the knob in the
 * top byte.
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 4 NonLin Reverb1,
 * 5 Large Plate, 6 Small Plate, 7 Gated Reverb, 8 Reverse Reverb, 9 MultiTap Delay,
 * 10 Dual Delay, 11 Tempo Delay, 23 Flanger, 43 3.3 sec DDL 2U, 46 NonLin Reverb2,
 * 54 ReverseReverb2, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_value_and_complement(uint8_t knob);

/* op $0f ($353e), 2 operand bytes: op $04's word, then the knob negated in the top
 * byte.
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 4 NonLin Reverb1,
 * 5 Large Plate, 6 Small Plate, 7 Gated Reverb, 8 Reverse Reverb, 46 NonLin
 * Reverb2, 54 ReverseReverb2, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_negated_value_and_complement(uint8_t knob);

/* op $10 ($33f0) and op $11 ($33e3), 1 or 2 operand bytes: op $04's word, then, when
 * `second_gpr` is not zero, the distance from the knob to the knob plus `limit`, in
 * the top byte. That sum is clamped to the signed window $00..$7f, but only after
 * the handler has tested the 8-bit sum's own sign, so a signed overflow that wraps
 * into $00..$7f passes through unchanged. `limit` is [FE+1] for $10 and [FE] for
 * $11, whose wrapper steps [FE-1] into the knob; `second_gpr` is the program byte
 * that would name the second GPR, and a zero leaves `count` at 1 and is not
 * consumed.
 *
 * Algorithms: op $10 in 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 5 Large
 * Plate, 6 Small Plate, 7 Gated Reverb; op $11 in 1 Hall Reverb, 2 Large Room Rev, 3
 * Small Room Rev. */
dp4_param_ops1_step dp4_param_ops1_value_and_delta(uint8_t knob, uint8_t limit, uint8_t second_gpr);

/* op $12 ($3416), 4 operand bytes: the knob clamped into the signed window `low` to
 * `high` in the top byte, then the negated clamp.
 *
 * Every record uses the same step, `12 0c 40 6f 70`: window $0c..$40, GPRs $6f and
 * $70. Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev. */
dp4_param_ops1_step dp4_param_ops1_clamped_value(uint8_t knob, uint8_t low, uint8_t high);

/* op $15 ($345e), 3 operand bytes: the 16-bit knob times $8e over 4, keeping the low
 * 16 bits, plus the step's 16-bit offset, in the top two bytes of the word. The knob
 * is the 16-bit value at [FE] (high byte) and [FE+1].
 *
 * 21 algorithms use it, 68 steps in all, always for a delay or a rate in device
 * units: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 4 NonLin Reverb1, 5 Large
 * Plate, 6 Small Plate, 7 Gated Reverb, 8 Reverse Reverb, 9 MultiTap Delay, 21 8
 * Voice Chorus, 22 EQ-Chorus-DDL, 24 Phaser - DDL, 25 PitchShift-DDL, 38
 * EQ-Tremolo-DDL, 39 EQ-Vibrato-DDL, 40 EQ-Panner-DDL, 46 NonLin Reverb2, 47
 * EQ-Flanger-DDL, 53 EQ-DDL-withLFO, 54 ReverseReverb2, 59 NonLin Reverb3. */
dp4_param_ops1_step dp4_param_ops1_scaled_value(uint16_t knob, uint16_t offset);

/* op $19 ($34d9), 5 operand bytes: op $30's level-scaled word with the knob level
 * doubled, see dp4_param_gain_words().
 *
 * Algorithms: 1 Hall Reverb, 2 Large Room Rev, 3 Small Room Rev, 21 8 Voice Chorus,
 * 23 Flanger, 26 PitchShifter, 36 Pitch Shift 2U, 39 EQ-Vibrato-DDL, 48
 * FastPitchShift, 53 EQ-DDL-withLFO. */
dp4_param_ops1_step dp4_param_ops1_doubled_gain(uint8_t knob, dp4_param_gain term);

/* op $1a ($3574), 3 operand bytes: the knob plus 8 (byte-wrapping) times the step's
 * 16-bit scale, the 24-bit product shifted right five, filling all three bytes.
 *
 * Algorithms: 21 8 Voice Chorus, 8 steps, one per GPR $90..$97. */
dp4_param_ops1_step dp4_param_ops1_scaled_gain(uint8_t knob, uint16_t scale);

#endif /* DP4_PARAM_OPS1_H */
