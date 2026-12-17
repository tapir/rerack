#include "h35k_deglitch.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
  DEGLITCH_CORR_WORDS = 320,
  DEGLITCH_WARMUP = 32,
  DEGLITCH_SAMPLES = DEGLITCH_CORR_WORDS + DEGLITCH_WARMUP,
  DEGLITCH_SAMPLE_WORDS = H35K_DEGLITCH_WORK_WORDS - DEGLITCH_SAMPLES
};

/* $296F / $1D02: analysis half-table length by Low Note (0..59). */
static const int16_t k_low_note[60] = {
    319, 301, 284, 268, 253, 239, 225, 213, 201, 190, 179, 169, 160, 151, 142,
    134, 127, 120, 113, 107, 101, 95,  90,  85,  80,  76,  71,  67,  64,  60,
    57,  54,  51,  48,  45,  43,  40,  38,  36,  34,  32,  30,  29,  27,  26,
    24,  23,  22,  20,  19,  18,  17,  16,  15,  15,  14,  13,  12,  12,  11,
};

/* $29E7: 2nd-order decimation IIR coefficients for High Note 0..3. */
static const int16_t k_high_note[4][5] = {
    {30927, -31016, 22, 44, 22},
    {29015, -29358, 86, 172, 86},
    {25005, -26311, 326, 652, 326},
    {16400, -21173, 1193, 2386, 1193},
};

static unsigned decimation_factor(int16_t multiplier) {
  return multiplier <= 1    ? 1u
         : multiplier <= 3  ? 2u
         : multiplier <= 7  ? 4u
         : multiplier <= 15 ? 8u
                            : 16u;
}

int16_t h35k_deglitch_setup(int low_note, int high_note, int source, h35k_deglitch_params *params) {
  const int low = h35k_clamp(low_note, 0, 59);
  const int high = h35k_clamp(high_note, 0, 4);
  const int src = h35k_clamp(source, 0, 100);

  const int16_t table_words = k_low_note[low];
  const int16_t shortest = (int16_t)(((uint16_t)table_words >> 1) - 2u);
  const int16_t multiplier = (int16_t)(16 >> high);

  memset(params, 0, sizeof *params);
  if (high < 4) {
    memcpy(params->filter, k_high_note[high], sizeof params->filter);
  }
  params->table_words = table_words;
  params->shortest = shortest;
  params->multiplier = multiplier;
  params->scale = 3000;
  params->threshold = h35k_mul_u16_lo((int16_t)src, 327);
  params->floor_level = 100;

  return (int16_t)((uint16_t)((uint32_t)(uint16_t)shortest * (uint16_t)multiplier) >> 1);
}

/* $26BF / $1A52 / $30F5: near/far window-edge pairs by High Note (0..4) and
 * Low Note (4 notes per pair from 46 down), preceded by 8 ROM words read when
 * Low Note > 46. */
static const int16_t k_band_edges[128] = {
    31035, 31017, 30999, 30981, 30963, 30946, 30928, 30910, 0,    500, 0,    575,  50,
    700,   150,   850,   300,   975,   450,   1250,  600,   1550, 900, 1850, 1200, 2350,
    1600,  3100,  2100,  3900,  4000,  5100,  0,     300,   0,    350, 50,   450,  100,
    525,   175,   575,   250,   750,   350,   1000,  450,   1200, 650, 1550, 800,  2100,
    1100,  2700,  2150,  3600,  0,     175,   0,     175,   50,   225, 50,   300,  100,
    400,   150,   525,   175,   700,   250,   850,   350,   1100, 400, 1550, 550,  2025,
    1050,  2750,  0,     175,   0,     225,   0,     225,   50,   275, 75,   275,  100,
    400,   125,   575,   175,   675,   200,   850,   250,   1275, 300, 1675, 600,  2300,
    0,     100,   0,     125,   0,     125,   0,     175,   0,    175, 0,    275,  0,
    400,   50,    500,   75,    675,   100,   1050,  125,   1400, 250, 2000,
};

