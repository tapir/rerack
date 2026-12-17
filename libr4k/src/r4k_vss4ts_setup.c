/* Reverb 4000 VSS-4 TS setup: the two-reverb preset record's words, in the
 * order the host's load writes them.
 *
 *   P:0x2f146  the init tables, the vss4ts_span coefficients and the input band
 *   P:0x2f196  the four-tap vss4ts_predelay of both engines
 *   P:0x2f236  the three seven-tap delay groups of both engines
 *   P:0x2f6ca  the line lengths and the mode byte
 *   P:0x2f872  the line gains and the polarity words
 *   P:0x2fa6e  the input vss4ts_shelf and the first damping coefficient
 *   P:0x2ffa2  the four-pole line filters
 *   P:0x2e908  the mute the load leaves, until the caller unmutes
 *
 * A record holds four 20-word blocks; the image reads the first two, one per
 * engine. Each block is type, build, then the eighteen knob words in the
 * host's order. The wet and dry controls are words 18 and 19; system input
 * and output trims are not algorithm parameters.
 */
#include "r4k_vss4ts_setup.h"
#include "r4k_tables.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_swf.h"
#include "r4k_vss4ts_internal.h"

enum { HZ_44100 = 44100, HZ_48000 = 48000, HZ_88200 = 88200, HZ_96000 = 96000 };

/* 0x12e10. A 0..255-ish frequency control becomes 10^(1 + (x + 24) / 80) Hz. */
static float vss4ts_control_hz(uint16_t control) {
  const float exponent =
      r4k_swf_add(1.0f, r4k_swf_mul((float)((uint32_t)control + 24u), 0x1.99999ap-7f));
  return r4k_swf_pow(10.0f, exponent);
}

/* 0x12882. The host's own exponential: a Pade pair on the argument reduced
 * with ln 2. It is not the ROM 0x4fcc8 routine r4k_swf_exp reproduces. */
static float vss4ts_h8_exp(float x) {
  if (x > 0x1.62e43p+9f) {
    return 0.0f;
  }
  if (x < -0x1.6232bep+9f) {
    return 0.0f;
  }
  if (fabsf(x) < 0x1.79ca1p-67f) {
    return 1.0f;
  }
  const float half = x >= 0.0f ? 0.5f : -0.5f;
  const float scaled = r4k_swf_add(r4k_swf_mul(x, 0x1.715476p+0f), half);
  const int32_t whole = (int32_t)scaled;
  const float fi = (float)whole;
  float folded = r4k_swf_mul(fi, 0x1.630000p-1f);
  uint32_t folded_bits;
  memcpy(&folded_bits, &folded, sizeof(folded_bits));
  if ((folded_bits & 0xffff0000u) != 0) {
    folded = -folded;
  }
  folded = r4k_swf_add(folded, x);
  const float f = r4k_swf_add(folded, -r4k_swf_mul(fi, -0x1.bd0106p-13f));
  const float square = r4k_swf_mul(f, f);
  const float first = r4k_swf_mul(
      f, r4k_swf_add(
             r4k_swf_mul(r4k_swf_add(r4k_swf_mul(square, 0x1.152a46p-16f), 0x1.c70e46p-8f), square),
             0.25f));
  const float second = r4k_swf_add(
      r4k_swf_mul(r4k_swf_add(r4k_swf_mul(square, 0x1.03f996p-11f), 0x1.c718e8p-5f), square), 0.5f);
  float ratio = r4k_swf_add(r4k_swf_div(first, r4k_swf_add(second, -first)), 0.5f);
  uint32_t bits;
  memcpy(&bits, &ratio, sizeof(bits));
  bits += (uint32_t)(whole + 1) << 23;
  memcpy(&ratio, &bits, sizeof(ratio));
  return ratio;
}

/* 0x1284a. 10^x through exp(x * ln 10). */
static float vss4ts_pow10(float exponent) {
  return vss4ts_h8_exp(r4k_swf_mul(exponent, 0x1.26bb1cp+1f));
}

/* 0x3094e. The decay control is 10..100 for the first hundred steps and ten
 * times the control minus 900 above that, wrapped through R6. */
static int32_t vss4ts_decay_control(uint16_t control) {
  const int32_t value = (int16_t)control;
  if (value <= 10) {
    return 10;
  }
  if (value <= 100) {
    return value;
  }
  return (int16_t)(uint16_t)(10u * (uint16_t)value + 0xfc7cu);
}

static uint16_t vss4ts_block_word(const r4k_vss4ts_preset *preset, unsigned engine, unsigned word) {
  return preset->word[R4K_VSS4TS_BLOCK_WORDS * engine + word];
}

static uint16_t vss4ts_parameter(const r4k_vss4ts_preset *preset, unsigned engine, unsigned index) {
  return vss4ts_block_word(preset, engine, index + 2);
}

