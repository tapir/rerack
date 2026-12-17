/* Parameter setup for VSS3, algorithm 4: the H8's preset load at 0x3197E and
 * the routines it runs, on the firmware's software float.
 *
 * The load copies the preset record's 0x68-byte value block into parameter RAM,
 * then runs one setup chain for every preset: 0x32024/0x3752E stage the early
 * reflection geometry, 0x3432C the decay matrix, 0x32B08/0x330CC the voice
 * program and its coefficients, 0x341B6 the delays, 0x354A8 the width and
 * damping filters, 0x33A9C the pan taps, 0x3690A the modulation sends,
 * 0x35F0E the post filters, 0x352EA the level rows, 0x359B0 the tap schedule
 * and 0x3197E's tail the dispersion filters. Each design reads the
 * value block's signed 16-bit fields at the offsets the firmware uses; this
 * module packs the knobs back into those fields and runs the same math at the
 * context's rate.
 *
 * The five-word filter designs end with a write to X:0x5B, the DSP's staging
 * register: the value block's last write stays staged for the first tank run,
 * which copies X:0x5C..0x60 to the destination and clears the register.
 */
#include "r4k_vss3_setup.h"

#include <float.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_swf.h"
#include "r4k_tables.h"
#include "r4k_vss3_internal.h"

_Static_assert(sizeof(float) == 4 && FLT_RADIX == 2 && FLT_MANT_DIG == 24,
               "VSS3 parameter math requires binary32 float");

static int vss3_to_int(float value) { return (int)value; }

static float vss3_to_float(int value) { return (float)value; }

/* The tan routine at H8 0x50188. It uses the 4/pi range reduction and a
 * rational polynomial on the reduced fraction.
 * shortcut: only the |x| < 8.3 branch is ported; VSS3 widths stay below it. */
static float vss3_h8_tan(float value) {
  int negative = value < 0.0f;
  const float magnitude = negative ? -value : value;
  const float scaled = r4k_swf_mul(magnitude, 0x1.45f306p+0f);
  const int quadrant = vss3_to_int(scaled) & 3;
  float fraction = r4k_swf_sub(scaled, (float)vss3_to_int(scaled));
  int reciprocal = 0;
  if (quadrant == 1) {
    fraction = r4k_swf_sub(1.0f, fraction);
    reciprocal = 1;
  } else if (quadrant == 2) {
    negative = !negative;
    reciprocal = 1;
  } else if (quadrant == 3) {
    fraction = r4k_swf_sub(1.0f, fraction);
    negative = !negative;
    reciprocal = 1;
  }
  const float square = r4k_swf_mul(fraction, fraction);
  const float numerator =
      r4k_swf_add(r4k_swf_mul(r4k_swf_add(square, -0x1.1da87ap+6f), square), 0x1.0dbc2ap+8f);
  const float denominator = r4k_swf_add(r4k_swf_mul(square, -0x1.90eca8p+3f), 0x1.a7b2e0p+7f);
  float result = r4k_swf_mul(fraction, r4k_swf_div(denominator, numerator));
  if (reciprocal != 0) {
    result = r4k_swf_div(1.0f, result);
  }
  return negative ? -result : result;
}

/* The sqrt routine at H8 0x50062: frexp, a linear seed, one Newton step and
 * the final 0.25*y + x/y average. */
static float vss3_h8_sqrt(float value) {
  if (!(value > 0.0f)) {
    return value == 0.0f ? 0.0f : 3.402823466e38f;
  }
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  int exponent = (int)((bits >> 23) & 0xffu) - 126;
  const uint32_t mantissa_bits = (bits & 0x807fffffu) | 0x3f000000u;
  float mantissa;
  memcpy(&mantissa, &mantissa_bits, sizeof(mantissa));
  float root = r4k_swf_mul(r4k_swf_add(mantissa, 0x1.84078ap-1f), 0x1.24a234p-1f);
  root = r4k_swf_add(root, r4k_swf_div(mantissa, root));
  if ((exponent & 1) != 0) {
    root = r4k_swf_mul(root, 0x1.6a09e6p+0f);
    --exponent;
  }
  const int scale = exponent / 2;
  uint32_t root_bits;
  memcpy(&root_bits, &root, sizeof(root_bits));
  if (scale >= 0) {
    root_bits += (uint32_t)scale << 23;
  } else {
    root_bits -= (uint32_t)-scale << 23;
  }
  memcpy(&root, &root_bits, sizeof(root));
  return r4k_swf_add(r4k_swf_div(value, root), r4k_swf_mul(root, 0.25f));
}

/* The sin routine at H8 0x4ff98/0x514c2. The quadrant reduction uses the
 * 2/pi scale and a pi/2 polynomial.
 * shortcut: only the normal-range branch is ported; VSS3 pan taps stay
 * within +/-150 degrees. */
static float vss3_h8_sin(float value) {
  int quadrant = value < 0.0f ? 2 : 0;
  const float magnitude = value < 0.0f ? -value : value;
  const float scaled = r4k_swf_mul(magnitude, 0x1.45f306p-1f);
  const int integer = vss3_to_int(scaled);
  float fraction = r4k_swf_sub(scaled, (float)integer);
  quadrant = (integer + quadrant) & 3;
  if ((quadrant & 1) != 0) {
    fraction = r4k_swf_sub(1.0f, fraction);
  }
  if (quadrant > 1) {
    fraction = -fraction;
  }
  const float square = r4k_swf_mul(fraction, fraction);
  float result = r4k_swf_add(r4k_swf_mul(square, 0x1.3daff6p-13f), -0x1.324ccap-8f);
  result = r4k_swf_add(r4k_swf_mul(result, square), 0x1.4668b0p-4f);
  result = r4k_swf_add(r4k_swf_mul(result, square), -0x1.4abbc2p-1f);
  result = r4k_swf_add(r4k_swf_mul(result, square), 0x1.921fb6p+0f);
  return r4k_swf_mul(result, fraction);
}

/* 10^x through the generic H8 powf at 0x51144. The VSS3 host reaches it from
 * 0x12e10; the exponent reduction uses the 0.625 mantissa split. */
static float vss3_h8_pow10_51144(float exponent) {
  const float mantissa = 0.625f;
  const float ln2 = 0x1.62e43p-1f;
  const float scaled = r4k_swf_mul(exponent, 4.0f);
  const float floored = (float)(int)scaled - ((float)(int)scaled > scaled);
  const int integer = vss3_to_int(floored);
  const float fraction = r4k_swf_sub(scaled, floored);
  const float logarithm = r4k_swf_log(mantissa);
  const float power = r4k_swf_exp(r4k_swf_add(
      r4k_swf_mul(r4k_swf_sub(exponent, (float)integer), logarithm), r4k_swf_mul(fraction, ln2)));
  float base = 1.0f;
  float square = mantissa;
  unsigned remaining = integer < 0 ? 0u - (unsigned)integer : (unsigned)integer;
  while (remaining != 0) {
    if ((remaining & 1) != 0) {
      base = r4k_swf_mul(base, square);
    }
    remaining >>= 1;
    if (remaining != 0) {
      square = r4k_swf_mul(square, square);
    }
  }
  if (integer < 0) {
    base = r4k_swf_div(1.0f, base);
  }
  uint32_t bits;
  memcpy(&bits, &base, sizeof(bits));
  bits += (uint32_t)integer << 23;
  memcpy(&base, &bits, sizeof(base));
  return r4k_swf_mul(power, base);
}

static float vss3_h8_pow10_exp(float exponent) {
  return r4k_swf_exp_12882(r4k_swf_mul(exponent, 0x1.26bb1cp+1f));
}

static int16_t vss3_param(const r4k_vss3_params *params, unsigned offset) {
  return params->word[offset / 2];
}

static uint8_t vss3_param_byte(const r4k_vss3_params *params, unsigned offset) {
  return (uint8_t)(params->word[offset / 2] & 0xff);
}

static unsigned vss3_geometry_row(const r4k_vss3_params *params) {
  const int index = 4 * vss3_param(params, 0x42) + vss3_param(params, 0x64);
  if (index < -64 || index >= 256) {
    return 0;
  }
  return r4k_tables_vss3_geom_lookup[index + 64];
}

static unsigned vss3_voice_index(const r4k_vss3_params *params) {
  const unsigned first = vss3_param_byte(params, 0x3f);
  const unsigned second = vss3_param_byte(params, 0x49);
  unsigned index = r4k_tables_vss3_voice_lookup[3 * first + second];
  if (first > 0x28) {
    if (index > 85) {
      index = 0;
    } else {
      index = r4k_tables_vss3_voice_second[3 * index + vss3_param_byte(params, 0x63)];
    }
  }
  if (index >= R4K_TABLES_VSS3_VOICES) {
    return R4K_TABLES_VSS3_VOICES - 1;
  }
  return index;
}

