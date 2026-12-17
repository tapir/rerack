/* Reverb 4000 NonLin2: the wet engine the setup's X and Y words drive.
 *
 * The DSP runs a 56-bit accumulator with a 24-bit fraction: one full-scale
 * word (0x800000) maps to 2^47. The engine's rings, pointers and DC filter
 * states live in the state; the coefficient tables and the offsets come from
 * the config. A different config keeps the delay rings and the feedback state:
 * the words the reference writes straight into DSP memory land on the next
 * eight-frame boundary, and the words it sends through the DSP command buffer
 * land on the second half of that aperture. The live gain words then glide to
 * their new targets.
 */
#include "r4k_nonlin2.h"
#include "r4k_job.h"

#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_input_dc.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_process.h"

enum {
  NONLIN2_RING_MASK = R4K_NONLIN2_RING_WORDS - 1,
  NONLIN2_LONG_MASK = R4K_NONLIN2_LONG_WORDS - 1,
  NONLIN2_LONG_BASE = 0x180000,
  NONLIN2_LONG_LAST = 0x19ffff,
  NONLIN2_RING_BASE_0 = 0x1a0000,
  NONLIN2_RING_BASE_1 = 0x1a8000,
  NONLIN2_RING_BASE_2 = 0x1b0000,
  NONLIN2_RING_LAST_0 = 0x1a7fff,
  NONLIN2_RING_LAST_1 = 0x1affff,
  NONLIN2_RING_LAST_2 = 0x1b7fff,
  NONLIN2_INPUT_BLOCK = 0x740,
  NONLIN2_WET_BLOCK = 0x700,
  NONLIN2_DRY_BLOCK = 0x594,
  NONLIN2_DECIMATOR = 0x400,
  NONLIN2_INTERPOLATOR = 0x400,
  NONLIN2_GAIN_RING = 0x500,
  NONLIN2_GAIN_TARGETS = 0x510,
};

enum { NONLIN2_INTERPOLATOR_WORDS = 100 };

/* The reference sends some edit words through the DSP command buffer instead of
 * writing DSP memory. The audio interrupt consumes one transfer on the second
 * half of the aperture it was issued in, and the envelope's second transfer
 * waits for the first, so its words land one half aperture later. Every other
 * edit word is a direct write and lands on the block boundary. */
typedef struct {
  uint16_t index;
  uint8_t epoch;
} nonlin2_staged_word;

static const nonlin2_staged_word k_nonlin2_staged[] = {
    {R4K_NONLIN2_PRE_DELAY, 1},          {R4K_NONLIN2_ENVELOPE_RATES, 2},
    {R4K_NONLIN2_ENVELOPE_RATES + 1, 2}, {R4K_NONLIN2_ENVELOPE_RATES + 2, 1},
    {R4K_NONLIN2_ENVELOPE_RATES + 3, 1}, {R4K_NONLIN2_ENVELOPE_RATES + 4, 1},
    {R4K_NONLIN2_ENVELOPE_RATES + 5, 1}, {R4K_NONLIN2_ENVELOPE_RATES + 6, 1},
    {R4K_NONLIN2_ENVELOPE_RATES + 7, 1}, {R4K_NONLIN2_LATE_FILTER + 16, 1},
    {R4K_NONLIN2_LATE_FILTER + 17, 1},   {R4K_NONLIN2_LATE_FILTER + 18, 1},
    {R4K_NONLIN2_LATE_FILTER + 19, 1},   {R4K_NONLIN2_LATE_FILTER + 20, 1},
    {R4K_NONLIN2_LATE_FILTER + 21, 1},   {R4K_NONLIN2_LATE_OFFSETS + 0, 1},
    {R4K_NONLIN2_LATE_OFFSETS + 1, 1},   {R4K_NONLIN2_LATE_OFFSETS + 2, 1},
    {R4K_NONLIN2_LATE_OFFSETS + 3, 1},   {R4K_NONLIN2_LATE_OFFSETS + 4, 1},
    {R4K_NONLIN2_LATE_OFFSETS + 5, 1},   {R4K_NONLIN2_LATE_OFFSETS + 6, 1},
    {R4K_NONLIN2_LATE_OFFSETS + 7, 1},   {R4K_NONLIN2_LATE_OFFSETS + 8, 1},
};

enum { NONLIN2_STAGED_WORDS = sizeof k_nonlin2_staged / sizeof *k_nonlin2_staged };

/* The audio path reaches the middle of an aperture here, where one transfer the
 * reference consumed becomes live. */
static void nonlin2_stage_half(r4k_nonlin2_state *state) {
  const unsigned epoch = state->staged_epoch;
  if (epoch == 0) {
    return;
  }
  for (unsigned i = 0; i < NONLIN2_STAGED_WORDS; ++i) {
    if (k_nonlin2_staged[i].epoch == epoch) {
      state->coef[k_nonlin2_staged[i].index] = state->applied.coef[k_nonlin2_staged[i].index];
    }
  }
  state->staged_epoch = epoch == 1 ? 2 : 0;
}

static int64_t nonlin2_product(int32_t x, int32_t y) {
  return 2 * (int64_t)r4k_s24((uint32_t)x) * r4k_s24((uint32_t)y);
}

/* The DSP rounds at the word boundary, tie to even, and keeps the result at
 * accumulator scale for the next MAC. */