static uint8_t vss4ts_row_byte(const uint16_t *row, unsigned offset) {
  return (uint8_t)(row[offset / 2] >> (offset % 2 == 0 ? 8 : 0));
}

/* The engine's selected record row: four 66-byte rows, chosen by the rate
 * family and the block's build word, then by the type word. */
static const uint16_t *vss4ts_engine_row(const r4k_vss4ts_preset *preset, unsigned engine,
                                         unsigned family);

/* One vss4ts_staged word, sign-extended the way the host leaves it. */
static void vss4ts_staged(r4k_vss4_emit emit, void *context, unsigned space, uint32_t address,
                          int32_t word) {
  emit(context, space, address, (uint32_t)word & 0xffffffu);
}

void r4k_vss4ts_preset_decode(r4k_vss4ts_preset *preset,
                              const uint8_t payload[R4K_VSS4TS_PAYLOAD_BYTES]) {
  for (unsigned i = 0; i < R4K_VSS4TS_PRESET_WORDS; ++i) {
    preset->word[i] = (uint16_t)((uint16_t)payload[2 * i] << 8 | payload[2 * i + 1]);
  }
}

/* ROM 0xb108c holds eight 66-byte rows per rate family, 44.1 first and 48 at
 * 0xb129c; a build word of one adds 0x420. A row is one engine's type. */

static const uint16_t *vss4ts_engine_row(const r4k_vss4ts_preset *preset, unsigned engine,
                                         unsigned family) {
  const bool flagged = vss4ts_block_word(preset, engine, 1) != 0;
  const unsigned index = vss4ts_block_word(preset, engine, 0);
  const uint16_t (*table)[33] =
      family == 0 ? (flagged ? r4k_tables_vss4ts_table_441_f1 : r4k_tables_vss4ts_table_441_f0)
                  : (flagged ? r4k_tables_vss4ts_table_480_f1 : r4k_tables_vss4ts_table_480_f0);
  /* One row per type: the panel's eight. Setup clamps to them, but a decoded
   * preset can still hold more, and the firmware then reads past the table. */
  return table[index < 8 ? index : 0];
}

/* System trims are not stored in either engine's parameter block. */
static void vss4ts_system_trims(r4k_vss4_emit emit, void *context) {
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x5c8, 0x0f9e4a);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x598, 0x09278b);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x599, 0x09278b);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x59a, -0x108442);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x59b, -0x108442);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x59c, -0x800000);
}

/* 0x2fd32: the shared coefficient table into both spaces, and the rate flag. */
static void vss4ts_init_tables(r4k_vss4_emit emit, void *context, bool dual) {
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x13, dual ? 1 : 0);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x372, 0x6e);
  for (unsigned i = 0; i < 110; ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x373 + i,
                  r4k_s24((uint32_t)r4k_tables_vss4ts_init_words[i]));
  }
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x5c8, 0x37);
  for (unsigned i = 0; i < 110; ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x5c9 + i,
                  r4k_s24((uint32_t)r4k_tables_vss4ts_init_words[i]));
  }
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x07, 0);
}

/* 0x30982: two coefficients from the table vss4ts_span and the nominal rate. */
static void vss4ts_span(r4k_vss4_emit emit, void *context, float nominal) {
  const float width = r4k_swf_div(100.0f, r4k_swf_mul(r4k_swf_div(2.0f, 2.0f), 4.0f));
  const float scaled = r4k_swf_mul(width, r4k_swf_div(nominal, 100.0f));
  const float angle = r4k_swf_div(-1.0f, r4k_swf_mul(scaled, 0x1.60418ap-5f));
  const float value = r4k_swf_add(-r4k_swf_exp(angle), 1.0f);
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0xbb, r4k_swf_q23(value));
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0xbc,
                r4k_swf_q23(r4k_swf_mul(r4k_swf_add(r4k_swf_div(1.0f, value), 1.0f), 0x1p-23f)));
}

/* 0x2ee2e: the twelve input-band words of both engines. */
static void vss4ts_input_band(r4k_vss4_emit emit, void *context) {
  static const int32_t band[12] = {0x7fffff, 0, 0, 0, 0x7fffff, 0, 0, 0x7fffff, 0, 0, 0x200000, 0};
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    for (unsigned i = 0; i < 12; ++i) {
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x45 + 12 * engine + i, band[i]);
    }
  }
}

/* 0x2f196: the four-tap vss4ts_predelay of both engines, in samples at the internal
 * rate. */
static void vss4ts_predelay(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                            float rate) {
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const float word = (float)(int16_t)vss4ts_parameter(preset, engine, 1);
    const float samples = r4k_swf_add(r4k_swf_mul(word, r4k_swf_div(rate, 1000.0f)), 0.5f);
    int32_t value = (int32_t)samples;
    if (value < 0) {
      value = 0;
    } else if (value > 32000) {
      value = 32000;
    }
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x43 + engine, value);
  }
}

