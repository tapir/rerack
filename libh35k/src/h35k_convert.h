/* Float <-> Q15 sample conversion: plugins exchange 32-bit float audio, while
 * the bit-exact kernels work on the device's 16-bit words, Q15 in an int16_t.
 *
 * f32 -> Q15 scales by 2^15, turns NaN into 0, rounds to nearest even and
 * saturates to [-0x8000, 0x7FFF]: +-Inf and anything at or beyond +-1.0
 * saturate, -1.0 gives -0x8000, denormals give 0. Q15 -> f32 scales by 2^-15,
 * which is exact.
 *
 * The path is chosen when the translation unit is compiled, in this order:
 * __AVX512F__, __AVX2__, __SSE2__ (present on every x86-64 target), AArch64
 * NEON, the RISC-V vector extension (V or Zve32f, intrinsics 1.0), otherwise
 * scalar. Defining H35K_NO_SIMD forces the scalar path. There is no runtime
 * dispatch and no global state.
 *
 * SSE2, AVX2 and the scalar path round in the current FP rounding mode; the
 * default round-to-nearest is assumed. FTZ and DAZ cannot change any result.
 */
#ifndef H35K_CONVERT_H
#define H35K_CONVERT_H

#include <stddef.h>
#include <stdint.h>

/* `dst` and `src` must not overlap. */
void h35k_f32_to_q15(int16_t *dst, const float *src, size_t count);
void h35k_q15_to_f32(float *dst, const int16_t *src, size_t count);

/* The path this build compiled, "AVX-512", "AVX2", "SSE2", "NEON", "RVV" or
 * "scalar", for a host to report. */
const char *h35k_convert_simd(void);

#endif /* H35K_CONVERT_H */
