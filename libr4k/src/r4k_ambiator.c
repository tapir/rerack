/* The Ambiator kernel: the input filter, the twelve lines with their diffusers
 * and four-section filters, the tap mixer, the half-rate FIR pair and the
 * coefficient ramp, driven one eight-frame block at a time.
 */
#include "r4k_ambiator.h"

#include "r4k_ambiator_internal.h"
#include "r4k_dsp_math.h"
#include "r4k_mix.h"
#include "r4k_process.h"

#include <string.h>

/* The wet kernel's two half-rate FIRs, Q23 taps. */
static const int32_t fir_88200[] = {
    54163,   340685,  1081930, 2199835, 3022496, 2637474, 893685,  -1028334, -1536705, -366460,
    973814,  915833,  -271498, -920948, -241701, 677476,  522112,  -366123,  -614591,  79337,
    580018,  143860,  -471706, -293740, 329863,  375333,  -182242, -400168,  46497,    381759,
    67286,   -333258, -154456, 266348,  214136,  -190728, -247894, 114087,   258850,   -42142,
    -250937, -21119,  228426,  73234,   -195554, -113000, 156284,  140236,   -114135,  -155552,
    72090,   160137,  -32543,  -155573, -2710,   143665,  32446,   -126298,  -55971,   105324,
    73060,   -82467,  -83877,  59251,   88906,   -36954,  -88860,  16586,    84601,    1122,
    -77092,  -15763,  67106,   26516,   -57255,  -37203,  41345,   37324,    -33522,   -40979,
    23257,   42217,   -12639,  -40381,  3449,    36440,   3723,    -31362,   -8863,    25873,
    12191,   -20467,  -14012,  15461,   14647,   -11037,  -14393,  7279,     13516,    -4206,
    -12236,  1790,    10735,   27,      -9152,   -1321,   7593,    2173,     -6130,    -2667,
    4811,    2880,    -3661,   -2884,   2691,    2741,    -1897,   -2504,    1266,     2213,
    -783,    -1902,   425,     1594,    -173,    -1306,   6,       1047,     96,       -823,
    -150,    635,     171,     -482,    -168,    360,     153,     -266,     -132,     197,
    113,     -151,    -99,     138,     92,      -235,    164,     -48,      5,        0,
};

static const int32_t fir_96000[] = {
    15136,   117730, 463629,  1193557, 2179534, 2853570, 2495329, 964123,  -838460, -1551970,
    -691940, 704322, 1102199, 183246,  -816165, -669704, 307476,  760140,  145609,  -594886,
    -431096, 318507, 536947,  -37486,  -499533, -185288, 371395,  322991,  -203452, -374259,
    36470,   353289, 101882,  -281812, -196745, 183248,  244168,  -78646,  -248248, -15505,
    218392,  88517,  -166257, -134999, 104161,  155067,  -42085,  -151368, -10935,  131074,
    51871,   -98241, -75005,  64550,   87809,   -26347,  -81135,  728,     71259,   20090,
    -56779,  -35738, 36827,   41278,   -18166,  -39343,  3626,    33129,   6175,    -25165,
    -11690,  17178,  13822,   -10196,  -13580,  4704,    11895,   -805,    -9522,   -1642,
    7015,    2907,   -4729,   -3306,   2856,    3142,    -1457,   -2668,   508,     2076,
    62,      -1494,  -347,    996,     441,     -611,    -419,    341,     343,     -167,
    -250,    67,     168,     -17,     -101,    0,       58,      8,       -41,     14,
};

static int64_t ambiator_to_accumulator(int32_t word) {
  return (int64_t)r4k_s24((uint32_t)word) * R4K_ACC_STEP;
}

/* r4k_limit48 with its test on the bits the 48-bit ladder drops: a value that
 * fits leaves nothing at bit 47 or above, so the two 48-bit bounds stay out of
 * the inner loops. */