/* 0x2f236. The selected row holds three seven-tap groups. The host turns each
 * line into a base, a length and a second tap; the sums below are 32-bit. */
static void vss4ts_delay_group(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                               unsigned family, unsigned rate_rounded) {
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const uint16_t *row = vss4ts_engine_row(preset, engine, family);
    int32_t first[7], second[7], third[7], length[7];
    for (unsigned i = 0; i < 7; ++i) {
      first[i] = row[1 + i];
      second[i] = row[8 + i];
      third[i] = row[15 + i];
      length[i] = first[i] - second[i] - third[i] - 1;
    }
    const unsigned base = 0x163 + 0x23 * engine;
    int32_t groups[6][5];
    groups[0][0] = r4k_s24((uint32_t)(-1 - length[0]));
    groups[0][1] = second[0];
    groups[0][2] = third[0];
    groups[0][3] = length[1] + (int32_t)rate_rounded + 1;
    groups[0][4] =
        r4k_s24((uint32_t)(-2 - (third[0] + second[0] + length[1] + (int32_t)rate_rounded + 1)));
    int32_t carry = groups[0][4];
    for (unsigned i = 1; i <= 5; ++i) {
      groups[i][0] = r4k_s24((uint32_t)(-1 - length[i]));
      groups[i][1] = r4k_s24((uint32_t)(second[i] - carry));
      groups[i][2] = third[i];
      groups[i][3] = length[i + 1] + (int32_t)rate_rounded + 1;
      groups[i][4] = r4k_s24(
          (uint32_t)(-2 - (third[i] + second[i] + length[i + 1] + (int32_t)rate_rounded + 1)));
      carry = groups[i][4];
    }
    /* 0x2f40e writes the base second tap first, then the five groups. */
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 1, groups[0][1]);
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 0, groups[0][0]);
    for (unsigned i = 2; i < 5; ++i) {
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + i, groups[0][i]);
    }
    for (unsigned i = 1; i <= 5; ++i) {
      for (unsigned column = 0; column < 5; ++column) {
        vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 5 * i + column, groups[i][column]);
      }
    }
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 30, r4k_s24((uint32_t)(-1 - length[6])));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 31,
                  r4k_s24((uint32_t)(second[6] - carry)));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 32, third[6]);
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 33,
                  r4k_s24((uint32_t)(-2 - (third[6] + second[6]))));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, base + 34, 0);
  }
}

/* 0x2f6ca: the two delay-line lengths and the flag/mode byte of each engine. */
static void vss4ts_delay_lengths(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                                 unsigned family) {
  const uint16_t *row[2] = {vss4ts_engine_row(preset, 0, family),
                            vss4ts_engine_row(preset, 1, family)};
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1a9, 0x2000);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1aa, row[0][30]);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1ac, row[0][31]);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1ae, row[0][32]);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1ab, row[1][30]);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1ad, row[1][31]);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x1af, row[1][32]);
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x08 + engine,
                  (vss4ts_row_byte(row[engine], 0x3b) & 0x30) != 0 ? 0 : 1);
  }
}

/* 0x2f872: six gain words and the sign flag of every delay line. The gains are
 * hundredths in the table and the block repeats the squared value. */
static void vss4ts_line_gains(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                              unsigned family) {
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const uint16_t *row = vss4ts_engine_row(preset, engine, family);
    for (unsigned i = 0; i < 7; ++i) {
      const unsigned at = 0x65 + 0x11 * (7 * engine + i);
      const float first = r4k_swf_div((float)(int8_t)vss4ts_row_byte(row, 0x2c + i), 100.0f);
      const float second = r4k_swf_div((float)(int8_t)vss4ts_row_byte(row, 0x33 + i), 100.0f);
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 0, 0x7fffff);
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 1, 0);
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 2, r4k_swf_q23(first));
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 3,
                    r4k_swf_q23(r4k_swf_mul(first, first)));
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 4, r4k_swf_q23(second));
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 5,
                    r4k_swf_q23(r4k_swf_mul(second, second)));
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + 0x10,
                    (vss4ts_row_byte(row, 0x3a) >> i) & 1 ? 0x7fffff : -0x800000);
    }
  }
}

/* 0x2fa6e: the input vss4ts_shelf and the first damping coefficient. The vss4ts_shelf is a
 * one-pole split around the table gain; the damping uses the tangent form. */