uint16_t h35k_deglitch_offset(int low_note, int high_note, int delay_ms) {
  const int low = h35k_clamp(low_note, 0, 59);
  const int high = h35k_clamp(high_note, 0, 4);
  const int16_t table_words = k_low_note[low];
  const int16_t multiplier = (int16_t)(16 >> high);
  const uint16_t delta = (uint16_t)((uint16_t)(46 - low) & 0xFFFCu);
  const unsigned byte_off = (uint16_t)(16u + 48u * (unsigned)high + delta);
  const int16_t near = byte_off + 1u < 256u ? k_band_edges[byte_off >> 1] : 0;
  const int16_t far = byte_off + 3u < 256u ? k_band_edges[(byte_off >> 1) + 1u] : 0;
  const uint16_t product =
      (uint16_t)((uint32_t)(uint16_t)table_words * (uint16_t)((uint16_t)multiplier << 1));
  const int16_t samples = h35k_mul_u16_lo((int16_t)delay_ms, 44);
  const int16_t span = (int16_t)((uint16_t)far - (uint16_t)near);

  if (samples >= 0 && span > samples) {
    return (uint16_t)(product - (uint16_t)near);
  }
  return (uint16_t)(product + (uint16_t)samples - (uint16_t)far);
}

static int16_t filter_step(const int16_t c[5], int16_t in_hist[2], int16_t out_hist[2], int16_t x) {
  int32_t acc = 0;
  acc = h35k_mac(acc, in_hist[1], c[4]);
  acc = h35k_mac(acc, in_hist[0], c[3]);
  in_hist[1] = in_hist[0];
  acc = h35k_mac(acc, x, c[2]);
  in_hist[0] = x;
  acc = h35k_mac(acc, out_hist[1], c[1]);
  const int16_t y_prev = out_hist[0];
  out_hist[1] = y_prev;
  acc = h35k_sat_add_shift(acc, y_prev, 15u);
  acc = h35k_mac(acc, y_prev, c[0]);
  const int16_t y_half = h35k_q15_from_acc(acc, 0u);
  const int16_t y = h35k_q15_from_acc(h35k_sat_add_high(acc, y_half), 0u);
  out_hist[0] = y;
  return y;
}

static void collect_block(const h35k_deglitch_params *params, const int16_t block[64],
                          h35k_deglitch_history *history, int pos) {
  const unsigned dec = decimation_factor(params->multiplier);
  int16_t *const samples = &history->work[DEGLITCH_SAMPLES];
  for (unsigned i = 64u; i != 0u; i -= dec) {
    int16_t y = 0;
    if (dec == 1u) {
      y = block[i - 1u];
    } else {
      for (unsigned j = 0u; j < dec; ++j) {
        y = filter_step(params->filter, history->input, history->output, block[i - 1u - j]);
      }
    }
    if (pos < DEGLITCH_SAMPLE_WORDS) {
      samples[pos] = y;
    }
    ++pos;
  }
}

static void collect_samples(const h35k_deglitch_params *params, const int16_t *delay,
                            uint16_t base_addr, h35k_deglitch_history *history) {
  const unsigned dec = decimation_factor(params->multiplier);
  int pos = dec > 1u ? -DEGLITCH_WARMUP : 0;
  while (pos < 2 * params->table_words) {
    int16_t block[64];
    for (unsigned i = 0u; i < 64u; ++i) {
      block[i] = delay[(uint16_t)(base_addr + i)];
    }
    collect_block(params, block, history, pos);
    pos += (int)(64u / dec);
    base_addr = (uint16_t)(base_addr - 64u);
  }
}

static void retain_lag_index(h35k_deglitch_history *history, unsigned table_words) {
  /* The lag scan leaves its final window index in the decimator's older output word. */
  const unsigned last = (table_words + 31u) & ~31u;
  history->output[1] = (int16_t)(last < 64u ? 64u : last);
}

