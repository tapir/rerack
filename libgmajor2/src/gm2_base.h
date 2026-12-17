/* What every module shares: the frame constants, the context that carries the
 * sample rate, and the contract of the knob lists. */
#ifndef GM2_BASE_H
#define GM2_BASE_H

/* A frame is one left and one right sample. */
#define GM2_CHANNELS 2u

/* The firmware's processing unit: its per-chunk work and its parameter jobs run
 * once every four frames. */
#define GM2_CHUNK_FRAMES 4u

/* Each gm2_X_setup.h lists a setup's raw knobs as GM2_X_SETUP_KNOBS(X), one
 * X(key, member, name, min, max, def) row per field of its raw struct, in struct
 * order: the knob's stable key for hosts, its member designator in that struct,
 * the label the firmware prints, the inclusive window setup clamps it to, and the
 * factory preset. The host's own tempo field beat_ms is no knob and has no row.
 * The Reverb's list gives the Spring bank in its def column, and
 * GM2_REVERB_SETUP_BANKS gives the Hall, Room and Plate banks in the same order. */

/* The device runs at 44.1 and 48 kHz, and a context holds no other rate: a host
 * at another one resamples. The effects' buffers hold their longest delays
 * only up to the faster of the two. */
#define GM2_SAMPLE_RATE_MAX 48000u

typedef struct {
  unsigned sample_rate; /* Hz; 0 = no rate */
} gm2_context;

/* Sets the rate in Hz: 0 on success; -1 for a NULL context or a rate other
 * than 44100 and 48000. A rejected rate leaves the context without one. */
int gm2_context_init(gm2_context *context, unsigned sample_rate);

/* The rate every setup reads, or 0 when the context holds no valid one. */
static inline unsigned gm2_context_rate(const gm2_context *context) {
  if (!context) {
    return 0u;
  }
  switch (context->sample_rate) {
  case 44100u:
  case GM2_SAMPLE_RATE_MAX:
    return context->sample_rate;
  default:
    return 0u;
  }
}

#endif /* GM2_BASE_H */