static void vss4ts_shelf(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                         float rate) {
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const float tangent = r4k_swf_tan(r4k_swf_div(
        r4k_swf_mul(0x1.921fb6p+1f, vss4ts_control_hz(vss4ts_parameter(preset, engine, 5))), rate));
    const float tangent_rate = r4k_swf_mul(tangent, rate);
    const float ratio =
        r4k_swf_div(r4k_swf_add(tangent_rate, -rate), r4k_swf_add(tangent_rate, rate));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x159 + 2 * engine,
                  r4k_swf_q23(r4k_swf_mul(r4k_swf_add(ratio, 1.0f), 0.5f)));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x15a + 2 * engine, r4k_swf_q23(ratio));

    const float frequency = vss4ts_control_hz(vss4ts_parameter(preset, engine, 3));
    const float gain = r4k_vss4_level_gain((float)(int16_t)vss4ts_parameter(preset, engine, 4));
    const float root = r4k_swf_sqrt(gain);
    const float scaled = r4k_swf_div(frequency, root);
    const float angle = r4k_swf_div(r4k_swf_mul(-0x1.921fb6p+2f, scaled), rate);
    const float pole = -vss4ts_h8_exp(angle);
    const float low = r4k_swf_mul(
        r4k_swf_add(r4k_swf_add(r4k_swf_mul(r4k_swf_add(gain, -1.0f), pole), gain), 1.0f), 0.5f);
    const float high = r4k_swf_mul(
        r4k_swf_add(r4k_swf_add(r4k_swf_mul(r4k_swf_add(gain, 1.0f), pole), gain), -1.0f), 0.5f);
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x5f + 3 * engine, r4k_swf_q23(low));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x60 + 3 * engine, r4k_swf_q23(high));
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x61 + 3 * engine, r4k_swf_q23(-pole));
  }
}

/* 0x2ff42 / 0x30b86. ROM 0x796d0 holds the decay scale curve, seven points
 * from 0.5 s to 6 s. The host interpolates linearly and clamps at the ends. */
