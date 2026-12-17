/* Reverb 4000 NonLin2 (algorithm 8): the host setup and the wet engine.
 *
 * The H8 boots the algorithm image, stages the preset's X and Y words, and
 * then runs the DSP in eight-frame blocks. The input's DC filter feeds two
 * diffusers; each runs a half-band decimator, a predelay and two FIR rings,
 * two recursive allpass lines and an interpolator at the double rate. The
 * output filters, the stereo matrix and the final allpass complete the wet
 * path in X:0x0700, and the delay memory sits at X:0x180000 and above.
 *
 * A config carries the DSP words the setup staged and the rate it was built
 * at. state_init boots the kernel from it. A different config passed to a
 * running state keeps the delay rings and the feedback state; the words the
 * reference writes straight into DSP memory land on the next eight-frame block
 * boundary, and the words it sends through the DSP command buffer land on the
 * second half of that aperture, one more half aperture for the envelope's
 * second transfer. The live gain words then glide to their new targets through
 * the kernel's parameter ramp. A config from another rate is ignored until the
 * state is initialized again.
 *
 * The bulk of the state is the delay memory, inline so a copied state is a
 * whole instance. The audio path allocates nothing and reads no context.
 */
#ifndef R4K_NONLIN2_H
#define R4K_NONLIN2_H

#include <stddef.h>
#include <stdint.h>

#include "r4k_base.h"

enum {
  R4K_NONLIN2_LONG_WORDS = 0x20000,
  R4K_NONLIN2_RING_WORDS = 0x8000,
  R4K_NONLIN2_RINGS = 3,

  /* The rest of the state, one span per region of the low map. */
  R4K_NONLIN2_ROUTING_WORDS = 0x15,
  R4K_NONLIN2_ENVELOPE_HISTORY_WORDS = 0x1e,
  R4K_NONLIN2_DECIMATOR_HISTORY_WORDS = 200,
  R4K_NONLIN2_DRY_HISTORY_WORDS = 0x20,
  R4K_NONLIN2_APERTURE_AUDIO_WORDS = 0x84,
  R4K_NONLIN2_FILTER_HISTORY_WORDS = 0x11,
  R4K_NONLIN2_INTERPOLATOR_HISTORY_WORDS = 0xe4,
  R4K_NONLIN2_LIVE_GAIN_WORDS = 16,
  R4K_NONLIN2_MIXER_HISTORY_WORDS = 0x28,
};

enum {
  R4K_NONLIN2_LONG_START = 0,
  R4K_NONLIN2_HALF_RATE = R4K_NONLIN2_LONG_START + 1,
  R4K_NONLIN2_DIFFUSER_OFFSETS = R4K_NONLIN2_HALF_RATE + 1,
  R4K_NONLIN2_ENVELOPE_OFFSETS = R4K_NONLIN2_DIFFUSER_OFFSETS + 80,
  R4K_NONLIN2_LATE_OFFSETS = R4K_NONLIN2_ENVELOPE_OFFSETS + 256,
  R4K_NONLIN2_INTERPOLATOR = R4K_NONLIN2_LATE_OFFSETS + 9,
  R4K_NONLIN2_PRE_DELAY = R4K_NONLIN2_INTERPOLATOR + 151,
  R4K_NONLIN2_DIFFUSER_LAYOUT = R4K_NONLIN2_PRE_DELAY + 2,
  R4K_NONLIN2_DIFFUSER = R4K_NONLIN2_DIFFUSER_LAYOUT + 10,
  R4K_NONLIN2_ENVELOPE_RATES = R4K_NONLIN2_DIFFUSER + 80,
  R4K_NONLIN2_ENVELOPE_LEVELS = R4K_NONLIN2_ENVELOPE_RATES + 8,
  R4K_NONLIN2_LATE_FILTER = R4K_NONLIN2_ENVELOPE_LEVELS + 256,
  R4K_NONLIN2_DECIMATOR = R4K_NONLIN2_LATE_FILTER + 22,
  R4K_NONLIN2_GAIN_TARGETS = R4K_NONLIN2_DECIMATOR + 151,
  R4K_NONLIN2_LEVEL_TRIMS = R4K_NONLIN2_GAIN_TARGETS + 6,
  R4K_NONLIN2_OUTPUT_FILTER = R4K_NONLIN2_LEVEL_TRIMS + 5,
  R4K_NONLIN2_COEFS = R4K_NONLIN2_OUTPUT_FILTER + 1,
};

typedef struct {
  unsigned sample_rate; /* 44100, 48000, 88200 or 96000 */
  int32_t coef[R4K_NONLIN2_COEFS];
} r4k_nonlin2_config;

typedef struct {
  int32_t coef[R4K_NONLIN2_COEFS]; /* the resident coefficient map */
  /* The config the last render accepted. Its command-buffer words reach coef
   * one half aperture at a time: staged_epoch 1 is the current aperture's
   * midpoint, 2 the next aperture's, and 0 means nothing is waiting. */
  r4k_nonlin2_config applied;
  unsigned staged_epoch;
  int32_t routing[R4K_NONLIN2_ROUTING_WORDS];
  int32_t envelope_history[R4K_NONLIN2_ENVELOPE_HISTORY_WORDS];
  int32_t decimator_history[R4K_NONLIN2_DECIMATOR_HISTORY_WORDS];
  int32_t dry_history[R4K_NONLIN2_DRY_HISTORY_WORDS];
  int32_t aperture_audio[R4K_NONLIN2_APERTURE_AUDIO_WORDS];
  int32_t filter_history[R4K_NONLIN2_FILTER_HISTORY_WORDS];
  int32_t diffuser_cursor[R4K_NONLIN2_RINGS];
  int32_t interpolator_history[R4K_NONLIN2_INTERPOLATOR_HISTORY_WORDS];
  int32_t live_gain[R4K_NONLIN2_LIVE_GAIN_WORDS];
  int32_t mixer_history[R4K_NONLIN2_MIXER_HISTORY_WORDS];
  int32_t dc_low[R4K_CHANNELS];
  int32_t long_ring[R4K_NONLIN2_LONG_WORDS];
  int32_t ring[R4K_NONLIN2_RINGS][R4K_NONLIN2_RING_WORDS];
  uint32_t long_ptr;                       /* X:0x009, less the ring's base */
  uint32_t ring_ptr[R4K_NONLIN2_RINGS];    /* Y:0x102, Y:0x106 and Y:0x107, less their bases */
  int64_t dc_history[R4K_CHANNELS];        /* X:0x781 and X:0x782, the input DC filter */
  r4k_chunk chunk;
} r4k_nonlin2_state;

/* Fills the rest state: the boot words, the config's words, the diffuser
 * cursors on their slots and the live gain words on their targets. A NULL
 * argument or a config for another rate than the four the library runs at
 * leaves the state untouched. */
void r4k_nonlin2_state_init(r4k_nonlin2_state *state, const r4k_nonlin2_config *config);

void r4k_nonlin2_process_split(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                               const int32_t *in_l, const int32_t *in_r, int32_t *out_l,
                               int32_t *out_r, size_t frames);

void r4k_nonlin2_process_f32(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                             const float *in_l, const float *in_r, float *out_l, float *out_r,
                             size_t frames);

void r4k_nonlin2_process_interleaved(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                                     const int32_t *in, int32_t *out, size_t frames);

void r4k_nonlin2_process_frame(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                               const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]);

#endif /* R4K_NONLIN2_H */
