/* The generated-input pattern of tests/dp4_signal.c against its description in
 * dp4_signal.h: determinism, per-instance state, Q15 bounds, the pattern's
 * anchors, the note's 110 -> 300 Hz change, and the explicit sample rate.
 *
 * Expectations are hand-derived from the pattern, never read back from an
 * effect: the reference noise is the header's own xorshift, the saw starts at
 * the bottom of its half-scale range, the sweep starts at phase zero, and the
 * click is the two full-scale words. Frequencies are measured from upward
 * zero crossings, which no phase convention can fake.
 */
#include "dp4_signal.h"

#include <stdio.h>
#include <string.h>

#define CYCLE_FRAMES 4096u
#define CYCLES 4u
#define STREAM_FRAMES (CYCLE_FRAMES * CYCLES)
#define SAW_FIRST 1024u
#define BURST_FIRST 2048u
#define BURST_FRAMES 512u
#define QUIET_FIRST 2560u
#define SWEEP_FIRST 3072u
#define SWEEP_FRAMES 512u
#define CLICK_FIRST 3584u
#define NOTE_FIRST 4096u
#define NOTE_CHANGE 6360u /* cycle 1, part 2264 */
#define NOTE_LAST 9216u   /* cycle 2, part 1024 */
#define SECOND_CLICK (3u * CYCLE_FRAMES + CLICK_FIRST)
#define SECOND_SWEEP (3u * CYCLE_FRAMES + SWEEP_FIRST)
#define ADVANCE 1234u
#define BLOCK 4096u

#define FULL 0x8000
#define HALF 0x4000
#define QUIET 32
#define PEAK 0x3E00

static int32_t stream_l[STREAM_FRAMES];
static int32_t stream_r[STREAM_FRAMES];
static int32_t copy_l[STREAM_FRAMES];
static int32_t copy_r[STREAM_FRAMES];
static int32_t scratch_l[BLOCK];
static int32_t scratch_r[BLOCK];

static const unsigned rates[] = {1u, 8000u, 44100u, 48000u, 96000u};

static unsigned check_flag(unsigned rate, const char *what, size_t frame) {
  printf("     %6u Hz %-20s frame %5zu\n", rate, what, frame);
  return 1;
}

/* One value in [low, high], with low == high for an exact anchor. */
static unsigned check_value(unsigned rate, const char *what, size_t frame, int32_t got, int32_t low,
                            int32_t high) {
  if (got >= low && got <= high) {
    return 0;
  }
  printf("     %6u Hz %-20s frame %5zu: %6ld not in [%6ld, %6ld]\n", rate, what, frame, (long)got,
         (long)low, (long)high);
  return 1;
}

static unsigned check_pair(unsigned rate, const char *what, const int32_t *left,
                           const int32_t *right, size_t first, size_t last, int32_t low,
                           int32_t high) {
  for (size_t i = first; i < last; i++) {
    if (left[i] < low || left[i] > high || right[i] < low || right[i] > high) {
      printf("     %6u Hz %-20s frame %5zu: %6ld/%6ld not in [%6ld, %6ld]\n", rate, what, i,
             (long)left[i], (long)right[i], (long)low, (long)high);
      return 1;
    }
  }
  return 0;
}

static unsigned check_mono(unsigned rate, const char *what, const int32_t *left,
                           const int32_t *right, size_t first, size_t last) {
  for (size_t i = first; i < last; i++) {
    if (left[i] != right[i]) {
      return check_flag(rate, what, i);
    }
  }
  return 0;
}

static unsigned check_negated(unsigned rate, const char *what, const int32_t *left,
                              const int32_t *right, size_t first, size_t last) {
  for (size_t i = first; i < last; i++) {
    if (left[i] != -right[i]) {
      return check_flag(rate, what, i);
    }
  }
  return 0;
}

static unsigned check_stereo(unsigned rate, const char *what, const int32_t *left,
                             const int32_t *right, size_t first, size_t last) {
  for (size_t i = first; i < last; i++) {
    if (left[i] != right[i]) {
      return 0;
    }
  }
  return check_flag(rate, what, first);
}

static int32_t peak_of(const int32_t *samples, size_t first, size_t last) {
  int32_t peak = 0;
  for (size_t i = first; i < last; i++) {
    int32_t magnitude = samples[i] < 0 ? -samples[i] : samples[i];
    peak = magnitude > peak ? magnitude : peak;
  }
  return peak;
}

