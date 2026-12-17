#include "h35k_deglitch.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"

#include <string.h>

enum {
  DEGLITCH_CORR_WORDS = 320,
  DEGLITCH_WARMUP = 32,
  DEGLITCH_SAMPLES = DEGLITCH_CORR_WORDS + DEGLITCH_WARMUP,
  DEGLITCH_SAMPLE_WORDS = H35K_DEGLITCH_WORK_WORDS - DEGLITCH_SAMPLES,
  DEGLITCH_PADDED_WORDS = DEGLITCH_WARMUP + DEGLITCH_SAMPLE_WORDS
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

static void collect_samples(const h35k_deglitch_params *params, const int16_t *delay,
                            uint16_t base_addr, h35k_deglitch_history *history,
                            int16_t padded[DEGLITCH_PADDED_WORDS]) {
  int16_t *const samples = &padded[DEGLITCH_WARMUP];
  const unsigned dec = decimation_factor(params->multiplier);
  const unsigned end = (unsigned)(2 * params->table_words);
  const unsigned per_chunk = 64u / dec;
  /* $09DC reads base_addr..base_addr+63 into $7F..$40 then steps -64, so
   * chronological consumption walks downward from base_addr + 63. */
  uint16_t addr = (uint16_t)(base_addr + 63u);
  int pos = dec > 1u ? -(int)DEGLITCH_WARMUP : 0;

  while (pos < (int)end) {
    if (dec == 1u) {
      for (unsigned i = 0; i < 64u; i++) {
        const int16_t s = delay[addr];
        addr = (uint16_t)(addr - 1u);
        if (pos >= 0 && pos < DEGLITCH_SAMPLE_WORDS) {
          samples[pos] = s;
        }
        pos++;
      }
    } else {
      for (unsigned k = 0; k < per_chunk; k++) {
        int16_t y = 0;
        for (unsigned j = 0; j < dec; j++) {
          const int16_t s = delay[addr];
          addr = (uint16_t)(addr - 1u);
          y = filter_step(params->filter, history->input, history->output, s);
        }
        if (pos < DEGLITCH_SAMPLE_WORDS) {
          samples[pos] = y;
        }
        pos++;
      }
    }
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

/* DSP3's table reads wrap from the end of the sample buffer to its mirrored
 * boot PROM. Even all-zero RAM has a first falling edge and a later peak. */
static int16_t scan_word(const int16_t *work, unsigned row) {
  static const int16_t boot[32] = {
      -1792,  4,      -1792,  0x0802, 0x7E03, 0x5000, 0x7E0F, 0x5002, 0x2C02, 0x4501, 0x7901,
      0x1C00, -256,   0x0011, 0x4602, -1792,  0x0014, 0x6601, 0x4602, 0x7D02, -2560,  0x0014,
      -1792,  0x0800, 0x7F80, 0x7F80, 0x7F80, 0x7F80, 0x7F80, 0x7F80, 0x7F80, 0x7F80,
  };
  return row < H35K_DEGLITCH_WORK_WORDS ? work[row] : boot[(row - H35K_DEGLITCH_WORK_WORDS) & 31u];
}

static int find_crossing(const int16_t *work, int start, unsigned count_minus_one, int16_t *a_out,
                         int16_t *b_out, int *pos_out) {
  int pos = start;
  for (unsigned i = 0; i <= count_minus_one; i++) {
    const unsigned row = (unsigned)(DEGLITCH_SAMPLES + pos);
    const int16_t a = scan_word(work, row);
    const int16_t b = scan_word(work, row + 1u);
    pos++;
    if (h35k_mul16(a, b) <= 0) {
      *a_out = a;
      *b_out = b;
      *pos_out = pos;
      return 1;
    }
  }
  return 0;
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

static int16_t collect_and_correlate(const h35k_deglitch_params *params, const int16_t *delay,
                                     uint16_t start_addr, h35k_deglitch_history *history,
                                     int16_t left_recip) {
  int16_t *const padded = &history->work[DEGLITCH_CORR_WORDS];
  int16_t *const corr = history->work;
  collect_samples(params, delay, start_addr, history, padded);
  int16_t *const samples = &padded[DEGLITCH_WARMUP];

  const unsigned table_words = (unsigned)params->table_words;
  const unsigned total = 2u * table_words;
  const unsigned scan_len = ((total - 1u) & 0x1FFu) + 1u;
  int16_t hi = 0;
  int16_t lo = 0;
  for (unsigned i = 0; i < scan_len; i++) {
    const int16_t s = samples[i];
    if (s >= hi) {
      hi = s;
    } else if (s <= lo) {
      lo = s;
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
    }
  } else if (recip == 0) {
    return 0;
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
                       int strongest, int16_t *period_out) {
  unsigned row = 1u;
  int16_t c = work[0];
  int16_t b = scan_word(work, row++);
  while (b >= c) {
    c = b;
    b = scan_word(work, row++);
  }
  const unsigned rise = row - 2u;
  const int16_t thresh = h35k_q15_from_acc(h35k_mul16(c, threshold), 1u);
  /* BANZ decrements only AR0's low nine bits, including on underflow. */
  const unsigned remaining = (table_words - 3u - rise - shortest) & 0x1FFu;
  row += shortest;
  int found = 0;
  int16_t best = 0;
  for (unsigned i = 0; i <= remaining; i++, row++) {
    const int16_t a = scan_word(work, row);
    if (b >= c && b > a && b >= thresh && (!strongest || b >= best)) {
      if (row <= H35K_DEGLITCH_WORK_WORDS) {
        work[row - 1u] = INT16_MAX;
      }
      *period_out = (int16_t)(row - 1u - rise);
      if (!strongest) {
        return 1;
      }
      found = 1;
      best = b;
    }
    c = b;
    b = a;
  }
  return found;
}

static int refine_period(const int16_t *work, int16_t *period_io, int16_t *fraction_out) {
  int16_t period = *period_io;
  int16_t a0 = 0;
  int16_t b0 = 0;
  int e = 0;
  if (!find_crossing(work, 0, (unsigned)(uint16_t)period & 0x1FFu, &a0, &b0, &e)) {
    *fraction_out = 0;
    return 0;
  }
  const int second_start = e + period - 2;
  int16_t c0 = 0;
  int16_t d0 = 0;
  int g = 0;
  if (second_start < -DEGLITCH_WARMUP || !find_crossing(work, second_start, 3u, &c0, &d0, &g)) {
    *fraction_out = 0;
    return 0;
  }
  const int16_t f = crossing_fraction(a0, b0);
  const int16_t h = crossing_fraction(c0, d0);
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

int h35k_deglitch_analyze(const h35k_deglitch_params *params, const int16_t *delay,
                          uint16_t start_addr, h35k_deglitch_history *history,
                          int16_t *splice_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }

  if (!collect_and_correlate(params, delay, start_addr, history, 0)) {
    return 0;
  }
  int16_t period = 0;
  if (!search_peak(history->work, (unsigned)params->table_words,
                   (unsigned)(uint16_t)params->shortest, params->threshold, 0, &period)) {
    return 0;
  }
  int16_t fraction = 0;
  (void)refine_period(history->work, &period, &fraction);
  *splice_out = scale_splice(params->multiplier, period, fraction);
  return 1;
}

int h35k_deglitch_analyze_stereo(const h35k_deglitch_params *params, const int16_t *delay,
                                 uint16_t left_start, uint16_t right_start, int both_channels,
                                 h35k_deglitch_history *history, int16_t *period_io,
                                 int16_t *fraction_io, int16_t *splice_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }

  const int16_t left_recip = collect_and_correlate(params, delay, left_start, history, 0);
  if ((!left_recip || both_channels) &&
      !collect_and_correlate(params, delay, right_start, history, left_recip)) {
    return 0;
  }

  int16_t period = *period_io;
  (void)search_peak(history->work, (unsigned)params->table_words,
                    (unsigned)(uint16_t)params->shortest, params->threshold, 1, &period);
  /* $0212 publishes before refinement, so the fraction applies to the next pass. */
  *splice_out = scale_splice(params->multiplier, period, *fraction_io);
  (void)refine_period(history->work, &period, fraction_io);
  *period_io = period;
  return 1;
}

int h35k_deglitch_analyze_diatonic(const h35k_deglitch_params *params, const int16_t *delay,
                                   uint16_t start_addr, h35k_deglitch_history *history,
                                   int16_t *splice_out, int16_t *pitch_out) {
  if (params->table_words < 11 || params->table_words > 319) {
    return 0;
  }

  h35k_deglitch_params wide = *params;
  wide.shortest = 3;
  const int loud = collect_and_correlate(&wide, delay, start_addr, history, 0) != 0;
  const int16_t *const work = history->work;
  const unsigned table_words = (unsigned)params->table_words;
  int16_t period = 0;
  int16_t fraction = 0;
  if (loud && search_peak(history->work, table_words, (unsigned)(uint16_t)params->shortest,
                          params->threshold, 0, &period)) {
    (void)refine_period(work, &period, &fraction);
    *splice_out = scale_splice(params->multiplier, period, fraction);
  }
  /* $0855 skips the splice on a quiet window, but not the pitch search at $0869. */
  if (search_peak(history->work, table_words, 3u, params->threshold, 0, &period) &&
      refine_period(work, &period, &fraction)) {
    *pitch_out = scale_splice(params->multiplier, period, fraction);
  }
  return loud;
}