static unsigned vss3_curve_index(const r4k_vss3_params *params) {
  const unsigned first = vss3_param_byte(params, 0x3f);
  const unsigned second = vss3_param_byte(params, 0x49);
  unsigned index = r4k_tables_vss3_voice_lookup[3 * first + second] & 0xff;
  if (first > 0x28) {
    if (index > 85) {
      index = 0;
    } else {
      index = r4k_tables_vss3_voice_second[3 * index + vss3_param_byte(params, 0x63)] & 0xff;
    }
  }
  return index < R4K_TABLES_VSS3_CURVES ? index : R4K_TABLES_VSS3_CURVES - 1;
}

static void vss3_emit_words(r4k_vss3_emit emit, void *context, const r4k_tables_vss3_word *words,
                            size_t count) {
  for (size_t i = 0; i < count; ++i) {
    emit(context, words[i].space, words[i].address, words[i].word);
  }
}

static void vss3_emit_word(r4k_vss3_emit emit, void *context, int space, uint32_t address,
                           int32_t word) {
  emit(context, space, address, (uint32_t)word & 0xffffffu);
}

/* 0x32024 and 0x3752e. The geometry row is 21 rows of delay vectors; the two
 * rate families have their own table. Every call writes the same 82 words. */
static void vss3_emit_geometry(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                               bool class_44) {
  const uint16_t *row = class_44 ? r4k_tables_vss3_geom44[vss3_geometry_row(params)]
                                 : r4k_tables_vss3_geom48[vss3_geometry_row(params)];
  const uint16_t *a = row + 0;
  const uint16_t *b = row + 7;
  const uint16_t *c = row + 14;
  const uint16_t *d = row + 17;
  const uint16_t *e = row + 24;
  const uint16_t *f = row + 31;
  const uint16_t *g = row + 34;
  const uint16_t *h = row + 41;
  const uint16_t *k = row + 48;
  const uint16_t *i = row + 51;
  const uint16_t *j = row + 58;
  const uint16_t *l = row + 65;
  for (unsigned step = 0; step < 7; ++step) {
    vss3_emit_word(emit, context, 1, 0x1d2 + 6 * step, g[step]);
    vss3_emit_word(emit, context, 1, 0x1d3 + 6 * step, g[step] + 1);
    vss3_emit_word(emit, context, 1, 0x1d4 + 6 * step, h[step]);
    vss3_emit_word(emit, context, 1, 0x1d5 + 6 * step, i[step]);
    vss3_emit_word(emit, context, 1, 0x1d6 + 6 * step, i[step] + 1);
    vss3_emit_word(emit, context, 1, 0x1d7 + 6 * step, j[step]);
  }
  for (unsigned step = 0; step < 3; ++step) {
    vss3_emit_word(emit, context, 1, 0x1fc + 2 * step, k[step]);
    vss3_emit_word(emit, context, 1, 0x1fd + 2 * step, l[step]);
  }
  for (unsigned step = 0; step < 7; ++step) {
    vss3_emit_word(emit, context, 1, 0x203 + 4 * step, a[step]);
    vss3_emit_word(emit, context, 1, 0x202 + 4 * step, b[step]);
    vss3_emit_word(emit, context, 1, 0x205 + 4 * step, d[step]);
    vss3_emit_word(emit, context, 1, 0x204 + 4 * step, e[step]);
  }
  for (unsigned step = 0; step < 3; ++step) {
    vss3_emit_word(emit, context, 1, 0x21e + 2 * step, c[step]);
    vss3_emit_word(emit, context, 1, 0x21f + 2 * step, f[step]);
  }
}

static int vss3_map3776a(int value) {
  if (value <= 10) {
    return 10;
  }
  if (value <= 100) {
    return value;
  }
  return 10 * value - 900;
}

static float vss3_matrix_scale(const r4k_vss3_params *params) {
  return r4k_swf_div(vss3_to_float(vss3_map3776a(vss3_param(params, 0x08))), 10.0f);
}

/* 0x3432c. The host calls this three times; the setup flag only changes a word
 * that the rate-family blocks never read, so the final state is one pass. */
static void vss3_emit_matrix(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                             bool class_44, float rate) {
  const unsigned row = vss3_geometry_row(params);
  const int32_t *extra =
      class_44 ? r4k_tables_vss3_matrix_extra44[row] : r4k_tables_vss3_matrix_extra48[row];
  float first = vss3_to_float(vss3_param(params, 0x14));
  float second = vss3_to_float(vss3_param(params, 0x16));
  float third = vss3_to_float(vss3_param(params, 0x18));
  float fourth = vss3_to_float(vss3_param(params, 0x1a));
  if (first < 10.0f) {
    first = 10.0f;
  }
  if (second < 10.0f) {
    second = 10.0f;
  }
  if (third < 10.0f) {
    third = 10.0f;
  }
  if (fourth < 10.0f) {
    fourth = 10.0f;
  }
  float decay = fourth > 81.0f
                    ? r4k_swf_sub(r4k_swf_mul(fourth, 1.8969999551773071f), 95.0f)
                    : r4k_swf_add(r4k_swf_mul(fourth, 0.74099999666213989f), 1.7999999523162842f);
  const int offset = -vss3_param(params, 0x12);
  if (offset > 0) {
    decay = r4k_swf_add(decay, r4k_swf_mul(r4k_swf_div(vss3_to_float(offset), 50.0f), decay));
  } else {
    decay = r4k_swf_add(decay, r4k_swf_div(r4k_swf_mul(r4k_swf_mul(decay, -4.0f),
                                                       r4k_swf_div(vss3_to_float(-offset), 50.0f)),
                                           5.0f));
  }
  if (decay > 250.0f) {
    decay = 250.0f;
  }
  if (decay < 10.0f) {
    decay = 10.0f;
  }
  const float scale = vss3_matrix_scale(params);
  const float inverse_rate = r4k_swf_div(1000.0f, rate);
  const float gain0 = r4k_swf_div(r4k_swf_mul(inverse_rate, -3.0f), r4k_swf_mul(scale, first));
  const float gain1 = r4k_swf_div(r4k_swf_mul(inverse_rate, -3.0f), r4k_swf_mul(scale, second));
  const float gain2 = r4k_swf_div(r4k_swf_mul(inverse_rate, -3.0f), r4k_swf_mul(scale, third));
  const float gain3 = r4k_swf_div(r4k_swf_mul(inverse_rate, -3.0f), r4k_swf_mul(scale, fourth));
  const float gain4 = r4k_swf_div(r4k_swf_mul(inverse_rate, -3.0f), r4k_swf_mul(scale, decay));
  float exponent96 =
      r4k_swf_mul(vss3_h8_pow10_51144(r4k_swf_add(
                      r4k_swf_mul(vss3_to_float(vss3_param(params, 0x1c) + 24), 0.0125f), 1.0f)),
                  -6.2831854820251465f);
  float exponent92 =
      r4k_swf_mul(vss3_h8_pow10_51144(r4k_swf_add(
                      r4k_swf_mul(vss3_to_float(vss3_param(params, 0x1e) + 24), 0.0125f), 1.0f)),
                  -6.2831854820251465f);
  float exponent8e =
      r4k_swf_mul(vss3_h8_pow10_51144(r4k_swf_add(
                      r4k_swf_mul(vss3_to_float(vss3_param(params, 0x20) + 24), 0.0125f), 1.0f)),
                  -6.2831854820251465f);
  exponent96 = r4k_swf_div(exponent96, rate);
  exponent92 = r4k_swf_div(exponent92, rate);
  exponent8e = r4k_swf_div(exponent8e, rate);
  const float exp96 = r4k_swf_exp_12882(exponent96);
  const float exp92 = r4k_swf_exp_12882(exponent92);
  const float exp8e = r4k_swf_exp_12882(exponent8e);
  for (unsigned step = 0; step < 14; ++step) {
    const float delay = vss3_to_float(extra[step]);
    const float p0 = vss3_h8_pow10_exp(r4k_swf_mul(gain0, delay));
    const float p1 = vss3_h8_pow10_exp(r4k_swf_mul(gain1, delay));
    const float p2 = vss3_h8_pow10_exp(r4k_swf_mul(gain2, delay));
    const float p3 = vss3_h8_pow10_exp(r4k_swf_mul(gain4, delay));
    const float p4 = vss3_h8_pow10_exp(r4k_swf_mul(gain3, delay));
    const float ratio = decay > 0.0f ? r4k_swf_div(p3, p4) : 0.0f;
    const float high = r4k_swf_mul(r4k_swf_div(r4k_swf_add(1.0f, ratio), 2.0f), p4);
    const float low = r4k_swf_mul(r4k_swf_div(r4k_swf_sub(1.0f, ratio), 2.0f), p4);
    const float mid = r4k_swf_mul(r4k_swf_sub(1.0f, exp8e), r4k_swf_sub(p2, p4));
    vss3_emit_word(emit, context, 1, 0x4e + 15 * step, r4k_swf_q23(high));
    vss3_emit_word(emit, context, 1, 0x4f + 15 * step, r4k_swf_q23(exp8e));
    vss3_emit_word(emit, context, 1, 0x50 + 15 * step, r4k_swf_q23(mid));
    vss3_emit_word(emit, context, 1, 0x51 + 15 * step, r4k_swf_q23(low));
    vss3_emit_word(emit, context, 1, 0x52 + 15 * step, r4k_swf_q23(exp92));
    vss3_emit_word(emit, context, 1, 0x53 + 15 * step, r4k_swf_q23(r4k_swf_sub(1.0f, exp92)));
    vss3_emit_word(emit, context, 1, 0x54 + 15 * step, r4k_swf_q23(r4k_swf_sub(p1, p2)));
    vss3_emit_word(emit, context, 1, 0x55 + 15 * step, r4k_swf_q23(exp96));
    vss3_emit_word(emit, context, 1, 0x56 + 15 * step, r4k_swf_q23(r4k_swf_sub(1.0f, exp96)));
    vss3_emit_word(emit, context, 1, 0x57 + 15 * step, r4k_swf_q23(r4k_swf_sub(p0, p1)));
  }
}