static int32_t ref_noise(uint32_t state) {
  return (int32_t)(dp4_signal_xorshift(&state) >> 16) - 0x8000;
}

static unsigned check_xorshift(void) {
  static const uint32_t seed[2] = {0x2545F491u, 0x9E3779B9u};
  static const uint32_t want[2][3] = {
      {0xE124B63Au, 0x8B9A74ABu, 0x64E1B3ACu},
      {0x510C4619u, 0xE02E553Eu, 0x7BB98F3Au},
  };
  unsigned bad = 0;
  for (size_t s = 0; s < 2u; s++) {
    uint32_t state = seed[s];
    for (size_t step = 0; step < 3u; step++) {
      uint32_t got = dp4_signal_xorshift(&state);
      if (got != want[s][step]) {
        printf("     xorshift seed %08lX step %zu: got %08lX, want %08lX\n", (unsigned long)seed[s],
               step, (unsigned long)got, (unsigned long)want[s][step]);
        bad++;
      }
    }
  }
  return bad;
}

static unsigned check_bounds(unsigned rate) {
  for (size_t i = 0; i < STREAM_FRAMES; i++) {
    unsigned bad = check_value(rate, "left bounds", i, stream_l[i], -FULL, FULL - 1);
    if (bad != 0u) {
      return bad;
    }
    bad = check_value(rate, "right bounds", i, stream_r[i], -FULL, FULL - 1);
    if (bad != 0u) {
      return bad;
    }
  }
  return 0;
}

/* The pattern in cycles 0 and 3, at every rate: the anchors the note windows
 * cannot reach. */
static unsigned check_pattern(unsigned rate) {
  const int32_t *left = stream_l;
  const int32_t *right = stream_r;
  int32_t noise_left = ref_noise(0x2545F491u);
  int32_t noise_right = ref_noise(0x9E3779B9u);
  unsigned bad = 0;
  bad += check_value(rate, "noise left", 0u, left[0], noise_left, noise_left);
  bad += check_value(rate, "noise right", 0u, right[0], noise_right, noise_right);
  bad += check_stereo(rate, "noise stereo", left, right, 0u, SAW_FIRST);
  bad += check_value(rate, "saw start left", SAW_FIRST, left[SAW_FIRST], -HALF, -HALF);
  bad += check_value(rate, "saw start right", SAW_FIRST, right[SAW_FIRST], -HALF, -HALF);
  bad += check_pair(rate, "saw range", left, right, SAW_FIRST, SAW_FIRST + 1024u, -HALF, HALF);
  bad += check_value(rate, "burst left off", BURST_FIRST + 64u, left[BURST_FIRST + 64u], 0, 0);
  bad += check_value(rate, "burst right off", BURST_FIRST + 32u, right[BURST_FIRST + 32u], 0, 0);
  bad += check_value(rate, "burst left gate", BURST_FIRST + 96u, left[BURST_FIRST + 96u], 0, 0);
  bad += check_pair(rate, "burst range", left, right, BURST_FIRST, BURST_FIRST + BURST_FRAMES,
                    -HALF, HALF);
  bad +=
      check_pair(rate, "quiet noise range", left, right, QUIET_FIRST, SWEEP_FIRST, -QUIET, QUIET);
  bad += check_value(rate, "sweep start left", SWEEP_FIRST, left[SWEEP_FIRST], 0, 0);
  bad += check_value(rate, "sweep start right", SWEEP_FIRST, right[SWEEP_FIRST], 0, 0);
  bad += check_pair(rate, "sweep range", left, right, SWEEP_FIRST, SWEEP_FIRST + SWEEP_FRAMES,
                    -HALF, HALF);
  bad +=
      check_negated(rate, "sweep polarity", left, right, SWEEP_FIRST, SWEEP_FIRST + SWEEP_FRAMES);
  bad += check_value(rate, "click peak left", CLICK_FIRST, left[CLICK_FIRST], 0x7FFF, 0x7FFF);
  bad += check_value(rate, "click peak right", CLICK_FIRST, right[CLICK_FIRST], 0x7FFF, 0x7FFF);
  bad += check_value(rate, "click trough left", CLICK_FIRST + 1u, left[CLICK_FIRST + 1u], -FULL,
                     -FULL);
  bad += check_value(rate, "click trough right", CLICK_FIRST + 1u, right[CLICK_FIRST + 1u], -FULL,
                     -FULL);
  bad += check_pair(rate, "click tail", left, right, CLICK_FIRST + 2u, CYCLE_FRAMES, 0, 0);
  bad += check_value(rate, "cycle 3 click", SECOND_CLICK, left[SECOND_CLICK], 0x7FFF, 0x7FFF);
  bad += check_value(rate, "cycle 3 trough", SECOND_CLICK + 1u, right[SECOND_CLICK + 1u], -FULL,
                     -FULL);
  bad += check_value(rate, "cycle 3 sweep", SECOND_SWEEP, right[SECOND_SWEEP], 0, 0);
  bad += check_stereo(rate, "cycle 3 noise stereo", left, right, 3u * CYCLE_FRAMES,
                      3u * CYCLE_FRAMES + SAW_FIRST);
  if (rate == 1u) {
    bad +=
        check_pair(rate, "1 Hz saw held", left, right, SAW_FIRST, SAW_FIRST + 1024u, -HALF, -HALF);
    bad += check_pair(rate, "1 Hz sweep held", left, right, SWEEP_FIRST, SWEEP_FIRST + SWEEP_FRAMES,
                      0, 0);
  } else {
    bad += check_value(rate, "saw peak", SAW_FIRST, peak_of(left, SAW_FIRST, SAW_FIRST + 1024u),
                       PEAK, FULL);
    bad += check_value(rate, "sweep peak", SWEEP_FIRST,
                       peak_of(left, SWEEP_FIRST, SWEEP_FIRST + SWEEP_FRAMES), PEAK, FULL);
  }
  return bad;
}

