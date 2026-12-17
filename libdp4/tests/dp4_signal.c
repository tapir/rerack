#include "dp4_signal.h"

#define PATTERN_FRAMES 4096u
#define PART_FRAMES 512u
#define SWEEP_FIRST 3072u
#define SWEEP_FRAMES 512u
#define SWEEP_MIN_HZ 20u
#define SWEEP_MAX_HZ 20000u
#define NOTE_FIRST_HZ 110u
#define NOTE_SECOND_HZ 300u
#define NOTE_CHANGE 2264u
#define HALF_SCALE 0x4000

/* One cycle of `hz` as a phase step over the 2^32 range. */
static uint32_t hz_step(unsigned sample_rate, unsigned hz) {
  return (uint32_t)(((uint64_t)hz << 32) / sample_rate);
}

/* Uniform over the whole Q15 range. */
static int32_t noise_sample(uint32_t *state) {
  return (int32_t)(dp4_signal_xorshift(state) >> 16) - 0x8000;
}

static int32_t saw_sample(uint32_t *phase, uint32_t step) {
  int32_t value = (int32_t)(*phase >> 16) - 0x8000;
  *phase += step;
  return value / 2;
}

/* A parabola over each half cycle, so no libm and no host rounding mode. */
static int32_t sine_sample(uint32_t phase) {
  uint32_t word = phase >> 16;
  int32_t t = (word & 0x8000u) != 0u ? (int32_t)(0xFFFFu - word) : (int32_t)word;
  int32_t bump = (int32_t)(((int64_t)t * (int64_t)(0x10000 - t)) >> 15);
  int32_t value = (int32_t)(((int64_t)bump * HALF_SCALE) >> 15);
  return (phase & 0x80000000u) != 0u ? -value : value;
}

int dp4_signal_init(dp4_signal *signal, unsigned sample_rate) {
  if (sample_rate == 0u) {
    *signal = (dp4_signal){0};
    return -1;
  }
  signal->noise[0] = 0x2545F491u;
  signal->noise[1] = 0x9E3779B9u;
  signal->saw[0] = 0;
  signal->saw[1] = 0;
  signal->step[0] = hz_step(sample_rate, 220u);
  signal->step[1] = hz_step(sample_rate, 330u);
  signal->note[0] = hz_step(sample_rate, NOTE_FIRST_HZ);
  signal->note[1] = hz_step(sample_rate, NOTE_SECOND_HZ);
  signal->sweep = 0;
  signal->rate = sample_rate;
  signal->frame = 0;
  return 0;
}

void dp4_signal_next(dp4_signal *signal, int32_t *left, int32_t *right) {
  if (signal->rate == 0u) {
    *left = 0;
    *right = 0;
    return;
  }
  uint32_t cycle = signal->frame / PATTERN_FRAMES;
  uint32_t part = signal->frame & (PATTERN_FRAMES - 1u);
  signal->frame++;
  if ((cycle & 3u) == 1u) {
    uint32_t note = part < NOTE_CHANGE ? 0u : 1u;
    int32_t value = sine_sample(signal->sweep);
    signal->sweep += signal->note[note];
    *left = value;
    *right = value;
    return;
  }
  if ((cycle & 3u) == 2u && part < 1024u) {
    int32_t value = sine_sample(signal->sweep);
    signal->sweep += signal->note[1];
    *left = value;
    *right = value;
    return;
  }
  if (part < 1024u) {
    *left = noise_sample(&signal->noise[0]);
    *right = noise_sample(&signal->noise[1]);
  } else if (part < 2048u) {
    *left = saw_sample(&signal->saw[0], signal->step[0]);
    *right = saw_sample(&signal->saw[1], signal->step[1]);
  } else if (part < 2048u + PART_FRAMES) {
    uint32_t n = part - 2048u;
    *left = (n % 128u) < 64u ? noise_sample(&signal->noise[0]) / 2 : 0;
    *right = ((n + 32u) % 128u) < 64u ? noise_sample(&signal->noise[1]) / 2 : 0;
  } else if (part < SWEEP_FIRST) {
    *left = noise_sample(&signal->noise[0]) / 1024;
    *right = noise_sample(&signal->noise[1]) / 1024;
  } else if (part < SWEEP_FIRST + SWEEP_FRAMES) {
    unsigned index = part - SWEEP_FIRST;
    if (index == 0u) {
      signal->sweep = 0;
    }
    int32_t value = sine_sample(signal->sweep);
    signal->sweep += hz_step(signal->rate, SWEEP_MIN_HZ + ((SWEEP_MAX_HZ - SWEEP_MIN_HZ) * index) /
                                                              (SWEEP_FRAMES - 1u));
    *left = value;
    *right = -value;
  } else {
    uint32_t n = part - (SWEEP_FIRST + SWEEP_FRAMES);
    int32_t value = n == 0u ? 0x7FFF : n == 1u ? -0x8000 : 0;
    *left = value;
    *right = value;
  }
}

void dp4_signal_fill(dp4_signal *signal, int32_t *left, int32_t *right, size_t frames) {
  for (size_t i = 0; i < frames; i++) {
    dp4_signal_next(signal, left + i, right + i);
  }
}