static float vss4ts_decay_curve(float seconds) {
  static const float points[7] = {0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
  static const float values[7] = {0.15f, 0.16f, 0.3f, 0.35f, 0.4f, 0.53f, 0.57f};
  if (seconds <= points[0]) {
    return values[0];
  }
  if (seconds >= points[6]) {
    return values[6];
  }
  unsigned at = 0;
  while (seconds >= points[at + 1]) {
    ++at;
  }
  const float width = r4k_swf_add(points[at + 1], -points[at]);
  const float position = r4k_swf_add(seconds, -points[at]);
  const float rise = r4k_swf_add(values[at + 1], -values[at]);
  return r4k_swf_add(values[at], r4k_swf_div(r4k_swf_mul(position, rise), width));
}

/* 0x2ffa2: the four-pole line filters. The row lengths set the exponential
 * decay of each pole; the three dampings and the decay control form the
 * numerator and denominator differences. */
static void vss4ts_line_filters(r4k_vss4_emit emit, void *context, const r4k_vss4ts_preset *preset,
                                unsigned family, float rate) {
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const uint16_t *row = vss4ts_engine_row(preset, engine, family);
    const int32_t p2 = (int16_t)vss4ts_parameter(preset, engine, 2);
    const int32_t p6 = (int16_t)vss4ts_parameter(preset, engine, 6);
    const uint16_t controls[4] = {
        vss4ts_parameter(preset, engine, 7), vss4ts_parameter(preset, engine, 8),
        vss4ts_parameter(preset, engine, 9), vss4ts_parameter(preset, engine, 10)};
    float band[4];
    for (unsigned i = 0; i < 4; ++i) {
      band[i] = r4k_swf_div(r4k_vss4_clamp((float)controls[i], 10.0f, 500.0f), 100.0f);
    }

    const float seconds = r4k_swf_mul(
        r4k_swf_div((float)vss4ts_decay_control(vss4ts_parameter(preset, engine, 0)), 100.0f),
        0x1.266666p+0f);
    const float length = r4k_swf_mul(seconds, rate);
    float table_scale = vss4ts_decay_curve(seconds);
    if (p2 > 0) {
      table_scale = r4k_swf_add(
          table_scale, r4k_swf_mul(r4k_swf_add(0.7f, -table_scale), r4k_swf_div((float)p2, 50.0f)));
    } else {
      table_scale = r4k_swf_mul(table_scale, r4k_swf_add(1.0f, r4k_swf_div((float)p2, 50.0f)));
    }
    if (table_scale > 0.7f) {
      table_scale = 0.7f;
    }

    float frequency[3];
    float damping[3];
    for (unsigned i = 0; i < 3; ++i) {
      frequency[i] = r4k_vss4_clamp(vss4ts_control_hz(vss4ts_parameter(preset, engine, 11 + i)),
                                    20.0f, 20000.0f);
      damping[i] = -vss4ts_h8_exp(r4k_swf_div(r4k_swf_mul(-0x1.921fb6p+2f, frequency[i]), rate));
    }

    float decay = r4k_vss4_clamp((float)controls[3], 10.0f, 500.0f);
    if (decay > 81.0f) {
      decay = r4k_swf_add(r4k_swf_mul(decay, 0x1.e5a1cap+0f), -95.0f);
    } else {
      decay = r4k_swf_add(r4k_swf_mul(decay, 0x1.7b645ap-1f), 0x1.ccccccp+0f);
    }
    if (p6 > 0) {
      decay = r4k_swf_add(decay, r4k_swf_mul(decay, r4k_swf_div((float)p6, 50.0f)));
    } else if (p6 != 0) {
      decay = r4k_swf_add(
          decay, r4k_swf_div(r4k_swf_mul(r4k_swf_mul(decay, -4.0f), r4k_swf_div((float)-p6, 50.0f)),
                             5.0f));
    }
    decay = r4k_swf_div(r4k_vss4_clamp(decay, 10.0f, 250.0f), 100.0f);

    const float keep[3] = {r4k_swf_add(1.0f, damping[0]), r4k_swf_add(1.0f, damping[1]),
                           r4k_swf_add(1.0f, damping[2])};
    for (unsigned i = 0; i < 7; ++i) {
      const float taps = (float)row[1 + i];
      float pole[4];
      const float factor[4] = {band[0], band[1], band[2], band[3]};
      for (unsigned k = 0; k < 4; ++k) {
        pole[k] =
            vss4ts_pow10(r4k_swf_div(r4k_swf_mul(-3.0f, taps), r4k_swf_mul(length, factor[k])));
      }
      const float decayed =
          vss4ts_pow10(r4k_swf_div(r4k_swf_mul(-3.0f, taps), r4k_swf_mul(length, decay)));
      /* 0x30694 emits in the host's own coefficient order. */
      const int32_t words[10] = {
          r4k_swf_q23(r4k_swf_mul(r4k_swf_add(pole[3], decayed), 0.5f)),
          r4k_swf_q23(-damping[0]),
          r4k_swf_q23(r4k_swf_mul(keep[0], r4k_swf_add(pole[0], -pole[1]))),
          r4k_swf_q23(r4k_swf_mul(r4k_swf_add(pole[3], -decayed), 0.5f)),
          r4k_swf_q23(-damping[1]),
          r4k_swf_q23(keep[1]),
          r4k_swf_q23(r4k_swf_add(pole[1], -pole[2])),
          r4k_swf_q23(-damping[2]),
          r4k_swf_q23(keep[2]),
          r4k_swf_q23(r4k_swf_add(pole[2], -pole[3])),
      };
      const unsigned at = 0x6b + 0x11 * (7 * engine + i);
      static const uint8_t order[10] = {7, 8, 4, 5, 1, 2, 3, 6, 0, 9};
      for (unsigned k = 0; k < 10; ++k) {
        vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, at + order[k], words[order[k]]);
      }
    }

    const uint8_t flags = vss4ts_row_byte(row, 0x3b);
    for (unsigned i = 0; i < 3; ++i) {
      const uint8_t shifted = (uint8_t)(flags >> i);
      float value = 0.0f;
      if ((shifted & 0x08) != 0) {
        value = (shifted & 1) != 0 ? table_scale : -table_scale;
      }
      vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x153 + engine + 2 * i, r4k_swf_q23(value));
    }
  }
}

/* 0x2edea and 0x2f0e2: the two constant tails of the load, then the fractional
 * delay coefficient of the input vss4ts_interpolator. */
static void vss4ts_delay_reset(r4k_vss4_emit emit, void *context) {
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x370, 0);
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x371, 0);
}

static void vss4ts_gain_constants(r4k_vss4_emit emit, void *context) {
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x15e, -0x800000);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x15d, -0x800000);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x5d, 0x101d3f);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x5e, 0x101d3f);
}

static void vss4ts_interpolator(r4k_vss4_emit emit, void *context, float rate) {
  const float pole = r4k_swf_add(r4k_swf_exp(r4k_swf_div(-0x1.921fb6p+3f, rate)), -1.0f);
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0xa2, r4k_swf_q23(pole));
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0xa3, 2);
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0xa4, r4k_swf_q23(pole));
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x04, 0x161);
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x05, 0x120);
}

/* 0x2e908 after the load: the host mutes the algorithm until the caller
 * unmutes it. The mute pair decides every one of the six words, so the
 * unmuted pair the same routine writes first is not vss4ts_staged. */
static void vss4ts_muted_gains(r4k_vss4_emit emit, void *context) {
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x590, -0x800000);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x591, -0x800000);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x593, 0);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x595, 0);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x592, -0x401370);
  vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x594, -0x401370);
}