/* The held note overrides cycles 1 and 2's first 1024 frames. */
static unsigned check_notes(unsigned rate) {
  const int32_t *left = stream_l;
  const int32_t *right = stream_r;
  int32_t peak = peak_of(left, NOTE_FIRST, NOTE_LAST);
  unsigned bad = 0;
  bad += check_pair(rate, "note range", left, right, NOTE_FIRST, NOTE_LAST, -HALF, HALF);
  bad += check_mono(rate, "note mono", left, right, NOTE_FIRST, NOTE_LAST);
  if (rate == 1u) {
    bad += check_value(rate, "1 Hz note silent", NOTE_FIRST, peak, 0, 0);
  } else {
    bad += check_value(rate, "note peak", NOTE_FIRST, peak, PEAK, FULL);
  }
  return bad;
}

static unsigned crossings(const int32_t *left, size_t first, size_t last) {
  unsigned count = 0;
  for (size_t i = first + 1u; i < last; i++) {
    if (left[i - 1u] < 0 && left[i] >= 0) {
      count++;
    }
  }
  return count;
}

/* Frames between upward zero crossings, within a frame of rate/hz per cycle. */
static unsigned check_spacing(unsigned rate, const char *what, size_t first, size_t last,
                              unsigned hz) {
  size_t from = 0;
  size_t to = 0;
  uint64_t count = 0;
  for (size_t i = first + 1u; i < last; i++) {
    if (stream_l[i - 1u] < 0 && stream_l[i] >= 0) {
      if (count == 0u) {
        from = i;
      }
      to = i;
      count++;
    }
  }
  if (count < 2u) {
    return check_flag(rate, what, first);
  }
  uint64_t cycles = count - 1u;
  uint64_t span = (uint64_t)(to - from);
  uint64_t want = (cycles * (uint64_t)rate + hz / 2u) / hz;
  if (span + cycles >= want && span <= want + cycles) {
    return 0;
  }
  printf("     %6u Hz %-20s %llu frames over %llu cycles, want about %llu each\n", rate, what,
         (unsigned long long)span, (unsigned long long)cycles, (unsigned long long)(rate / hz));
  return 1;
}

/* Measured rates, so the 110 -> 300 Hz change cannot hide behind a phase. The
 * sweep needs a Nyquist above 20 kHz to read its rising pitch at all. */