static inline int64_t ambiator_limit48(int64_t value) {
  const int64_t scale = value >> 47;
  if ((uint64_t)(scale + 1) <= 1) {
    return value;
  }
  return scale < 0 ? INT64_C(-0x800000000000) : INT64_C(0x7fffffffffff);
}

/* The 24-bit saturation of a word the ladder has already shifted. */
static inline int32_t ambiator_clamp24(int64_t word) {
  return (int32_t)(word > 0x7fffff ? 0x7fffff : word < -0x800000 ? -0x800000 : word);
}

/* r4k_floor_step24(r4k_limit48(value)). The shift and the saturation commute,
 * so the saturation lands on the 24-bit word and needs no 48-bit bounds. */
static inline int32_t ambiator_word24(int64_t value) {
  return ambiator_clamp24(r4k_floor_step24(value));
}

static int32_t ambiator_magnitude(int32_t word) {
  const int32_t signed_word = r4k_s24((uint32_t)word);
  return signed_word < 0 ? -signed_word : signed_word;
}

static void ambiator_store_long(int32_t *high, int32_t *low, int64_t value) {
  const int64_t limited = ambiator_limit48(value);
  *high = (int32_t)r4k_floor_step24(limited);
  *low = (int32_t)((uint64_t)limited & 0xffffffu);
}

/* Copies the signed 24-bit words of a bank or a history, so the kernel masks it
 * once per block instead of once per read. */
static void ambiator_copy_words(int32_t *words, const int32_t *source, unsigned count) {
  for (unsigned i = 0; i < count; ++i) {
    words[i] = r4k_s24((uint32_t)source[i]);
  }
}

/* The input filter's four sections, P:0x0235..0x026E: a direct form whose 48-bit
 * accumulator carries each section's low word to the next. Reads the words of a
 * masked bank and a normalized X history. */
static inline int64_t
ambiator_cascade(int64_t input, int32_t x[10], int32_t y[10],
                 const int32_t coefficients[R4K_AMBIATOR_FILTER_COEFFICIENTS]) {
  for (unsigned section = 0; section < R4K_AMBIATOR_FILTER_COEFFICIENTS / 5; ++section) {
    const unsigned slot = 2 * section;
    const int32_t *c = &coefficients[5 * section];
    const int64_t limited = ambiator_limit48(input);
    const int32_t word = (int32_t)r4k_floor_step24(limited);
    /* Doubled once per product, and again as the section hands its sum on. */
    const int64_t sum =
        2 * ((int64_t)c[0] * x[slot] + (int64_t)c[1] * x[slot + 1] + (int64_t)c[2] * word -
             (int64_t)c[3] * x[slot + 2] - (int64_t)c[4] * x[slot + 3]);
    x[slot + 1] = x[slot];
    x[slot] = word;
    y[slot] = (int32_t)((uint64_t)limited & 0xffffffu);
    /* The feedback delay carries the low word its previous store left. */
    input = 2 * sum + ((uint32_t)y[slot + 2] & 0xffffffu);
  }
  x[9] = x[8];
  ambiator_store_long(&x[8], &y[8], input);
  return input;
}

void r4k_ambiator_filter_init(r4k_ambiator_filter *state, int32_t base, int32_t span) {
  *state = (r4k_ambiator_filter){0};
  state->x[0] = 1;
  state->x[1] = (int32_t)((uint64_t)((int64_t)base + span - 1) & 0xffffffu);
  state->y[0] = (int32_t)((uint32_t)base & 0xffffffu);
  state->y[1] = (int32_t)((uint32_t)span & 0xffffffu);
}

