/* Float <-> Q15 sample conversion: plugins exchange 32-bit float audio, while
 * the bit-exact kernels work on Q15, a signed 16-bit sample held in an int32.
 *
 * f32 -> Q15 scales by 2^15, turns NaN into 0, rounds to nearest even and
 * saturates to [-0x8000, 0x7FFF]: +-Inf and anything at or beyond +-1.0
 * saturate, -1.0 gives -0x8000, denormals give 0. Q15 -> f32 reads bits 15..0
 * as a signed value and scales by 2^-15, which is exact.
 *
 * The path is chosen when the translation unit is compiled, in this order:
 * __AVX512F__, __AVX2__, __SSE2__ (present on every x86-64 target), AArch64
 * NEON, the RISC-V vector extension (V or Zve32f, intrinsics 1.0), otherwise
 * scalar. Defining DP4_NO_SIMD forces the scalar path. There is no runtime
 * dispatch and no global state.
 *
 * SSE2, AVX2 and the scalar path round in the current FP rounding mode; the
 * default round-to-nearest is assumed. FTZ and DAZ cannot change any result.
 */
#ifndef DP4_CONVERT_H
#define DP4_CONVERT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* `dst` and `src` must not overlap. */
void dp4_f32_to_q15(int32_t *dst, const float *src, size_t count);
void dp4_q15_to_f32(float *dst, const int32_t *src, size_t count);

/* The path this build compiled, "AVX-512", "AVX2", "SSE2", "NEON", "RVV" or
 * "scalar", for a host to report. */
const char *dp4_convert_simd(void);

#ifdef __cplusplus
}
#endif

#endif /* DP4_CONVERT_H */