static int16_t dot32(const int16_t *x, const int16_t *y, int bounded) {
  int32_t acc = 0;
  if (bounded) {
    for (unsigned i = 0; i < 32u; i++) {
      acc += (int32_t)x[i] * y[i];
    }
  } else {
    for (unsigned i = 0; i < 32u; i++) {
      acc = h35k_mac(acc, x[i], y[i]);
    }
  }
  return h35k_q15_from_acc(acc, 1u);
}

static void correlate_range(const int16_t samples[DEGLITCH_SAMPLE_WORDS],
                            int16_t corr[DEGLITCH_CORR_WORDS], unsigned table_words,
                            unsigned base_lag, unsigned lags_minus_one, int add_first,
                            int bounded) {
  /* $0AF6 runs window 0 then checks the limit after each following window, so
   * window 32 always runs even when table_words <= 32. */
  for (unsigned win = 0u; win <= 32u || win < table_words; win += 32u) {
    for (unsigned k = 0; k <= lags_minus_one; k++) {
      const unsigned lag = base_lag + k;
      const int16_t d = dot32(&samples[win], &samples[win + lag], bounded);
      if (win == 0u && add_first == 0) {
        corr[lag] = d;
      } else {
        corr[lag] = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(corr[lag]), d), 0u);
      }
    }
  }
}

static void correlate(const h35k_deglitch_params *params,
                      const int16_t samples[DEGLITCH_SAMPLE_WORDS],
                      int16_t corr[DEGLITCH_CORR_WORDS], int add_first) {
  const unsigned words = (unsigned)params->table_words;
  const unsigned shortest = (unsigned)(uint16_t)params->shortest;
  const unsigned last_win = words <= 32u ? 32u : (words - 1u) & ~31u;
  const unsigned last_lag = words >= shortest + 2u && words > 16u ? words - 1u : 15u;
  /* At |sample| <= 8191 every partial sum of 32 products fits. Check the tail
   * that the normalization did not cover. */
  int bounded = params->scale >= -8191 && params->scale <= 8191;
  for (unsigned i = 2u * words + 17u; bounded && i <= last_win + last_lag + 31u; i++) {
    bounded = samples[i] >= -8191 && samples[i] <= 8191;
  }
  correlate_range(samples, corr, words, 0u, 15u, add_first, bounded);
  if (words >= shortest + 2u) {
    correlate_range(samples, corr, words, shortest, words - shortest - 1u, add_first, bounded);
  }
}

/* Beyond work RAM the tracker sees a repeating 32-word address space. Only
 * local maxima and interpolated zero crossings affect its result. */
enum { WRAP_BOUNDARY = -1792 };
static const uint32_t WRAP_RISES = UINT32_C(0xFFAB665A);

static int wrapped_peak(unsigned phase, int after_skip) {
  /* Distance below full scale at each local maximum. A lag skip can land
   * partway down a slope, replacing its left neighbour with the pre-skip value. */
  static const uint16_t headroom[32] = {
      [1] = 32763,  [4] = 508,   [6] = 496,  [7] = 12285,  [10] = 1790, [11] = 25599,
      [14] = 14845, [17] = 6654, [19] = 765, [21] = 32747, [31] = 127,
  };
  if (!headroom[phase] || (!after_skip && (phase == 7u || phase == 11u))) {
    return INT16_MIN;
  }
  return INT16_MAX - headroom[phase];
}

static int16_t crossing_fraction(int16_t a, int16_t b) {
  const int16_t num = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(a)), 0u);
  const int16_t den =
      h35k_q15_from_acc(h35k_sat_abs32(h35k_sat_sub_high(h35k_acc_from_high(b), a)), 0u);
  int32_t acc = h35k_acc_from_high(num);
  for (unsigned i = 0; i < 15u; i++) {
    acc = h35k_div_step(acc, den);
  }
  return h35k_low16(h35k_acc_from_q15(h35k_low16(acc), 1u));
}

