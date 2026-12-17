/* DVR-2 setup: the H8 preset loaders and their coefficient designers,
 * translated to C17. The WIZ decoder and the write-for-write translation stay
 * available to the reference harness; hosts use r4k_dvr2_setup_config.
 */
#include "r4k_dvr2_setup.h"
#include "r4k_tables.h"

#include "r4k_dsp_math.h"
#include "r4k_dvr2_internal.h"
#include "r4k_swf.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static void dvr2_bank_filters(unsigned hz, const uint16_t word[R4K_DVR2_PARAM_WORDS],
                              r4k_dvr2_emit emit, void *context);

/* H8 init and preset load at 0x3d2f2 and 0x3d534. */

static const uint32_t k_tap_lengths[4] = {0x4b4, 0x4df, 0x507, 0x531};

enum {
  HZ_44100 = 44100,
  HZ_48000 = 48000,
  HZ_88200 = 88200,
  HZ_96000 = 96000,
  RATE_CLASS_44K = 1,
  RATE_CLASS_48K = 2,
  DELAY_LIMIT = 0xbb7f,
  DUAL_RATE_EXTRA = 12,
  DVR2_X_SPACE = 0,
  DVR2_Y_SPACE = 1,
  DVR2_P_SPACE = 2,
};

/* Early reflection tap delays in milliseconds, H8 ROM 0xcc42a..0xcc466. */
static const float k_tap_delay_ms[] = {
    3.99f, 79.9f, 67.6f,  51.8f, 20.5f, 83.74f, 26.4f,  50.0f,
    92.6f, 75.0f, 94.99f, 64.2f, 87.0f, 42.5f,  103.0f, 105.12f,
};

/* Lengths in milliseconds, H8 ROM 0xcc3f6 (three) and 0xcc41e..0xcc426. */
static const float k_reflection_ms[] = {1.72f, 5.5f, 14.82f};
static const float k_diffusion_ms[] = {8.02f, 11.88f, 9.99f};

/* H8 ROM 0xcc3f6+12: the reflection allpass coefficient, -1/sqrt(2). */
static const float k_reflection_gain = -0.70703125f;

/* The two impulse tables are the q23 of the ROM floats at 0x72d1e (110 words,
 * 48/96 kHz) and 0x72ed8 (150 words, 44.1/88.2 kHz); the loader uploads them
 * to Y:0x153 and X:0x1c8. The modulation ramp lives in r4k_dvr2.c. */

/* H8 ROM 0xcc4aa: the hi-cut curve, six rows of (x, y) pairs. 0x430de
 * interpolates a row linearly between the pair that brackets the key. */

/* H8 ROM 0xcc43e/0xcc452/0xcc466: the three hi-cut band scalers. */
static const float k_hi_cut_scalers[3] = {0x1.4ef5c2p+6f, 0x1.7bf5c2p+6f, 0x1.a47ae2p+6f};

/* H8 ROM 0xcc8fa: the twenty-four reflection signs and weights. */
static const float k_reflection_signs[24] = {
    -1.0f, 1.0f, 1.0f,  1.0f, 1.0f,  1.0f,   1.0f,   1.0f,  -1.0f, 0.5f,  -0.375f, 0.25f,
    1.0f,  1.0f, -1.0f, 1.0f, -0.5f, 0.375f, -0.25f, -1.0f, 1.0f,  -1.0f, -1.0f,   -1.0f,
};

/* The rational tan(pi*y/4) the H8 uses at 0x50188 (quadrant reduction at
 * 0x503ee); a table-free port of the firmware's soft float. */
static float dvr2_h8_tangent(float x) {
  const int negative = signbit(x) != 0;
  float y = fabsf(x);
  const float scaled = r4k_swf_mul(y, 0x1.45f306p+0f);
  const int whole = (int)scaled;
  const float fraction = scaled - (float)whole;
  const int quadrant = whole & 3;
  int invert = 0;
  int flip = negative;
  if (quadrant == 1) {
    y = 1.0f - fraction;
    invert = 1;
  } else if (quadrant == 2) {
    y = fraction;
    invert = 1;
    flip = !flip;
  } else if (quadrant == 3) {
    y = 1.0f - fraction;
    flip = !flip;
  } else {
    y = fraction;
  }
  const float square = r4k_swf_mul(y, y);
  const float inner = r4k_swf_add(-0x1.1da87ap+6f, square);
  const float denominator = r4k_swf_add(r4k_swf_mul(square, inner), 0x1.0dbc2ap+8f);
  const float numerator = r4k_swf_add(0x1.a7b2e0p+7f, r4k_swf_mul(square, -0x1.90eca8p+3f));
  float result = r4k_swf_mul(y, r4k_swf_div(numerator, denominator));
  if (invert) {
    result = r4k_swf_div(1.0f, result);
  }
  if (flip) {
    result = -result;
  }
  return result;
}

typedef struct {
  const r4k_dvr2_params *params;
  const r4k_dvr2_tables *tables;
  r4k_dvr2_emit emit;
  void *context;
  int status;
  int rate_class;
  int rate_code;   /* 0x21ecb6: hz / 100, the code 0x42f94 answers */
  int system_rate; /* 0x21f160: hz / 10, or hz / 20 above 48 kHz */
  int dual;
  float rate_tenth; /* 441 or 480: ROM 0x42f94's answer */
  int delay_slot;
} dvr2_host;

static void dvr2_put(dvr2_host *h, int space, uint32_t address, uint32_t word) {
  h->emit(h->context, space, address, word);
}

static void dvr2_put_block(dvr2_host *h, int space, uint32_t address, const int32_t *words,
                           size_t count) {
  for (size_t i = 0; i < count; ++i) {
    dvr2_put(h, space, address + (uint32_t)i, (uint32_t)words[i] & 0xffffffu);
  }
}

/* Round ms * rate/10 the way the firmware does: (int)(ms * hz / 1000 + 0.5). */
static int32_t dvr2_scaled_samples(const dvr2_host *h, float milliseconds) {
  const float rate = r4k_swf_div(h->rate_tenth, 10.0f);
  return (int32_t)r4k_swf_add(r4k_swf_mul(milliseconds, rate), 0.5f);
}

static void dvr2_set_rate(dvr2_host *h, unsigned hz) {
  switch (hz) {
  case HZ_44100:
  case HZ_88200:
    h->rate_class = RATE_CLASS_44K;
    break;
  case HZ_48000:
  case HZ_96000:
    h->rate_class = RATE_CLASS_48K;
    break;
  default:
    h->status |= R4K_DVR2_UNSUPPORTED_RATE;
    h->rate_class = RATE_CLASS_48K;
    break;
  }
  h->rate_code = (int)(hz / 100u);
  h->system_rate = (int)(hz / (r4k_rate_is_double(hz) ? 20u : 10u));
  h->dual = r4k_rate_is_double(hz);
  h->rate_tenth = h->rate_class == RATE_CLASS_44K ? 441.0f : 480.0f;
}

/* 0x3d894: upload the room response table the reverb runs on. */
static void dvr2_emit_impulse_tables(dvr2_host *h) {
  dvr2_put(h, DVR2_X_SPACE, 0x10, (uint32_t)h->dual);
  const uint32_t *table;
  uint32_t count;
  if (h->rate_class == RATE_CLASS_48K) {
    table = h->tables != NULL && h->tables->impulse_48k != NULL
                ? (const uint32_t *)h->tables->impulse_48k
                : r4k_tables_dvr2_impulse_48k_table;
    count = R4K_DVR2_IMPULSE_48K_WORDS;
  } else {
    table = h->tables != NULL && h->tables->impulse_44k != NULL
                ? (const uint32_t *)h->tables->impulse_44k
                : r4k_tables_dvr2_impulse_44k_table;
    count = R4K_DVR2_IMPULSE_44K_WORDS;
  }
  dvr2_put(h, DVR2_Y_SPACE, 0x153, count);
  for (uint32_t i = 0; i < count; ++i) {
    dvr2_put(h, DVR2_Y_SPACE, 0x154 + i, table[i] & 0xffffffu);
    dvr2_put(h, DVR2_X_SPACE, 0x1c9 + i, table[i] & 0xffffffu);
  }
  dvr2_put(h, DVR2_X_SPACE, 0x1c8, count / 2u);
}

/* 0x43094: upload the 2048 word ramp at X:0x1a1000. */
static void dvr2_emit_ramp_table(dvr2_host *h) {
  const uint32_t *const ramp = h->tables != NULL && h->tables->ramp != NULL
                                   ? (const uint32_t *)h->tables->ramp
                                   : (const uint32_t *)r4k_dvr2_ramp_table;
  for (uint32_t i = 0; i < R4K_DVR2_RAMP_WORDS; ++i) {
    dvr2_put(h, DVR2_X_SPACE, 0x1a1000u + i, ramp[i] & 0xffffffu);
  }
}

/* 0x3df16: the hold/DC coefficient pair at X:0x5a. */
static void dvr2_emit_hold_coefficients(dvr2_host *h) {
  /* The firmware builds the factor as 100 / ((5 / 2) * 4) = 10, so the span is
   * 0.043 * rate * 10 with a rounding step per operation. It reads the rate
   * code at 0x21ecb6, not 0x42f94's answer. */
  const float ten = r4k_swf_mul(4.0f, r4k_swf_div(5.0f, 2.0f));
  const float factor = r4k_swf_div(100.0f, ten);
  const float span = r4k_swf_mul(0.043f, r4k_swf_mul((float)h->rate_code, factor));
  const float decay = r4k_swf_exp(r4k_swf_div(-1.0f, span));
  const float one_minus = r4k_swf_add(1.0f, -decay);
  const float inverse = r4k_swf_div(1.0f, one_minus);
  const int32_t words[2] = {
      r4k_swf_q23(one_minus),
      r4k_swf_q23(r4k_swf_mul(r4k_swf_add(inverse, 1.0f), 0x1p-23f)),
  };
  dvr2_put_block(h, DVR2_X_SPACE, 0x5a, words, 2);
}

