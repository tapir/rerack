/* Fixed-point Q15 setup and mixing math helpers shared by the effects. */
#ifndef H35K_FIXED_MATH_H
#define H35K_FIXED_MATH_H

#include <stdint.h>

/* A raw knob value forced into its window, as the firmware's parameter accessor does. */
static inline int h35k_clamp(int value, int low, int high) {
  return value < low ? low : value > high ? high : value;
}

/* Unsigned 16x16 multiply, low 16 bits. */
int16_t h35k_mul_u16_lo(int16_t a, int16_t b);

/* Signed product fractional part (|a*b| & 0x7FFF, signed). */
int16_t h35k_q15_mul_frac(int16_t a, int16_t b);

/* Signed Q15 multiply rounded half away from zero. */
int16_t h35k_q15_mul(int16_t a, int16_t b);

/* Wrapping 16-bit signed add. */
int16_t h35k_add_i16(int16_t a, int16_t b);

/* 0..100 % -> Q15 gain. */
int16_t h35k_percent_q15(int16_t value);

/* The same with a slope one LSB lower, which Ultra-Tap and the Digiplex family use. */
int16_t h35k_percent_q15_low(int16_t value);

/* 0..1000 -> Q15 scale. */
int16_t h35k_scale_q15(int16_t value);

/* 0..10000 -> Q15 rate step. */
int16_t h35k_rate_q15(int16_t value);

/* Milliseconds -> sample count at 44.1 kHz. */
int16_t h35k_ms_to_samples(int16_t milliseconds);

/* Tenths of a millisecond -> sample count at 44.1 kHz. */
int16_t h35k_tenth_ms_to_samples(int16_t tenths);

/* Linear interpolation over a (2^exponent + 1)-entry table for phase 0..0x7FFF. */
int16_t h35k_table_interp(const int16_t *table, unsigned exponent, int16_t phase);

/* Unsigned 16/16 division; returns 0xFFFF with remainder = dividend when divisor == 0. */
uint16_t h35k_div_u16(uint16_t dividend, uint16_t divisor, uint16_t *remainder);

/* Draws a value in [0, bound], negated for a negative bound, from the 24-bit
 * LFSR (low byte in state[0]) and steps it once. */
int16_t h35k_prng_range(uint8_t state[3], int bound);

/* Shared 75-entry reverb decay gain table. */
extern const int16_t h35k_decay_table[75];

/* 0..100 % Mix -> one channel's dry and wet MDAC codes. */
void h35k_mix_codes(int mix, int16_t *dry_code, int16_t *wet_code);

/* Ideal wet/dry blend using 8-bit MDAC codes, saturated to Q15. */
int16_t h35k_mix_sample(int16_t wet, int16_t dry, int16_t wet_code, int16_t dry_code);

/* 0..100 % Feedback -> the feedback MDAC's code. */
uint8_t h35k_feedback_code(int feedback);

/* Pitch in cents (-2400..1200) -> 12-bit variable-rate synthesizer divide word. */
int16_t h35k_synth_divide(int cents);

/* Pitch in cents (-4800..3600) -> the frequency ratio in thousandths. */
int16_t h35k_pitch_ratio(int cents);

#endif /* H35K_FIXED_MATH_H */