static int find_crossing(const int16_t *work, int start, unsigned count_minus_one,
                         int16_t *fraction, int *pos) {
  static const uint16_t crossing_q16[32] = {
      [0] = 65390,  [1] = 144,    [2] = 30566,  [11] = 63276, [12] = 61454, [14] = 59578,
      [15] = 64812, [19] = 64004, [20] = 65026, [21] = 722,   [22] = 30582, [31] = 65280,
  };
  for (unsigned i = 0; i <= count_minus_one; i++) {
    const unsigned row = (unsigned)(DEGLITCH_SAMPLES + start) + i;
    if (row < H35K_DEGLITCH_WORK_WORDS) {
      const int16_t a = work[row];
      const int16_t b = row + 1u < H35K_DEGLITCH_WORK_WORDS ? work[row + 1u] : WRAP_BOUNDARY;
      if (h35k_mul16(a, b) > 0) {
        continue;
      }
      *fraction = crossing_fraction(a, b);
    } else {
      const uint16_t phase = crossing_q16[(row - H35K_DEGLITCH_WORK_WORDS) & 31u];
      if (!phase) {
        continue;
      }
      *fraction = h35k_s16(phase);
    }
    *pos = start + (int)i + 1;
    return 1;
  }
  return 0;
}

typedef struct {
  unsigned minima;
  int quiet;
  int clipped;
} range_stats;

typedef struct {
  unsigned rise;
  unsigned candidates;
  unsigned rising;
  unsigned maxima;
  unsigned qualified;
  unsigned records;
  unsigned crossing_span;
  unsigned crossings;
  int refined;
} peak_stats;

static int16_t normalize_and_correlate(const h35k_deglitch_params *params,
                                       h35k_deglitch_history *history, int16_t left_recip,
                                       range_stats *range) {
  int16_t *const samples = &history->work[DEGLITCH_SAMPLES];
  int16_t *const corr = history->work;
  const unsigned table_words = (unsigned)params->table_words;
  const unsigned total = 2u * table_words;
  const unsigned scan_len = ((total - 1u) & 0x1FFu) + 1u;
  *range = (range_stats){0};
  int16_t hi = 0;
  int16_t lo = 0;
  for (unsigned i = 0; i < scan_len; i++) {
    const int16_t s = samples[i];
    if (s >= hi) {
      hi = s;
    } else if (s <= lo) {
      lo = s;
      ++range->minima;
    }
  }

  const int16_t centre =
      h35k_q15_from_acc(h35k_sat_add_shift(h35k_acc_from_q15(hi, 15u), lo, 15u), 0u);
  const int16_t half =
      h35k_q15_from_acc(h35k_sat_sub_shift(h35k_acc_from_q15(hi, 15u), lo, 15u), 0u);
  /* Stereo $0845 still accumulates a quiet right window using the left reciprocal. */
  int16_t recip = left_recip;
  if (half > params->floor_level) {
    int32_t recip_acc = 0x3FFF;
    for (unsigned i = 0; i < 16u; i++) {
      recip_acc = h35k_div_step(recip_acc, half);
    }
    recip = h35k_low16(recip_acc);
    if (recip == 0) {
      recip = 1;
      range->clipped = 1;
    }
  } else {
    range->quiet = 1;
    if (!recip) {
      return 0;
    }
  }

  for (unsigned i = 0; i <= total + 16u; i++) {
    int16_t w = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(samples[i]), centre), 0u);
    w = h35k_low16(h35k_mul16(w, recip));
    samples[i] = h35k_q15_from_acc(h35k_mul16(w, params->scale), 1u);
  }

  correlate(params, samples, corr, left_recip != 0);
  retain_lag_index(history, table_words);
  return recip;
}