r4k_vss3_reflection_plan r4k_vss3_plan(const r4k_vss3_params *params) {
  const unsigned voice = vss3_voice_index(params);
  return (r4k_vss3_reflection_plan){r4k_tables_vss3_program_swap[voice],
                                    r4k_tables_vss3_program_clr[voice],
                                    r4k_tables_vss3_program_clrb[voice]};
}

/* 0x32b08/0x330cc. The host assembles a 105 word DSP program and a 56 word
 * coefficient vector per voice, then copies the program to two P slots. */
static void vss3_emit_program(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                              bool class_44) {
  const unsigned voice = vss3_voice_index(params);
  const unsigned curve = vss3_curve_index(params);
  const r4k_vss3_reflection_plan plan = r4k_vss3_plan(params);
  uint32_t program[105];
  unsigned count = 0;
  for (unsigned step = 0; step < 49; ++step) {
    const unsigned n = step % 3;
    const bool swapped = (plan.use_x >> step) & 1u;
    program[count++] = swapped ? (0xf088d2u | (n << 8)) : (0xd09cd2u | (n << 13));
    program[count++] = 0x78dd00u | (n << 16);
    if ((plan.save >> step) & 1u) {
      program[count++] = ((plan.save_b >> step) & 1u) ? 0x575b1bu : 0x565b13u;
    }
  }
  for (unsigned step = 0; step < count; ++step) {
    vss3_emit_word(emit, context, 2, 0x491 + step, (int32_t)program[step]);
    vss3_emit_word(emit, context, 2, 0x667 + step, (int32_t)program[step]);
  }
  vss3_emit_word(emit, context, 2, 0x480, 0);
  vss3_emit_word(emit, context, 1, 0x138, 0x491);
  const float factor = class_44 ? 1.0f : 0x1.16a3b4p+0f;
  const uint16_t *coefficients = r4k_tables_vss3_voice_coeff[voice];
  int32_t buffer[56];
  for (unsigned step = 0; step < 3; ++step) {
    buffer[step] =
        vss3_to_int(r4k_swf_add(r4k_swf_mul(vss3_to_float(coefficients[step]), factor), 0.5f));
  }
  for (unsigned step = 3; step < 56; ++step) {
    buffer[step] = vss3_to_int(r4k_swf_mul(vss3_to_float(coefficients[step]), factor)) -
                   vss3_to_int(r4k_swf_mul(vss3_to_float(coefficients[step - 3]), factor));
  }
  for (unsigned step = 0; step < 56; ++step) {
    vss3_emit_word(emit, context, 1, 0x13c + step, buffer[step]);
  }
  for (unsigned step = 0; step < 56; ++step) {
    vss3_emit_word(emit, context, 0, 0x174 + step, r4k_tables_vss3_curve_coeff[curve][step]);
    vss3_emit_word(emit, context, 1, 0x174 + step, r4k_tables_vss3_curve_coeff[curve][step]);
  }
}

/* 0x341b6. Delay times in samples from two preset fields and the rate family. */
static void vss3_emit_timing(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                             bool class_44, bool double_rate) {
  const float rate = class_44 ? 44.1f : 48.0f;
  float buffer = r4k_swf_mul(vss3_to_float(vss3_param(params, 0x0a)), rate);
  float line = r4k_swf_mul(vss3_to_float(vss3_param(params, 0x40)), rate);
  if (buffer > 9600.0f) {
    buffer = 9600.0f;
  }
  if (line > 9600.0f) {
    line = 9600.0f;
  }
  vss3_emit_word(emit, context, 1, 0x43, vss3_to_int(r4k_swf_add(buffer, 1.0f)));
  vss3_emit_word(emit, context, 1, 0x48, 0);
  vss3_emit_word(emit, context, 1, 0x41, vss3_to_int(r4k_swf_add(line, double_rate ? 5.0f : 9.0f)));
  vss3_emit_word(emit, context, 1, 0x42, 0x2582);
}

/* 0x354a8. Stereo width and one damping pair. The two branches reduce the
 * same tan() coefficient and a one-pole exponent. */
static void vss3_emit_filter(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                             bool class_44) {
  const float rate = class_44 ? 44100.0f : 48000.0f;
  const float width = vss3_h8_pow10_51144(
      r4k_swf_add(r4k_swf_mul(vss3_to_float(vss3_param(params, 0x10) + 24), 0.0125f), 1.0f));
  const float damping = vss3_h8_pow10_51144(
      r4k_swf_add(r4k_swf_mul(vss3_to_float(vss3_param(params, 0x0c) + 24), 0.0125f), 1.0f));
  const float tangent = vss3_h8_tan(r4k_swf_div(r4k_swf_mul(width, 3.1415927410125732f), rate));
  const float scaled = r4k_swf_mul(tangent, rate);
  const float coefficient = r4k_swf_div(r4k_swf_sub(scaled, rate), r4k_swf_add(scaled, rate));
  const float half = r4k_swf_div(r4k_swf_add(coefficient, 1.0f), 2.0f);
  vss3_emit_word(emit, context, 1, 0x122, r4k_swf_q23(half));
  vss3_emit_word(emit, context, 1, 0x123, r4k_swf_q23(coefficient));
  vss3_emit_word(emit, context, 1, 0x124, r4k_swf_q23(half));
  vss3_emit_word(emit, context, 1, 0x125, r4k_swf_q23(coefficient));
  const float filter = r4k_swf_pow_db(r4k_swf_mul(vss3_to_float(vss3_param(params, 0x0e)), 0.5f));
  const float root = vss3_h8_sqrt(filter);
  const float exponent = r4k_swf_exp_12882(
      r4k_swf_div(r4k_swf_mul(damping, -6.2831854820251465f), r4k_swf_mul(root, rate)));
  const float negative = -exponent;
  const float low = r4k_swf_div(
      r4k_swf_add(r4k_swf_add(r4k_swf_mul(r4k_swf_add(filter, 1.0f), negative), filter), -1.0f),
      2.0f);
  const float high = r4k_swf_div(
      r4k_swf_add(r4k_swf_add(r4k_swf_mul(r4k_swf_sub(filter, 1.0f), negative), filter), 1.0f),
      2.0f);
  vss3_emit_word(emit, context, 1, 0x44, r4k_swf_q23(r4k_swf_div(high, 4.0f)));
  vss3_emit_word(emit, context, 1, 0x45, r4k_swf_q23(r4k_swf_div(low, 4.0f)));
  vss3_emit_word(emit, context, 1, 0x46, r4k_swf_q23(exponent));
}

/* 0x1307e. The pan-level field is not a plain dB value; the two tails below
 * -80 dB expand and saturate. */
