/* The NonLin2 pieces no host needs: the preset payload decoder, the
 * write-for-write setup translation the reference harness replays, and the
 * staged block entry points the captured-state fixtures check. Not installed.
 */
#ifndef R4K_NONLIN2_INTERNAL_H
#define R4K_NONLIN2_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "r4k_nonlin2.h"
#include "r4k_nonlin2_setup.h"

enum {
  /* The host copies these bytes from the preset record into its parameter
   * block; the load routine copies the same 30 bytes to 0x21ed10. */
  R4K_NONLIN2_PAYLOAD_BYTES = 30,
  R4K_NONLIN2_PARAM_WORDS = 15,
  R4K_NONLIN2_RECORD_BYTES = 0x200,
  R4K_NONLIN2_RECORD_VALUES = 0x20,
};

/* The fifteen parameter words of one preset, in the firmware's order. Words
 * 0 and 1 are unused and word 2 (Dry) belongs to the block mixer, so the
 * native config does not consume them. */
typedef struct {
  uint16_t word[R4K_NONLIN2_PARAM_WORDS];
} r4k_nonlin2_preset;

/* Eight stereo frames, [channel][frame]. */
typedef struct {
  int32_t sample[R4K_CHANNELS][R4K_CHUNK_FRAMES];
} r4k_nonlin2_input;

/* The wet pair and the two status streams the DSP aperture returns. */
typedef struct {
  int32_t sample[4][R4K_CHUNK_FRAMES];
} r4k_nonlin2_output;

typedef void (*r4k_nonlin2_emit)(void *context, int space, uint32_t address, int32_t word);

enum {
  R4K_NONLIN2_X_SPACE = 0,
  R4K_NONLIN2_Y_SPACE = 1,
  R4K_NONLIN2_WORD_MASK = 0x7ff,
  R4K_NONLIN2_COEF_SPANS = 15,
};

typedef struct {
  uint16_t address;
  uint16_t index;
  uint16_t words;
  bool y;
} r4k_nonlin2_coef_span;

extern const r4k_nonlin2_coef_span r4k_nonlin2_coef_spans[R4K_NONLIN2_COEF_SPANS];

static inline unsigned r4k_nonlin2_coef_index(bool y, uint32_t address) {
  for (unsigned i = 0; i < R4K_NONLIN2_COEF_SPANS; ++i) {
    const r4k_nonlin2_coef_span *span = &r4k_nonlin2_coef_spans[i];
    const uint32_t offset = address - span->address;
    if (span->y == y && offset < span->words) {
      return span->index + offset;
    }
  }
  return R4K_NONLIN2_COEFS;
}

/* A region of the low map: true when `address` lies in [base, base + words). */
static inline bool r4k_nonlin2_in(unsigned address, unsigned base, unsigned words) {
  return address - base < words;
}

/* The byte offset of the state word a low address maps to, or SIZE_MAX for an
 * address the regions do not cover. The hot regions are tested first: the
 * kernel walks the aperture, the dry history, the gain words and the
 * coefficient words it reads every frame far more often than the rest of the
 * map. */