/* The image's own start words: the interrupt's descriptor, the resampler's ring
 * pointers, the de-emphasis pair and the copy of the muted gains. */
static void vss4ts_image_start(r4k_vss4_emit emit, void *context, unsigned sample_rate) {
  static const int32_t descriptor[] = {0x54,  0x45, 0x41,     0x180000, 6,     0x5f,
                                       0x163, 0x60, 0x190000, 0x198000, 0x1a9, 0x1a0000,
                                       0x9a,  6,    0x6b0,    0x370,    0xc};
  static const int32_t resampler[] = {0x400, 0x500, 0x480, 0x500};
  for (unsigned i = 0; i < sizeof(descriptor) / sizeof(*descriptor); ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x41 + i, descriptor[i]);
  }
  for (unsigned i = 0; i < sizeof(resampler) / sizeof(*resampler); ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x14 + i, resampler[i]);
  }
  /* The vss4ts_interpolator reads its history from Y:0x580, which the load copies out of
   * Y:0x590: the muted gain pair, then the system trims. */
  static const int32_t copy[16] = {-0x800000, -0x800000, -0x401370, 0,         -0x401370, 0, 0, 0,
                                   0x09278b,  0x09278b,  -0x108442, -0x108442, -0x800000, 0, 0, 0};
  const int32_t emphasis = r4k_rate_is_44k(sample_rate) ? -0x956 : -0x894;
  for (unsigned i = 0; i < sizeof(copy) / sizeof(*copy); ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, 0x580 + i, copy[i]);
  }
  for (unsigned i = 0x15f; i <= 0x162; ++i) {
    vss4ts_staged(emit, context, R4K_VSS4_Y_SPACE, i, emphasis);
  }
}

void r4k_vss4ts_boot_emit(r4k_vss4_emit emit, void *context, unsigned hz) {
  unsigned family;
  bool dual;
  switch (hz) {
  case HZ_44100:
    family = 0;
    dual = false;
    break;
  case HZ_48000:
    family = 1;
    dual = false;
    break;
  case HZ_88200:
    family = 0;
    dual = true;
    break;
  case HZ_96000:
    family = 1;
    dual = true;
    break;
  default:
    return;
  }
  const float rate = family == 0 ? 44100.0f : 48000.0f;
  (void)family;
  vss4ts_image_start(emit, context, hz);
  vss4ts_system_trims(emit, context);
  vss4ts_init_tables(emit, context, dual);
  vss4ts_span(emit, context, (float)hz);
  vss4ts_input_band(emit, context);
  vss4ts_delay_reset(emit, context);
  vss4ts_muted_gains(emit, context);
  vss4ts_gain_constants(emit, context);
  vss4ts_interpolator(emit, context, rate);
  /* X:0x05 closes the load: the image stages nothing more until the caller
   * unmutes, and the word reads back as zero. */
  vss4ts_staged(emit, context, R4K_VSS4_X_SPACE, 0x05, 0);
}

/* The group layout of the TS image: the only place the load's firmware
 * addresses appear. The values live in config->coef[] at `index`. */
const r4k_vss4_coef_span r4k_vss4ts_coef_spans[] = {
    {0x008, R4K_VSS4TS_FLAGS, {0, 0, 2}, 0, 1, R4K_VSS4_X_SPACE},
    {0x043, R4K_VSS4TS_PREDELAY, {0, 0, 2}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x05f, R4K_VSS4TS_SHELF, {0, 0, 6}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x065, R4K_VSS4TS_DIFFUSION, {0, 0, 6}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x06b, R4K_VSS4TS_LINE_FILTER, {0, 0, 10}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x075, R4K_VSS4TS_DIFFUSION_POLARITY, {0, 0, 1}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x153, R4K_VSS4TS_LINE_LEVEL, {0, 0, 6}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x159, R4K_VSS4TS_SHELF_PAIR, {0, 0, 4}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x163, R4K_VSS4TS_DELAY_GROUP, {0, 0, 35}, 0x23, 2, R4K_VSS4_Y_SPACE},
    {0x1a9, R4K_VSS4TS_LENGTH, {0, 0, 7}, 0, 1, R4K_VSS4_Y_SPACE},
};
const unsigned r4k_vss4ts_coef_span_count =
    (unsigned)(sizeof(r4k_vss4ts_coef_spans) / sizeof(*r4k_vss4ts_coef_spans));

/* One staged word into the group the tables name. */
static bool vss4ts_stage_coef(r4k_vss4ts_config *config, unsigned space, uint32_t address,
                              int32_t value) {
  for (unsigned i = 0; i < r4k_vss4ts_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4ts_coef_spans[i];
    const unsigned words = span->words[R4K_VSS4_TS];
    if (span->space != space || words == 0) {
      continue;
    }
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      const uint32_t base = span->address + lane * span->stride;
      if (address >= base && address - base < words) {
        config->coef[span->index + lane * words + (address - base)] = value;
        return true;
      }
    }
  }
  return false;
}