/* 0x409a8: rate scaled reverse counters at X:0x83. */
static void dvr2_emit_rate_block(dvr2_host *h) {
  const float rate = r4k_swf_div(h->rate_tenth, 10.0f);
  const int32_t words[3] = {
      (int32_t)r4k_swf_add(-r4k_swf_mul(rate, 16.21f), -0.5f),
      (int32_t)r4k_swf_add(-r4k_swf_mul(rate, 27.21f), -0.5f),
      0x1000,
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0x83, words, 3);
}

/* 0x3ed96: the tank geometry words. */
static void dvr2_emit_tank_words(dvr2_host *h) {
  const int32_t pointer[2] = {0x205b00, 0};
  dvr2_put_block(h, DVR2_P_SPACE, 0x37f, pointer, 2);
  const int32_t base = 0xa0900;
  dvr2_put(h, DVR2_P_SPACE, 0x243, (uint32_t)base);
  dvr2_put(h, DVR2_P_SPACE, 0x263, (uint32_t)base);
  dvr2_put(h, DVR2_P_SPACE, 0x283, (uint32_t)base);
  dvr2_put(h, DVR2_P_SPACE, 0x2a3, (uint32_t)base);
}

/* 0x3ef08: diffusion mode and its four delay-line pointers. Word 16 picks the
 * normal or the low resolution layout. */
static void dvr2_emit_diffusion_mode(dvr2_host *h) {
  const float one_minus = r4k_swf_add(1.0f, -r4k_swf_exp(r4k_swf_div(-1.0f, h->rate_tenth)));
  const bool low_resolution = h->params->low_resolution;
  dvr2_put(h, DVR2_Y_SPACE, 0x13, (uint32_t)r4k_swf_q23(one_minus));
  const int32_t pointer[2] = {low_resolution ? 0x2099e : 0x56e100, 0};
  dvr2_put_block(h, DVR2_P_SPACE, 0x3a0, pointer, 2);
  static const uint32_t bases[4] = {0x495, 0x4c0, 0x4e8, 0x512};
  for (unsigned i = 0; i < 4; ++i) {
    const int32_t pair[2] = {low_resolution ? 0 : 0xa6180,
                             low_resolution ? 0 : (int32_t)k_tap_lengths[i]};
    dvr2_put_block(h, DVR2_P_SPACE, bases[i], pair, 2);
  }
  dvr2_put(h, DVR2_X_SPACE, 0x0a, (uint32_t)low_resolution);
  dvr2_put(h, DVR2_Y_SPACE, 0x8b, low_resolution ? 0xffff00 : 0xffffff);
  dvr2_put(h, DVR2_P_SPACE, 0x34e, low_resolution ? 0x200048 : 0x208f00);
}

/* 0x430de: linear interpolation of one hi-cut curve row at `key`. */
static float dvr2_interpolate_hi_cut(unsigned row, float key) {
  const float *const curve = r4k_tables_dvr2_hi_cut_curve[row];
  int index = (int)curve[0];
  if (key > curve[2 * index]) {
    --index;
  } else {
    for (index = 1; curve[2 * index + 2] < key; ++index) {
    }
  }
  const float x0 = curve[2 * index];
  const float y0 = curve[2 * index + 1];
  const float x1 = curve[2 * index + 2];
  const float y1 = curve[2 * index + 3];
  const float t = r4k_swf_div(r4k_swf_add(key, -x0), r4k_swf_add(x1, -x0));
  return r4k_swf_add(r4k_swf_mul(t, r4k_swf_add(y1, -y0)), y0);
}

/* 0x1284a: the firmware's 10^x, which is 0x12882 exp of x * ln 10. */
static float dvr2_h8_pow10(float exponent) {
  return r4k_swf_exp_12882(r4k_swf_mul(exponent, 0x1.26bb1cp+1f));
}

/* 0x3f286: the hi-cut EQ. One 10-word block per band scaler at Y:0x92, 0x9c
 * and 0xa6; all three share the five curve results and differ only in the
 * rounded rate factor. */
static void dvr2_emit_hi_cut(dvr2_host *h) {
  const float hz = r4k_swf_mul(h->rate_tenth, 100.0f);
  const uint16_t *word = h->params->word;
  const bool legacy = word[0] == 0;
  const int decay = legacy ? r4k_tables_dvr2_legacy_decay[r4k_clamp_raw(word[7], 0, 15)] : word[11];
  const int lo_decay = legacy ? 5 * (1 + r4k_clamp_raw(word[8], 0, 3)) : word[12];
  const int hi_decay =
      legacy ? r4k_tables_dvr2_legacy_hi_decay[r4k_clamp_raw(word[9], 0, 3)] : word[13];
  const float x1 = r4k_swf_div((float)decay, 10.0f);
  const float x2 = r4k_swf_div((float)lo_decay, 10.0f);
  const float x3 =
      hi_decay < 67 ? r4k_swf_add(r4k_swf_div((float)hi_decay, 100.0f), 0.01f) : 0x1.028f5cp+0f;
  const float key0 = r4k_swf_mul(x2, x1);
  const float key2 = r4k_swf_mul(x3, x1);
  const float curve[5] = {
      dvr2_interpolate_hi_cut(0, key0), dvr2_interpolate_hi_cut(1, x1),
      dvr2_interpolate_hi_cut(2, key2), dvr2_interpolate_hi_cut(3, key2),
      dvr2_interpolate_hi_cut(4, key2),
  };
  const float negative_two_pi = -0x1.921fb6p+2f;
  const float e400 = r4k_swf_exp_12882(r4k_swf_div(r4k_swf_mul(negative_two_pi, 400.0f), hz));
  const float e800 = r4k_swf_exp_12882(r4k_swf_div(r4k_swf_mul(negative_two_pi, 800.0f), hz));
  const float e_tap = r4k_swf_exp_12882(r4k_swf_div(r4k_swf_mul(negative_two_pi, curve[4]), hz));
  const float scaled_rate = r4k_swf_mul(x1, hz);
  for (unsigned band = 0; band < 3; ++band) {
    const float rounded = (float)(int)r4k_swf_add(
        r4k_swf_mul(r4k_swf_div(hz, 1000.0f), k_hi_cut_scalers[band]), 0.5f);
    const float gain = r4k_swf_mul(r4k_swf_add(rounded, -1.0f), -3.0f);
    float a[4];
    a[0] = dvr2_h8_pow10(r4k_swf_div(gain, r4k_swf_mul(scaled_rate, r4k_swf_div(curve[0], x1))));
    a[1] = dvr2_h8_pow10(r4k_swf_div(gain, r4k_swf_mul(scaled_rate, r4k_swf_div(curve[1], x1))));
    a[2] = dvr2_h8_pow10(r4k_swf_div(gain, r4k_swf_mul(scaled_rate, r4k_swf_div(curve[2], x1))));
    a[3] =
        r4k_swf_div(curve[3], x1) > 0.0f
            ? dvr2_h8_pow10(r4k_swf_div(gain, r4k_swf_mul(scaled_rate, r4k_swf_div(curve[3], x1))))
            : 0.0f;
    const int32_t words[10] = {
        r4k_swf_q23(r4k_swf_mul(0.5f, r4k_swf_add(a[2], a[3]))),
        r4k_swf_q23(e400),
        r4k_swf_q23(r4k_swf_mul(r4k_swf_add(a[0], -a[1]), r4k_swf_add(1.0f, -e400))),
        r4k_swf_q23(r4k_swf_mul(0.5f, r4k_swf_add(a[2], -a[3]))),
        r4k_swf_q23(e800),
        r4k_swf_q23(r4k_swf_add(1.0f, -e800)),
        r4k_swf_q23(0.0f),
        r4k_swf_q23(e_tap),
        r4k_swf_q23(r4k_swf_add(1.0f, -e_tap)),
        r4k_swf_q23(r4k_swf_add(a[1], -a[2])),
    };
    dvr2_put_block(h, DVR2_Y_SPACE, 0x92u + 10u * band, words, 10);
  }
}

/* 0x12c34: the firmware's seven-argument filter designer, specialised to the
 * argument set every 0x3e2f0 call uses (arg6 = arg4 = arg1 = 1, arg2 = arg0 =
 * 0, reg = 1). Operation order follows the H8 soft float. */
static void dvr2_design_early_reflection(float frequency, float coefficient, float out[5]) {
  const float scaled = r4k_swf_mul(frequency, 0x1.921fb6p+1f); /* arg5 * pi */
  const float a = r4k_swf_div(1.0f, dvr2_h8_tangent(scaled));
  const float square = r4k_swf_mul(a, a);
  const float b = square;
  const float d = r4k_swf_mul(coefficient, a);
  const float e = r4k_swf_add(r4k_swf_add(b, d), 1.0f);
  out[0] = r4k_swf_mul(r4k_swf_div(1.0f, e), 0.25f);
  out[1] = r4k_swf_mul(r4k_swf_div(2.0f, e), 0.5f);
  out[2] = r4k_swf_mul(r4k_swf_div(1.0f, e), 0.5f);
  out[3] = r4k_swf_mul(r4k_swf_div(r4k_swf_mul(r4k_swf_add(1.0f, -b), 2.0f), e), -0.5f);
  out[4] = -r4k_swf_div(r4k_swf_add(1.0f, r4k_swf_add(b, -d)), e);
}