static inline r4k_ambiator_filter_output
ambiator_filter_mid(r4k_ambiator_filter *state,
                    const int32_t coef[R4K_AMBIATOR_FILTER_COEFFICIENTS], int32_t mid) {
  if (ambiator_magnitude(mid) > ambiator_magnitude(state->hold)) {
    state->hold = r4k_s24((uint32_t)mid);
  }

  const int32_t address = state->y[0];
  int64_t next = ambiator_to_accumulator(address) + r4k_word_acc(state->x[0]);
  if (next > r4k_word_acc(state->x[1])) {
    next -= ambiator_to_accumulator(state->y[1]);
  }
  state->y[0] = ambiator_word24(next);

  const int64_t filtered = ambiator_cascade(r4k_word_acc(mid), &state->x[2], &state->y[2], coef);
  return (r4k_ambiator_filter_output){address,
                                      ambiator_word24(filtered + r4k_word_acc(state->x[12]))};
}

static int32_t ambiator_stereo_mid(int32_t left, int32_t right) {
  return ambiator_word24((ambiator_to_accumulator(left) + ambiator_to_accumulator(right)) / 2);
}

r4k_ambiator_filter_output
r4k_ambiator_filter_process(r4k_ambiator_filter *state,
                            const int32_t coef[R4K_AMBIATOR_FILTER_COEFFICIENTS], int32_t left,
                            int32_t right) {
  int32_t words[R4K_AMBIATOR_FILTER_COEFFICIENTS];
  ambiator_copy_words(words, coef, R4K_AMBIATOR_FILTER_COEFFICIENTS);
  ambiator_copy_words(state->x, state->x, sizeof state->x / sizeof *state->x);
  return ambiator_filter_mid(state, words, ambiator_stereo_mid(left, right));
}

/* The coefficient ramp walks the 401-word bank five words per call, where the
 * gain job walks sixteen four at a time. */
void r4k_ambiator_ramp_advance(int32_t live[R4K_AMBIATOR_COEFS], uint16_t *next,
                               const int32_t target[R4K_AMBIATOR_COEFS], int32_t speed,
                               int32_t threshold) {
  unsigned index = *next % R4K_AMBIATOR_COEFS;
  for (unsigned i = 0; i < R4K_AMBIATOR_RAMP_STEP; ++i) {
    live[index] = r4k_job_smooth(live[index], target[index], speed, threshold);
    if (++index == R4K_AMBIATOR_COEFS) {
      index = 0;
    }
  }
  *next = (uint16_t)index;
}

bool r4k_ambiator_fir_for_rate(unsigned hz, const int32_t **taps, size_t *count) {
  switch (hz) {
  case 44100:
  case 48000:
    *taps = NULL;
    *count = 0;
    return true;
  case 88200:
    *taps = fir_88200;
    *count = sizeof(fir_88200) / sizeof(*fir_88200);
    return true;
  case 96000:
    *taps = fir_96000;
    *count = sizeof(fir_96000) / sizeof(*fir_96000);
    return true;
  default:
    return false;
  }
}

/* count never exceeds the history, so the circular read walks at most two
 * contiguous spans and needs no per-tap wrap test. */
int32_t r4k_ambiator_decimate(int32_t history[R4K_AMBIATOR_DECIMATOR_WORDS], unsigned *next,
                              const int32_t input[4], const int32_t *taps, size_t count) {
  if (*next >= R4K_AMBIATOR_DECIMATOR_WORDS || count > R4K_AMBIATOR_DECIMATOR_WORDS) {
    return 0;
  }
  unsigned index = *next;
  for (unsigned frame = 0; frame < 2; ++frame) {
    const int32_t sum =
        r4k_s24((uint32_t)input[2 * frame]) + r4k_s24((uint32_t)input[2 * frame + 1]);
    history[index] = (sum - (sum < 0)) / 2;
    index = r4k_ring_previous(index, R4K_AMBIATOR_DECIMATOR_WORDS);
  }
  *next = index;
  int64_t acc = 0;
  for (size_t done = 0; done < count;) {
    if (++index == R4K_AMBIATOR_DECIMATOR_WORDS) {
      index = 0;
    }
    size_t span = R4K_AMBIATOR_DECIMATOR_WORDS - index;
    if (span > count - done) {
      span = count - done;
    }
    const int32_t *h = &history[index];
    const int32_t *t = &taps[done];
    for (size_t i = 0; i < span; ++i) {
      acc += (int64_t)h[i] * r4k_s24((uint32_t)t[i]);
    }
    done += span;
    index += (unsigned)span - 1;
  }
  return ambiator_word24(2 * acc);
}