static float vss3_map_pan_level(int value) {
  if (value <= -100) {
    return -200.0f;
  }
  if (value < -80) {
    return vss3_to_float((value + 80) * 3 - 40);
  }
  if (value < 0) {
    return vss3_to_float(value) / 2.0f;
  }
  return 0.0f;
}

/* 0x33a9c/0x33cc0. Four pan taps per curve. The output order is the local
 * layout of the original routine: tap 1, tap 0, tap 2, tap 3. */
static void vss3_emit_pan(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params) {
  const unsigned curve = vss3_curve_index(params);
  const int16_t *taps = r4k_tables_vss3_pan_taps[curve];
  const int pan = vss3_param(params, 0x3a);
  float left = 0.0f;
  float right = 0.0f;
  if (pan > 0) {
    right = -((pan > 30) ? vss3_to_float(pan - 27) : vss3_to_float(pan) / 10.0f);
  } else if (pan < 0) {
    left = (pan < -30) ? vss3_to_float(pan + 27) : vss3_to_float(pan) / 10.0f;
  }
  const float gain_left = r4k_swf_pow_db(left);
  const float gain_right = r4k_swf_pow_db(right);
  const float level = r4k_swf_pow_db(vss3_map_pan_level(vss3_param(params, 0x36)));
  int32_t output[4][2];
  for (unsigned i = 0; i < 4; ++i) {
    if (taps[i] == 0xb5) {
      output[i][0] = 0;
      output[i][1] = 0;
      continue;
    }
    const float angle =
        r4k_swf_div(r4k_swf_mul(vss3_to_float(taps[i]), 3.1415927410125732f), 180.0f);
    const float sine = r4k_swf_mul(vss3_h8_sin(angle), 2.0f);
    const float side0 =
        r4k_swf_div(r4k_swf_mul(r4k_swf_mul(r4k_swf_add(1.0f, sine), gain_right), level), 8.0f);
    const float side1 =
        r4k_swf_div(r4k_swf_mul(r4k_swf_mul(r4k_swf_sub(1.0f, sine), gain_left), level), 8.0f);
    output[i][0] = r4k_swf_q23(side0);
    output[i][1] = r4k_swf_q23(side1);
  }
  vss3_emit_word(emit, context, 1, 0x1c1, output[1][0]);
  vss3_emit_word(emit, context, 1, 0x1c2, output[1][1]);
  vss3_emit_word(emit, context, 1, 0x1c3, output[0][0]);
  vss3_emit_word(emit, context, 1, 0x1c4, output[0][1]);
  vss3_emit_word(emit, context, 1, 0x1c5, output[2][0]);
  vss3_emit_word(emit, context, 1, 0x1c6, output[2][1]);
  vss3_emit_word(emit, context, 1, 0x1c7, output[3][0]);
  vss3_emit_word(emit, context, 1, 0x1c8, output[3][1]);
}

static int vss3_early_color(const r4k_vss3_params *params) {
  const int color = vss3_param(params, 0x34);
  return color < -40 ? -40 : color > 40 ? 40 : color;
}

/* The shelf level scales the voice's cutoff before the bilinear transform. */
static void vss3_emit_input_eq(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                               bool class_44) {
  const float rate = class_44 ? 44100.0f : 48000.0f;
  const int first = vss3_param(params, 0x3e);
  const int second = vss3_param(params, 0x48);
  const int third = vss3_param(params, 0x62);
  unsigned voice = r4k_tables_vss3_voice_lookup[(3 * first + second) & 0x3ff];
  if (first > 0x28) {
    voice = r4k_tables_vss3_voice_second[(3 * voice + (unsigned)third) & 0x1ff];
  }
  const float frequency = r4k_tables_vss3_input_freq[voice < sizeof(r4k_tables_vss3_input_freq) /
                                                                 sizeof(*r4k_tables_vss3_input_freq)
                                                         ? voice
                                                         : 0];
  const int level = vss3_early_color(params);
  float gain;
  if (level > 12) {
    gain = r4k_swf_add(r4k_swf_pow(2.0f, r4k_swf_div(vss3_to_float(level - 12), 38.0f)), 2.0f);
  } else if (level < -12) {
    gain = r4k_swf_mul(r4k_swf_pow(0.5f, r4k_swf_div(vss3_to_float(-level - 12), 19.0f)), 0.5f);
  } else {
    gain = r4k_swf_pow(2.0f, r4k_swf_div(vss3_to_float(level), 12.0f));
  }
  float shelf = r4k_swf_mul(frequency, gain);
  if (shelf > 22000.0f) {
    shelf = 22000.0f;
  }
  if (shelf < 20.0f) {
    shelf = 20.0f;
  }
  const float tangent = vss3_h8_tan(r4k_swf_div(r4k_swf_mul(shelf, 3.1415927410125732f), rate));
  const float scaled = r4k_swf_mul(tangent, rate);
  const float coefficient = r4k_swf_div(r4k_swf_sub(scaled, rate), r4k_swf_add(scaled, rate));
  vss3_emit_word(emit, context, 1, 0x47,
                 r4k_swf_q23(r4k_swf_div(r4k_swf_add(coefficient, 1.0f), 2.0f)));
  vss3_emit_word(emit, context, 1, 0x49, r4k_swf_q23(coefficient));
}

/* 0x3690a. The LFO phases are fixed at 0 and 90 degrees, so the four
 * modulation words are the two branch gains divided by sqrt(2). The
 * reflection sends use the same gain at -4 dB and -5 dB. */
static void vss3_emit_post_lattice(r4k_vss3_emit emit, void *context,
                                   const r4k_vss3_params *params) {
  const int depth = vss3_param(params, 0x3c);
  float negative = 0.0f;
  float positive = 0.0f;
  if (depth > 0) {
    positive = -((depth > 30) ? vss3_to_float(depth - 27) : vss3_to_float(depth) / 10.0f);
  } else if (depth < 0) {
    negative = (depth < -30) ? vss3_to_float(depth + 27) : vss3_to_float(depth) / 10.0f;
  }
  const float gain = r4k_swf_pow_db(vss3_map_pan_level(vss3_param(params, 0x38)));
  const float root = r4k_swf_div(r4k_swf_pow_db(negative), 0x1.6a09e6p+0f);
  const float other = r4k_swf_div(r4k_swf_pow_db(positive), 0x1.6a09e6p+0f);
  vss3_emit_word(emit, context, 1, 0x126, r4k_swf_q23(other));
  vss3_emit_word(emit, context, 1, 0x127, 0);
  vss3_emit_word(emit, context, 1, 0x128, 0);
  vss3_emit_word(emit, context, 1, 0x129, r4k_swf_q23(root));
  vss3_emit_word(emit, context, 1, 0x1c9, r4k_swf_q23(r4k_swf_mul(r4k_swf_pow_db(-4.0f), gain)));
  vss3_emit_word(emit, context, 1, 0x1ca, r4k_swf_q23(r4k_swf_mul(r4k_swf_pow_db(-5.0f), gain)));
}

/* 0x35f0e. The two post-lattice coefficient pairs come from the 9-float
 * voice row: a one-pole bilinear coefficient at the two shelf frequencies. */
static void vss3_emit_post_filter(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                                  bool class_44) {
  const float rate = class_44 ? 44100.0f : 48000.0f;
  const float *row = r4k_tables_vss3_post_table[vss3_param(params, 0x26) & 63];
  const float first = vss3_h8_tan(r4k_swf_div(r4k_swf_mul(row[5], 3.1415927410125732f), rate));
  const float second = vss3_h8_tan(r4k_swf_div(r4k_swf_mul(row[4], 3.1415927410125732f), rate));
  const float coefficient1 = r4k_swf_div(r4k_swf_sub(r4k_swf_mul(first, rate), rate),
                                         r4k_swf_add(r4k_swf_mul(first, rate), rate));
  const float coefficient2 = r4k_swf_div(r4k_swf_sub(r4k_swf_mul(second, rate), rate),
                                         r4k_swf_add(r4k_swf_mul(second, rate), rate));
  const float a = r4k_swf_div(r4k_swf_add(coefficient1, 1.0f), 2.0f);
  const float b = r4k_swf_div(r4k_swf_sub(1.0f, coefficient2), 2.0f);
  vss3_emit_word(emit, context, 1, 0x12a, r4k_swf_q23(a));
  vss3_emit_word(emit, context, 1, 0x12b, r4k_swf_q23(coefficient1));
  vss3_emit_word(emit, context, 1, 0x12c, r4k_swf_q23(b));
  vss3_emit_word(emit, context, 1, 0x12d, r4k_swf_q23(coefficient2));
  vss3_emit_word(emit, context, 1, 0x130, r4k_swf_q23(a));
  vss3_emit_word(emit, context, 1, 0x131, r4k_swf_q23(coefficient1));
  vss3_emit_word(emit, context, 1, 0x132, r4k_swf_q23(b));
  vss3_emit_word(emit, context, 1, 0x133, r4k_swf_q23(coefficient2));
}