/* 0x12b40 with x1 = x3 = x4 = g = 1, x5 = 0: the three descriptor words. */
static void dvr2_design_descriptor(float frequency, float out[3]) {
  const float scaled = r4k_swf_mul(frequency, 0x1.921fb6p+1f);
  const float a = r4k_swf_div(1.0f, dvr2_h8_tangent(scaled));
  const float c = r4k_swf_add(1.0f, a);
  out[0] = r4k_swf_div(1.0f, c);
  out[1] = r4k_swf_div(1.0f, c);
  out[2] = r4k_swf_div(r4k_swf_add(1.0f, -a), c);
}

static float dvr2_filter_hz(const dvr2_host *h) {
  return h->params->word[0] == 0 ? 11000.0f : r4k_swf_mul((float)h->params->word[31], 500.0f);
}

/* 0x3e2f0 stages five copies of the early filter. */
static void dvr2_emit_early_reflections(dvr2_host *h) {
  static const uint32_t bases[5] = {0x57, 0xf2, 0x108, 0x11e, 0x134};
  const float rate = r4k_swf_mul(h->rate_tenth, 100.0f);
  const float frequency = r4k_swf_div(dvr2_filter_hz(h), rate);
  const float q = h->params->word[0] == 0 ? 1.2f : r4k_swf_div((float)h->params->word[32], 10.0f);
  const float third = r4k_swf_div(0x1.c7b890p-2f, q);
  const float coefficients[3] = {0x1.cd4bf0p+0f, 0x1.3f3a14p+0f, third};
  int32_t words[18];
  for (unsigned call = 0; call < 3; ++call) {
    float out[5];
    dvr2_design_early_reflection(frequency, coefficients[call], out);
    words[5 * call + 0] = r4k_swf_q23(r4k_swf_mul(-4.0f, out[0]));
    words[5 * call + 1] = r4k_swf_q23(r4k_swf_mul(-2.0f, out[1]));
    words[5 * call + 2] = r4k_swf_q23(r4k_swf_mul(-2.0f, out[2]));
    words[5 * call + 3] = r4k_swf_q23(r4k_swf_mul(2.0f, out[3]));
    words[5 * call + 4] = r4k_swf_q23(out[4]);
  }
  float descriptor[3];
  dvr2_design_descriptor(frequency, descriptor);
  words[15] = r4k_swf_q23(-descriptor[2]);
  words[16] = r4k_swf_q23(-descriptor[1]);
  words[17] = r4k_swf_q23(-descriptor[0]);
  for (unsigned i = 0; i < 5; ++i) {
    dvr2_put_block(h, DVR2_Y_SPACE, bases[i], words, 18);
  }
}

/* 0x3e978: the tank's five-coefficient first-stage filter. t is word31 * 500
 * (11000 when word 0 is zero), x = 16000 / t, and the designer runs with
 * arg1 = reg = x*x, arg7 = x*1.161657 and arg0 = x*4.506226. */
static void dvr2_emit_tank_taps(dvr2_host *h) {
  const float rate = r4k_swf_mul(h->rate_tenth, 100.0f);
  const float t = dvr2_filter_hz(h);
  const float x = r4k_swf_div(16000.0f, t);
  const float arg0 = r4k_swf_mul(x, 0x1.206602p+2f);
  const float arg1 = r4k_swf_mul(x, x);
  const float arg7 = r4k_swf_mul(x, 0x1.296260p+0f);
  const float scaled = r4k_swf_mul(r4k_swf_div(1.0f, rate), r4k_swf_mul(0x1.921fb6p+1f, t));
  const float a = r4k_swf_div(1.0f, dvr2_h8_tangent(scaled));
  const float b = r4k_swf_mul(a, a);
  const float d = r4k_swf_mul(arg7, a);
  const float e = r4k_swf_add(r4k_swf_add(b, d), arg1);
  const float zero_term = r4k_swf_mul(arg0, a);
  const float out0 = r4k_swf_mul(r4k_swf_div(r4k_swf_add(arg1, zero_term), e), 0.25f);
  const float out1 = r4k_swf_mul(r4k_swf_div(r4k_swf_mul(arg1, 2.0f), e), 0.5f);
  const float out2 = r4k_swf_mul(r4k_swf_div(r4k_swf_add(arg1, -zero_term), e), 0.5f);
  const float out3 = r4k_swf_mul(r4k_swf_div(r4k_swf_mul(r4k_swf_add(arg1, -b), 2.0f), e), -0.5f);
  const float out4 = -r4k_swf_div(r4k_swf_add(arg1, r4k_swf_add(b, -d)), e);
  const int32_t words[5] = {
      r4k_swf_q23(r4k_swf_mul(2.0f, out0)), r4k_swf_q23(out1), r4k_swf_q23(out2), r4k_swf_q23(out4),
      r4k_swf_q23(r4k_swf_mul(2.0f, out3)),
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0x69, words, 5);
}

/* 0x3ebd2: the four pre-filter biquads. It calls the firmware's biquad
 * designer (0x12b40) with x1 = x3 = x4 = 1, x2 = w = 3500 / rate, x5 = 0 and
 * gain 1, which reduces to a = 1/tan(pi*w), out = (1, 1, 1 - a) / (1 + a). */
static void dvr2_emit_prefilters(dvr2_host *h) {
  const float hz = r4k_rate_is_double((unsigned)h->rate_code * 100u)
                       ? r4k_swf_mul(r4k_swf_div((float)h->rate_code, 2.0f), 100.0f)
                       : r4k_swf_mul((float)h->rate_code, 100.0f);
  const float corner = r4k_swf_div(3500.0f, hz);
  const float scaled = r4k_swf_mul(0x1.921fb6p+1f, corner); /* pi * 3500 / rate */
  const float tangent = dvr2_h8_tangent(scaled);
  const float a = r4k_swf_div(1.0f, tangent);
  const float b = r4k_swf_mul(1.0f, a);
  const float c = r4k_swf_add(1.0f, b);
  const float d = r4k_swf_mul(0.0f, a);
  const int32_t words[3] = {
      r4k_swf_q23(r4k_swf_div(r4k_swf_add(1.0f, d), c)),
      r4k_swf_q23(r4k_swf_div(r4k_swf_add(1.0f, -d), c)),
      r4k_swf_q23(r4k_swf_div(r4k_swf_add(1.0f, -b), c)),
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0x104, words, 3);
  dvr2_put_block(h, DVR2_Y_SPACE, 0x11a, words, 3);
  dvr2_put_block(h, DVR2_Y_SPACE, 0x130, words, 3);
  dvr2_put_block(h, DVR2_Y_SPACE, 0x146, words, 3);
}

/* 0x40c80: early reflection tap delays, X:0x74..0x8d. */
static void dvr2_emit_tap_delays(dvr2_host *h) {
  /* The block order in ROM 0xcc42a, not the source order. */
  static const struct {
    unsigned index;
    int adjust; /* 0: samples, 1: samples + 0x4000, 2: -samples */
  } order[17] = {
      {5, 0}, {10, 1}, {10, 2}, {15, 1}, {15, 2}, {11, 0}, {6, 0}, {1, 0}, {12, 0},
      {7, 0}, {2, 0},  {13, 0}, {8, 0},  {3, 0},  {14, 0}, {9, 0}, {4, 0},
  };
  int32_t values[26];
  for (unsigned i = 0; i < 17; ++i) {
    const int32_t samples = dvr2_scaled_samples(h, k_tap_delay_ms[order[i].index]);
    values[i] = order[i].adjust == 1 ? samples + 0x4000 : order[i].adjust == 2 ? -samples : samples;
  }
  for (unsigned i = 0; i < 9; ++i) {
    values[17 + i] = values[8 + i];
  }
  dvr2_put_block(h, DVR2_X_SPACE, 0x74, values, 17);
  dvr2_put_block(h, DVR2_X_SPACE, 0x85, values + 17, 9);
  dvr2_put(h, DVR2_Y_SPACE, 0x8a, (uint32_t)dvr2_scaled_samples(h, k_tap_delay_ms[0]));
}

/* 0x40a48: reflection lengths and the shared allpass coefficient. */
static void dvr2_emit_reflection_lengths(dvr2_host *h) {
  const int32_t lengths[4] = {
      0x500,
      dvr2_scaled_samples(h, k_reflection_ms[0]),
      dvr2_scaled_samples(h, k_reflection_ms[1]),
      dvr2_scaled_samples(h, k_reflection_ms[2]),
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0x86, lengths, 4);
  const int32_t pair[2] = {
      r4k_swf_q23(k_reflection_gain),
      r4k_swf_q23(r4k_swf_mul(k_reflection_gain, k_reflection_gain)),
  };
  const int32_t six[6] = {pair[0], pair[1], pair[0], pair[1], pair[0], pair[1]};
  dvr2_put_block(h, DVR2_Y_SPACE, 0x8c, six, 6);
}

/* 0x40bc2: diffusion line lengths. */
static void dvr2_emit_diffusion_lengths(dvr2_host *h) {
  const int32_t words[3] = {
      dvr2_scaled_samples(h, k_diffusion_ms[0]),
      dvr2_scaled_samples(h, k_diffusion_ms[1]),
      dvr2_scaled_samples(h, k_diffusion_ms[2]),
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0xe3, words, 3);
}