static int64_t nonlin2_macr(int64_t accumulator, int32_t x, int32_t y) {
  return r4k_round_acc(r4k_mac(accumulator, x, y));
}

static int64_t nonlin2_word_acc(int32_t word) { return r4k_word_acc(r4k_s24((uint32_t)word)); }

/* A step that stays inside a power-of-two modulo window and the 24-bit address
 * space needs no correction: window and pointer are both plain masks. */
static inline uint32_t nonlin2_step(uint32_t address, int32_t delta, uint32_t mask) {
  const uint32_t next = address + (uint32_t)delta;
  if (R4K_LIKELY((mask & (mask + 1)) == 0 && (uint32_t)delta + mask <= 2 * mask &&
                 (address | next) <= 0xffffffu)) {
    return (address & ~mask) | (next & mask);
  }
  const uint32_t modulo = mask + 1;
  const uint32_t low = address & ~mask;
  const uint32_t high = low + modulo - 1;
  uint32_t wrapped = next & 0xffffffu;
  if (delta > 0 && wrapped > high) {
    wrapped -= modulo;
  } else if (delta < 0 && wrapped < low) {
    wrapped += modulo;
  }
  return wrapped & 0xffffffu;
}

static inline int32_t nonlin2_x(const r4k_nonlin2_state *state, uint32_t address) {
  return r4k_nonlin2_read_low(state, false, address & R4K_NONLIN2_WORD_MASK);
}

static inline int32_t nonlin2_y(const r4k_nonlin2_state *state, uint32_t address) {
  return r4k_nonlin2_read_low(state, true, address & R4K_NONLIN2_WORD_MASK);
}

static inline void nonlin2_x_store(r4k_nonlin2_state *state, uint32_t address, int32_t value) {
  r4k_nonlin2_store_low(state, false, address & R4K_NONLIN2_WORD_MASK, value);
}

static inline void nonlin2_y_store(r4k_nonlin2_state *state, uint32_t address, int32_t value) {
  r4k_nonlin2_store_low(state, true, address & R4K_NONLIN2_WORD_MASK, value);
}

static int32_t nonlin2_ring(const r4k_nonlin2_state *state, unsigned ring, uint32_t address) {
  return state->ring[ring][address & NONLIN2_RING_MASK];
}

static void nonlin2_ring_store(r4k_nonlin2_state *state, unsigned ring, uint32_t address,
                               int32_t value) {
  state->ring[ring][address & NONLIN2_RING_MASK] = value;
}

static int32_t nonlin2_long(const r4k_nonlin2_state *state, uint32_t address) {
  return state->long_ring[address & NONLIN2_LONG_MASK];
}

static void nonlin2_long_store(r4k_nonlin2_state *state, uint32_t address, int32_t value) {
  state->long_ring[address & NONLIN2_LONG_MASK] = value;
}

/* One ring of the character and diffuser FIRs. The three phases step in
 * lockstep so the loop's index, branch and ring mask serve all three, and each
 * phase keeps its own total so the additions stay in the firmware's order. A
 * position is masked only where it indexes the ring, which is exact modulo the
 * ring size, and no total can wrap the accumulator: one phase sums at most 128
 * signed 24-bit products. */
static int64_t nonlin2_fir(const int32_t *history, const int32_t *offsets, const int32_t *gains,
                           uint32_t cursor[3], unsigned first, unsigned end) {
  const unsigned lane = first % 3;
  uint64_t pos0 = cursor[lane];
  uint64_t pos1 = cursor[(lane + 1) % 3];
  uint64_t pos2 = cursor[(lane + 2) % 3];
  int64_t sum0 = 0;
  int64_t sum1 = 0;
  int64_t sum2 = 0;
  unsigned tap = first;
  for (; tap + 3 <= end; tap += 3) {
    pos0 += (uint32_t)offsets[tap];
    pos1 += (uint32_t)offsets[tap + 1];
    pos2 += (uint32_t)offsets[tap + 2];
    sum0 += (int64_t)history[pos0 & NONLIN2_RING_MASK] * gains[tap];
    sum1 += (int64_t)history[pos1 & NONLIN2_RING_MASK] * gains[tap + 1];
    sum2 += (int64_t)history[pos2 & NONLIN2_RING_MASK] * gains[tap + 2];
  }
  /* The one or two taps left over belong to the following phases, in order. */
  if (tap < end) {
    pos0 += (uint32_t)offsets[tap];
    sum0 += (int64_t)history[pos0 & NONLIN2_RING_MASK] * gains[tap];
    if (++tap < end) {
      pos1 += (uint32_t)offsets[tap];
      sum1 += (int64_t)history[pos1 & NONLIN2_RING_MASK] * gains[tap];
    }
  }
  cursor[lane] = (uint32_t)(pos0 & NONLIN2_RING_MASK);
  cursor[(lane + 1) % 3] = (uint32_t)(pos1 & NONLIN2_RING_MASK);
  cursor[(lane + 2) % 3] = (uint32_t)(pos2 & NONLIN2_RING_MASK);
  return r4k_round_acc(2 * ((sum0 + sum1) + sum2));
}

/* P:0x05e5..0x0609: two recursive allpass lines over X:0x1b0000. The
 * accumulators arrive from the character FIR, one per line. */