/* 0x35720. Stereo width from the level row and two modulation fields. */
static void vss3_emit_width(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params) {
  const int index = 4 * vss3_param(params, 0x42) + vss3_param(params, 0x64);
  const unsigned row =
      (index >= -64 && index < 1024) ? r4k_tables_vss3_level_lookup[index + 64] : 0;
  const int mapped = vss3_map3776a(vss3_param(params, 0x08));
  float level;
  if (mapped > 600) {
    level = 0.57999998331069946f;
  } else if (mapped > 300) {
    level = r4k_swf_div(
        r4k_swf_add(r4k_swf_div(r4k_swf_mul(vss3_to_float(mapped), 0x1.154fe0p+2f), 100.0f),
                    32.220001220703125f),
        100.0f);
  } else if (mapped > 80) {
    level = r4k_swf_div(
        r4k_swf_add(r4k_swf_div(r4k_swf_mul(vss3_to_float(mapped), 13.199999809265137f), 100.0f),
                    5.5f),
        100.0f);
  } else {
    level = 0.15000000596046448f;
  }
  if (vss3_param(params, 0x42) >= 3) {
    level = mapped < 200 ? 0.4699999988079071f : 0.57999998331069946f;
  }
  const int depth = vss3_param(params, 0x22);
  if (depth > 0) {
    level = r4k_swf_add(level, r4k_swf_mul(level, r4k_swf_div(vss3_to_float(depth), 50.0f)));
  } else {
    level = r4k_swf_add(level, r4k_swf_div(r4k_swf_mul(r4k_swf_mul(level, -2.0f),
                                                       r4k_swf_div(vss3_to_float(-depth), 50.0f)),
                                           3.0f));
  }
  if (level > 0.69999998807907104f) {
    level = 0.69999998807907104f;
  }
  const float *taps = row < 64 ? r4k_tables_vss3_level_taps[row] : r4k_tables_vss3_level_taps[0];
  vss3_emit_word(emit, context, 1, 0x11c, r4k_swf_q23(r4k_swf_mul(level, taps[0])));
  vss3_emit_word(emit, context, 1, 0x11d, r4k_swf_q23(r4k_swf_mul(level, taps[3])));
  vss3_emit_word(emit, context, 1, 0x11e, r4k_swf_q23(r4k_swf_mul(level, taps[1])));
  vss3_emit_word(emit, context, 1, 0x11f, r4k_swf_q23(r4k_swf_mul(level, taps[4])));
  vss3_emit_word(emit, context, 1, 0x120, r4k_swf_q23(r4k_swf_mul(level, taps[2])));
  vss3_emit_word(emit, context, 1, 0x121, r4k_swf_q23(r4k_swf_mul(level, taps[5])));
}

static void vss3_emit_late_schedule(r4k_vss3_emit emit, void *context,
                                    const r4k_vss3_params *params, float rate) {
  static const float times[][6] = {
      {0},
      {0.122676f, 0.418028f, 4.0f, 0.122676f, 0.418028f, 5.5f},
      {0.122676f, 0.5f, 1.0f, 0.122676f, 0.5f, 1.5f},
      {0.122676f, 0.35f, 9.0f, 0.122676f, 0.35f, 11.0f},
      {0.122676f, 0.5f, 4.1f, 0.122676f, 0.5f, 7.1f},
      {0.122676f, 0.5f, 5.0f, 0.122676f, 0.5f, 5.0f},
  };
  const unsigned type = (unsigned)vss3_param(params, 0x26);
  const int level = vss3_param(params, 0x28);
  const float base = -9.0f;
  const float level_db =
      level > 0
          ? r4k_swf_sub(base, r4k_swf_div(r4k_swf_mul(vss3_to_float(level), base), 50.0f))
          : r4k_swf_add(
                base,
                r4k_swf_div(r4k_swf_mul(r4k_swf_add(base, 100.0f), vss3_to_float(level)), 50.0f));
  const bool active = type > 0 && type < sizeof(times) / sizeof(*times);
  const int32_t gain = active ? r4k_swf_q23(r4k_swf_pow_db(level_db)) : 0;
  const float sr_ms = r4k_swf_div(rate, 1000.0f);
  const int width = vss3_param(params, 0x2a);
  const float stretch =
      r4k_swf_add(1.0f, width > 0 ? r4k_swf_div(vss3_to_float(width), 33.33f)
                                  : r4k_swf_div(r4k_swf_mul(vss3_to_float(width), 3.0f), 400.0f));
  const float span = r4k_swf_sub(100.0f, vss3_to_float(vss3_param(params, 0x2c)));
  for (unsigned side = 0; side < 2; ++side) {
    int32_t start = 0, count = 0, step = 0;
    if (active) {
      const float min = times[type][3 * side], max = times[type][3 * side + 1];
      const float delay = r4k_swf_sub(
          max, r4k_swf_div(r4k_swf_mul(span, r4k_swf_div(r4k_swf_sub(max, min), 2.0f)), 50.0f));
      start = vss3_to_int(r4k_swf_mul(sr_ms, min));
      count = vss3_to_int(r4k_swf_mul(sr_ms, r4k_swf_sub(delay, min)));
      step = r4k_swf_q23(
          r4k_swf_div(r4k_swf_div(1024.0f, rate), r4k_swf_mul(times[type][3 * side + 2], stretch)));
    }
    vss3_emit_word(emit, context, 0, 0x6bb + 4 * side, gain);
    vss3_emit_word(emit, context, 1, 0x6b9 + 4 * side, count);
    vss3_emit_word(emit, context, 1, 0x6ba + 4 * side, start);
    vss3_emit_word(emit, context, 1, 0x1983c1 + 32 * side, step);
  }
}

/* 0x359b0. The X schedule is constant. The Y schedule names a reflection
 * slot, a small tap count from the 0x14a-byte geometry row, and the delay
 * address for each of the fourteen taps. */