static unsigned check_frequencies(unsigned rate) {
  if (rate == 1u) {
    return 0;
  }
  unsigned bad = 0;
  bad += check_spacing(rate, "note 110 Hz", NOTE_FIRST, NOTE_CHANGE, 110u);
  bad += check_spacing(rate, "note 300 Hz", NOTE_CHANGE, NOTE_LAST, 300u);
  if (rate >= 44100u) {
    if (crossings(stream_l, SWEEP_FIRST, SWEEP_FIRST + 128u) > 10u) {
      bad += check_flag(rate, "sweep starts slow", SWEEP_FIRST);
    }
    if (crossings(stream_l, SWEEP_FIRST + 384u, SWEEP_FIRST + SWEEP_FRAMES) < 20u) {
      bad += check_flag(rate, "sweep ends fast", SWEEP_FIRST + 384u);
    }
  }
  return bad;
}

/* Two instances at the same position agree with the stream, so advancing one
 * cannot have moved the other. Filling and next() agree frame for frame. */
static unsigned check_state(unsigned rate) {
  dp4_signal advanced;
  dp4_signal fresh;
  dp4_signal split;
  if (dp4_signal_init(&advanced, rate) != 0 || dp4_signal_init(&fresh, rate) != 0 ||
      dp4_signal_init(&split, rate) != 0) {
    return check_flag(rate, "init", 0u);
  }
  dp4_signal_fill(&advanced, scratch_l, scratch_r, ADVANCE);
  dp4_signal_fill(&advanced, scratch_l, scratch_r, BLOCK);
  for (size_t i = 0; i < BLOCK; i++) {
    if (scratch_l[i] != stream_l[ADVANCE + i] || scratch_r[i] != stream_r[ADVANCE + i]) {
      return check_flag(rate, "advanced instance", ADVANCE + i);
    }
  }
  dp4_signal_fill(&fresh, scratch_l, scratch_r, BLOCK);
  for (size_t i = 0; i < BLOCK; i++) {
    if (scratch_l[i] != stream_l[i] || scratch_r[i] != stream_r[i]) {
      return check_flag(rate, "fresh instance", i);
    }
  }
  dp4_signal_fill(&split, scratch_l, scratch_r, BLOCK / 2u);
  for (size_t i = BLOCK / 2u; i < BLOCK; i++) {
    dp4_signal_next(&split, &scratch_l[i], &scratch_r[i]);
  }
  for (size_t i = 0; i < BLOCK; i++) {
    if (scratch_l[i] != stream_l[i] || scratch_r[i] != stream_r[i]) {
      return check_flag(rate, "next matches fill", i);
    }
  }
  return 0;
}

static unsigned check_rate(unsigned rate) {
  dp4_signal first;
  dp4_signal second;
  if (dp4_signal_init(&first, rate) != 0) {
    return check_flag(rate, "init", 0u);
  }
  dp4_signal_fill(&first, stream_l, stream_r, STREAM_FRAMES);
  unsigned bad = check_bounds(rate);
  bad += check_pattern(rate);
  bad += check_notes(rate);
  bad += check_frequencies(rate);
  bad += check_state(rate);
  if (dp4_signal_init(&second, rate) != 0) {
    return bad + check_flag(rate, "reinit", 0u);
  }
  dp4_signal_fill(&second, copy_l, copy_r, STREAM_FRAMES);
  if (memcmp(stream_l, copy_l, sizeof stream_l) != 0) {
    bad += check_flag(rate, "left determinism", 0u);
  }
  if (memcmp(stream_r, copy_r, sizeof stream_r) != 0) {
    bad += check_flag(rate, "right determinism", 0u);
  }
  return bad;
}

static unsigned check_zero_rate(void) {
  dp4_signal signal;
  unsigned bad = 0;
  if (dp4_signal_init(&signal, 0u) != -1) {
    printf("     a rate of 0 Hz did not return -1\n");
    bad++;
  }
  dp4_signal_fill(&signal, scratch_l, scratch_r, BLOCK);
  for (size_t i = 0; i < BLOCK; i++) {
    if (scratch_l[i] != 0 || scratch_r[i] != 0) {
      printf("     a rejected rate is not silent: %ld/%ld at frame %zu\n", (long)scratch_l[i],
             (long)scratch_r[i], i);
      bad++;
      break;
    }
  }
  return bad;
}

int main(void) {
  unsigned differing = check_xorshift();
  for (size_t i = 0; i < sizeof rates / sizeof rates[0]; i++) {
    differing += check_rate(rates[i]);
  }
  differing += check_zero_rate();
  printf("signal          %s  %zu rates\n", differing == 0u ? "PASS" : "FAIL",
         sizeof rates / sizeof rates[0]);
  return differing == 0u ? 0 : 1;
}