static void nonlin2_stage_allpass(r4k_nonlin2_state *state, int64_t *inout_a, int64_t *inout_b) {
  const int32_t *c = state->coef + R4K_NONLIN2_LATE_FILTER;
  const int32_t *n = state->coef + R4K_NONLIN2_LATE_OFFSETS;
  uint32_t r0 =
      state->ring_ptr[2] == NONLIN2_RING_LAST_2 ? NONLIN2_RING_BASE_2 : state->ring_ptr[2] + 1;
  state->ring_ptr[2] = r0;
  nonlin2_y_store(state, 0x107, (int32_t)r0);
  uint32_t r1 = r0;
  int32_t n0 = n[0];
  int32_t n1 = n[1];
  int64_t a = *inout_a;
  int64_t b = *inout_b;
  int32_t x0 = nonlin2_ring(state, 2, r0);
  int32_t y0 = c[0];
  int32_t y1 = c[1];
  int32_t x1;
  r0 = nonlin2_step(r0, n0, 0x7fff);

  x1 = r4k_store24(a);
  a = r4k_mac(a, y0, x0);
  r1 = nonlin2_step(r1, n1, 0x7fff);
  n1 = n[2];
  nonlin2_ring_store(state, 2, r0, r4k_store24(a));
  r0 = nonlin2_step(r0, 1, 0x7fff);
  n0 = n[3];
  a = -nonlin2_product(x1, c[0]);
  a = r4k_mac(a, x0, y1);
  x0 = nonlin2_ring(state, 2, r1);
  r1 = nonlin2_step(r1, n1, 0x7fff);
  y0 = c[2];
  y1 = c[3];
  x1 = r4k_store24(a);
  a = r4k_mac(a, y0, x0);
  nonlin2_ring_store(state, 2, r1, r4k_store24(a));
  r1 = nonlin2_step(r1, 1, 0x7fff);
  n1 = n[4];
  a = -nonlin2_product(x1, y0);
  a = nonlin2_macr(a, x0, y1);
  x0 = nonlin2_ring(state, 2, r0);
  r0 = nonlin2_step(r0, n0, 0x7fff);
  y0 = c[4];
  y1 = c[5];
  x1 = r4k_store24(a);
  a = r4k_mac(a, y0, x0);
  nonlin2_ring_store(state, 2, r0, r4k_store24(a));
  r0 = nonlin2_step(r0, 1, 0x7fff);
  n0 = n[5];
  a = -nonlin2_product(x1, y0);
  a = nonlin2_macr(a, x0, y1);
  x0 = nonlin2_ring(state, 2, r1);
  r1 = nonlin2_step(r1, n1, 0x7fff);
  y0 = c[6];
  y1 = c[7];
  x1 = r4k_store24(a);
  a = r4k_mac(a, y0, x0);
  nonlin2_ring_store(state, 2, r1, r4k_store24(a));
  r1 = nonlin2_step(r1, 1, 0x7fff);
  n1 = n[6];
  a = -nonlin2_product(x1, y0);
  a = nonlin2_macr(a, x0, y1);

  x0 = nonlin2_ring(state, 2, r0);
  r0 = nonlin2_step(r0, n0, 0x7fff);
  y0 = c[8];
  y1 = c[9];
  x1 = r4k_store24(b);
  b = r4k_mac(b, y0, x0);
  nonlin2_ring_store(state, 2, r0, r4k_store24(b));
  r0 = nonlin2_step(r0, 1, 0x7fff);
  n0 = n[7];
  b = -nonlin2_product(x1, y0);
  b = nonlin2_macr(b, x0, y1);
  x0 = nonlin2_ring(state, 2, r1);
  r1 = nonlin2_step(r1, n1, 0x7fff);
  y0 = c[10];
  y1 = c[11];
  x1 = r4k_store24(b);
  b = r4k_mac(b, y0, x0);
  nonlin2_ring_store(state, 2, r1, r4k_store24(b));
  r1 = nonlin2_step(r1, 1, 0x7fff);
  n1 = n[8];
  b = -nonlin2_product(x1, y0);
  b = nonlin2_macr(b, x0, y1);

  x0 = nonlin2_ring(state, 2, r0);
  r0 = nonlin2_step(r0, n0, 0x7fff);
  y0 = c[12];
  y1 = c[13];
  x1 = r4k_store24(b);
  b = r4k_mac(b, y0, x0);
  nonlin2_ring_store(state, 2, r0, r4k_store24(b));
  b = -nonlin2_product(x1, y0);
  b = r4k_mac(b, x0, y1);
  x0 = nonlin2_ring(state, 2, r1);
  r1 = nonlin2_step(r1, n1, 0x7fff);
  y0 = c[14];
  y1 = c[15];
  x1 = r4k_store24(b);
  b = r4k_mac(b, y0, x0);
  nonlin2_ring_store(state, 2, r1, r4k_store24(b));
  b = -nonlin2_product(x1, y0);

  y0 = c[16];
  b = nonlin2_macr(b, x0, y1);
  x0 = r4k_store24(a);
  a = nonlin2_product(y0, x0);
  y1 = c[17];
  const int32_t old_b = r4k_store24(b);
  b = nonlin2_product(x0, y1);
  y0 = c[18];
  a = nonlin2_macr(a, old_b, y0);
  b = nonlin2_macr(b, c[19], old_b);

  *inout_a = a;
  *inout_b = b;
  nonlin2_y_store(state, 0x0f, r4k_store24(a));
  nonlin2_y_store(state, 0x10, r4k_store24(b));
}