static int search_peak(int16_t *work, unsigned table_words, unsigned shortest, int16_t threshold,
                       int strongest, int16_t *period_out, peak_stats *stats) {
  unsigned rise = 0u;
  while (rise + 1u < H35K_DEGLITCH_WORK_WORDS && work[rise + 1u] >= work[rise]) {
    rise++;
  }
  int16_t peak = work[rise];
  int16_t previous = rise + 1u < H35K_DEGLITCH_WORK_WORDS ? work[rise + 1u] : WRAP_BOUNDARY;
  if (peak <= previous) {
    /* The ramp continues across the boundary to the first local maximum. */
    rise += 2u;
    peak = (int16_t)wrapped_peak(1u, 0);
  }
  const int16_t thresh = h35k_q15_from_acc(h35k_mul16(peak, threshold), 1u);
  /* BANZ decrements only AR0's low nine bits. The initial falling pair
   * cannot win, so the first candidate is the sample after the lag skip. */
  const unsigned remaining = (table_words - 3u - rise - shortest) & 0x1FFu;
  unsigned row = rise + 2u + shortest;
  *stats = (peak_stats){.rise = rise};
  int found = 0;
  int best = 0;
  for (unsigned i = 0; i < remaining; i++, row++) {
    ++stats->candidates;
    int value;
    if (row < H35K_DEGLITCH_WORK_WORDS) {
      value = work[row];
      const int16_t next = row + 1u < H35K_DEGLITCH_WORK_WORDS ? work[row + 1u] : WRAP_BOUNDARY;
      stats->rising += value >= previous;
      const int local = value >= previous && value > next;
      previous = (int16_t)value;
      if (!local) {
        continue;
      }
    } else {
      const unsigned phase = (row - H35K_DEGLITCH_WORK_WORDS) & 31u;
      value = wrapped_peak(phase, i == 0u);
      stats->rising += i == 0u ? (unsigned)(value >= previous) : (WRAP_RISES >> phase) & 1u;
      if (value == INT16_MIN || (i == 0u && value < previous)) {
        continue;
      }
    }
    ++stats->maxima;
    if (value < thresh) {
      continue;
    }
    ++stats->qualified;
    if (!strongest || value >= best) {
      if (row < H35K_DEGLITCH_WORK_WORDS) {
        work[row] = INT16_MAX;
      }
      *period_out = (int16_t)(row - rise);
      ++stats->records;
      if (!strongest) {
        return 1;
      }
      found = 1;
      best = value;
    }
  }
  return found;
}

static int refine_period(const int16_t *work, int16_t *period_io, int16_t *fraction_out,
                         peak_stats *stats) {
  int16_t period = *period_io;
  int16_t f = 0;
  int e = 0;
  const unsigned count = (unsigned)(uint16_t)period & 0x1FFu;
  if (!find_crossing(work, 0, count, &f, &e)) {
    stats->crossing_span = count + 1u;
    *fraction_out = 0;
    return 0;
  }
  stats->crossings = 1u;
  stats->crossing_span = (unsigned)e;
  const int second_start = e + period - 2;
  int16_t h = 0;
  int g = 0;
  if (second_start < -DEGLITCH_WARMUP || !find_crossing(work, second_start, 3u, &h, &g)) {
    stats->crossing_span += 4u;
    *fraction_out = 0;
    return 0;
  }
  stats->crossings = 2u;
  stats->crossing_span += (unsigned)(g - second_start);
  int32_t acc = h35k_acc_from_high((int16_t)g);
  acc = h35k_sat_add_u16(acc, (uint16_t)h);
  acc = h35k_sat_sub_high(acc, (int16_t)e);
  acc = h35k_sat_sub_u16(acc, (uint16_t)f);
  const int16_t high = h35k_q15_from_acc(acc, 0u);
  const int16_t low = h35k_low16(acc);
  int32_t delta = h35k_sat_sub_high(acc, period);
  delta = h35k_sat_abs32(delta);
  delta = h35k_sat_sub_shift(delta, 1, 1u);
  if (delta < 0) {
    *fraction_out = 0;
    return 0;
  }
  stats->refined = 1;
  const int32_t refined = h35k_sat_add_u16(h35k_acc_from_high(high), (uint16_t)low);
  *period_io = h35k_q15_from_acc(refined, 0u);
  *fraction_out = h35k_low16(refined);
  return 1;
}