static void vss3_emit_schedule(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params,
                               bool class_44) {
  for (unsigned step = 0; step < 14; ++step) {
    vss3_emit_word(emit, context, 0, 0x680 + 4 * step, 0);
    vss3_emit_word(emit, context, 0, 0x681 + 4 * step, 0);
    vss3_emit_word(emit, context, 0, 0x682 + 4 * step, 0x1d2 + 3 * (int)step);
    vss3_emit_word(emit, context, 0, 0x683 + 4 * step, 0x7fffff);
  }
  vss3_emit_word(emit, context, 0, 0x6b8, 0);
  vss3_emit_word(emit, context, 0, 0x6b9, 0);
  vss3_emit_word(emit, context, 0, 0x6ba, 0x12e);
  vss3_emit_word(emit, context, 0, 0x6bc, 0);
  vss3_emit_word(emit, context, 0, 0x6bd, 0);
  vss3_emit_word(emit, context, 0, 0x6be, 0x12f);

  const int lookup = 8 * vss3_param(params, 0x42) + 2 * vss3_param(params, 0x64);
  const unsigned row =
      (lookup >= 0 && lookup < 1024) ? r4k_tables_vss3_sched_lookup[(unsigned)lookup / 2] : 0;
  const int voice = vss3_param(params, 0x2e);
  const int tap_count = vss3_param(params, 0x32);
  const bool alternate = vss3_param(params, 0x64) < 2 && vss3_param(params, 0x42) < 4;
  const uint32_t *geometry = class_44 ? r4k_tables_vss3_sched_geom44[row < 21 ? row : 0]
                                      : r4k_tables_vss3_sched_geom48[row < 21 ? row : 0];
  const uint32_t *counts =
      alternate ? r4k_tables_vss3_sched_38b[voice & 15] : r4k_tables_vss3_sched_38[voice & 15];
  const uint32_t *addresses =
      alternate ? r4k_tables_vss3_sched_70b[voice & 15] : r4k_tables_vss3_sched_70[voice & 15];
  for (unsigned step = 0; step < 14; ++step) {
    const int small = vss3_to_int(r4k_swf_mul(vss3_to_float((int)counts[step]),
                                              r4k_swf_div(vss3_to_float(2 * tap_count), 100.0f)));
    vss3_emit_word(emit, context, 1, 0x680 + 4 * step,
                   (int32_t)(0x010000 | (addresses[step] & 0xffffu) | (2u * step)));
    vss3_emit_word(emit, context, 1, 0x681 + 4 * step, 2 * small);
    vss3_emit_word(emit, context, 1, 0x682 + 4 * step,
                   vss3_to_int(r4k_swf_add(vss3_to_float((int32_t)geometry[step]),
                                           r4k_swf_add(-vss3_to_float(small), 0.5f))));
    vss3_emit_word(emit, context, 1, 0x683 + 4 * step, 0x4b + 15 * (int)step);
  }
  const uint32_t *ramps =
      alternate ? r4k_tables_vss3_sched_a8b[voice & 15] : r4k_tables_vss3_sched_a8[voice & 15];
  const float *times =
      alternate ? r4k_tables_vss3_sched_f0b[voice & 15] : r4k_tables_vss3_sched_f0[voice & 15];
  const float scale = r4k_swf_div(1024.0f, class_44 ? 44100.0f : 48000.0f);
  const int bend = vss3_param(params, 0x30);
  const float length =
      r4k_swf_add(vss3_param(params, 0x30) > 0 ? r4k_swf_mul(vss3_to_float(bend), 3.0f)
                                               : r4k_swf_mul(vss3_to_float(bend), 0.75f),
                  100.0f);
  for (unsigned step = 0; step < 14; ++step) {
    if ((addresses[step] & 0x10000u) != 0) {
      vss3_emit_word(emit, context, 1, 0x198001 + 32 * step,
                     r4k_swf_q23(r4k_swf_div(vss3_to_float((int32_t)ramps[step]), 360.0f)));
      const int32_t increment =
          r4k_swf_q23(r4k_swf_div(scale, r4k_swf_mul(times[step], r4k_swf_div(length, 100.0f))));
      vss3_emit_word(emit, context, 1, 0x198201 + 32 * step, increment);
      if (step == 0) {
        vss3_emit_word(emit, context, 0, 0xd, increment);
      }
    }
  }
  vss3_emit_word(emit, context, 1, 0x6b8, 0x01009c);
  vss3_emit_word(emit, context, 1, 0x6bb, 0x135);
  vss3_emit_word(emit, context, 1, 0x6bc, 0x01009e);
  vss3_emit_word(emit, context, 1, 0x6bf, 0x137);
  vss3_emit_late_schedule(emit, context, params, class_44 ? 44100.0f : 48000.0f);
}

/* 0x352ea. Only the five columns below and after the decay matrix survive the
 * later calls. */
static void vss3_emit_levels(r4k_vss3_emit emit, void *context, const r4k_vss3_params *params) {
  const unsigned row = vss3_geometry_row(params);
  const int index = 4 * vss3_param(params, 0x42) + vss3_param(params, 0x64);
  const unsigned voice =
      (index >= -64 && index < 1024 && r4k_tables_vss3_level_lookup[index + 64] < 64)
          ? r4k_tables_vss3_level_lookup[index + 64]
          : 0;
  const float scale = vss3_to_float(r4k_tables_vss3_level_scale[row]) / 100.0f;
  for (unsigned step = 0; step < 14; ++step) {
    const float level = r4k_swf_mul(r4k_tables_vss3_level_a1[voice][step], scale);
    vss3_emit_word(emit, context, 1, 0x4a + 15 * step, 0x7fffff);
    vss3_emit_word(emit, context, 1, 0x4b + 15 * step, 0);
    vss3_emit_word(emit, context, 1, 0x4c + 15 * step, r4k_swf_q23(level));
    vss3_emit_word(emit, context, 1, 0x4d + 15 * step, r4k_swf_q23(r4k_swf_mul(level, level)));
    vss3_emit_word(emit, context, 1, 0x58 + 15 * step,
                   r4k_swf_q23(r4k_tables_vss3_level_a2[voice][step]));
  }
}

/* The filter designer's power routine uses a different log polynomial than r4k_swf_log. */
static float vss3_dispersion_pow(float x, float y) {
  uint32_t bits;
  memcpy(&bits, &x, sizeof(bits));
  int power = (int)(bits >> 23) - 126;
  bits = (bits & 0x7fffff) | 0x3f000000;
  float fraction;
  memcpy(&fraction, &bits, sizeof(fraction));
  float t;
  if (fraction > 0x1.6a09e6p-1f) {
    t = r4k_swf_div(r4k_swf_sub(fraction, 1.0f), r4k_swf_add(r4k_swf_mul(fraction, 0.5f), 0.5f));
  } else {
    --power;
    const float diff = r4k_swf_sub(fraction, 0.5f);
    t = r4k_swf_div(diff, r4k_swf_add(r4k_swf_mul(diff, 0.5f), 0.5f));
  }
  const float z = r4k_swf_mul(t, t);
  float a = r4k_swf_add(z, -0x1.1d5804p5f);
  a = r4k_swf_add(r4k_swf_mul(a, z), 0x1.380840p8f);
  a = r4k_swf_add(r4k_swf_mul(a, z), -0x1.80bfeap9f);
  float b = r4k_swf_add(r4k_swf_mul(z, -0x1.94415cp-1f), 0x1.0624a2p4f);
  b = r4k_swf_add(r4k_swf_mul(b, z), -0x1.007ff2p6f);
  const float poly = r4k_swf_add(r4k_swf_mul(t, r4k_swf_mul(r4k_swf_div(b, a), z)), t);
  const float exponent = vss3_to_float(power);
  const float ln = r4k_swf_add(r4k_swf_mul(exponent, 0x1.63p-1f),
                               r4k_swf_add(r4k_swf_mul(exponent, -0x1.bd0106p-13f), poly));
  return r4k_swf_exp_12882(r4k_swf_mul(ln, y));
}

static void vss3_dispersion_filter(const float raw[4], int color, float rate, int32_t result[5]) {
  const float pi = 0x1.921fb6p1f;
  float db = raw[3], freq = raw[0];
  if (color > 12 || color < -12) {
    const int beyond = color > 12 ? color - 12 : color + 12;
    const float change = r4k_swf_div(r4k_swf_mul(vss3_to_float(beyond / 10), db), 2.0f);
    db = db < 0.0f ? r4k_swf_sub(db, change) : r4k_swf_add(db, change);
    if (color > 12) {
      freq = r4k_swf_mul(freq, r4k_swf_pow(3.0f, r4k_swf_div(vss3_to_float(beyond), 25.0f)));
    } else {
      freq =
          r4k_swf_mul(freq, r4k_swf_pow(0x1.554c98p-2f, r4k_swf_div(vss3_to_float(beyond), 25.0f)));
    }
  }
  const float angle = r4k_swf_div(r4k_swf_mul(freq, pi), rate);
  const float warped = r4k_swf_mul(r4k_swf_div(rate, pi), vss3_h8_tan(angle));
  const float omega = r4k_swf_mul(warped, 2.0f * pi);
  const float gain = r4k_swf_pow_db(db < 0.0f ? -db : db);
  const float shape = raw[2];
  const float g = r4k_swf_mul(vss3_dispersion_pow(gain, r4k_swf_div(-shape, 4.0f)), omega);
  const float w = r4k_swf_div(r4k_swf_mul(omega, omega), g);
  const float q = r4k_swf_mul(
      vss3_dispersion_pow(gain, r4k_swf_add(shape < 0.0f ? -shape : shape, -1.0f)), raw[1]);
  const float scale = shape > 0.0f ? r4k_swf_div(r4k_swf_mul(w, w), r4k_swf_mul(g, g)) : 1.0f;
  const float altered[] = {r4k_swf_mul(r4k_swf_mul(g, g), scale),
                           r4k_swf_mul(r4k_swf_div(g, q), scale), scale};
  const float original[] = {r4k_swf_mul(w, w), r4k_swf_div(w, raw[1]), 1.0f};
  const float *const num = db > 0.0f ? altered : original;
  const float *const den = db > 0.0f ? original : altered;
  static const float z[3][3] = {{1.0f, 2.0f, 4.0f}, {2.0f, 0.0f, -8.0f}, {1.0f, -2.0f, 4.0f}};
  float p[3][2];
  for (unsigned i = 0; i < 3; ++i) {
    for (unsigned j = 0; j < 2; ++j) {
      const float *a = j == 0 ? num : den;
      const float c2 = r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(a[2], z[i][2]), rate), rate);
      const float c1 = r4k_swf_mul(r4k_swf_mul(a[1], z[i][1]), rate);
      p[i][j] = r4k_swf_add(r4k_swf_add(c2, c1), r4k_swf_mul(a[0], z[i][0]));
    }
  }
  const float den0 = p[0][1];
  for (unsigned i = 0; i < 3; ++i) {
    p[i][0] = r4k_swf_div(p[i][0], den0);
    p[i][1] = r4k_swf_div(p[i][1], den0);
  }
  result[0] = r4k_swf_q23(r4k_swf_div(p[2][0], 4.0f));
  result[1] = r4k_swf_q23(r4k_swf_div(p[0][0], 4.0f));
  result[2] = r4k_swf_q23(r4k_swf_div(p[1][0], 4.0f));
  result[3] = r4k_swf_q23(r4k_swf_div(-p[1][1], 2.0f));
  result[4] = r4k_swf_q23(r4k_swf_div(-p[2][1], 2.0f));
}