static void nonlin2_engine(r4k_nonlin2_state *state, int32_t mid, int64_t *out_a, int64_t *out_b) {
  const uint32_t long_ptr =
      state->long_ptr == NONLIN2_LONG_BASE ? NONLIN2_LONG_LAST : state->long_ptr - 1;
  state->long_ptr = long_ptr;
  nonlin2_x_store(state, 0x09, (int32_t)long_ptr);
  nonlin2_long_store(state, long_ptr, mid);
  const int32_t predelay = nonlin2_y(state, 0x0d);
  uint32_t read_ptr = long_ptr + (uint32_t)predelay;
  while (read_ptr > NONLIN2_LONG_LAST) {
    read_ptr -= R4K_NONLIN2_LONG_WORDS;
  }
  const int32_t delayed = nonlin2_long(state, read_ptr);
  nonlin2_y_store(state, 0x0a, delayed);

  const uint32_t base1 =
      state->ring_ptr[0] == NONLIN2_RING_BASE_0 ? NONLIN2_RING_LAST_0 : state->ring_ptr[0] - 1;
  state->ring_ptr[0] = base1;
  nonlin2_y_store(state, 0x102, (int32_t)base1);
  nonlin2_ring_store(state, 0, base1, delayed);

  uint32_t diffuser_cursor[] = {base1, base1, base1};
  int64_t a = nonlin2_fir(state->ring[0], state->coef + R4K_NONLIN2_DIFFUSER_OFFSETS,
                          state->coef + R4K_NONLIN2_DIFFUSER, diffuser_cursor, 0, 80);
  /* Recursive tail of the first FIR: one-pole low-passes in X:0x11c and X:0x11d, mixed by
   * tc[6] and tc[7]. The stores truncate, so a negative state too small to step stays:
   * after the input stops X:0x11c can hold a constant that leaves as wet DC (Breathing
   * 130BPM: about +10,000 Q23 LSB). */
  const int32_t *tc = state->coef + R4K_NONLIN2_ENVELOPE_RATES;
  int32_t x0 = r4k_store24(a);
  a = nonlin2_product(tc[0], delayed);
  a = nonlin2_macr(a, tc[1], x0);
  x0 = r4k_store24(a);
  int32_t x1 = nonlin2_x(state, 0x11c);
  a = nonlin2_product(tc[2], x1);
  a = r4k_mac(a, tc[3], x0);
  x1 = nonlin2_x(state, 0x11d);
  {
    const int32_t saved = r4k_store24(a);
    a = nonlin2_product(tc[4], x1);
    x1 = saved;
  }
  nonlin2_x_store(state, 0x11c, x1);
  a = r4k_mac(a, tc[5], x0);
  nonlin2_x_store(state, 0x11d, r4k_store24(a));
  a = r4k_mac(a, tc[6], x0);
  a = nonlin2_macr(a, tc[7], x1);

  const uint32_t base2 =
      state->ring_ptr[1] == NONLIN2_RING_BASE_1 ? NONLIN2_RING_LAST_1 : state->ring_ptr[1] - 1;
  state->ring_ptr[1] = base2;
  nonlin2_y_store(state, 0x106, (int32_t)base2);
  nonlin2_ring_store(state, 1, base2, r4k_store24(a));

  const int32_t *offsets = state->coef + R4K_NONLIN2_ENVELOPE_OFFSETS;
  const int32_t *levels = state->coef + R4K_NONLIN2_ENVELOPE_LEVELS;
  uint32_t character_cursor[] = {base2, base2, base2};
  int64_t acc_a = nonlin2_fir(state->ring[1], offsets, levels, character_cursor, 0, 128);
  int64_t acc_b = nonlin2_fir(state->ring[1], offsets, levels, character_cursor, 128, 256);

  nonlin2_stage_allpass(state, &acc_a, &acc_b);
  *out_a = acc_a;
  *out_b = acc_b;
}

static void nonlin2_diffuser(r4k_nonlin2_state *state, uint32_t input_base, uint32_t output_base,
                             unsigned pairs) {
  uint32_t input_ptr = input_base;
  uint32_t output_ptr = output_base;
  /* Y:0x00e is a coefficient word, and the engine writes no coefficient word. */
  const int32_t feedback = nonlin2_y(state, 0x0e);
  for (unsigned pair = 0; pair < pairs; ++pair) {
    const int32_t left = nonlin2_x(state, input_ptr);
    const int32_t right = nonlin2_x(state, input_ptr + 1);
    const int32_t mid = (left + right) >> 1;
    nonlin2_y_store(state, 0x0b, left);
    int64_t a;
    int64_t b;
    nonlin2_engine(state, mid, &a, &b);
    a = nonlin2_macr(a, -feedback, left);
    b = nonlin2_macr(b, -feedback, left);
    nonlin2_x_store(state, output_ptr, r4k_store24(a));
    nonlin2_x_store(state, output_ptr + 1, r4k_store24(b));
    input_ptr = nonlin2_step(input_ptr, 8, 0x3f);
    output_ptr = nonlin2_step(output_ptr, 8, 0x3f);
  }
  nonlin2_x_store(state, 0x02, (int32_t)input_ptr);
  nonlin2_x_store(state, 0x03, (int32_t)output_ptr);
}