static int16_t scale_splice(int16_t multiplier, int16_t period, int16_t fraction) {
  const int16_t frac_hi = (int16_t)(((uint16_t)fraction >> 8) & 0xFFu);
  const int16_t frac_mul = h35k_low16(h35k_mul16(multiplier, frac_hi));
  const int16_t frac_part = h35k_q15_from_acc(h35k_acc_from_q15(frac_mul, 8u), 0u);
  const int32_t prod = h35k_mul16(multiplier, period);
  return h35k_low16(h35k_sat_add_shift(prod, frac_part, 0u));
}

enum { QUIET, NO_PEAK, SPLICE };

static int analyze_window(const h35k_deglitch_params *params, h35k_deglitch_history *history,
                          int diatonic, int16_t *splice, range_stats *range, peak_stats *stats) {
  h35k_deglitch_params wide = *params;
  if (diatonic) {
    wide.shortest = 3;
  }
  if (!normalize_and_correlate(&wide, history, 0, range)) {
    return QUIET;
  }
  int16_t period, fraction;
  if (!search_peak(history->work, (unsigned)params->table_words,
                   (unsigned)(uint16_t)params->shortest, params->threshold, 0, &period, stats)) {
    return NO_PEAK;
  }
  (void)refine_period(history->work, &period, &fraction, stats);
  *splice = scale_splice(params->multiplier, period, fraction);
  return SPLICE;
}

static void finish_stereo(const h35k_deglitch_params *params, h35k_deglitch_history *history,
                          int16_t *period_io, int16_t *fraction_io, int16_t *splice_out,
                          peak_stats *stats) {
  int16_t period = *period_io;
  (void)search_peak(history->work, (unsigned)params->table_words,
                    (unsigned)(uint16_t)params->shortest, params->threshold, 1, &period, stats);
  /* $0212 publishes before refinement, so the fraction applies to the next pass. */
  *splice_out = scale_splice(params->multiplier, period, *fraction_io);
  (void)refine_period(history->work, &period, fraction_io, stats);
  *period_io = period;
}

static int diatonic_pitch(const h35k_deglitch_params *params, h35k_deglitch_history *history,
                          int16_t *pitch, peak_stats *stats) {
  int16_t period, fraction;
  /* $0869 searches even a quiet window, but requires successful refinement. */
  if (!search_peak(history->work, (unsigned)params->table_words, 3u, params->threshold, 0, &period,
                   stats)) {
    return 0;
  }
  if (!refine_period(history->work, &period, &fraction, stats)) {
    return 0;
  }
  *pitch = scale_splice(params->multiplier, period, fraction);
  return 1;
}

/* Latency depends on the correlation dimensions and signal shape. Keep
 * fractional frames until the end: rounding each stage changes which
 * samples the next window sees. */
enum { FRAME = 104 };
enum { LOAD, RIGHT_WINDOW, SEND_SPLICE, SEND_PITCH };

static unsigned correlation_latency(const h35k_deglitch_params *params, const range_stats *range,
                                    int diatonic, int accumulate) {
  const unsigned words = (unsigned)params->table_words;
  const unsigned scanned = ((2u * words - 1u) & 511u) + 1u;
  const unsigned extrema = 16u * scanned + 2u * range->minima;
  if (range->quiet && !accumulate) {
    return 40u + extrema;
  }
  const unsigned lags = words - (diatonic ? 3u : (unsigned)(uint16_t)params->shortest);
  const unsigned columns = words <= 32u ? 1u : (words - 1u) / 32u;
  const unsigned scale = 56u * words + (range->clipped ? 2u : 0u);
  const unsigned extra = accumulate ? (range->quiet ? 56u : 108u) + 7u * lags : 0u;
  return 2947u + extrema + scale + 86u * lags + (2448u + 93u * lags) * columns + extra;
}