static void dvr2_emit_predelay(dvr2_host *h) {
  const uint16_t *word = h->params->word;
  const int milliseconds = word[0] == 0 ? 20 * r4k_clamp_raw(word[10], 0, 3) : (int16_t)word[14];
  int32_t length = (int32_t)r4k_swf_add(
      r4k_swf_mul((float)milliseconds, r4k_swf_div(h->rate_tenth, 10.0f)), 0.5f);
  if (h->dual) {
    length += DUAL_RATE_EXTRA;
  }
  if (length > DELAY_LIMIT) {
    length = DELAY_LIMIT;
  }
  if (h->delay_slot != 0 && length == 0) {
    return;
  }
  if (h->delay_slot == 0) {
    dvr2_put(h, DVR2_Y_SPACE, 0xed, 0);
    dvr2_put(h, DVR2_Y_SPACE, 0xec, (uint32_t)length);
    dvr2_put(h, DVR2_Y_SPACE, 0xef, 0x800000);
    h->delay_slot = 1;
  } else {
    dvr2_put(h, DVR2_Y_SPACE, 0xef, 0);
    dvr2_put(h, DVR2_Y_SPACE, 0xea, (uint32_t)length);
    dvr2_put(h, DVR2_Y_SPACE, 0xed, 0x800000);
    h->delay_slot = 0;
  }
  dvr2_put(h, DVR2_X_SPACE, 0x0d, 0x1a1000);
}

/* 0x3fe54: the output network's holding words and taps. The six X:0x600 words
 * are the host's zero initialisation of the tank's 48-bit accumulators (the
 * engine fills them afterwards). */
static void dvr2_emit_output_rate(dvr2_host *h) {
  dvr2_put(h, DVR2_X_SPACE, 0xd7, (uint32_t)h->system_rate);
  dvr2_put(h, DVR2_X_SPACE, 0xd9, (uint32_t)h->system_rate);
  for (uint32_t i = 0; i < 6; ++i) {
    dvr2_put(h, DVR2_X_SPACE, 0x600 + i, 0);
  }
  const float hz = r4k_swf_mul(h->rate_tenth, 100.0f);
  /* Y:0x14f: the output level, proportional to preset word 15. */
  const float size = r4k_swf_div((float)(int16_t)h->params->word[15], 100.0f);
  const float span = r4k_swf_div(r4k_swf_mul(hz, size), 1000.0f);
  const float scaled = r4k_swf_mul(span, r4k_swf_mul(0x1.266666p+1f, 0.5f));
  const float gain = r4k_swf_mul(r4k_swf_mul(scaled, 32768.0f), 2.0f);
  dvr2_put(h, DVR2_Y_SPACE, 0x14f, (uint32_t)(int32_t)gain);
  /* Y:0x14c: 1.332 * 0.5, a constant. */
  dvr2_put(h, DVR2_Y_SPACE, 0x14c, (uint32_t)r4k_swf_q23(r4k_swf_mul(0x1.54fdf4p+0f, 0.5f)));
  /* Y:0x150: 10 / rate. */
  dvr2_put(h, DVR2_Y_SPACE, 0x150, (uint32_t)r4k_swf_q23(r4k_swf_div(10.0f, hz)));
  /* Y:0x149..0x14b: 4 * t / rate for the three output taps. */
  static const float tap_fractions[3] = {0x1.164474p-1f, 0x1.1717e0p-1f, 0x1.7392e2p-1f};
  int32_t taps[3];
  for (unsigned i = 0; i < 3; ++i) {
    taps[i] = r4k_swf_q23(r4k_swf_mul(r4k_swf_div(tap_fractions[i], hz), 4.0f));
  }
  dvr2_put_block(h, DVR2_Y_SPACE, 0x149, taps, 3);
  /* Y:0xc5..0xca: the fixed output holding words. */
  static const int32_t holding[6] = {0x7fffff, 0, 0, 0x7fffff, 0, 0x7fffff};
  dvr2_put_block(h, DVR2_Y_SPACE, 0xc5, holding, 6);
}

/* 0x410c8: reflection signs and weights, from ROM 0xcc8fa. */
static void dvr2_emit_reflection_signs(dvr2_host *h) {
  int32_t words[12];
  for (unsigned i = 0; i < 12; ++i) {
    words[i] = r4k_swf_q23(k_reflection_signs[i]);
  }
  dvr2_put_block(h, DVR2_Y_SPACE, 0xcb, words, 12);
  for (unsigned i = 0; i < 12; ++i) {
    words[i] = r4k_swf_q23(k_reflection_signs[12 + i]);
  }
  dvr2_put_block(h, DVR2_Y_SPACE, 0xd7, words, 12);
}

/* 0x40fc2: the fixed feedback matrix pattern at Y:0xb0. */
static void dvr2_emit_feedback_pattern(dvr2_host *h) {
  static const int32_t pattern[21] = {
      -0x200000, 0x200000, 0x200000,  0x200000, -0x200000, 0x200000,  0x200000,
      -0x200000, 0x200000, -0x200000, 0x200000, 0x200000,  -0x200000, 0x200000,
      0x200000,  0x200000, -0x200000, 0x200000, 0x200000,  -0x200000, 0x200000,
  };
  dvr2_put_block(h, DVR2_Y_SPACE, 0xb0, pattern, 21);
}

/* 0x40182: the hold word at Y:0x12. */
static void dvr2_emit_hold_word(dvr2_host *h) { dvr2_put(h, DVR2_Y_SPACE, 0x12, 0x7fffff); }

/* 0x40310: the constant graph words. Every word is a literal in the firmware
 * and identical for every preset and rate. */
static void dvr2_emit_constant_graph(dvr2_host *h) {
  static const struct {
    int space;
    uint32_t address;
    uint32_t word;
  } words[] = {
      {DVR2_Y_SPACE, 0x41, 0x2eb},     {DVR2_X_SPACE, 0x5d, 0x180000},
      {DVR2_X_SPACE, 0x6e, 0x190000},  {DVR2_Y_SPACE, 0x42, 0xd3},
      {DVR2_Y_SPACE, 0x6e, 1},         {DVR2_X_SPACE, 0x0a, 1},
      {DVR2_Y_SPACE, 0x14d, 0x400000}, {DVR2_Y_SPACE, 0x14e, 0x7fffff},
      {DVR2_X_SPACE, 0xd6, 1},         {DVR2_Y_SPACE, 0x151, 0x7fffff},
      {DVR2_X_SPACE, 0x0c, 1},         {DVR2_X_SPACE, 0x09, 0},
      {DVR2_Y_SPACE, 0xf1, 0x400000},  {DVR2_Y_SPACE, 0x107, 0x400000},
      {DVR2_Y_SPACE, 0x11d, 0x400000}, {DVR2_Y_SPACE, 0x133, 0x400000},
      {DVR2_Y_SPACE, 0x43, 0xa},       {DVR2_Y_SPACE, 0x44, 0x57},
      {DVR2_Y_SPACE, 0x45, 0x5e},      {DVR2_Y_SPACE, 0x46, 9},
      {DVR2_Y_SPACE, 0x47, 0xd2},      {DVR2_Y_SPACE, 0x48, 0xf1},
      {DVR2_Y_SPACE, 0x49, 0x9a},      {DVR2_Y_SPACE, 0x4a, 0x401},
      {DVR2_Y_SPACE, 0x4b, 0xd2},      {DVR2_Y_SPACE, 0x4c, 0x41},
      {DVR2_Y_SPACE, 0x6f, 0xe6},      {DVR2_Y_SPACE, 0x70, 0xe8},
      {DVR2_Y_SPACE, 0x71, 0x190000},  {DVR2_Y_SPACE, 0x72, 0x83},
      {DVR2_Y_SPACE, 0x73, 0x8b},      {DVR2_Y_SPACE, 0x74, 0x194000},
      {DVR2_Y_SPACE, 0x75, 0x74},      {DVR2_Y_SPACE, 0x76, 0x8e},
      {DVR2_Y_SPACE, 0x77, 0xda},      {DVR2_Y_SPACE, 0x78, 0xeb},
      {DVR2_Y_SPACE, 0x79, 0x1a0000},  {DVR2_Y_SPACE, 0x7a, 0xe3},
      {DVR2_Y_SPACE, 0x7b, 0xa},       {DVR2_Y_SPACE, 0x7c, 0xd6},
      {DVR2_Y_SPACE, 0x7d, 0x14c},     {DVR2_Y_SPACE, 0x7e, 0x600},
      {DVR2_Y_SPACE, 0x7f, 0x149},     {DVR2_Y_SPACE, 0x80, 0x7c},
      {DVR2_Y_SPACE, 0x81, 0x85},      {DVR2_Y_SPACE, 0x82, 0xca},
      {DVR2_X_SPACE, 0x400, 0x800000}, {DVR2_X_SPACE, 0x401, 0x800000},
      {DVR2_X_SPACE, 0x402, 0},        {DVR2_X_SPACE, 0x403, 0},
      {DVR2_X_SPACE, 0x404, 0},
  };
  for (size_t i = 0; i < sizeof(words) / sizeof(*words); ++i) {
    dvr2_put(h, words[i].space, words[i].address, words[i].word);
  }
}

static void dvr2_emit_mixer(dvr2_host *h) {
  const int wet_level = (int16_t)h->params->word[5];
  const int dry_level = (int16_t)h->params->word[3];
  const int32_t wet = r4k_swf_q23(-r4k_swf_pow_db(r4k_swf_mixer_db(wet_level)));
  const int32_t dry =
      h->params->dry_enabled ? r4k_swf_q23(-r4k_swf_pow_db(r4k_swf_mixer_db(dry_level))) : 0;
  const int32_t levels[] = {0x800000, 0x800000, wet, dry, wet, dry};
  dvr2_put_block(h, DVR2_Y_SPACE, 0x430, levels, 6);
}