static int32_t nonlin2_decimate(r4k_nonlin2_state *state, uint32_t input_base, int32_t mid[2]) {
  int32_t *history = state->decimator_history;
  const int32_t *taps = state->coef + R4K_NONLIN2_DECIMATOR + 1;
  const uint32_t count = (uint32_t)nonlin2_y(state, 0x304);
  unsigned index =
      ((uint32_t)nonlin2_x(state, 0x0b) - NONLIN2_DECIMATOR) % R4K_NONLIN2_DECIMATOR_HISTORY_WORDS;
  for (unsigned phase = 0; phase < 2; ++phase) {
    const uint32_t frame = input_base + phase * 8;
    mid[phase] = (nonlin2_x(state, frame) + nonlin2_x(state, frame + 1)) >> 1;
    nonlin2_y_store(state, 0x0b + phase, mid[phase]);
    history[index] = mid[phase];
    index = r4k_ring_previous(index, R4K_NONLIN2_DECIMATOR_HISTORY_WORDS);
  }
  nonlin2_x_store(state, 0x0b, (int32_t)(NONLIN2_DECIMATOR + index));

  int64_t accumulator = 0;
  for (unsigned i = 0; i < count && i < R4K_NONLIN2_DECIMATOR_HISTORY_WORDS; ++i) {
    index = r4k_ring_next(index, R4K_NONLIN2_DECIMATOR_HISTORY_WORDS);
    accumulator = r4k_mac(accumulator, history[index], taps[i]);
  }
  return r4k_store24(accumulator);
}

static void nonlin2_interpolate(r4k_nonlin2_state *state, unsigned channel, int32_t wet,
                                const int32_t mid[2], uint32_t output_base) {
  const unsigned base = NONLIN2_INTERPOLATOR + 0x80 * channel;
  const unsigned pointer = 0x0c + channel;
  int32_t *history = state->interpolator_history + 0x80 * channel;
  const int32_t *taps = state->coef + R4K_NONLIN2_INTERPOLATOR + 1;
  const uint32_t count = (uint32_t)nonlin2_x(state, 0x4c8);
  unsigned index = ((uint32_t)nonlin2_x(state, pointer) - base) % NONLIN2_INTERPOLATOR_WORDS;
  history[index] = wet;
  nonlin2_x_store(state, pointer,
                  (int32_t)(base + r4k_ring_previous(index, NONLIN2_INTERPOLATOR_WORDS)));

  int64_t accumulator[2] = {0, 0};
  for (unsigned i = 0; i < count && i < NONLIN2_INTERPOLATOR_WORDS; ++i) {
    const int32_t sample = history[index];
    accumulator[0] = r4k_mac(accumulator[0], sample, taps[2 * i]);
    accumulator[1] = r4k_mac(accumulator[1], sample, taps[2 * i + 1]);
    index = r4k_ring_next(index, NONLIN2_INTERPOLATOR_WORDS);
  }
  /* Subtract the direct term before limiting the interpolated result to 24 bits. */
  const int32_t feedback = nonlin2_y(state, 0x0e);
  for (unsigned phase = 0; phase < 2; ++phase) {
    const int64_t mixed =
        r4k_round_acc(r4k_acc56(2 * accumulator[phase] - nonlin2_product(feedback, mid[phase])));
    nonlin2_x_store(state, output_base + 8 * phase + channel, r4k_store24(mixed));
  }
}

static void nonlin2_diffuser_double_rate(r4k_nonlin2_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; frame += 2) {
    if (frame == R4K_CHUNK_FRAMES / 2) {
      nonlin2_stage_half(state);
    }
    int32_t mid[2];
    const int32_t input = nonlin2_decimate(state, NONLIN2_INPUT_BLOCK + 8 * frame, mid);
    int64_t a;
    int64_t b;
    nonlin2_engine(state, input, &a, &b);
    nonlin2_interpolate(state, 0, r4k_store24(a), mid, NONLIN2_WET_BLOCK + 8 * frame);
    nonlin2_interpolate(state, 1, r4k_store24(b), mid, NONLIN2_WET_BLOCK + 8 * frame);
  }
}

static void nonlin2_input_filter(r4k_nonlin2_state *state) {
  const int32_t c0 = nonlin2_y(state, 0x508);
  const int32_t c1 = nonlin2_y(state, 0x509);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const uint32_t base = NONLIN2_INPUT_BLOCK + 8 * frame;
    const int32_t left = nonlin2_x(state, base);
    const int32_t right = nonlin2_x(state, base + 1);
    const int64_t a = nonlin2_macr(nonlin2_word_acc(left), c0, left);
    const int64_t b = nonlin2_macr(nonlin2_word_acc(right), c1, right);
    nonlin2_x_store(state, base, r4k_store24(a));
    nonlin2_x_store(state, base + 1, r4k_store24(b));
  }
  nonlin2_x_store(state, 0x02, NONLIN2_INPUT_BLOCK);
}