void r4k_ambiator_interpolate(int32_t history[R4K_CHANNELS][R4K_AMBIATOR_INTERPOLATOR_WORDS],
                              unsigned *next, const int32_t wet[2], const int32_t *taps,
                              size_t count, int32_t output[4]) {
  if (*next >= R4K_AMBIATOR_INTERPOLATOR_WORDS || count > R4K_AMBIATOR_INTERPOLATOR_WORDS) {
    for (unsigned i = 0; i < 4; ++i) {
      output[i] = 0;
    }
    return;
  }
  const unsigned head = *next;
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    history[channel][head] = r4k_s24((uint32_t)wet[channel]);
    int64_t even = 0;
    int64_t odd = 0;
    unsigned index = head;
    for (size_t done = 0; done < count;) {
      size_t span = R4K_AMBIATOR_INTERPOLATOR_WORDS - index;
      if (span > count - done) {
        span = count - done;
      }
      const int32_t *h = &history[channel][index];
      const int32_t *t = &taps[2 * done];
      for (size_t i = 0; i < span; ++i) {
        even += (int64_t)h[i] * r4k_s24((uint32_t)t[2 * i]);
        odd += (int64_t)h[i] * r4k_s24((uint32_t)t[2 * i + 1]);
      }
      done += span;
      index = 0;
    }
    output[channel] = ambiator_word24(4 * even);
    output[R4K_CHANNELS + channel] = ambiator_word24(4 * odd);
  }
  *next = r4k_ring_previous(head, R4K_AMBIATOR_INTERPOLATOR_WORDS);
}

/* One all-pass step: the new word of a delay cell and the accumulator it hands
 * on. The step sign-extends the cell word, so it takes the raw 24-bit words the
 * fixtures stage; the coefficient arrives already masked. */
static inline int32_t ambiator_diffuse_step(int64_t *acc, int32_t cell, int64_t gain) {
  const int64_t old = r4k_s24((uint32_t)cell);
  const int64_t next = ambiator_word24(*acc + 2 * old * gain);
  *acc = old * R4K_ACC_STEP - 2 * next * gain;
  return (int32_t)next;
}

/* A line's three diffusers over the delay memory, each stage reading its cell,
 * writing the new word and advancing that cell's cursor. */
static inline int64_t ambiator_diffuse(int32_t tap, const int32_t coefficients[4], int32_t *arena,
                                       r4k_ambiator_delay delay[R4K_AMBIATOR_DIFFUSERS]) {
  int64_t acc = -2 * (int64_t)r4k_s24((uint32_t)tap) * coefficients[0];
  for (unsigned i = 0; i < R4K_AMBIATOR_DIFFUSERS; ++i) {
    r4k_ambiator_delay *stage = &delay[i];
    const uint32_t cursor = stage->cursor;
    arena[cursor] = ambiator_diffuse_step(&acc, arena[cursor], coefficients[i + 1]);
    uint32_t next = cursor + 1;
    if (stage->words == 1) {
      /* M=0 selects bit-reversed addressing, so (Rn)+ toggles the low bit. */
      next = cursor ^ 1u;
    } else if (next >= stage->start + stage->words) {
      /* The AGU steps one buffer back instead of renormalizing the address. */
      next -= stage->words;
    }
    stage->cursor = next;
  }
  return 4 * acc;
}