/* 0x41198: the late reflection weights. Preset word 33 selects between the two
 * fixed matrices; every factory preset splits on it. */
static void dvr2_emit_late_weights(dvr2_host *h) {
  static const int32_t plain[4] = {0x000000, 0x400000, 0x000000, 0x7fffff};
  static const int32_t shaped[4] = {0x2aaaaa, 0x6aaaaa, 0xd55556, 0x600000};
  dvr2_bank_filters((unsigned)h->rate_code * 100u, h->params->word, h->emit, h->context);
  const bool transformer = h->params->word[0] != 0 && h->params->word[33] != 0;
  dvr2_put_block(h, DVR2_Y_SPACE, 0x652, transformer ? shaped : plain, 4);
}

/* The load routine 0x3d534 copies the payload into the state block and runs
 * these in order; 0x3ed74 runs the second half of them again from inside. */
static void dvr2_run_preset(dvr2_host *h) {
  dvr2_emit_hold_coefficients(h);   /* 0x3df16 */
  dvr2_emit_constant_graph(h);      /* 0x40310 */
  dvr2_emit_rate_block(h);          /* 0x409a8 */
  dvr2_emit_predelay(h);            /* 0x3e04e, first slot */
  dvr2_emit_tank_words(h);          /* 0x3ed96 */
  dvr2_emit_diffusion_mode(h);      /* 0x3ef08 */
  dvr2_emit_prefilters(h);          /* 0x3ebd2 */
  dvr2_emit_hi_cut(h);              /* 0x3f286 */
  dvr2_emit_reflection_signs(h);    /* 0x410c8 */
  dvr2_emit_reflection_lengths(h);  /* 0x40a48 */
  dvr2_emit_diffusion_lengths(h);   /* 0x40bc2 */
  dvr2_emit_tap_delays(h);          /* 0x40c80 */
  dvr2_emit_early_reflections(h);   /* 0x3e2f0 */
  dvr2_emit_tank_taps(h);           /* 0x3e978 */
  dvr2_emit_output_rate(h);         /* 0x3fe54 */
  dvr2_emit_mixer(h);               /* 0x23dcc */
  dvr2_emit_late_weights(h);        /* 0x41198 */
  dvr2_emit_hold_word(h);           /* 0x40182 */
  dvr2_emit_feedback_pattern(h);    /* 0x40fc2 */
  dvr2_emit_predelay(h);            /* 0x3e04e, second slot */
}

void r4k_dvr2_params_decode(r4k_dvr2_params *params,
                            const uint8_t payload[R4K_DVR2_PAYLOAD_BYTES]) {
  for (unsigned i = 0; i < R4K_DVR2_PARAM_WORDS; ++i) {
    params->word[i] = (uint16_t)((uint16_t)payload[2 * i] << 8 | payload[2 * i + 1]);
  }
  params->low_resolution = params->word[16] != 0;
  params->dry_enabled = false;
}

int r4k_dvr2_params_configure(const r4k_dvr2_params *params, unsigned hz,
                              const r4k_dvr2_tables *tables, r4k_dvr2_emit emit, void *context) {
  if (params == NULL || emit == NULL) {
    return R4K_DVR2_INVALID_ARGUMENT;
  }
  r4k_dvr2_params legacy;
  if (params->word[0] == 0) {
    legacy = *params;
    legacy.word[15] = 100;
    legacy.word[16] = legacy.word[17] = 1;
    legacy.low_resolution = true;
    params = &legacy;
  }
  dvr2_host h = {
      .params = params,
      .tables = tables,
      .emit = emit,
      .context = context,
      .status = R4K_DVR2_OK,
      .delay_slot = 0,
  };
  dvr2_set_rate(&h, hz);
  if (h.status != R4K_DVR2_OK) {
    return h.status;
  }
  dvr2_emit_impulse_tables(&h); /* 0x3d894 */
  dvr2_emit_ramp_table(&h);     /* 0x43094 */
  dvr2_run_preset(&h);          /* 0x3d534 */
  /* 0x3d534 itself ends with the mute word and the two trailing constants. */
  dvr2_put(&h, DVR2_Y_SPACE, 0x7, 0);
  dvr2_put(&h, DVR2_P_SPACE, 0x2e0, 0);
  return h.status;
}

/* --- tank filter banks ---------------------------------------------------- */

enum {
  BANK_X_SPACE = 0,
};

/* 0x3d80adfd: 2*pi/100, the constant the loader divides by the rate code. */
static const float bank_k_two_pi_per_hundred = 0x1.015bfap-4f;

/* The designers scale the three numerator coefficients by ROM 0xcc3ec and
 * 0xcc3f0 and both feedback coefficients by 0xcc3ec alone. */
static const float bank_k_feedforward_scale = 0.5f;
static const float bank_k_feedforward_lsb = 0.125f;

/* H8 ROM 0xcc3a8: the ripple row the shelf design reads with the shape byte. */
static const float bank_k_ripple[] = {
    0.1f, 0.12f, 0.16f, 0.2f, 0.25f, 0.32f, 0.4f, 0.5f, 0.63f,  0.8f,
    1.0f, 1.25f, 1.6f,  2.0f, 2.5f,  3.2f,  4.0f, 0.5f, 0.125f,
};

/* The parameter block 0x41198 builds for every designer call. */
typedef struct {
  uint8_t index;   /* +0: ROM 0x3d23c frequency index */
  uint8_t shape;   /* +1: bank_k_ripple row, or the Q switch of 0x4240a/0x429e6 */
  int16_t gain;    /* +2: shelf depth in tenths of a dB */
  bool enabled;    /* +4: the loader's flag, which it also pushes as an argument */
  float rate;      /* +6: 2*pi/fs */
} bank_params;

/* ROM 0x848e. */
static float dvr2_bank_h8_int_to_float(int32_t value) { return (float)value; }