static void nonlin2_copy_pairs(r4k_nonlin2_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const uint32_t base = NONLIN2_INPUT_BLOCK + 8 * frame;
    nonlin2_x_store(state, NONLIN2_DRY_BLOCK + 2 * frame, nonlin2_x(state, base));
    nonlin2_x_store(state, NONLIN2_DRY_BLOCK + 1 + 2 * frame, nonlin2_x(state, base + 1));
  }
  nonlin2_x_store(state, 0x02, NONLIN2_INPUT_BLOCK);
}

static void nonlin2_peak_hold(r4k_nonlin2_state *state, uint32_t source, uint32_t target,
                              unsigned channel) {
  int32_t hold = nonlin2_y(state, target);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const int32_t sample = r4k_s24((uint32_t)nonlin2_x(state, source + 8 * frame + channel));
    const int32_t magnitude = sample < 0 ? -sample : sample;
    const int32_t held = hold < 0 ? -hold : hold;
    if (magnitude > held) {
      hold = sample;
    }
  }
  nonlin2_y_store(state, target, hold);
}

static void nonlin2_input_gain(r4k_nonlin2_state *state) {
  const int32_t gain0 = nonlin2_y(state, 0x500);
  const int32_t gain1 = nonlin2_y(state, 0x501);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const uint32_t base = NONLIN2_INPUT_BLOCK + 8 * frame;
    const int32_t left = nonlin2_x(state, base);
    const int32_t right = nonlin2_x(state, base + 1);
    nonlin2_x_store(state, base, r4k_store24(r4k_round_acc(-nonlin2_product(left, gain0))));
    nonlin2_x_store(state, base + 1, r4k_store24(r4k_round_acc(-nonlin2_product(right, gain1))));
  }
  nonlin2_x_store(state, 0x02, NONLIN2_INPUT_BLOCK);
}

static void nonlin2_output_filter(r4k_nonlin2_state *state) {
  const int32_t c0 = nonlin2_y(state, 0x502);
  const int32_t c1 = nonlin2_y(state, 0x503);
  const int32_t c2 = nonlin2_y(state, 0x504);
  const int32_t c3 = nonlin2_y(state, 0x505);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const uint32_t base = NONLIN2_WET_BLOCK + 8 * frame;
    const int32_t diffused = nonlin2_x(state, base);
    int64_t a = -nonlin2_product(c0, diffused);
    a = nonlin2_macr(a, -c1, nonlin2_x(state, NONLIN2_DRY_BLOCK + 2 * frame));
    int64_t b = -nonlin2_product(c2, nonlin2_x(state, base + 1));
    b = nonlin2_macr(b, -c3, nonlin2_x(state, NONLIN2_DRY_BLOCK + 1 + 2 * frame));
    nonlin2_x_store(state, base, r4k_store24(a));
    nonlin2_x_store(state, base + 1, r4k_store24(b));
  }
  nonlin2_x_store(state, 0x03, NONLIN2_WET_BLOCK);
}

static void nonlin2_matrix(r4k_nonlin2_state *state) {
  const int32_t c0 = nonlin2_y(state, 0x50a);
  const int32_t c1 = nonlin2_y(state, 0x50b);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const uint32_t base = NONLIN2_WET_BLOCK + 8 * frame;
    const int32_t x0 = nonlin2_x(state, base);
    const int32_t x1 = nonlin2_x(state, base + 1);
    nonlin2_y_store(state, 0x538 + 2 * frame, x0);
    nonlin2_y_store(state, 0x539 + 2 * frame, x1);
    const int64_t a = nonlin2_macr(nonlin2_word_acc(x0), c0, x0);
    const int64_t b = nonlin2_macr(nonlin2_word_acc(x1), c1, x1);
    nonlin2_x_store(state, base, r4k_store24(a));
    nonlin2_x_store(state, base + 1, r4k_store24(b));
  }
  nonlin2_x_store(state, 0x12, NONLIN2_WET_BLOCK);
}

static void nonlin2_final_allpass(r4k_nonlin2_state *state) {
  const int32_t gain = nonlin2_y(state, 0x50c);
  const int32_t lfo = nonlin2_y(state, 0x534);
  const int32_t increment = nonlin2_y(state, 0x535);
  uint32_t r3 = 0x538;
  uint32_t r6 = 0x52c;
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const int32_t left = nonlin2_y(state, r3);
    r3 = (r3 + 1) & 0xffffffu;
    int64_t a = r4k_round_acc(-nonlin2_product(left, gain));
    const int32_t right = nonlin2_y(state, r3);
    r3 = (r3 + 1) & 0xffffffu;
    int64_t b = r4k_round_acc(-nonlin2_product(right, gain));
    const int32_t x1_in = r4k_store24(a);
    const int32_t y1_in = r4k_store24(b);

    a = (int64_t)r4k_s24((uint32_t)increment);
    int32_t x0 = nonlin2_x(state, 0x592);
    b = nonlin2_product(lfo, x0);
    b = r4k_acc56((b >> 1) + a);
    a = nonlin2_word_acc(x0);
    a = r4k_acc56(a >> 1);
    b = nonlin2_word_acc((int32_t)(b & 0xffffff));
    const int32_t phase1 = r4k_store24(b);
    nonlin2_x_store(state, 0x592, phase1);
    b = r4k_acc56((b >> 1) - a);
    const int32_t saved_phase1 = r4k_store24(b);

    x0 = nonlin2_x(state, 0x593);
    b = nonlin2_product(lfo, x0);
    a = (int64_t)r4k_s24((uint32_t)increment);
    b = r4k_acc56((b >> 1) + a);
    a = nonlin2_word_acc(x0);
    a = r4k_acc56(a >> 1);
    b = nonlin2_word_acc((int32_t)(b & 0xffffff));
    const int32_t phase2 = r4k_store24(b);
    nonlin2_x_store(state, 0x593, phase2);
    b = r4k_acc56((b >> 1) - a);
    const int32_t saved_phase2 = r4k_store24(b);

    a = nonlin2_word_acc(y1_in);
    a = r4k_mac(a, nonlin2_y(state, 0x536), saved_phase1);
    b = nonlin2_word_acc(x1_in);
    b = r4k_mac(b, saved_phase2, nonlin2_y(state, 0x537));
    nonlin2_y_store(state, (r6 - 8) & 0xffffffu, r4k_store24(b));
    nonlin2_y_store(state, r6, r4k_store24(a));
    r6 = (r6 + 1) & 0xffffffu;
  }
}