int64_t r4k_ambiator_diffuse(int32_t tap, const int32_t coefficients[4],
                             int32_t *const delay[R4K_AMBIATOR_DIFFUSERS]) {
  int32_t words[4];
  ambiator_copy_words(words, coefficients, 4);
  int64_t acc = -2 * (int64_t)r4k_s24((uint32_t)tap) * words[0];
  for (unsigned i = 0; i < R4K_AMBIATOR_DIFFUSERS; ++i) {
    *delay[i] = ambiator_diffuse_step(&acc, *delay[i], words[i + 1]);
  }
  return 4 * acc;
}

static inline void ambiator_mix(r4k_ambiator_taps *state, const int32_t taps[R4K_AMBIATOR_TAPS],
                                const int32_t gains[R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES]) {
  /* Every mix reads the same taps, so one pass over them keeps one total each. */
  int64_t total[R4K_AMBIATOR_TAP_MIXES];
  int64_t a0 = 0;
  int64_t a1 = 0;
  int64_t a2 = 0;
  int64_t a3 = 0;
  int64_t a4 = 0;
  int64_t a5 = 0;
  int64_t a6 = 0;
  const int32_t *gain = gains;
  for (unsigned tap = 0; tap < R4K_AMBIATOR_TAPS; ++tap, ++gain) {
    const int64_t sample = taps[tap];
    a0 -= sample * gain[0 * R4K_AMBIATOR_TAPS];
    a1 -= sample * gain[1 * R4K_AMBIATOR_TAPS];
    a2 -= sample * gain[2 * R4K_AMBIATOR_TAPS];
    a3 -= sample * gain[3 * R4K_AMBIATOR_TAPS];
    a4 -= sample * gain[4 * R4K_AMBIATOR_TAPS];
    a5 -= sample * gain[5 * R4K_AMBIATOR_TAPS];
    a6 -= sample * gain[6 * R4K_AMBIATOR_TAPS];
  }
  total[0] = a0;
  total[1] = a1;
  total[2] = a2;
  total[3] = a3;
  total[4] = a4;
  total[5] = a5;
  total[6] = a6;
  for (unsigned mix = 0; mix < R4K_AMBIATOR_TAP_MIXES; ++mix) {
    const int64_t word = r4k_round_word(2 * total[mix]);
    const int32_t sample = ambiator_clamp24(word);
    if (mix < 2) {
      state->wet[mix] = sample;
    }
    if (mix == R4K_AMBIATOR_TAP_MIXES - 1) {
      state->feedback = sample;
    } else {
      const int64_t peak = (int64_t)r4k_s24((uint32_t)state->peaks[mix]);
      if ((word < 0 ? -word : word) > (peak < 0 ? -peak : peak)) {
        state->peaks[mix] = sample;
      }
    }
  }
}

void r4k_ambiator_mix_taps(r4k_ambiator_taps *state, const int32_t taps[R4K_AMBIATOR_TAPS],
                           const int32_t gains[R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES]) {
  int32_t words[R4K_AMBIATOR_TAPS];
  int32_t bank[R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES];
  ambiator_copy_words(words, taps, R4K_AMBIATOR_TAPS);
  ambiator_copy_words(bank, gains, R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES);
  ambiator_mix(state, words, bank);
}

static void ambiator_run_lines(r4k_ambiator_line lines[R4K_AMBIATOR_LINES], int32_t *arena,
                               r4k_ambiator_delay input,
                               const int32_t bank[R4K_AMBIATOR_LINES * R4K_AMBIATOR_LINE_GAINS],
                               int32_t taps[R4K_AMBIATOR_LINES]) {
  const int32_t *window = arena + input.start;
  const uint32_t last = input.cursor - input.start;
  for (unsigned i = 0; i < R4K_AMBIATOR_LINES; ++i) {
    r4k_ambiator_line *line = &lines[i];
    const uint32_t tap = last >= line->lag ? last - line->lag : input.words - (line->lag - last);
    const int32_t sample = window[tap];
    const int32_t *coefficients = &bank[i * R4K_AMBIATOR_LINE_GAINS];
    const int64_t diffused = ambiator_diffuse(sample, coefficients, arena, line->allpass);
    ambiator_cascade(diffused, line->x, line->y, coefficients + 4);
    taps[i] = line->x[8];
  }
}