/* `and.w #0x7fff,e6` clears the sign bit. */
static float dvr2_bank_h8_abs(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  bits &= 0x7fffffffu;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

/* `mov.w e6,e6; beq .+4; xor.w #0x8000,e6`: negate unless the exponent word is
 * zero, which is how the compiler spells a sign flip on a float. */
static float dvr2_bank_h8_negate_if_set(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  if ((bits & 0xffff0000u) != 0) {
    bits ^= 0x80000000u;
  }
  memcpy(&value, &bits, sizeof(value));
  return value;
}

/* ROM 0x84f8: orders two binary32 values, by magnitude when both are negative.
 * Returns the sign of a - b. */
static int dvr2_bank_h8_compare(float a, float b) {
  uint32_t left, right;
  memcpy(&left, &a, sizeof(left));
  memcpy(&right, &b, sizeof(right));
  if ((int32_t)left < 0 && (int32_t)right < 0) {
    left &= 0x7fffffffu;
    right &= 0x7fffffffu;
  }
  return left < right ? -1 : left > right ? 1 : 0;
}

/* ROM 0x513a0, entered through 0x4ff6e: atan of the magnitude on one quarter
 * turn, then the sign of the argument. libm differs in the last step. */
static float dvr2_bank_h8_atangent(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  const float magnitude = dvr2_bank_h8_abs(value);
  float result;
  if (magnitude == 1.0f) {
    result = 0x1.921fb6p-1f;
  } else {
    const bool above = magnitude > 1.0f;
    const float reduced =
        above ? r4k_swf_div(r4k_swf_add(magnitude, -1.0f), r4k_swf_add(magnitude, 1.0f))
              : magnitude;
    const float base = above ? 0x1.921fb6p-1f : 0.0f;
    const float square = r4k_swf_mul(reduced, reduced);
    float numerator = r4k_swf_add(r4k_swf_mul(square, -0x1.57fe48p-7f), 0x1.4c891p-2f);
    numerator = r4k_swf_add(r4k_swf_mul(numerator, square), 0x1.7f803p+1f);
    numerator = r4k_swf_add(r4k_swf_mul(numerator, square), 0x1.d1fb6ap+1f);
    float denominator = r4k_swf_add(square, 0x1.0d69d4p+2f);
    denominator = r4k_swf_add(r4k_swf_mul(denominator, square), 0x1.d1fb6cp+1f);
    result = r4k_swf_add(base, r4k_swf_mul(reduced, r4k_swf_div(numerator, denominator)));
  }
  return (int32_t)bits < 0 ? dvr2_bank_h8_negate_if_set(result) : result;
}

/* ROM 0x4ffa8: sinh, 0.5*(e^x - e^-x) with the firmware's rails. */
static float dvr2_bank_h8_hyperbolic_sine(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  const bool negative = (int32_t)bits < 0;
  const uint32_t magnitude = bits & 0x7fffffffu;
  float result = dvr2_bank_h8_abs(value);
  if ((int32_t)magnitude > (int32_t)0x43317218) {
    result = 0x1.fffffep+127f;
  } else if ((int32_t)magnitude >= (int32_t)0x3380346c &&
             (int32_t)magnitude < (int32_t)0x40ff5c29) {
    const float exponential = r4k_swf_mul(r4k_swf_exp(dvr2_bank_h8_abs(value)), 0.5f);
    result = r4k_swf_add(exponential, dvr2_bank_h8_negate_if_set(r4k_swf_div(0.25f, exponential)));
  }
  return negative ? dvr2_bank_h8_negate_if_set(result) : result;
}

/* ROM 0x3d23c, 0x1284a and 0x12882: the index byte selects a frequency from a
 * log scale, 10^(1 + (index + 24)/80). The exp at 0x12882 is not the one at
 * 0x4fcc8, so the value differs from pow(10, x) in the last bit. */
static float dvr2_bank_h8_frequency(uint8_t index) {
  const float decades = r4k_swf_add(
      r4k_swf_mul(dvr2_bank_h8_int_to_float((int32_t)index + 0x18), 0x1.99999ap-7f), 1.0f);
  return r4k_swf_exp_12882(r4k_swf_mul(decades, 0x1.26bb1cp+1f));
}

/* The shelf depth every designer starts from: the gain in tenths over ten, or
 * 0.1 when the loader disabled the bank or left the gain at zero. */
static float dvr2_bank_depth(const bank_params *p, bool *collapsed) {
  const float depth = r4k_swf_div(dvr2_bank_h8_int_to_float(p->gain), 10.0f);
  *collapsed = depth == 0.0f || !p->enabled;
  return *collapsed ? 0.1f : depth;
}

/* The band frequency the designers normalise: ROM 0x3d23c's hertz over fs. */
static float dvr2_bank_frequency(const bank_params *p) {
  return r4k_swf_div(r4k_swf_mul(dvr2_bank_h8_frequency(p->index), p->rate), 0x1.921fb6p+2f);
}

/* The Q switch of ROM 0x4240a and 0x429e6: the shape byte selects one of four
 * factors and anything past the third falls back to the first. */
static float dvr2_bank_q(uint8_t shape) {
  static const float factor[4] = {0x1.547ae2p+0f, 1.0f, 0x1.69fbe8p-1f, 0.5f};
  return shape < 4 ? factor[shape] : factor[0];
}

/* The same switch leaves three steps per shape index for the bandwidth term. */
static int32_t dvr2_bank_steps(uint8_t shape) { return shape < 4 ? 3 * ((int32_t)shape + 1) : 3; }

/* 0x419a6: the shelf section behind X:0x625, X:0x62a and X:0x62f. */
static void dvr2_bank_design_shelf(const bank_params *p, float out[5]) {
  float x22, x26, x2a, x2e, x32, x36, x3a, x3e, x42, x46, x4a, x4e, x52, x56, x5a, x5e, x62, x66,
      x6a, x6e, x72, x76, x7a, x86, x8a, x8e, x92, x96, x9a, x9e, xa2, xa6, xaa, xae, xb2, xb6;
  float e5, e6;
  bool collapsed;

  /* 0x419c6..0x41a22: the depth, its fallback and the normalised frequency. */
  const float depth = dvr2_bank_depth(p, &collapsed);
  const float frequency = dvr2_bank_frequency(p);
  /* 0x41a92..0x41aa6: the ripple row. */
  x76 = bank_k_ripple[p->shape];
  /* 0x41ada..0x41af8: the shelf gain. */
  xae = r4k_swf_pow(10.0f, r4k_swf_div(depth, 20.0f));
  /* 0x41afe..0x41b0e */
  x9a = r4k_swf_mul(frequency, 0x1.921fb6p+2f);
  /* 0x41b14..0x41b54: the bandwidth, 4*pi*frequency*sinh(ln2*ripple/2). */
  e6 = r4k_swf_log(2.0f);
  e6 = r4k_swf_mul(e6, x76);
  e6 = r4k_swf_div(e6, 2.0f);
  e6 = dvr2_bank_h8_hyperbolic_sine(e6);
  e5 = e6;
  e6 = r4k_swf_mul(x9a, 2.0f);
  x9e = r4k_swf_mul(e6, e5);
  /* 0x41b5a..0x41bb0: the gain, its root and the two differences. */
  e6 = 1.0f;
  xb2 = e6;
  e6 = r4k_swf_mul(e6, xae);
  x8a = r4k_swf_sqrt(e6);
  x96 = r4k_swf_mul(xae, xae);
  x7a = r4k_swf_mul(x8a, x8a);
  x8e = dvr2_bank_h8_abs(r4k_swf_sub(x96, x7a));
  xaa = r4k_swf_mul(xb2, xb2);
  x6e = dvr2_bank_h8_abs(r4k_swf_sub(x96, xaa));
  xa2 = dvr2_bank_h8_abs(r4k_swf_sub(x7a, xaa));
  /* 0x41bfa..0x41c1e: the pole term. */
  e6 = r4k_swf_mul(x9a, x9a);
  x86 = r4k_swf_add(e6, -0x1.3bd3ccp+3f);
  xb6 = r4k_swf_mul(x86, x86);
  /* 0x41c24..0x41ce6: the two branch terms and their root. */
  e6 = r4k_swf_mul(x96, xa2);
  e6 = r4k_swf_mul(r4k_swf_mul(e6, 0x1.921fb6p+1f), 0x1.921fb6p+1f);
  e6 = r4k_swf_mul(r4k_swf_mul(e6, x9e), x9e);
  x62 = r4k_swf_add(r4k_swf_div(e6, x8e), r4k_swf_mul(xaa, xb6));
  e6 = r4k_swf_mul(xa2, 0x1.921fb6p+1f);
  e6 = r4k_swf_mul(r4k_swf_mul(e6, 0x1.921fb6p+1f), x9e);
  e6 = r4k_swf_mul(e6, x9e);
  x66 = r4k_swf_add(r4k_swf_div(e6, x8e), xb6);
  xa6 = r4k_swf_sqrt(r4k_swf_div(x62, x66));

  /* 0x41cec..0x41ee0: above half the sample rate the band is redesigned at
   * 0.499 of full scale and every intermediate is rebuilt from that. */
  uint32_t frequency_bits;
  memcpy(&frequency_bits, &frequency, sizeof(frequency_bits));
  if ((int32_t)frequency_bits >= (int32_t)0x3f000000) {
    x9a = r4k_swf_mul(0x1.fef9dcp-2f, 0x1.921fb6p+2f);
    e5 = r4k_swf_log10(xa6);
    e6 = r4k_swf_mul(r4k_swf_mul(x76, 20.0f), e5);
    x76 = r4k_swf_div(e6, depth);
    xae = xa6;
    x8a = r4k_swf_sqrt(r4k_swf_mul(1.0f, xae));
    x96 = r4k_swf_mul(xae, xae);
    x86 = r4k_swf_mul(x8a, x8a);
    x8e = dvr2_bank_h8_abs(r4k_swf_sub(x96, x86));
    xaa = r4k_swf_mul(xb2, xb2);
    x6e = dvr2_bank_h8_abs(r4k_swf_sub(x96, xaa));
    xa2 = dvr2_bank_h8_abs(r4k_swf_sub(x86, xaa));
    x7a = r4k_swf_add(r4k_swf_mul(x9a, x9a), -0x1.3bd3ccp+3f);
    xb6 = r4k_swf_mul(x7a, x7a);
    e6 = r4k_swf_mul(x96, xa2);
    e6 = r4k_swf_mul(r4k_swf_mul(e6, 0x1.921fb6p+1f), 0x1.921fb6p+1f);
    e6 = r4k_swf_mul(r4k_swf_mul(e6, x9e), x9e);
    x62 = r4k_swf_add(r4k_swf_div(e6, x8e), r4k_swf_mul(xaa, xb6));
    e6 = r4k_swf_mul(xa2, 0x1.921fb6p+1f);
    e6 = r4k_swf_mul(r4k_swf_mul(e6, 0x1.921fb6p+1f), x9e);
    e6 = r4k_swf_mul(e6, x9e);
    x66 = r4k_swf_add(r4k_swf_div(e6, x8e), xb6);
    xa6 = r4k_swf_sqrt(r4k_swf_div(x62, x66));
  }

  /* 0x41ee6..0x41f8e: the differences the tangent terms need. */
  xaa = r4k_swf_mul(xae, xae);
  x7a = r4k_swf_mul(1.0f, xa6);
  x22 = dvr2_bank_h8_abs(r4k_swf_sub(xaa, x7a));
  x96 = r4k_swf_mul(xa6, xa6);
  x5e = dvr2_bank_h8_abs(r4k_swf_sub(xaa, x96));
  x86 = r4k_swf_mul(x8a, x8a);
  x26 = dvr2_bank_h8_abs(r4k_swf_sub(x86, x7a));
  x72 = dvr2_bank_h8_abs(r4k_swf_sub(x86, x96));
  /* 0x41f94..0x41fde: the damping term, 2^(-ripple/2) * 2*pi*frequency. */
  xb6 = r4k_swf_tan(r4k_swf_div(x9a, 2.0f));
  e5 = r4k_swf_div(dvr2_bank_h8_negate_if_set(x76), 2.0f);
  x46 = r4k_swf_mul(r4k_swf_pow(2.0f, e5), x9a);
  /* 0x41fe4..0x4205a */
  e6 = r4k_swf_mul(xa2, x5e);
  e5 = r4k_swf_mul(x72, x6e);
  e6 = r4k_swf_sqrt(r4k_swf_div(e6, e5));
  e6 = r4k_swf_mul(r4k_swf_mul(e6, xb6), xb6);
  e5 = r4k_swf_tan(r4k_swf_div(x46, 2.0f));
  x2a = r4k_swf_mul(dvr2_bank_h8_atangent(r4k_swf_div(e6, e5)), 2.0f);
  x2e = r4k_swf_sub(x2a, x46);
  /* 0x42070..0x420e8 */
  e6 = r4k_swf_sqrt(r4k_swf_div(x5e, x6e));
  x92 = r4k_swf_mul(r4k_swf_mul(e6, xb6), xb6);
  e6 = r4k_swf_add(r4k_swf_mul(r4k_swf_sqrt(r4k_swf_div(xa2, x72)), x92), 1.0f);
  x4a = r4k_swf_mul(e6, r4k_swf_tan(r4k_swf_div(x2e, 2.0f)));
  /* 0x420ee..0x42168 */
  e6 = dvr2_bank_h8_negate_if_set(r4k_swf_sqrt(r4k_swf_mul(xa2, x72)));
  e5 = r4k_swf_add(e6, x26);
  x6a = r4k_swf_mul(x92, 2.0f);
  e6 = dvr2_bank_h8_negate_if_set(r4k_swf_mul(e5, x6a));
  x56 = r4k_swf_add(e6, r4k_swf_mul(r4k_swf_mul(x4a, x4a), x72));
  /* 0x4216e..0x421a0 */
  e6 = dvr2_bank_h8_negate_if_set(r4k_swf_sqrt(r4k_swf_mul(x6e, x5e)));
  x5a = r4k_swf_mul(r4k_swf_add(e6, x22), x6a);
  /* 0x421a6..0x42206 */
  x4e = r4k_swf_sqrt(r4k_swf_div(r4k_swf_add(x56, x5a), x8e));
  e6 = r4k_swf_add(r4k_swf_mul(x86, x5a), r4k_swf_mul(xaa, x56));
  x52 = r4k_swf_sqrt(r4k_swf_div(e6, x8e));
  /* 0x4220c..0x42286 */
  xb6 = r4k_swf_div(1.0f, r4k_swf_add(r4k_swf_add(x92, 1.0f), x4e));
  x3e = r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(1.0f, x92), -2.0f), xb6);
  x42 = r4k_swf_mul(r4k_swf_sub(r4k_swf_add(x92, 1.0f), x4e), xb6);
  if (collapsed) {
    /* 0x42292..0x422b6 */
    x32 = 1.0f;
    x36 = x3e;
    x3a = x42;
  } else {
    /* 0x422ba..0x42344 */
    const float slope = r4k_swf_add(r4k_swf_mul(xb2, x92), xa6);
    x6a = r4k_swf_add(slope, x52);
    x32 = r4k_swf_mul(x6a, xb6);
    e6 = r4k_swf_add(dvr2_bank_h8_negate_if_set(r4k_swf_mul(xb2, x92)), xa6);
    x36 = r4k_swf_mul(r4k_swf_mul(e6, -2.0f), xb6);
    x3a = r4k_swf_mul(r4k_swf_sub(slope, x52), xb6);
  }
  /* 0x4234a..0x423ee */
  out[0] = r4k_swf_mul(r4k_swf_mul(x32, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[1] = r4k_swf_mul(r4k_swf_mul(x36, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[2] = r4k_swf_mul(r4k_swf_mul(x3a, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[3] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x42), bank_k_feedforward_scale);
  out[4] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x3e), bank_k_feedforward_scale);
}

/* 0x4240a: the section behind X:0x620. */
static void dvr2_bank_design_section(const bank_params *p, float out[5]) {
  float x26, x2a, x2e, x32, x36, x3a, x3e, x42, x46, x4a, x4e, x52, x5a, x5e, x62, x66, x6a, x6e,
      x72, x76, x7a;
  bool collapsed;

  /* 0x42428..0x4242e: the half the comparison below works against. */
  x76 = 0.5f;
  const float depth = dvr2_bank_depth(p, &collapsed);
  x5e = dvr2_bank_frequency(p);
  /* 0x42490..0x42554: the Q switch. */
  x62 = dvr2_bank_q(p->shape);
  const int32_t steps = dvr2_bank_steps(p->shape);
  /* 0x42556..0x425b8: the bandwidth in octaves and the folded frequency. */
  x5a = r4k_swf_div(dvr2_bank_h8_abs(depth), r4k_swf_mul(dvr2_bank_h8_int_to_float(steps), 2.0f));
  x26 = r4k_swf_mul(r4k_swf_pow(2.0f, x5a), x5e);
  x7a = r4k_swf_div(x5e, r4k_swf_pow(2.0f, x5a));
  {
    uint32_t bits;
    memcpy(&bits, &x7a, sizeof(bits));
    if ((int32_t)bits >= (int32_t)0x3f000000) {
      x7a = 0x1.fef9dcp-2f;
    }
  }
  x66 = 1.0f;
  if (dvr2_bank_h8_compare(x26, x76) > 0) {
    /* 0x425ea..0x426e4: wider than half an octave, so the frequency is folded
     * back and the gain becomes a difference of octaves. */
    x5e = r4k_swf_sqrt(r4k_swf_mul(x76, x7a));
    if (dvr2_bank_h8_compare(x7a, x76) > 0) {
      x7a = x76;
    }
    const float e6 = r4k_swf_log(r4k_swf_div(x76, x7a));
    float e5 = dvr2_bank_h8_int_to_float(steps);
    uint32_t depth_bits;
    memcpy(&depth_bits, &depth, sizeof(depth_bits));
    if ((int32_t)depth_bits <= 0) {
      e5 = dvr2_bank_h8_negate_if_set(e5);
    }
    const float x56 = r4k_swf_div(r4k_swf_mul(e6, e5), r4k_swf_log(2.0f));
    x66 = r4k_swf_pow(10.0f, r4k_swf_div(r4k_swf_sub(depth, x56), 20.0f));
  }
  /* 0x426f2..0x42764 */
  x6a = r4k_swf_pow(10.0f, r4k_swf_div(depth, 20.0f));
  x32 = r4k_swf_sqrt(x6a);
  x2a = r4k_swf_div(1.0f, x32);
  x4a = r4k_swf_sqrt(x2a);
  x2e = r4k_swf_mul(r4k_swf_mul(r4k_swf_add(r4k_swf_div(1.0f, x4a), x4a), 0.5f), x62);
  /* 0x4276a..0x4283a */
  x4e = r4k_swf_div(1.0f, r4k_swf_mul(r4k_swf_tan(r4k_swf_mul(x5e, 0x1.921fb6p+1f)), x4a));
  x52 = r4k_swf_mul(r4k_swf_mul(x4e, 2.0f), x2e);
  x72 = r4k_swf_mul(x4e, x4e);
  x6e = r4k_swf_div(1.0f, r4k_swf_add(r4k_swf_add(x72, 1.0f), x52));
  x42 = r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(x72, 1.0f), -2.0f), x6e);
  x46 = r4k_swf_mul(r4k_swf_sub(r4k_swf_add(x72, 1.0f), x52), x6e);
  if (collapsed) {
    /* 0x42846..0x4286a */
    x36 = 1.0f;
    x3a = x42;
    x3e = x46;
  } else {
    /* 0x4286e..0x4291c */
    x5a = r4k_swf_mul(x52, x32);
    x36 = r4k_swf_mul(r4k_swf_mul(r4k_swf_add(r4k_swf_add(x5a, x72), x6a), x66), x6e);
    x3a = r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(x72, x6a), -2.0f), x66), x6e);
    x3e = r4k_swf_mul(
        r4k_swf_mul(r4k_swf_add(r4k_swf_add(dvr2_bank_h8_negate_if_set(x5a), x72), x6a), x66), x6e);
  }
  /* 0x42922..0x429c6 */
  out[0] = r4k_swf_mul(r4k_swf_mul(x36, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[1] = r4k_swf_mul(r4k_swf_mul(x3a, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[2] = r4k_swf_mul(r4k_swf_mul(x3e, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[3] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x46), bank_k_feedforward_scale);
  out[4] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x42), bank_k_feedforward_scale);
}

/* 0x429e6: the section behind X:0x634. */
static void dvr2_bank_design_fixed(const bank_params *p, float out[5]) {
  float x26, x2e, x36, x3a, x3e, x42, x46, x4a, x4e, x52, x56, x5a, x5e, x62, x66, x6a, x6e, x72,
      x76;
  bool collapsed;

  /* 0x42a04..0x42a0a: the half the comparison below works against. */
  x72 = 0.5f;
  float depth = dvr2_bank_depth(p, &collapsed);
  x5e = dvr2_bank_frequency(p);
  /* 0x42a6c..0x42b30: the Q switch. */
  x62 = dvr2_bank_q(p->shape);
  const int32_t steps = dvr2_bank_steps(p->shape);
  /* 0x42b32..0x42bf8: the bandwidth in octaves and the folded frequency. */
  x6a = r4k_swf_div(dvr2_bank_h8_abs(depth), r4k_swf_mul(dvr2_bank_h8_int_to_float(steps), 2.0f));
  x26 = r4k_swf_mul(r4k_swf_pow(2.0f, x6a), x5e);
  x76 = r4k_swf_div(x5e, r4k_swf_pow(2.0f, x6a));
  {
    uint32_t bits;
    memcpy(&bits, &x76, sizeof(bits));
    if ((int32_t)bits >= (int32_t)0x3f000000) {
      x76 = 0x1.fef9dcp-2f;
    }
  }
  if (dvr2_bank_h8_compare(x26, x72) > 0) {
    /* 0x42bc6..0x42c7e: the folded frequency replaces the band frequency and,
     * unlike 0x4240a, the rewritten depth replaces the shelf depth. */
    x5e = r4k_swf_sqrt(r4k_swf_mul(x72, x76));
    if (dvr2_bank_h8_compare(x76, x72) > 0) {
      x76 = x72;
    }
    const float e6 = r4k_swf_log(r4k_swf_div(x72, x76));
    float e5 = dvr2_bank_h8_int_to_float(steps);
    uint32_t depth_bits;
    memcpy(&depth_bits, &depth, sizeof(depth_bits));
    if ((int32_t)depth_bits <= 0) {
      e5 = dvr2_bank_h8_negate_if_set(e5);
    }
    depth = r4k_swf_div(r4k_swf_mul(e6, e5), r4k_swf_log(2.0f));
  }
  /* 0x42c82..0x42db4 */
  x36 = r4k_swf_pow(10.0f, r4k_swf_div(depth, 20.0f));
  x3a = r4k_swf_sqrt(x36);
  x52 = r4k_swf_sqrt(x3a);
  x2e = r4k_swf_mul(r4k_swf_mul(r4k_swf_add(r4k_swf_div(1.0f, x52), x52), 0.5f), x62);
  x56 = r4k_swf_div(1.0f, r4k_swf_mul(r4k_swf_tan(r4k_swf_mul(x5e, 0x1.921fb6p+1f)), x52));
  x5a = r4k_swf_mul(r4k_swf_mul(x56, 2.0f), x2e);
  x66 = r4k_swf_mul(x56, x56);
  x6e = r4k_swf_div(1.0f, r4k_swf_add(r4k_swf_add(x66, 1.0f), x5a));
  x4a = r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(x66, 1.0f), -2.0f), x6e);
  x4e = r4k_swf_mul(r4k_swf_sub(r4k_swf_add(x66, 1.0f), x5a), x6e);
  if (collapsed) {
    /* 0x42dca..0x42dee */
    x3e = 1.0f;
    x42 = x4a;
    x46 = x4e;
  } else {
    /* 0x42df2..0x42e94 */
    const float x32 = r4k_swf_mul(x5a, x3a);
    x6a = r4k_swf_mul(x36, x66);
    x3e = r4k_swf_mul(r4k_swf_add(r4k_swf_add(x32, x6a), 1.0f), x6e);
    x42 = r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(x6a, 1.0f), -2.0f), x6e);
    x46 = r4k_swf_mul(r4k_swf_add(r4k_swf_sub(x6a, x32), 1.0f), x6e);
  }
  /* 0x42e9a..0x42f3e */
  out[0] = r4k_swf_mul(r4k_swf_mul(x3e, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[1] = r4k_swf_mul(r4k_swf_mul(x42, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[2] = r4k_swf_mul(r4k_swf_mul(x46, bank_k_feedforward_scale), bank_k_feedforward_lsb);
  out[3] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x4e), bank_k_feedforward_scale);
  out[4] = r4k_swf_mul(dvr2_bank_h8_negate_if_set(x4a), bank_k_feedforward_scale);
}

static void dvr2_bank_filters(unsigned hz, const uint16_t word[R4K_DVR2_PARAM_WORDS],
                              r4k_dvr2_emit emit, void *context) {
  /* 0x4120c..0x4124a: 2*pi over the rate code, or over half of it above
   * 48 kHz, which is the argument every designer receives. */
  const unsigned rate_code = hz / 100u;
  const unsigned divisor = r4k_rate_is_double(hz) ? rate_code / 2u : rate_code;
  bank_params params = {
      .index = 0x20,
      .shape = 0x10,
      .gain = 0,
      .enabled = true,
      .rate = 0.0f,
  };
  params.rate = r4k_swf_div(bank_k_two_pi_per_hundred, dvr2_bank_h8_int_to_float((int32_t)divisor));

  /* 0x4126a and 0x4154a: the two preset words that pick the variant. The
   * designers also receive the same flag through their enable field. */
  const bool low_band = word[33] != 0 && word[0] != 0;
  const bool high_band = word[34] != 0 || word[0] == 0;

  /* The banks in the order the loader writes them: 0x625, 0x62a, 0x62f, 0x620,
   * 0x634. */
  static const struct {
    uint32_t address;
    uint8_t bank; /* 0 shelf, 1 section, 2 fixed */
    uint8_t index;
    uint8_t shape;
    int16_t gain;
    uint8_t variant; /* 0 always on, 1 word 33, 2 word 34 */
  } banks[5] = {
      {0x625, 0, 0x20, 0x10, 100, 1},  {0x62a, 0, 0x20, 0x10, -100, 1},
      {0x62f, 0, 0x4e, 0x0a, -10, 2},  {0x620, 1, 0x1e, 0x02, -10, 2},
      {0x634, 2, 0xd8, 0x02, -100, 0},
  };
  for (size_t i = 0; i < sizeof(banks) / sizeof(*banks); ++i) {
    const bool on = banks[i].variant == 0 ? true : banks[i].variant == 1 ? low_band : high_band;
    /* 0x412be, 0x416c0: the disabled loader clears the gain and leaves the
     * index and shape at the previous bank's values, which the firmware's own
     * frame still holds. */
    params.index = banks[i].variant != 0 && !on ? 0x20 : banks[i].index;
    params.shape = banks[i].variant != 0 && !on ? 0x10 : banks[i].shape;
    params.gain = on ? banks[i].gain : 0;
    params.enabled = on;
    float coefficients[5];
    if (banks[i].bank == 0) {
      dvr2_bank_design_shelf(&params, coefficients);
    } else if (banks[i].bank == 1) {
      dvr2_bank_design_section(&params, coefficients);
    } else {
      dvr2_bank_design_fixed(&params, coefficients);
    }
    for (unsigned k = 0; k < 5; ++k) {
      emit(context, BANK_X_SPACE, banks[i].address + k, (uint32_t)r4k_swf_q23(coefficients[k]));
    }
  }
}

/* --- host setup ----------------------------------------------------------- */

/* The H8 clamps every preset word to the table at 0xcc160 when a parameter is
 * set; these are the DVR-2 words that table bounds. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_DVR2_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* The translation writes firmware addresses; the config keeps the named
 * coefficient runs instead. Words outside the runs are program patches, the
 * room response, the modulation ramp and the loader's zeroed state words, which
 * state_init owns. */
static void dvr2_config_emit(void *context, int space, uint32_t address, uint32_t word) {
  r4k_dvr2_config *config = context;
  for (unsigned i = 0; i < R4K_DVR2_COEF_SPANS; ++i) {
    const r4k_dvr2_coef_span *span = &r4k_dvr2_coef_spans[i];
    if ((int)span->y != space) {
      continue;
    }
    const uint32_t offset = address - span->address;
    if (offset < span->words) {
      config->coef[span->index + offset] = r4k_s24(word);
      return;
    }
  }
}

static uint16_t dvr2_nearest_step(int raw, const int steps[], uint16_t count) {
  const int value = r4k_clamp_raw(raw, steps[0], steps[count - 1]);
  uint16_t index = 0;
  while (index + 1 < count && value - steps[index] > steps[index + 1] - value) {
    ++index;
  }
  return index;
}

static void dvr2_legacy_knobs(r4k_dvr2_params *params, const r4k_dvr2_setup_raw *raw) {
  static const int lo_decay[4] = {5, 10, 15, 20};
  static const int pre_delay[4] = {0, 20, 40, 60};
  params->word[7] = dvr2_nearest_step(raw->decay, r4k_tables_dvr2_legacy_decay, 16);
  params->word[8] = dvr2_nearest_step(raw->lo_decay, lo_decay, 4);
  params->word[9] = dvr2_nearest_step(raw->hi_decay, r4k_tables_dvr2_legacy_hi_decay, 4);
  params->word[10] = dvr2_nearest_step(raw->pre_delay, pre_delay, 4);
}

int r4k_dvr2_setup_config(const r4k_context *context, const r4k_dvr2_setup_raw *raw,
                          r4k_dvr2_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  r4k_dvr2_params params = {.dry_enabled = raw->dry_enabled};
  params.word[0] = (uint16_t)!raw->legacy_mode;
  params.word[3] = (uint16_t)(int16_t)r4k_clamp_raw(raw->dry_level, dry_level_MIN, dry_level_MAX);
  params.word[5] = (uint16_t)(int16_t)r4k_clamp_raw(raw->wet_level, wet_level_MIN, wet_level_MAX);
  if (raw->legacy_mode) {
    dvr2_legacy_knobs(&params, raw);
  } else {
    params.word[11] = (uint16_t)r4k_clamp_raw(raw->decay, decay_MIN, decay_MAX);
    params.word[12] = (uint16_t)r4k_clamp_raw(raw->lo_decay, lo_decay_MIN, lo_decay_MAX);
    params.word[13] = (uint16_t)r4k_clamp_raw(raw->hi_decay, hi_decay_MIN, hi_decay_MAX);
    params.word[14] = (uint16_t)r4k_clamp_raw(raw->pre_delay, pre_delay_MIN, pre_delay_MAX);
  }
  params.word[15] = (uint16_t)r4k_clamp_raw(raw->mod_depth, mod_depth_MIN, mod_depth_MAX);
  params.word[16] = (uint16_t)r4k_clamp_raw(raw->lo_res, lo_res_MIN, lo_res_MAX);
  params.word[31] = (uint16_t)r4k_clamp_raw(raw->hi_cut, hi_cut_MIN, hi_cut_MAX);
  params.word[32] = (uint16_t)r4k_clamp_raw(raw->q_scale, q_scale_MIN, q_scale_MAX);
  params.word[33] = (uint16_t)r4k_clamp_raw(raw->input_trans, input_trans_MIN, input_trans_MAX);
  params.word[34] = (uint16_t)r4k_clamp_raw(raw->trim_lo, trim_lo_MIN, trim_lo_MAX);
  params.low_resolution = params.word[16] != 0;
  memset(config, 0, sizeof(*config));
  config->sample_rate = rate;
  config->legacy_mode = raw->legacy_mode;
  if (r4k_dvr2_params_configure(&params, rate, NULL, dvr2_config_emit, config) != R4K_DVR2_OK) {
    return -1;
  }
  return 0;
}