static unsigned peak_latency(const peak_stats *s, int strongest) {
  const unsigned slope = 20u * s->rise + 14u * s->candidates + 4u * (s->rising + s->maxima);
  if (!strongest && !s->records) {
    return 53u + slope;
  }
  const unsigned peaks = strongest ? 4u * s->qualified + 10u * s->records : 0u;
  const unsigned interpolation = s->crossings < 2u ? 18u + 16u * s->crossings
                                 : s->refined      ? 167u
                                                   : 165u;
  return 56u + slope + peaks + 16u * s->crossing_span + interpolation;
}

static void after_diatonic_splice(h35k_deglitch_clock *clock, h35k_deglitch_history *history,
                                  int16_t *result, unsigned elapsed) {
  peak_stats pitch;
  const int found = diatonic_pitch(&clock->params, history, result, &pitch);
  elapsed += peak_latency(&pitch, 0) + (pitch.records ? 8u : 4u);
  clock->next = found ? SEND_PITCH : LOAD;
  clock->wait =
      found ? (uint16_t)((elapsed + 39u) / FRAME - 1u) : (uint16_t)((elapsed + 18u) / FRAME + 2u);
}

int h35k_deglitch_step(h35k_deglitch_clock *clock, h35k_deglitch_history *history,
                       const h35k_deglitch_params *params, const int16_t *delay, uint16_t write_ptr,
                       const uint16_t offsets[2], h35k_deglitch_route route, int16_t *result,
                       int16_t *published) {
  if (clock->wait != 0u) {
    /* $08E2 requests the next window's parameters. Edits after that FIRQ
     * miss the transfer even though DSP3 reads the words one frame later. */
    if (--clock->wait == 1u && clock->collected == 0u && clock->next == LOAD) {
      clock->params = *params;
      clock->right_offset = offsets[1];
      clock->paired = (uint8_t)(route == H35K_DEGLITCH_STEREO_BOTH ||
                                (clock->channel == 0u && route == H35K_DEGLITCH_PAIRED));
      clock->address = offsets[route == H35K_DEGLITCH_ALTERNATE ? clock->channel ^ 1u : 0u];
    }
    return -1;
  }
  const int stereo = route == H35K_DEGLITCH_STEREO || route == H35K_DEGLITCH_STEREO_BOTH;
  const int diatonic = route == H35K_DEGLITCH_DIATONIC;
  if (clock->collected == 0u) {
    int channel = -1;
    if (clock->next == SEND_SPLICE || clock->next == SEND_PITCH) {
      *published = *result;
      if (diatonic && clock->next == SEND_SPLICE) {
        after_diatonic_splice(clock, history, result, 97u);
        return 0;
      }
      channel = clock->next == SEND_PITCH;
      clock->next = LOAD;
      clock->wait = 3u;
      return channel;
    }
    if (stereo || diatonic) {
      if (clock->next == RIGHT_WINDOW) {
        clock->address = clock->right_offset;
      } else {
        clock->reciprocal = 0;
      }
      ++clock->address;
    } else {
      channel = clock->channel;
      *published = *result;
      if (route != H35K_DEGLITCH_MONO) {
        clock->channel ^= 1u;
      }
      if (clock->paired) {
        clock->paired = 0u;
        return channel;
      }
    }
    clock->address = (uint16_t)(clock->address + write_ptr);
    clock->position = clock->params.multiplier == 1 ? 0 : -DEGLITCH_WARMUP;
    clock->collected = 1u;
    clock->wait = (stereo || diatonic) ? 2u : 3u;
    return channel;
  }

  const unsigned offset = (unsigned)clock->collected - 1u;
  for (unsigned i = 9u; i < 16u; ++i) {
    clock->block[offset + i] = delay[(uint16_t)(clock->address + offset + i)];
  }
  if (offset != 48u) {
    clock->collected += 16u;
    return -1;
  }

  const unsigned dec = decimation_factor(clock->params.multiplier);
  collect_block(&clock->params, clock->block, history, clock->position);
  clock->position += (int16_t)(64u / dec);
  /* $0920..$09DB: time between 64-word reads and phase of the first
   * range scan after the last block, in 104-tick audio frames. */
  const unsigned frames = dec == 1u ? 10u : dec == 2u ? 22u : dec == 16u ? 19u : 20u;
  const unsigned phase = dec == 2u ? 36u : dec == 4u ? 84u : dec == 16u ? 68u : 4u;
  if (clock->position < 2 * clock->params.table_words) {
    clock->address = (uint16_t)(clock->address - 64u);
    clock->collected = 1u;
    clock->wait = (uint16_t)(frames - 4u);
    return -1;
  }

  range_stats range;
  peak_stats peak;
  unsigned elapsed = (frames - 5u) * FRAME + phase;
  clock->collected = 0u;
  if (stereo) {
    const int right = clock->next == RIGHT_WINDOW;
    const int16_t recip =
        normalize_and_correlate(&clock->params, history, clock->reciprocal, &range);
    elapsed += correlation_latency(&clock->params, &range, 0, clock->reciprocal != 0);
    if (!right && (!recip || clock->paired)) {
      clock->reciprocal = recip;
      clock->next = RIGHT_WINDOW;
      clock->wait = (uint16_t)((elapsed + (recip ? 21u : 18u)) / FRAME - 1u);
    } else if (!recip) {
      clock->next = LOAD;
      clock->wait = (uint16_t)((elapsed + 21u) / FRAME + 2u);
    } else {
      finish_stereo(&clock->params, history, &clock->period, &clock->fraction, result, &peak);
      clock->next = SEND_SPLICE;
      clock->wait =
          (uint16_t)((elapsed + peak_latency(&peak, 1) + (right ? 39u : 42u)) / FRAME - 1u);
    }
    return -1;
  }

  const int outcome = analyze_window(&clock->params, history, diatonic, result, &range, &peak);
  elapsed += correlation_latency(&clock->params, &range, diatonic, 0);
  if (outcome != QUIET) {
    elapsed += peak_latency(&peak, 0) + (outcome == SPLICE ? 25u : 2u) + (diatonic ? 4u : 0u);
  }
  if (!diatonic) {
    clock->wait = (uint16_t)((elapsed + 18u) / FRAME + 2u);
  } else if (outcome == SPLICE) {
    clock->next = SEND_SPLICE;
    clock->wait = (uint16_t)((elapsed + 16u) / FRAME - 1u);
  } else {
    after_diatonic_splice(clock, history, result, elapsed);
  }
  return -1;
}