/* One mid sample through the input filter, the twelve lines and the tap mixer.
 * The tap mixer's feedback word lands in the input filter's last X word. */
static void ambiator_wet_sample(r4k_ambiator_state *state, int32_t mid,
                                const int32_t bank[R4K_AMBIATOR_COEFS]) {
  const r4k_ambiator_filter_output filtered = ambiator_filter_mid(&state->input, bank, mid);
  state->arena[filtered.address] = filtered.sample;
  const r4k_ambiator_delay delay = {.cursor = (uint32_t)state->input.y[0],
                                    .start = state->input_start,
                                    .words = (uint32_t)state->input.y[1]};
  int32_t taps[R4K_AMBIATOR_TAPS];
  taps[0] = mid;
  ambiator_run_lines(state->lines, state->arena, delay, bank + R4K_AMBIATOR_COEF_LINES, taps + 1);
  ambiator_mix(&state->mix, taps, bank + R4K_AMBIATOR_COEF_TAPS);
  state->input.x[12] = state->mix.feedback;
}

void r4k_ambiator_wet_block(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                            const int32_t input[R4K_AMBIATOR_WET_WORDS],
                            int32_t output[R4K_AMBIATOR_WET_WORDS]) {
  /* The ramp only moves between blocks, so one masked copy of the live bank
   * serves every word the block's samples read. */
  int32_t bank[R4K_AMBIATOR_COEFS];
  ambiator_copy_words(bank, state->coef, R4K_AMBIATOR_COEFS);
  /* Every filter writes only 24-bit words to its X history, so the block
   * normalizes it once here instead of at every read. */
  ambiator_copy_words(state->input.x, state->input.x,
                      sizeof state->input.x / sizeof *state->input.x);
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    ambiator_copy_words(state->lines[line].x, state->lines[line].x,
                        sizeof state->lines[line].x / sizeof *state->lines[line].x);
  }
  if (config->half_rate) {
    for (unsigned i = 0; i < R4K_AMBIATOR_WET_WORDS; i += 4) {
      ambiator_wet_sample(state,
                          r4k_ambiator_decimate(state->decimator, &state->decimator_pos, input + i,
                                                config->fir, config->fir_count),
                          bank);
      r4k_ambiator_interpolate(state->interpolator, &state->interpolator_pos, state->mix.wet,
                               config->fir, config->fir_count / 2, output + i);
    }
  } else {
    for (unsigned i = 0; i < R4K_AMBIATOR_WET_WORDS; i += 2) {
      ambiator_wet_sample(state, ambiator_stereo_mid(input[i], input[i + 1]), bank);
      output[i] = state->mix.wet[0];
      output[i + 1] = state->mix.wet[1];
    }
  }
  r4k_ambiator_ramp_advance(state->coef, &state->coef_next, config->coef, config->ramp_speed,
                            config->ramp_threshold);
}

/* H8:0x475b8 writes zero into the twelve line level words and parks the ramp
 * fast, polls every five audible blocks until line 11's live level reaches the
 * threshold, and then lands the lengths, holds the levels, and lifts them through
 * 0x0ccccc before the config's own line blocks come back. */
static void ambiator_stage_levels(r4k_ambiator_config *config, int32_t word) {
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    config
        ->coef[R4K_AMBIATOR_COEF_LINES + R4K_AMBIATOR_LINE_GAINS * line + R4K_AMBIATOR_LINE_LEVEL] =
        word;
  }
}