static void vss3_emit_dispersion(r4k_vss3_emit emit, void *ctx, const r4k_vss3_params *params,
                                 bool class_44) {
  const int first = vss3_param(params, 0x3e);
  const int second = vss3_param(params, 0x48);
  const int third = vss3_param(params, 0x62);
  unsigned voice = r4k_tables_vss3_voice_lookup[(3 * first + second) & 0x3ff];
  if (first > 0x28) {
    voice = r4k_tables_vss3_voice_second[(3 * voice + (unsigned)third) & 0x1ff];
  }
  const float rate = class_44 ? 44100.0f : 48000.0f;
  const int color = vss3_early_color(params);
  if (voice >= sizeof(r4k_tables_vss3_dispersion_rows) / sizeof(*r4k_tables_vss3_dispersion_rows)) {
    voice = 0;
  }
  for (unsigned i = 0; i < 4; ++i) {
    int32_t coeff[5];
    vss3_dispersion_filter(r4k_tables_vss3_dispersion_rows[voice][i], color, rate, coeff);
    for (unsigned tap = 0; tap < 5; ++tap) {
      vss3_emit_word(emit, ctx, 0, 0x5c + tap, coeff[tap]);
    }
    /* Writing the destination advances the DSP's five-word staging bank. */
    vss3_emit_word(emit, ctx, 0, 0x5b, 0x1ad + 5 * (3 - (int)i));
  }
}

int r4k_vss3_params_configure(const r4k_vss3_params *params, unsigned hz, r4k_vss3_emit emit,
                              void *context) {
  if (params == NULL || emit == NULL || !r4k_rate_supported(hz)) {
    return -1;
  }
  const bool class_44 = r4k_rate_is_44k(hz);
  const bool double_rate = r4k_rate_is_double(hz);
  vss3_emit_words(emit, context, r4k_tables_vss3_fixed_words,
                  sizeof(r4k_tables_vss3_fixed_words) / sizeof(r4k_tables_vss3_fixed_words[0]));
  vss3_emit_word(emit, context, 0, 0x16, double_rate ? 1 : 0);
  vss3_emit_words(
      emit, context, class_44 ? r4k_tables_vss3_rate44_words : r4k_tables_vss3_rate48_words,
      class_44 ? sizeof(r4k_tables_vss3_rate44_words) / sizeof(r4k_tables_vss3_rate44_words[0])
               : sizeof(r4k_tables_vss3_rate48_words) / sizeof(r4k_tables_vss3_rate48_words[0]));
  for (unsigned step = 0; step < 256; ++step) {
    vss3_emit_word(emit, context, 1, 0x500 + step, (int32_t)r4k_tables_vss3_sine[step]);
  }
  vss3_emit_schedule(emit, context, params, class_44);
  vss3_emit_timing(emit, context, params, class_44, double_rate);
  vss3_emit_filter(emit, context, params, class_44);
  vss3_emit_width(emit, context, params);
  vss3_emit_pan(emit, context, params);
  vss3_emit_input_eq(emit, context, params, class_44);
  vss3_emit_post_lattice(emit, context, params);
  vss3_emit_post_filter(emit, context, params, class_44);
  vss3_emit_levels(emit, context, params);
  vss3_emit_matrix(emit, context, params, class_44, class_44 ? 44100.0f : 48000.0f);
  vss3_emit_geometry(emit, context, params, class_44);
  vss3_emit_program(emit, context, params, class_44);
  vss3_emit_dispersion(emit, context, params, class_44);
  vss3_emit_word(emit, context, 0, 0x10, 0x7fffff);
  vss3_emit_word(emit, context, 0, 0x11, 0x7fffff);
  return 0;
}

/* The value block fields the setup reads, at their device offsets. */
enum {
  VSS3_DECAY = 0x08,
  VSS3_REV_DELAY = 0x0a,
  VSS3_LO_CUT = 0x0c,
  VSS3_LO_DAMP = 0x0e,
  VSS3_HI_CUT = 0x10,
  VSS3_HI_SOFTEN = 0x12,
  VSS3_LO_DECAY = 0x14,
  VSS3_LO_MID_DECAY = 0x16,
  VSS3_HI_MID_DECAY = 0x18,
  VSS3_HI_DECAY = 0x1a,
  VSS3_LO_XOVER = 0x1c,
  VSS3_MID_XOVER = 0x1e,
  VSS3_HI_XOVER = 0x20,
  VSS3_DIFFUSE = 0x22,
  VSS3_SPACE_MOD_TYPE = 0x26,
  VSS3_SPACE_MOD_DEPTH = 0x28,
  VSS3_SPACE_MOD_RATE = 0x2a,
  VSS3_SPACE_MOD_WIDTH = 0x2c,
  VSS3_MOD_TYPE = 0x2e,
  VSS3_MOD_RATE = 0x30,
  VSS3_MOD_WIDTH = 0x32,
  VSS3_HI_COLOR = 0x34,
  VSS3_EARLY_LEVEL = 0x36,
  VSS3_REVERB_LEVEL = 0x38,
  VSS3_EARLY_BALANCE = 0x3a,
  VSS3_BALANCE = 0x3c,
  VSS3_EARLY_TYPE = 0x3e,
  VSS3_PRE_DELAY = 0x40,
  VSS3_REVERB_TYPE = 0x42,
  VSS3_EARLY_SIZE = 0x48,
  VSS3_EARLY_POSITION = 0x62,
  VSS3_WIDTH = 0x64,
};

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_VSS3_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

void r4k_vss3_params_decode(r4k_vss3_params *params, const uint8_t payload[R4K_VSS3_VALUE_BYTES]) {
  for (unsigned i = 0; i < R4K_VSS3_PARAM_WORDS; ++i) {
    params->word[i] = (int16_t)((uint16_t)payload[2u * i] << 8 | payload[2u * i + 1u]);
  }
}