typedef struct {
  r4k_vss4ts_config *config;
  bool overflow;
} r4k_vss4ts_decoder;

static void vss4ts_stage_config(void *context, unsigned space, uint32_t address, uint32_t word) {
  r4k_vss4ts_decoder *decoder = context;
  if (space == R4K_VSS4_P_SPACE) {
    return;
  }
  if (!vss4ts_stage_coef(decoder->config, space, address, r4k_s24(word))) {
    decoder->overflow = true;
  }
}

int r4k_vss4ts_config_build(r4k_vss4ts_config *config, const r4k_vss4ts_preset *preset,
                            unsigned hz) {
  if (config == NULL || preset == NULL) {
    return R4K_VSS4_UNSUPPORTED_RATE;
  }
  unsigned family;
  switch (hz) {
  case HZ_44100:
    family = 0;
    break;
  case HZ_48000:
    family = 1;
    break;
  case HZ_88200:
    family = 0;
    break;
  case HZ_96000:
    family = 1;
    break;
  default:
    return R4K_VSS4_UNSUPPORTED_RATE;
  }
  const float rate = family == 0 ? 44100.0f : 48000.0f;
  const unsigned rounded = family == 0 ? 44 : 48;
  memset(config, 0, sizeof *config);
  config->sample_rate = hz;
  for (unsigned engine = 0; engine < R4K_CHANNELS; ++engine) {
    config->wet[engine] = -0x401370;
  }
  r4k_vss4ts_decoder decoder = {.config = config, .overflow = false};
  const r4k_vss4_emit emit = vss4ts_stage_config;
  void *const context = &decoder;
  vss4ts_predelay(emit, context, preset, rate);
  vss4ts_delay_group(emit, context, preset, family, rounded);
  vss4ts_delay_lengths(emit, context, preset, family);
  vss4ts_line_gains(emit, context, preset, family);
  vss4ts_shelf(emit, context, preset, rate);
  vss4ts_line_filters(emit, context, preset, family, rate);
  return decoder.overflow ? R4K_VSS4_INVALID_TABLES : R4K_VSS4_OK;
}

/* The knobs used by one engine, in preset order; both engines share the first
 * engine's window. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_VSS4TS_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* The load stores the master decay in hundredths of a second up to one second
 * and as ten times the seconds above it. */
static int vss4ts_decay_word(int ms) {
  const int clamped = r4k_clamp_raw(ms, engine_0_decay_MIN, engine_0_decay_MAX);
  return clamped <= 1000 ? clamped / 10 : (clamped + 9000) / 100;
}

static void vss4ts_setup_record(r4k_vss4ts_preset *preset, const r4k_vss4ts_setup_raw *raw) {
  memset(preset, 0, sizeof *preset);
  for (unsigned engine = 0; engine < R4K_VSS4TS_ENGINES; ++engine) {
    const r4k_vss4ts_engine_raw *knob = &raw->engine[engine];
    uint16_t *block = preset->word + R4K_VSS4TS_BLOCK_WORDS * engine;
    block[0] = (uint16_t)r4k_clamp_raw(knob->reverb_type, engine_0_reverb_type_MIN,
                                       engine_0_reverb_type_MAX);
    block[1] = (uint16_t)r4k_clamp_raw(knob->build, engine_0_build_MIN, engine_0_build_MAX);
    block[2] = (uint16_t)(int16_t)vss4ts_decay_word(knob->decay);
    block[3] =
        (uint16_t)r4k_clamp_raw(knob->pre_delay, engine_0_pre_delay_MIN, engine_0_pre_delay_MAX);
    block[4] =
        (uint16_t)(int16_t)r4k_clamp_raw(knob->diffuse, engine_0_diffuse_MIN, engine_0_diffuse_MAX);
    block[5] = (uint16_t)r4k_clamp_raw(knob->lo_cut, engine_0_lo_cut_MIN, engine_0_lo_cut_MAX);
    block[6] =
        (uint16_t)(int16_t)r4k_clamp_raw(knob->lo_damp, engine_0_lo_damp_MIN, engine_0_lo_damp_MAX);
    block[7] = (uint16_t)r4k_clamp_raw(knob->hi_cut, engine_0_hi_cut_MIN, engine_0_hi_cut_MAX);
    block[8] = (uint16_t)(int16_t)r4k_clamp_raw(knob->hi_soften, engine_0_hi_soften_MIN,
                                                engine_0_hi_soften_MAX);
    block[9] =
        (uint16_t)r4k_clamp_raw(knob->lo_decay, engine_0_lo_decay_MIN, engine_0_lo_decay_MAX);
    block[10] = (uint16_t)r4k_clamp_raw(knob->lo_mid_decay, engine_0_lo_mid_decay_MIN,
                                        engine_0_lo_mid_decay_MAX);
    block[11] = (uint16_t)r4k_clamp_raw(knob->hi_mid_decay, engine_0_hi_mid_decay_MIN,
                                        engine_0_hi_mid_decay_MAX);
    block[12] =
        (uint16_t)r4k_clamp_raw(knob->hi_decay, engine_0_hi_decay_MIN, engine_0_hi_decay_MAX);
    block[13] =
        (uint16_t)r4k_clamp_raw(knob->lo_xover, engine_0_lo_xover_MIN, engine_0_lo_xover_MAX);
    block[14] =
        (uint16_t)r4k_clamp_raw(knob->mid_xover, engine_0_mid_xover_MIN, engine_0_mid_xover_MAX);
    block[15] =
        (uint16_t)r4k_clamp_raw(knob->hi_xover, engine_0_hi_xover_MIN, engine_0_hi_xover_MAX);
  }
}

