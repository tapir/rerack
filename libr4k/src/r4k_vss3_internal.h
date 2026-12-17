/* The VSS3 pieces no host needs: the preset value block decoder, its H8
 * translation and the raw eight frame aperture the reference fixtures check.
 * Not installed.
 */
#ifndef R4K_VSS3_INTERNAL_H
#define R4K_VSS3_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_vss3.h"

enum {
  /* The host copies the first 0x68 bytes of the preset record's value block
   * (record offset 0x20) into parameter RAM before the VSS3 load routine. */
  R4K_VSS3_VALUE_BYTES = 0x68,
  R4K_VSS3_PARAM_WORDS = R4K_VSS3_VALUE_BYTES / 2,
  /* The audio aperture's streams: the wet pair and two status words. */
  R4K_VSS3_STREAMS = 4,
  R4K_VSS3_WORDS = 0x800,
};

static inline size_t r4k_vss3_low_base(bool y) {
  return y ? offsetof(r4k_vss3_state, input_control) : offsetof(r4k_vss3_state, aperture_control);
}

static inline const int32_t *r4k_vss3_low(const r4k_vss3_state *state, bool y, unsigned address) {
  /* Callers pass a low address; layout checks cover every word between regions. */
  return (const int32_t *)((const unsigned char *)state + r4k_vss3_low_base(y) +
                           address * sizeof(int32_t));
}

static inline int32_t *r4k_vss3_low_mut(r4k_vss3_state *state, bool y, unsigned address) {
  return (int32_t *)((unsigned char *)state + r4k_vss3_low_base(y) + address * sizeof(int32_t));
}

/* The preset value block as the H8 reads it: big-endian 16-bit fields at even
 * offsets, the ones the translation does not read left as decoded. */
typedef struct {
  int16_t word[R4K_VSS3_PARAM_WORDS];
} r4k_vss3_params;

void r4k_vss3_params_decode(r4k_vss3_params *params, const uint8_t payload[R4K_VSS3_VALUE_BYTES]);

/* Emits one DSP word: 0 = X, 1 = Y, 2 = P, matching the reference write trace.
 * Returns 0 on success, -1 for a NULL emit or a rate the translation does not
 * cover (44.1, 48, 88.2 and 96 kHz). */
typedef void (*r4k_vss3_emit)(void *context, int space, uint32_t address, uint32_t word);

int r4k_vss3_params_configure(const r4k_vss3_params *params, unsigned hz, r4k_vss3_emit emit,
                              void *context);

r4k_vss3_reflection_plan r4k_vss3_plan(const r4k_vss3_params *params);

typedef struct {
  uint16_t address;
  uint16_t index;
  uint16_t words_44;
  uint16_t words_48;
  bool y;
} r4k_vss3_coef_span;

enum { R4K_VSS3_COEF_SPANS = 17 };
extern const r4k_vss3_coef_span r4k_vss3_coef_spans[R4K_VSS3_COEF_SPANS];

static inline unsigned r4k_vss3_coef_words(const r4k_vss3_coef_span *span, unsigned rate) {
  return r4k_rate_is_44k(rate) ? span->words_44 : span->words_48;
}

typedef struct {
  int64_t a, b;
  int32_t x0, y0;
  uint32_t r0, r1, r2, r3, r4, r5, r6;
  int32_t n0, n1, n2;
} r4k_vss3_tail_registers;

void r4k_vss3_reflection_tail(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                              r4k_vss3_tail_registers *tail);

/* One eight frame block through the raw engine. A NULL config stages no new
 * words; the `tank` flag off holds the tank, which is what the shared aperture
 * fixture records. */
void r4k_vss3_audio_block(r4k_vss3_state *state, const r4k_vss3_config *config, bool tank,
                          const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS]);

/* The four aperture streams as the interrupt last latched them: the wet pair
 * and two status streams, each eight frames. */
void r4k_vss3_aperture_read(const r4k_vss3_state *state,
                            int32_t output[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES]);

#endif /* R4K_VSS3_INTERNAL_H */