static inline size_t r4k_nonlin2_low_offset(bool y, unsigned address) {
  if (y) {
    if (r4k_nonlin2_in(address, 0x500u, R4K_NONLIN2_LIVE_GAIN_WORDS))
      return offsetof(r4k_nonlin2_state, live_gain) + (address - 0x500u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x520u, R4K_NONLIN2_MIXER_HISTORY_WORDS))
      return offsetof(r4k_nonlin2_state, mixer_history) + (address - 0x520u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x0du, 2))
      return offsetof(r4k_nonlin2_state, coef) +
             (R4K_NONLIN2_PRE_DELAY + (address - 0x0du)) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x304u, 151))
      return offsetof(r4k_nonlin2_state, coef) +
             (R4K_NONLIN2_DECIMATOR + (address - 0x304u)) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x400u, R4K_NONLIN2_INTERPOLATOR_HISTORY_WORDS))
      return offsetof(r4k_nonlin2_state, interpolator_history) +
             (address - 0x400u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x000u, R4K_NONLIN2_FILTER_HISTORY_WORDS) && address != 0x0d &&
        address != 0x0e)
      return offsetof(r4k_nonlin2_state, filter_history) + address * sizeof(int32_t);
    if (address == 0x102)
      return offsetof(r4k_nonlin2_state, diffuser_cursor);
    if (address == 0x106)
      return offsetof(r4k_nonlin2_state, diffuser_cursor) + sizeof(int32_t);
    if (address == 0x107)
      return offsetof(r4k_nonlin2_state, diffuser_cursor) + 2 * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x781u, R4K_CHANNELS))
      return offsetof(r4k_nonlin2_state, dc_low) + (address - 0x781u) * sizeof(int32_t);
  } else {
    if (r4k_nonlin2_in(address, 0x700u, R4K_NONLIN2_APERTURE_AUDIO_WORDS))
      return offsetof(r4k_nonlin2_state, aperture_audio) + (address - 0x700u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x590u, R4K_NONLIN2_DRY_HISTORY_WORDS))
      return offsetof(r4k_nonlin2_state, dry_history) + (address - 0x590u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x400u, R4K_NONLIN2_DECIMATOR_HISTORY_WORDS))
      return offsetof(r4k_nonlin2_state, decimator_history) + (address - 0x400u) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x4c8u, 151))
      return offsetof(r4k_nonlin2_state, coef) +
             (R4K_NONLIN2_INTERPOLATOR + (address - 0x4c8u)) * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x000u, R4K_NONLIN2_ROUTING_WORDS) && address != 0x0a)
      return offsetof(r4k_nonlin2_state, routing) + address * sizeof(int32_t);
    if (r4k_nonlin2_in(address, 0x100u, R4K_NONLIN2_ENVELOPE_HISTORY_WORDS))
      return offsetof(r4k_nonlin2_state, envelope_history) + (address - 0x100u) * sizeof(int32_t);
  }
  const unsigned index = r4k_nonlin2_coef_index(y, address);
  return index < R4K_NONLIN2_COEFS ? offsetof(r4k_nonlin2_state, coef) + index * sizeof(int32_t)
                                   : SIZE_MAX;
}

static inline int32_t r4k_nonlin2_read_low(const r4k_nonlin2_state *state, bool y,
                                           unsigned address) {
  const size_t offset = r4k_nonlin2_low_offset(y, address);
  return offset == SIZE_MAX ? 0 : *(const int32_t *)((const unsigned char *)state + offset);
}

static inline void r4k_nonlin2_store_low(r4k_nonlin2_state *state, bool y, unsigned address,
                                         int32_t value) {
  const size_t offset = r4k_nonlin2_low_offset(y, address);
  if (offset != SIZE_MAX)
    *(int32_t *)((unsigned char *)state + offset) = value;
}

/* The 30 payload bytes as the preset's fifteen big-endian words. */
void r4k_nonlin2_params_decode(r4k_nonlin2_preset *preset,
                               const uint8_t payload[R4K_NONLIN2_PAYLOAD_BYTES]);
void r4k_nonlin2_params_record(r4k_nonlin2_preset *preset,
                               const uint8_t record[R4K_NONLIN2_RECORD_BYTES]);

/* The reference harness's mapping of a preset payload onto the public knobs. */
void r4k_nonlin2_params_raw(const r4k_nonlin2_preset *preset, r4k_nonlin2_setup_raw *raw);

/* The boot words and the staged block the captured-state fixtures drive. */
void r4k_nonlin2_reset(r4k_nonlin2_state *state);
void r4k_nonlin2_read(const r4k_nonlin2_state *state, r4k_nonlin2_output *output);
void r4k_nonlin2_audio_block(r4k_nonlin2_state *state, const r4k_nonlin2_input *input);

#endif /* R4K_NONLIN2_INTERNAL_H */