void r4k_vss4ts_setup_apply_link(r4k_vss4ts_setup_raw *raw, unsigned engine,
                                 r4k_vss4ts_link_edit edit) {
  if (raw == NULL || !raw->link || engine >= R4K_VSS4TS_ENGINES) {
    return;
  }
  const r4k_vss4ts_engine_raw *a = &raw->engine[0];
  r4k_vss4ts_engine_raw *b = &raw->engine[1];
  if (engine != 0 && edit != R4K_VSS4TS_LINK_WET && edit != R4K_VSS4TS_LINK_DRY) {
    return;
  }
  switch (edit) {
  case R4K_VSS4TS_LINK_WET:
    b->wet_level = a->wet_level;
    break;
  case R4K_VSS4TS_LINK_DRY:
    b->dry_level = a->dry_level;
    break;
  case R4K_VSS4TS_LINK_TOGGLE:
    *b = *a;
    break;
  case R4K_VSS4TS_LINK_TYPE_BUILD:
    b->reverb_type = a->reverb_type;
    b->build = a->build;
    break;
  case R4K_VSS4TS_LINK_DECAY:
    b->decay = a->decay;
    break;
  case R4K_VSS4TS_LINK_PRE_DELAY:
    b->pre_delay = a->pre_delay;
    break;
  case R4K_VSS4TS_LINK_INPUT_TONE:
    b->lo_cut = a->lo_cut;
    b->lo_damp = a->lo_damp;
    b->hi_cut = a->hi_cut;
    break;
  case R4K_VSS4TS_LINK_DECAY_SHAPE:
    b->diffuse = a->diffuse;
    b->hi_soften = a->hi_soften;
    b->lo_decay = a->lo_decay;
    b->lo_mid_decay = a->lo_mid_decay;
    b->hi_mid_decay = a->hi_mid_decay;
    b->hi_decay = a->hi_decay;
    b->lo_xover = a->lo_xover;
    b->mid_xover = a->mid_xover;
    b->hi_xover = a->hi_xover;
    break;
  default:
    break;
  }
}

int r4k_vss4ts_setup_config(const r4k_context *context, const r4k_vss4ts_setup_raw *raw,
                            r4k_vss4ts_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  r4k_vss4ts_preset preset;
  vss4ts_setup_record(&preset, raw);
  if (r4k_vss4ts_config_build(config, &preset, rate) != R4K_VSS4_OK) {
    return -1;
  }
  for (unsigned engine = 0; engine < R4K_CHANNELS; ++engine) {
    const r4k_vss4ts_engine_raw *knob = &raw->engine[engine];
    const int wet_level =
        r4k_clamp_raw(knob->wet_level, engine_0_wet_level_MIN, engine_0_wet_level_MAX);
    const int dry_level =
        r4k_clamp_raw(knob->dry_level, engine_0_dry_level_MIN, engine_0_dry_level_MAX);
    const float wet_db = r4k_swf_add(r4k_swf_level_db(wet_level), -3.0f);
    const float dry_db = r4k_swf_mixer_db(dry_level);
    config->wet[engine] =
        wet_level <= engine_0_wet_level_MIN
            ? 0
            : r4k_swf_q23(r4k_swf_mul(-r4k_vss4_level_gain(wet_db), 0x1.6a09e6p-1f));
    config->dry[engine] =
        dry_level <= engine_0_dry_level_MIN ? 0 : r4k_swf_q23(-r4k_vss4_level_gain(dry_db));
  }
  return 0;
}

void r4k_vss4ts_state_boot(r4k_vss4_core_state *state, unsigned hz) {
  if (state == NULL) {
    return;
  }
  r4k_vss4ts_boot_emit(r4k_vss4_core_stage_state, state, hz);
}