/* The knobs back into the value block's fields. */
static void vss3_pack_params(r4k_vss3_params *params, const r4k_vss3_setup_raw *raw) {
  memset(params, 0, sizeof *params);
  params->word[VSS3_DECAY / 2] = (int16_t)r4k_clamp_raw(raw->decay, decay_MIN, decay_MAX);
  params->word[VSS3_REV_DELAY / 2] =
      (int16_t)r4k_clamp_raw(raw->rev_delay, rev_delay_MIN, rev_delay_MAX);
  params->word[VSS3_LO_CUT / 2] = (int16_t)r4k_clamp_raw(raw->lo_cut, lo_cut_MIN, lo_cut_MAX);
  params->word[VSS3_LO_DAMP / 2] = (int16_t)r4k_clamp_raw(raw->lo_damp, lo_damp_MIN, lo_damp_MAX);
  params->word[VSS3_HI_CUT / 2] = (int16_t)r4k_clamp_raw(raw->hi_cut, hi_cut_MIN, hi_cut_MAX);
  params->word[VSS3_HI_SOFTEN / 2] =
      (int16_t)r4k_clamp_raw(raw->hi_soften, hi_soften_MIN, hi_soften_MAX);
  params->word[VSS3_LO_DECAY / 2] =
      (int16_t)r4k_clamp_raw(raw->lo_decay, lo_decay_MIN, lo_decay_MAX);
  params->word[VSS3_LO_MID_DECAY / 2] =
      (int16_t)r4k_clamp_raw(raw->lo_mid_decay, lo_mid_decay_MIN, lo_mid_decay_MAX);
  params->word[VSS3_HI_MID_DECAY / 2] =
      (int16_t)r4k_clamp_raw(raw->hi_mid_decay, hi_mid_decay_MIN, hi_mid_decay_MAX);
  params->word[VSS3_HI_DECAY / 2] =
      (int16_t)r4k_clamp_raw(raw->hi_decay, hi_decay_MIN, hi_decay_MAX);
  params->word[VSS3_LO_XOVER / 2] =
      (int16_t)r4k_clamp_raw(raw->lo_xover, lo_xover_MIN, lo_xover_MAX);
  params->word[VSS3_MID_XOVER / 2] =
      (int16_t)r4k_clamp_raw(raw->mid_xover, mid_xover_MIN, mid_xover_MAX);
  params->word[VSS3_HI_XOVER / 2] =
      (int16_t)r4k_clamp_raw(raw->hi_xover, hi_xover_MIN, hi_xover_MAX);
  params->word[VSS3_DIFFUSE / 2] = (int16_t)r4k_clamp_raw(raw->diffuse, diffuse_MIN, diffuse_MAX);
  params->word[VSS3_SPACE_MOD_TYPE / 2] =
      (int16_t)r4k_clamp_raw(raw->space_mod_type, space_mod_type_MIN, space_mod_type_MAX);
  params->word[VSS3_SPACE_MOD_DEPTH / 2] =
      (int16_t)r4k_clamp_raw(raw->space_mod_depth, space_mod_depth_MIN, space_mod_depth_MAX);
  params->word[VSS3_SPACE_MOD_RATE / 2] =
      (int16_t)r4k_clamp_raw(raw->space_mod_rate, space_mod_rate_MIN, space_mod_rate_MAX);
  params->word[VSS3_SPACE_MOD_WIDTH / 2] =
      (int16_t)r4k_clamp_raw(raw->space_mod_width, space_mod_width_MIN, space_mod_width_MAX);
  params->word[VSS3_MOD_TYPE / 2] =
      (int16_t)r4k_clamp_raw(raw->mod_type, mod_type_MIN, mod_type_MAX);
  params->word[VSS3_MOD_RATE / 2] =
      (int16_t)r4k_clamp_raw(raw->mod_rate, mod_rate_MIN, mod_rate_MAX);
  params->word[VSS3_MOD_WIDTH / 2] =
      (int16_t)r4k_clamp_raw(raw->mod_width, mod_width_MIN, mod_width_MAX);
  params->word[VSS3_HI_COLOR / 2] =
      (int16_t)r4k_clamp_raw(raw->hi_color, hi_color_MIN, hi_color_MAX);
  params->word[VSS3_EARLY_LEVEL / 2] =
      (int16_t)r4k_clamp_raw(raw->early_level, early_level_MIN, early_level_MAX);
  params->word[VSS3_REVERB_LEVEL / 2] =
      (int16_t)r4k_clamp_raw(raw->reverb_level, reverb_level_MIN, reverb_level_MAX);
  params->word[VSS3_EARLY_BALANCE / 2] =
      (int16_t)r4k_clamp_raw(raw->early_balance, early_balance_MIN, early_balance_MAX);
  params->word[VSS3_BALANCE / 2] = (int16_t)r4k_clamp_raw(raw->balance, balance_MIN, balance_MAX);
  params->word[VSS3_EARLY_TYPE / 2] =
      (int16_t)r4k_clamp_raw(raw->early_type, early_type_MIN, early_type_MAX);
  params->word[VSS3_PRE_DELAY / 2] =
      (int16_t)r4k_clamp_raw(raw->pre_delay, pre_delay_MIN, pre_delay_MAX);
  params->word[VSS3_REVERB_TYPE / 2] =
      (int16_t)r4k_clamp_raw(raw->reverb_type, reverb_type_MIN, reverb_type_MAX);
  params->word[VSS3_EARLY_SIZE / 2] =
      (int16_t)r4k_clamp_raw(raw->early_size, early_size_MIN, early_size_MAX);
  params->word[VSS3_EARLY_POSITION / 2] =
      (int16_t)r4k_clamp_raw(raw->early_position, early_position_MIN, early_position_MAX);
  params->word[VSS3_WIDTH / 2] = (int16_t)r4k_clamp_raw(raw->width, width_MIN, width_MAX);
}

const r4k_vss3_coef_span r4k_vss3_coef_spans[R4K_VSS3_COEF_SPANS] = {
    {0x00d, R4K_VSS3_MODULATION_STEP, 1, 1, false},
    {0x010, R4K_VSS3_INPUT_LEVEL, 2, 2, false},
    {0x016, R4K_VSS3_RATE_MODE, 1, 1, false},
    {0x045, R4K_VSS3_DELAY_LAYOUT, 28, 28, false},
    {0x174, R4K_VSS3_REFLECTION_CURVE, 56, 56, false},
    {0x2c8, R4K_VSS3_INTERPOLATOR, 151, 111, false},
    {0x680, R4K_VSS3_MODULATION_GAIN, 64, 64, false},
    {0x009, R4K_VSS3_CLEAR, 1, 1, true},
    {0x041, R4K_VSS3_TANK_GEOMETRY, 237, 237, true},
    {0x130, R4K_VSS3_POST_DAMPING, 4, 4, true},
    {0x138, R4K_VSS3_VOICE_DELAYS, 60, 60, true},
    {0x174, R4K_VSS3_LATTICE_CURVE, 56, 56, true},
    {0x1ac, R4K_VSS3_TANK_FILTER, 31, 31, true},
    {0x1d2, R4K_VSS3_REFLECTION_MATRIX, 83, 83, true},
    {0x277, R4K_VSS3_DECIMATOR, 151, 111, true},
    {0x680, R4K_VSS3_MODULATION_SCHEDULE, 64, 64, true},
    {0x490, R4K_VSS3_OUTPUT_MIXER, 6, 6, true},
};

static void vss3_stage_coef(r4k_vss3_config *config, bool y, uint32_t address, int32_t value) {
  for (unsigned i = 0; i < R4K_VSS3_COEF_SPANS; ++i) {
    const r4k_vss3_coef_span *span = &r4k_vss3_coef_spans[i];
    const uint32_t offset = address - span->address;
    if (span->y == y && offset < r4k_vss3_coef_words(span, config->sample_rate)) {
      config->coef[span->index + offset] = value;
      return;
    }
  }
}

static void vss3_stage_high(r4k_vss3_config *config, uint32_t address, int32_t value) {
  if (address >= 0x198001u && address < 0x198001u + 32u * R4K_VSS3_TAPS &&
      (address - 0x198001u) % 32u == 0u) {
    config->ramp[(address - 0x198001u) / 32u] = value;
  } else if (address >= 0x198201u && address < 0x198201u + 32u * R4K_VSS3_TAPS &&
             (address - 0x198201u) % 32u == 0u) {
    config->speed[(address - 0x198201u) / 32u] = value;
  } else if (address == 0x1983c1u || address == 0x1983e1u) {
    config->stride[(address - 0x1983c1u) / 32u] = value;
  }
}

static void vss3_stage_config(void *context, int space, uint32_t address, uint32_t word) {
  r4k_vss3_config *config = context;
  const int32_t value = r4k_s24(word);
  if (space == 0 && address == 0x5b && word >= 0x1ad && word <= 0x1bc) {
    for (unsigned i = 0; i < 5; ++i) {
      vss3_stage_coef(config, true, word + i, config->coef[R4K_VSS3_DELAY_LAYOUT + 0x17 + i]);
    }
    vss3_stage_coef(config, false, address, 0);
  } else if (space == 1 && address >= R4K_VSS3_WORDS) {
    vss3_stage_high(config, address, value);
  } else if (space == 0 || space == 1) {
    vss3_stage_coef(config, space == 1, address, value);
  }
}

int r4k_vss3_setup_config(const r4k_context *context, const r4k_vss3_setup_raw *raw,
                          r4k_vss3_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  r4k_vss3_params params;
  vss3_pack_params(&params, raw);
  memset(config, 0, sizeof *config);
  config->sample_rate = rate;
  config->plan = r4k_vss3_plan(&params);
  config->mod_type = params.word[VSS3_MOD_TYPE / 2];
  const int dry_level = r4k_clamp_raw(raw->dry_level, dry_level_MIN, dry_level_MAX);
  const int32_t dry =
      raw->dry_enabled ? r4k_swf_q23(-r4k_swf_pow_db(r4k_swf_mixer_db(dry_level))) : 0;
  const int32_t mixer[] = {-0x800000, -0x800000, -0x800000, dry, -0x800000, dry};
  memcpy(config->coef + R4K_VSS3_OUTPUT_MIXER, mixer, sizeof mixer);
  return r4k_vss3_params_configure(&params, rate, vss3_stage_config, config);
}
