/* The stereo test signal behind the audio coverage captures: 4,096 frames
 * that repeat, with the noise, tone and sweep phases continuing from one
 * repeat to the next.
 *
 *   0-1023    full-scale noise
 *   1024-2047 sawtooth 220 Hz left and 330 Hz right, -6 dBFS
 *   2048-2559 noise bursts at -6 dBFS, 64 frames on and 64 off, right 32 late
 *   2560-3071 noise at -60 dBFS
 *   3072-3583 sweep from 20 Hz to 20 kHz, -6 dBFS, right is the left negated
 *   3584-4095 0x7FFFFF, -0x800000, then silence on both channels
 *
 * A four-cycle pitch transition window overrides the pattern: cycle 1 is a clean
 * monophonic note of 110 Hz that changes to 300 Hz at frame 2264, and cycle 2
 * continues 300 Hz for its first 1024 frames. Cycles 0 and 3 run the pattern
 * above.
 *
 * Integer only, so every host generates the same words at the same rate.
 */
#ifndef R4K_SIGNAL_H
#define R4K_SIGNAL_H

#include <stdint.h>

typedef struct {
  uint32_t noise[2];
  uint32_t saw[2];
  uint32_t step[2];
  uint32_t sweep;
  uint32_t frame;
  unsigned rate;
} r4k_signal;

static inline uint32_t r4k_signal_xorshift(uint32_t *state) {
  uint32_t x = *state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  *state = x;
  return x;
}

/* One cycle of `hz` as a phase step over the 2^32 range. */
static inline uint32_t r4k_signal_hz_step(unsigned hz, unsigned rate) {
  return (uint32_t)(((uint64_t)hz << 32) / rate);
}

/* Uniform over the whole 24-bit range. */
static inline int32_t r4k_signal_noise(uint32_t *state) {
  return (int32_t)(r4k_signal_xorshift(state) >> 8) - 0x800000;
}

static inline int32_t r4k_signal_saw(uint32_t *phase, uint32_t step) {
  const int32_t value = (int32_t)(*phase >> 8) - 0x800000;
  *phase += step;
  return value / 2;
}

/* A parabola through the half cycles, within a fraction of a percent of a sine
 * and free of both libm and the host's rounding mode. */
static inline int32_t r4k_signal_sine(uint32_t phase) {
  const uint32_t word = phase >> 8;
  const int32_t t = (word & 0x800000u) != 0u ? (int32_t)(0xFFFFFFu - word) : (int32_t)word;
  const int32_t bump = (int32_t)(((int64_t)t * (int64_t)(0x1000000 - t)) >> 23);
  const int32_t value = (int32_t)(((int64_t)bump * 0x400000) >> 23);
  return (phase & 0x80000000u) != 0u ? -value : value;
}

static inline uint32_t r4k_signal_word(int32_t value) { return (uint32_t)value & 0xffffffu; }

static inline void r4k_signal_init(r4k_signal *signal, unsigned rate) {
  signal->noise[0] = 0x2545F491u;
  signal->noise[1] = 0x9E3779B9u;
  signal->saw[0] = 0;
  signal->saw[1] = 0;
  signal->step[0] = r4k_signal_hz_step(220u, rate);
  signal->step[1] = r4k_signal_hz_step(330u, rate);
  signal->sweep = 0;
  signal->frame = 0;
  signal->rate = rate;
}

/* One stereo frame as signed 24-bit words in the low three bytes. */
static inline void r4k_signal_next(r4k_signal *signal, uint32_t *left, uint32_t *right) {
  enum { PATTERN_FRAMES = 4096, PART_FRAMES = 512, SWEEP_FIRST = 3072, SWEEP_FRAMES = 512 };
  const uint32_t cycle = signal->frame / PATTERN_FRAMES;
  const uint32_t part = signal->frame & (PATTERN_FRAMES - 1u);
  signal->frame++;
  if ((cycle & 3u) == 1u) {
    const unsigned hz = part < 2264u ? 110u : 300u;
    const int32_t value = r4k_signal_sine(signal->sweep);
    signal->sweep += r4k_signal_hz_step(hz, signal->rate);
    *left = *right = r4k_signal_word(value);
    return;
  }
  if ((cycle & 3u) == 2u && part < 1024u) {
    const int32_t value = r4k_signal_sine(signal->sweep);
    signal->sweep += r4k_signal_hz_step(300u, signal->rate);
    *left = *right = r4k_signal_word(value);
    return;
  }
  if (part < 1024u) {
    *left = r4k_signal_word(r4k_signal_noise(&signal->noise[0]));
    *right = r4k_signal_word(r4k_signal_noise(&signal->noise[1]));
  } else if (part < 2048u) {
    *left = r4k_signal_word(r4k_signal_saw(&signal->saw[0], signal->step[0]));
    *right = r4k_signal_word(r4k_signal_saw(&signal->saw[1], signal->step[1]));
  } else if (part < 2048u + PART_FRAMES) {
    const uint32_t n = part - 2048u;
    *left = r4k_signal_word((n % 128u) < 64u ? r4k_signal_noise(&signal->noise[0]) / 2 : 0);
    *right =
        r4k_signal_word(((n + 32u) % 128u) < 64u ? r4k_signal_noise(&signal->noise[1]) / 2 : 0);
  } else if (part < 3072u) {
    *left = r4k_signal_word(r4k_signal_noise(&signal->noise[0]) / 1024);
    *right = r4k_signal_word(r4k_signal_noise(&signal->noise[1]) / 1024);
  } else if (part < 3584u) {
    const unsigned index = part - SWEEP_FIRST;
    if (index == 0u) {
      signal->sweep = 0;
    }
    const int32_t value = r4k_signal_sine(signal->sweep);
    signal->sweep +=
        r4k_signal_hz_step(20u + ((20000u - 20u) * index) / (SWEEP_FRAMES - 1u), signal->rate);
    *left = r4k_signal_word(value);
    *right = r4k_signal_word(-value);
  } else {
    const uint32_t n = part - 3584u;
    const int32_t value = n == 0u ? 0x7FFFFF : n == 1u ? -0x800000 : 0;
    *left = *right = r4k_signal_word(value);
  }
}

#endif /* R4K_SIGNAL_H */