static void nonlin2_parameter_ramp(r4k_nonlin2_state *state) {
  const int32_t speed = nonlin2_x(state, 0x590);
  const int32_t threshold = nonlin2_x(state, 0x591);
  uint32_t r1 = (uint32_t)nonlin2_x(state, 0x14);
  for (unsigned i = 0; i < 4; ++i) {
    nonlin2_y_store(
        state, r1,
        r4k_job_smooth(nonlin2_y(state, r1), nonlin2_y(state, r1 + 16), speed, threshold));
    r1 = nonlin2_step(r1, 1, 0x0f);
  }
  nonlin2_x_store(state, 0x14, (int32_t)r1);
}

void r4k_nonlin2_reset(r4k_nonlin2_state *state) {
  memset(state, 0, sizeof(*state));
  nonlin2_x_store(state, 0x02, NONLIN2_INPUT_BLOCK);
  nonlin2_x_store(state, 0x03, NONLIN2_WET_BLOCK);
  nonlin2_x_store(state, 0x09, NONLIN2_LONG_BASE);
  nonlin2_x_store(state, 0x0b, NONLIN2_DECIMATOR);
  nonlin2_x_store(state, 0x0c, NONLIN2_INTERPOLATOR);
  nonlin2_x_store(state, 0x0d, 0x480);
  nonlin2_x_store(state, 0x0e, 0xffffff);
  nonlin2_x_store(state, 0x0f, 0x5101);
  nonlin2_x_store(state, 0x11, NONLIN2_INPUT_BLOCK);
  nonlin2_x_store(state, 0x12, NONLIN2_WET_BLOCK);
  nonlin2_x_store(state, 0x13, NONLIN2_DRY_BLOCK);
  nonlin2_x_store(state, 0x14, NONLIN2_GAIN_RING);
  nonlin2_x_store(state, 0x590, 0x00bac7);
  nonlin2_x_store(state, 0x591, 0xac0000);
  nonlin2_x_store(state, 0x592, 0);
  nonlin2_x_store(state, 0x593, 0x001234);
  state->long_ptr = NONLIN2_LONG_BASE;
  state->ring_ptr[0] = NONLIN2_RING_BASE_0;
  state->ring_ptr[1] = NONLIN2_RING_BASE_1;
  state->ring_ptr[2] = NONLIN2_RING_BASE_2;
  nonlin2_y_store(state, 0x05, 0xfff76c);
  nonlin2_y_store(state, 0x518, 0x800000);
  nonlin2_y_store(state, 0x519, 0x800000);
  nonlin2_y_store(state, 0x51a, 0x800000);
  nonlin2_y_store(state, 0x51b, 0x800000);
  nonlin2_y_store(state, 0x534, 0x0b2d9d);
  nonlin2_y_store(state, 0x535, 0x361963);
}

void r4k_nonlin2_read(const r4k_nonlin2_state *state, r4k_nonlin2_output *output) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    output->sample[0][frame] = r4k_s24((uint32_t)nonlin2_x(state, NONLIN2_WET_BLOCK + 8 * frame));
    output->sample[1][frame] =
        r4k_s24((uint32_t)nonlin2_x(state, NONLIN2_WET_BLOCK + 1 + 8 * frame));
    output->sample[2][frame] = nonlin2_y(state, 0x524 + frame);
    output->sample[3][frame] = nonlin2_y(state, 0x52c + frame);
  }
}

