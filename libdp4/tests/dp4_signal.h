/* The stereo test pattern every fixture audio run is driven with: 4,096 frames
 * that repeat, with the noise continuing from one repeat to the next.
 *
 *   0-1023    full-scale noise
 *   1024-2047 sawtooth 220 Hz left and 330 Hz right, -6 dBFS
 *   2048-2559 noise bursts at -6 dBFS, 64 frames on and 64 off, right shifted 32
 *   2560-3071 noise at -60 dBFS
 *   3072-3583 sweep from 20 Hz to 20 kHz, -6 dBFS, right is the left negated
 *   3584-4095 0x7FFF, -0x8000, then silence on both channels
 *
 * A four-cycle pitch transition window overrides the pattern: cycle 1 is a clean
 * monophonic note of 110 Hz that changes to 300 Hz at frame 2264, and cycle 2
 * continues 300 Hz for its first 1024 frames. Cycles 0 and 3 run the pattern
 * above.
 *
 * Samples are Q15, a signed 16-bit value held in an int32_t: [-0x8000, 0x7FFF].
 * The note and the sweep are -6 dBFS sines built from a parabola, so the pattern
 * needs neither libm nor a particular host rounding mode.
 *
 * The sample rate is explicit, an effect's verified device rate in Hz, so the
 * pattern's frequencies stay right at any rate. Each instance owns its generator
 * and phases and seeds them the same way, so two instances given the same rate
 * produce the same samples and never disturb each other. Integer only, no
 * allocation and no global state, so x86-64 and AArch64 generate the same
 * samples.
 */
#ifndef DP4_SIGNAL_H
#define DP4_SIGNAL_H

#include <stddef.h>
#include <stdint.h>

/* One step of the xorshift generator behind the noise. */
static inline uint32_t dp4_signal_xorshift(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

typedef struct {
  uint32_t noise[2];
  uint32_t saw[2];
  uint32_t step[2]; /* sawtooth phase steps, 220 Hz and 330 Hz */
  uint32_t note[2]; /* note phase steps, 110 Hz and 300 Hz */
  uint32_t sweep;
  uint32_t rate;
  uint32_t frame;
} dp4_signal;

/* Seeds the pattern for `sample_rate`, in Hz. Returns 0, or -1 for a rate of 0,
 * which leaves the instance emitting silence. */
int dp4_signal_init(dp4_signal *signal, unsigned sample_rate);

/* One stereo frame of Q15 samples. */
void dp4_signal_next(dp4_signal *signal, int32_t *left, int32_t *right);

void dp4_signal_fill(dp4_signal *signal, int32_t *left, int32_t *right, size_t frames);

#endif /* DP4_SIGNAL_H */