int h35k_deglitch_analyze(const h35k_deglitch_params *params, const int16_t *delay,
                          uint16_t start_addr, h35k_deglitch_history *history,
                          int16_t *splice_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }
  range_stats range;
  peak_stats peak;
  collect_samples(params, delay, start_addr, history);
  return analyze_window(params, history, 0, splice_out, &range, &peak) == SPLICE;
}

int h35k_deglitch_analyze_stereo(const h35k_deglitch_params *params, const int16_t *delay,
                                 uint16_t left_start, uint16_t right_start, int both_channels,
                                 h35k_deglitch_history *history, int16_t *period_io,
                                 int16_t *fraction_io, int16_t *splice_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }

  range_stats range;
  peak_stats peak;
  collect_samples(params, delay, left_start, history);
  const int16_t left_recip = normalize_and_correlate(params, history, 0, &range);
  if (!left_recip || both_channels) {
    collect_samples(params, delay, right_start, history);
    if (!normalize_and_correlate(params, history, left_recip, &range)) {
      return 0;
    }
  }

  finish_stereo(params, history, period_io, fraction_io, splice_out, &peak);
  return 1;
}

int h35k_deglitch_analyze_diatonic(const h35k_deglitch_params *params, const int16_t *delay,
                                   uint16_t start_addr, h35k_deglitch_history *history,
                                   int16_t *splice_out, int16_t *pitch_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }

  collect_samples(params, delay, start_addr, history);
  range_stats range;
  peak_stats peak;
  const int outcome = analyze_window(params, history, 1, splice_out, &range, &peak);
  (void)diatonic_pitch(params, history, pitch_out, &peak);
  return outcome != QUIET;
}
