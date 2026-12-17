/* Stereo frames, the Reverb 4000 aperture, the sample-rate context and the
 * contract of the knob lists. */
#ifndef R4K_BASE_H
#define R4K_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define R4K_CHANNELS 2u
#define R4K_CHUNK_FRAMES 8u
#define R4K_LATENCY_FRAMES R4K_CHUNK_FRAMES
#define R4K_SAMPLE_RATE_MAX 96000u

/* Each r4k_X_setup.h lists a setup's raw knobs as R4K_X_SETUP_KNOBS(X), one
 * X(key, member, name, min, max, def) row per knob field of its raw struct, in
 * struct order: the knob's stable key for hosts, its member designator in that
 * struct, the label the panel prints, the inclusive window setup clamps it to
 * and the raw value of the effect's reference preset, the preset the
 * <preset>-<rate> fixtures record and reverse_engineering/control_metadata.py
 * lists. Bool fields (dry_enabled, dry_pan, legacy_mode, link) are no knobs and
 * have no row. */

typedef struct {
  unsigned sample_rate;
} r4k_context;

/* The device's four rates, which are the only ones the library runs at. */
static inline bool r4k_rate_supported(unsigned hz) {
  return hz == 44100u || hz == 48000u || hz == 88200u || hz == 96000u;
}

/* 44.1 and 88.2 kHz share the firmware's 44.1 kHz tables, 48 and 96 kHz the others. */
static inline bool r4k_rate_is_44k(unsigned hz) { return hz == 44100u || hz == 88200u; }

/* At 88.2 and 96 kHz an effect halves the rate around its reverb. */
static inline bool r4k_rate_is_double(unsigned hz) { return hz > 48000u; }

/* Sets the rate in Hz: 0 on success; -1 for a NULL context or a rate other
 * than 44100, 48000, 88200 and 96000. A rejected rate leaves the context
 * without one. */
int r4k_context_init(r4k_context *context, unsigned sample_rate);

/* The rate every setup reads, or 0 when the context holds no valid one. */
static inline unsigned r4k_context_rate(const r4k_context *context) {
  return context != NULL && r4k_rate_supported(context->sample_rate) ? context->sample_rate : 0u;
}

/* The whole eight-frame blocks an effect has rendered when `seconds` of device
 * time have passed since its rest state: round(seconds * rate) frames, with the
 * partial block dropped. A time that is not finite, is negative or lies beyond
 * 2^40 frames (about 130 days at 96 kHz) is the rest state's, 0. */
uint64_t r4k_align_blocks(unsigned sample_rate, double seconds);

typedef struct {
  int32_t in[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t out[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  unsigned pos;
} r4k_chunk;

#endif /* R4K_BASE_H */