void r4k_nonlin2_audio_block(r4k_nonlin2_state *state, const r4k_nonlin2_input *input) {
  /* The DC coefficient is a coefficient word, which no part of the block writes. */
  const int32_t dc_coefficient = nonlin2_y(state, 0x05);
  r4k_input_dc_state dc = {.history = {state->dc_history[0], state->dc_history[1]}};
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const int32_t in[2] = {r4k_s24((uint32_t)input->sample[0][frame]),
                           r4k_s24((uint32_t)input->sample[1][frame])};
    int32_t filtered[2];
    r4k_input_dc_process(&dc, dc_coefficient, in, filtered);
    nonlin2_x_store(state, NONLIN2_INPUT_BLOCK + 8 * frame, filtered[0]);
    nonlin2_x_store(state, NONLIN2_INPUT_BLOCK + 8 * frame + 1, filtered[1]);
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    state->dc_history[channel] = dc.history[channel];
    nonlin2_x_store(state, 0x781 + channel, r4k_store24(dc.history[channel]));
    nonlin2_y_store(state, 0x781 + channel, (int32_t)(dc.history[channel] & 0xffffff));
  }

  nonlin2_input_filter(state);
  nonlin2_copy_pairs(state);
  nonlin2_peak_hold(state, NONLIN2_INPUT_BLOCK, 0x520, 0);
  nonlin2_peak_hold(state, NONLIN2_INPUT_BLOCK, 0x521, 1);
  nonlin2_input_gain(state);

  if ((nonlin2_x(state, 0x0a) & 1) != 0) {
    nonlin2_diffuser_double_rate(state);
  } else {
    nonlin2_diffuser(state, NONLIN2_INPUT_BLOCK, NONLIN2_WET_BLOCK, 4);
    nonlin2_stage_half(state);
    nonlin2_diffuser(state, NONLIN2_INPUT_BLOCK + 0x20, NONLIN2_WET_BLOCK + 0x20, 4);
  }
  nonlin2_x_store(state, 0x02, NONLIN2_INPUT_BLOCK);
  nonlin2_x_store(state, 0x03, NONLIN2_WET_BLOCK);

  nonlin2_output_filter(state);
  nonlin2_peak_hold(state, NONLIN2_WET_BLOCK, 0x522, 0);
  nonlin2_peak_hold(state, NONLIN2_WET_BLOCK, 0x523, 1);
  nonlin2_matrix(state);
  nonlin2_final_allpass(state);
  nonlin2_parameter_ramp(state);
}

static void nonlin2_config_apply(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                                 bool first) {
  const unsigned addresses[] = {2, 6, 7};
  if (first || state->coef[R4K_NONLIN2_LONG_START] != config->coef[R4K_NONLIN2_LONG_START]) {
    state->routing[9] = config->coef[R4K_NONLIN2_LONG_START];
  }
  for (unsigned ring = 0; ring < R4K_NONLIN2_RINGS; ++ring) {
    const unsigned index = R4K_NONLIN2_DIFFUSER_LAYOUT + addresses[ring];
    if (first || state->coef[index] != config->coef[index]) {
      state->diffuser_cursor[ring] = config->coef[index];
    }
  }
  if (first) {
    memcpy(state->coef, config->coef, sizeof state->coef);
    state->applied = *config;
    state->staged_epoch = 0;
    return;
  }
  /* The command-buffer words keep their old values until their transfer lands. */
  int32_t stamped[NONLIN2_STAGED_WORDS];
  for (unsigned i = 0; i < NONLIN2_STAGED_WORDS; ++i) {
    stamped[i] = state->coef[k_nonlin2_staged[i].index];
  }
  memcpy(state->coef, config->coef, sizeof state->coef);
  for (unsigned i = 0; i < NONLIN2_STAGED_WORDS; ++i) {
    state->coef[k_nonlin2_staged[i].index] = stamped[i];
  }
  state->applied = *config;
  /* shortcut: a config that arrives while the previous edit's second transfer
   * is still due replaces it, upgrade if a host edits faster than one aperture. */
  state->staged_epoch = 1;
}

static void nonlin2_config_update(r4k_nonlin2_state *state, const r4k_nonlin2_config *config) {
  if (config == NULL || config->sample_rate != state->applied.sample_rate) {
    return;
  }
  /* With no transfer pending, coef is the accepted map, so the comparison can
   * read the copy the audio path already keeps hot. */
  const int32_t *resident = state->staged_epoch == 0 ? state->coef : state->applied.coef;
  if (memcmp(resident, config->coef, sizeof state->coef) != 0) {
    nonlin2_config_apply(state, config, false);
  }
}

static void nonlin2_render(r4k_nonlin2_state *state, const r4k_nonlin2_config *config) {
  nonlin2_config_update(state, config);
  r4k_nonlin2_input input;
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      input.sample[channel][frame] = state->chunk.in[R4K_CHANNELS * frame + channel];
    }
  }
  r4k_nonlin2_audio_block(state, &input);
  r4k_nonlin2_output fresh;
  r4k_nonlin2_read(state, &fresh);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      state->chunk.out[R4K_CHANNELS * frame + channel] =
          r4k_s24((uint32_t)fresh.sample[channel][frame]);
    }
  }
}

static void nonlin2_frame(r4k_nonlin2_state *state, const r4k_nonlin2_config *config,
                          const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (r4k_chunk_frame(&state->chunk, in, out)) {
    nonlin2_render(state, config);
  }
}

R4K_PROCESS_DEFINE(nonlin2, nonlin2_frame)

void r4k_nonlin2_state_init(r4k_nonlin2_state *state, const r4k_nonlin2_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  r4k_nonlin2_reset(state);
  nonlin2_config_apply(state, config, true);
  for (unsigned i = 0; i < R4K_NONLIN2_LIVE_GAIN_WORDS; ++i) {
    state->live_gain[i] = nonlin2_y(state, NONLIN2_GAIN_TARGETS + i);
  }
  state->chunk = (r4k_chunk){0};
}