/* The level the host's wait watches: the last line's. */
static int32_t ambiator_wait_level(const r4k_ambiator_state *state) {
  return state->coef[R4K_AMBIATOR_COEF_LINES + R4K_AMBIATOR_LINE_GAINS * (R4K_AMBIATOR_LINES - 1) +
                     R4K_AMBIATOR_LINE_LEVEL];
}

/* A settled effect can skip the geometry walk. A staged edit can resize the
 * rings before it replaces the applied config, so canceling it also needs the walk. */
static void ambiator_block(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                           bool apply_geometry, const int32_t in[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                           int32_t out[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  if (apply_geometry) {
    for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
      state->lines[line].lag = config->lag[line];
      for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
        r4k_ambiator_delay *delay = &state->lines[line].allpass[stage];
        const uint32_t words = config->allpass[line][stage];
        if (words != delay->words) {
          /* The AGU's window is the live cursor rounded down to a multiple of the
           * next power of two at or above the length, and the cursor itself stays
           * where it was. */
          uint32_t bank = 1;
          while (bank < words) {
            bank *= 2;
          }
          delay->start = delay->cursor & ~(bank - 1);
          delay->words = words;
        }
      }
    }
  }

  const int32_t *gain = state->gains.live;
  const r4k_mix_config mix = {
      .wet = {gain[R4K_AMBIATOR_GAIN_MIX], gain[R4K_AMBIATOR_GAIN_MIX + 2]},
      .dry = {gain[R4K_AMBIATOR_GAIN_MIX + 1], gain[R4K_AMBIATOR_GAIN_MIX + 3]},
  };
  int32_t dry[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t wet_in[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  int32_t wet[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; i += 2) {
    r4k_input_dc_process(&state->dc, config->dc_coefficient, in + i, dry + i);
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned index = i + channel;
      const int64_t drive = r4k_s24((uint32_t)gain[R4K_AMBIATOR_GAIN_WET_INPUT + channel]);
      dry[index] = r4k_mix_trim(dry[index], gain[R4K_AMBIATOR_GAIN_INPUT_TRIM + channel]);
      wet_in[index] = r4k_round_store24(-2 * drive * dry[index]);
    }
  }
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; i += R4K_AMBIATOR_WET_WORDS) {
    r4k_ambiator_wet_block(state, config, wet_in + i, wet + i);
  }
  for (unsigned i = 0; i < R4K_CHUNK_FRAMES * R4K_CHANNELS; i += 2) {
    /* The host's status words are the mix before the output trim, which the DSP
     * keeps for the next aperture in Y:0x5A4 and Y:0x5AC, so the mix lands
     * there and the output trim reads it back. */
    r4k_mix_process(&mix, wet + i, dry + i, state->status + i);
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      const unsigned index = i + channel;
      out[index] =
          r4k_mix_trim(state->status[index], gain[R4K_AMBIATOR_GAIN_OUTPUT_TRIM + channel]);
    }
  }
  r4k_job_gains_advance(&state->gains, config->gain, config->gain_speed, config->gain_threshold);
}

/* The aperture collects the next chunk while it returns the one before it, so a
 * config passed at any frame of a chunk is applied to the chunk's last frame
 * boundary and reaches the host one chunk later. */
static void ambiator_frame(r4k_ambiator_state *state, const r4k_ambiator_config *config,
                           const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (!r4k_chunk_frame(&state->chunk, in, out)) {
    return;
  }
  const r4k_ambiator_config *render = &state->applied;
  r4k_ambiator_config staged;
  bool apply_geometry = config != NULL && config->sample_rate == state->applied.sample_rate &&
                        memcmp(&state->applied, config, sizeof(*config)) != 0;
  if (apply_geometry) {
    if (memcmp(state->applied.allpass, config->allpass, sizeof config->allpass) != 0) {
      /* The caller keeps handing over the new config for the whole wait, so the
       * staged words are built here instead of being copied into the state. */
      if (state->fade_tick == 0 &&
          (state->stage == R4K_AMBIATOR_STAGE_NONE || state->stage == R4K_AMBIATOR_STAGE_FADE)) {
        state->stage = R4K_AMBIATOR_STAGE_FADE;
        if (ambiator_wait_level(state) <= R4K_AMBIATOR_FADE_LEVEL) {
          state->stage = R4K_AMBIATOR_STAGE_RESIZE;
        }
        state->fade_tick = R4K_AMBIATOR_FADE_POLL_BLOCKS;
      }
      staged = state->applied;
      staged.ramp_speed =
          state->stage == R4K_AMBIATOR_STAGE_FADE ? R4K_AMBIATOR_FADE_SPEED : config->ramp_speed;
      staged.ramp_threshold = state->stage == R4K_AMBIATOR_STAGE_FADE ? R4K_AMBIATOR_FADE_THRESHOLD
                                                                      : config->ramp_threshold;
      if (state->stage != R4K_AMBIATOR_STAGE_FADE) {
        memcpy(staged.allpass, config->allpass, sizeof staged.allpass);
      }
      ambiator_stage_levels(
          &staged, state->stage == R4K_AMBIATOR_STAGE_PRE_GAIN ? R4K_AMBIATOR_PRE_GAIN : 0);
      render = &staged;
      if (--state->fade_tick == 0 && state->stage != R4K_AMBIATOR_STAGE_FADE) {
        if (state->stage == R4K_AMBIATOR_STAGE_RESIZE) {
          state->stage = R4K_AMBIATOR_STAGE_PRE_GAIN;
          state->fade_tick = R4K_AMBIATOR_FADE_POLL_BLOCKS;
        } else {
          state->applied = *config;
          state->stage = R4K_AMBIATOR_STAGE_NONE;
        }
      }
    } else {
      state->applied = *config;
      state->fade_tick = 0;
      state->stage = R4K_AMBIATOR_STAGE_NONE;
    }
  } else if (state->stage != R4K_AMBIATOR_STAGE_NONE) {
    /* The caller came back to the live config, so the wait ends here. */
    state->fade_tick = 0;
    state->stage = R4K_AMBIATOR_STAGE_NONE;
    apply_geometry = true;
  }
  ambiator_block(state, render, apply_geometry, state->chunk.in, state->chunk.out);
}

/* The two status streams the aperture returns beside the audio pair. The DSP
 * fills Y:0x5A4..0x5AB and Y:0x5AC..0x5B3 from the block's mix words before the
 * output trim, so a host that reads them one block late sees that block's mix. */
void r4k_ambiator_pending(const r4k_ambiator_state *state, int32_t status[2 * R4K_CHUNK_FRAMES]) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    status[frame] = state->status[R4K_CHANNELS * frame];
    status[R4K_CHUNK_FRAMES + frame] = state->status[R4K_CHANNELS * frame + 1];
  }
}

void r4k_ambiator_state_init(r4k_ambiator_state *state, const r4k_ambiator_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  memset(state, 0, sizeof *state);
  state->applied = *config;
  memcpy(state->coef, config->coef, sizeof state->coef);
  memcpy(state->gains.live, config->gain, sizeof state->gains.live);
  state->input_start = R4K_AMBIATOR_INPUT_START;
  r4k_ambiator_filter_init(&state->input, R4K_AMBIATOR_INPUT_START,
                           R4K_AMBIATOR_ARENA_WORDS - R4K_AMBIATOR_INPUT_START);
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    state->lines[line].lag = config->lag[line];
    for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
      const uint32_t address =
          (line * R4K_AMBIATOR_DIFFUSERS + stage) * R4K_AMBIATOR_ALLPASS_SLOT_WORDS;
      state->lines[line].allpass[stage] = (r4k_ambiator_delay){
          .cursor = address, .start = address, .words = config->allpass[line][stage]};
    }
  }
}

R4K_PROCESS_DEFINE(ambiator, ambiator_frame)
