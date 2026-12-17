/* Reverb 4000 NonLin2 setup: the H8 preset loader at 0x043ae2 and the
 * coefficient designers it calls, translated to C17. The payload decoder and
 * the write-for-write translation stay available to the reference harness;
 * hosts use r4k_nonlin2_setup_config.
 *
 * The firmware's load routine copies the preset's thirty payload bytes into
 * its parameter block at 0x21ed10 and then runs, in order, the init nodes
 * (0x0452e2), the rate table builder (0x043d2a), the trims, the gain law
 * (0x0440c0), the envelope (0x044152), the character curve (0x044438), the
 * time constants (0x044a64), the diffusion stages (0x044b8a), the diffusion
 * taps (0x044e30) and the pre-delay (0x04512a). This module resolves the same
 * words directly.
 */
#include "r4k_nonlin2_setup.h"
#include "r4k_tables.h"

#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_nonlin2_internal.h"
#include "r4k_swf.h"

static float nonlin2_negate(float value) { return -value; }

static int32_t nonlin2_truncate(float value) { return (int32_t)value; }

static float nonlin2_float_bits(uint32_t bits) {
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static uint32_t nonlin2_word16(const uint32_t packed[16], unsigned offset) {
  const uint32_t pair = packed[offset / 4];
  return (pair >> (16 * (1 - (offset / 2) % 2))) & 0xffffu;
}

static uint16_t nonlin2_value_word(const r4k_nonlin2_preset *preset, unsigned index) {
  return preset->word[index];
}

static int16_t nonlin2_value_signed(const r4k_nonlin2_preset *preset, unsigned index) {
  return (int16_t)preset->word[index];
}

enum {
  NONLIN2_RATE_44_1 = 0,
  NONLIN2_RATE_48 = 1,
  NONLIN2_RATE_88_2 = 2,
  NONLIN2_RATE_96 = 3,
  NONLIN2_RATE_INVALID = 4,
};

static unsigned nonlin2_rate_from_hz(unsigned rate_hz) {
  switch (rate_hz) {
  case 44100:
    return NONLIN2_RATE_44_1;
  case 48000:
    return NONLIN2_RATE_48;
  case 88200:
    return NONLIN2_RATE_88_2;
  case 96000:
    return NONLIN2_RATE_96;
  default:
    return NONLIN2_RATE_INVALID;
  }
}

void r4k_nonlin2_params_decode(r4k_nonlin2_preset *preset,
                               const uint8_t payload[R4K_NONLIN2_PAYLOAD_BYTES]) {
  for (unsigned i = 0; i < R4K_NONLIN2_PARAM_WORDS; ++i) {
    preset->word[i] = (uint16_t)((uint16_t)payload[2 * i] << 8 | payload[2 * i + 1]);
  }
}

void r4k_nonlin2_params_record(r4k_nonlin2_preset *preset,
                               const uint8_t record[R4K_NONLIN2_RECORD_BYTES]) {
  r4k_nonlin2_params_decode(preset, record + R4K_NONLIN2_RECORD_VALUES);
}

void r4k_nonlin2_params_raw(const r4k_nonlin2_preset *preset, r4k_nonlin2_setup_raw *raw) {
  *raw = (r4k_nonlin2_setup_raw){
      .attack = nonlin2_value_signed(preset, 5),
      .hold = nonlin2_value_signed(preset, 6),
      .release = nonlin2_value_signed(preset, 7),
      .pre_delay = nonlin2_value_signed(preset, 4),
      .style = nonlin2_value_signed(preset, 10),
      .diffuse = nonlin2_value_signed(preset, 11),
      .width = nonlin2_value_signed(preset, 14),
      .lo_cut = nonlin2_value_signed(preset, 8),
      .hi_cut = nonlin2_value_signed(preset, 9),
      .twist_type = nonlin2_value_signed(preset, 12),
      .twist_ratio = nonlin2_value_signed(preset, 13),
      .wet_level = nonlin2_value_signed(preset, 3),
      .dry_level = nonlin2_value_signed(preset, 2),
  };
}
/* A-struct field +0xa4 (base coefficient) per character index. */
static const float k_nonlin2_character[20] = {
    0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0,
    0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0,
    0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0,
    0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0,
    0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p+0,
};

static const uint8_t k_nonlin2_stage_block_index[20] = {0, 2, 2, 1, 1, 1, 2, 1, 2, 1,
                                                        1, 1, 2, 0, 0, 2, 1, 3, 2, 0};

/* 0x452e2, run from the init and again from the load entry. */
static void nonlin2_init_nodes(r4k_nonlin2_emit emit, void *context, bool dual) {
  emit(context, R4K_NONLIN2_Y_SPACE, 0x100, 0x610);
  emit(context, R4K_NONLIN2_X_SPACE, 0x009, 0x180000);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x00e, 0);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x101, 0x00a);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x102, 0x1a0000);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x103, 0x10b);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x104, 0x11e);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x105, 0x11c);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x106, 0x1a8000);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x107, 0x1b0000);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x108, 0x00f);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x109, 0x100);
  emit(context, R4K_NONLIN2_X_SPACE, 0x00a, dual ? 1 : 0);
}

/* 0x43d2a: the half-band table for the rate family. The host writes the count
 * to Y:0x304 and the taps to Y:0x305, then half the count to X:0x4c8 and all
 * taps again to X:0x4c9. */
static void nonlin2_halfband(r4k_nonlin2_emit emit, void *context, unsigned rate) {
  const bool family_48 = rate == NONLIN2_RATE_48 || rate == NONLIN2_RATE_96;
  const int32_t *taps = family_48 ? r4k_tables_nonlin2_halfband_48 : r4k_tables_nonlin2_halfband_44;
  const unsigned count = family_48 ? 110 : 150;
  emit(context, R4K_NONLIN2_Y_SPACE, 0x304, (int32_t)count);
  for (unsigned i = 0; i < count; ++i) {
    emit(context, R4K_NONLIN2_Y_SPACE, 0x305 + i, taps[i]);
  }
  emit(context, R4K_NONLIN2_X_SPACE, 0x4c8, (int32_t)count / 2);
  for (unsigned i = 0; i < count; ++i) {
    emit(context, R4K_NONLIN2_X_SPACE, 0x4c9 + i, taps[i]);
  }
}

/* The six System Default trim words the shared H8 trim path writes before the
 * algorithm nodes: ramp targets for Y:0x508/0x50a/0x50c plus Y:0x548. They are
 * identical for every factory preset and rate (verified over 104 H8 runs). */
static void nonlin2_trims(r4k_nonlin2_emit emit, void *context) {
  static const int32_t ramp[5] = {0x09278b, 0x09278b, 0xef7bbe, 0xef7bbe, 0x800000};
  for (unsigned i = 0; i < 5; ++i) {
    emit(context, R4K_NONLIN2_Y_SPACE, 0x518 + i, ramp[i]);
  }
  emit(context, R4K_NONLIN2_Y_SPACE, 0x548, 0x0f9e4a);
}

/* The knob windows the firmware's accessor clamps to. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_NONLIN2_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static void nonlin2_gains(r4k_nonlin2_emit emit, void *context, int wet_level, int dry_level) {
  const int32_t wet = r4k_tables_nonlin2_level_gain[wet_level - wet_level_MIN];
  const int32_t dry = r4k_tables_nonlin2_level_gain[dry_level - dry_level_MIN];
  const int32_t gain[] = {-0x400000, -0x400000, wet, dry, wet, dry};
  for (unsigned i = 0; i < sizeof(gain) / sizeof(*gain); i++) {
    emit(context, R4K_NONLIN2_Y_SPACE, 0x510 + i, gain[i]);
  }
}

/* 0x44e30: the forty pair-weighted diffusion taps in Y:0x10b..0x15a. The
 * character index only selects the table; the scaling is already folded in. */
static bool nonlin2_diffusion(r4k_nonlin2_emit emit, void *context,
                              const r4k_nonlin2_preset *preset) {
  const unsigned character = nonlin2_value_word(preset, 12);
  if (character >= 20) {
    return false;
  }
  for (unsigned i = 0; i < 40; ++i) {
    emit(context, R4K_NONLIN2_Y_SPACE, 0x10b + 2 * i, r4k_tables_nonlin2_diffusion[character][i]);
    emit(context, R4K_NONLIN2_Y_SPACE, 0x10c + 2 * i, r4k_tables_nonlin2_diffusion[character][i]);
  }
  return true;
}

/* 0x44152: envelope shape into Y:0x273 and the two-value follow pair into
 * Y:0x15b. Word 12 selects the character coefficient at A[p12]+0xa4, words 13
 * and 14 are the two time controls. */
static bool nonlin2_envelope(r4k_nonlin2_emit emit, void *context,
                             const r4k_nonlin2_preset *preset) {
  const unsigned character = nonlin2_value_word(preset, 12);
  if (character >= 20) {
    return false;
  }
  const float coefficient = k_nonlin2_character[character];
  const int16_t p13 = nonlin2_value_signed(preset, 13);
  const int16_t p14 = nonlin2_value_signed(preset, 14);
  const float half = r4k_swf_div((float)p14, 2.0f);
  const float rise = r4k_swf_div(r4k_swf_add(half, 50.0f), 100.0f);
  const float fall = r4k_swf_div(r4k_swf_add(nonlin2_negate(half), 50.0f), 100.0f);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x273, r4k_swf_q23(rise));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x274, r4k_swf_q23(fall));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x275, r4k_swf_q23(fall));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x276, r4k_swf_q23(rise));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x277, 0);
  /* The H8 uploads six words but initializes four. The fifth slot holds a stale
   * host stack word that tracks half the preset's word 3 Wet value; for the
   * three -6 factory presets that is -3.0 and its low 24 bits land here. */
  int32_t stale = 0;
  if (nonlin2_value_word(preset, 3) != 0) {
    const float wet_half = r4k_swf_mul((float)nonlin2_value_signed(preset, 3), 0.5f);
    uint32_t bits;
    memcpy(&bits, &wet_half, sizeof(bits));
    stale = (int32_t)(bits & 0xffffffu);
  }
  emit(context, R4K_NONLIN2_Y_SPACE, 0x278, stale);
  const float head = r4k_swf_div(r4k_swf_add(nonlin2_negate((float)p13), 100.0f), 100.0f);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x15b, r4k_swf_q23(r4k_swf_mul(head, coefficient)));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x15c, r4k_swf_q23(r4k_swf_div((float)p13, 100.0f)));
  return true;
}

/* 0x44a64: one-pole times from the 0x4549c curve, into Y:0x15d. The first pair
 * comes from word 8, the second from word 9.
 * shortcut: the curve table covers parameter values 0..255; a larger or
 * negative word clamps to the table end. Factory presets stay below 222. */
static void nonlin2_time(r4k_nonlin2_emit emit, void *context, const r4k_nonlin2_preset *preset,
                         float rate, float minus_two_pi) {
  const unsigned slow = nonlin2_value_word(preset, 8) > 255 ? 255 : nonlin2_value_word(preset, 8);
  const unsigned fast = nonlin2_value_word(preset, 9) > 255 ? 255 : nonlin2_value_word(preset, 9);
  const float g_slow = nonlin2_float_bits(r4k_tables_nonlin2_curve[slow]);
  const float g_fast = nonlin2_float_bits(r4k_tables_nonlin2_curve[fast]);
  const float slow_time = r4k_swf_exp(r4k_swf_div(r4k_swf_mul(g_slow, minus_two_pi), rate));
  const float fast_time = r4k_swf_exp(r4k_swf_div(r4k_swf_mul(g_fast, minus_two_pi), rate));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x15d, r4k_swf_q23(slow_time));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x15e, r4k_swf_q23(r4k_swf_sub(1.0f, slow_time)));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x15f, r4k_swf_q23(fast_time));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x160, r4k_swf_q23(r4k_swf_sub(1.0f, fast_time)));
  emit(context, R4K_NONLIN2_Y_SPACE, 0x161, 0);
  emit(context, R4K_NONLIN2_Y_SPACE, 0x162, -0x800000);
}

/* 0x44b8a: eight diffusion stages. The block selected by word 10 carries the
 * stage offsets, enable indices and target values. A stage turns off when word
 * 11 is zero, its index reaches 100 or its target is not positive; a disabled
 * stage uploads offset 1, gain 0 and a flat 1.0 complement. */
static bool nonlin2_stages(r4k_nonlin2_emit emit, void *context, const r4k_nonlin2_preset *preset) {
  const unsigned index = nonlin2_value_word(preset, 10);
  const unsigned spread = nonlin2_value_word(preset, 11);
  if (index >= 20) {
    return false;
  }
  const uint32_t *block = r4k_tables_nonlin2_stage_blocks[k_nonlin2_stage_block_index[index]];
  int32_t offsets[8];
  for (unsigned stage = 0; stage < 8; ++stage) {
    const unsigned position = nonlin2_word16(block, 0x10 + 2 * stage);
    const float target = nonlin2_float_bits(block[8 + stage]);
    bool enabled = spread != 0 && position < 100 && (int32_t)block[8 + stage] > 0;
    float amount = 0.0f;
    if (enabled) {
      const float fraction = r4k_swf_mul((float)position, 0.01f);
      const float remaining = r4k_swf_sub(1.0f, fraction);
      const float scaled = r4k_swf_div(target, remaining);
      const float wanted = r4k_swf_mul((float)spread, 0.01f);
      amount = r4k_swf_sub(r4k_swf_mul(scaled, wanted), r4k_swf_mul(scaled, fraction));
      enabled = amount >= 0.0f;
    }
    if (enabled) {
      offsets[stage] = (int32_t)nonlin2_word16(block, 2 * stage);
      emit(context, R4K_NONLIN2_Y_SPACE, 0x263 + 2 * stage, r4k_swf_q23(amount));
      emit(context, R4K_NONLIN2_Y_SPACE, 0x264 + 2 * stage,
           r4k_swf_q23(r4k_swf_sub(1.0f, r4k_swf_mul(amount, amount))));
    } else {
      offsets[stage] = 1;
      emit(context, R4K_NONLIN2_Y_SPACE, 0x263 + 2 * stage, 0);
      emit(context, R4K_NONLIN2_Y_SPACE, 0x264 + 2 * stage, 0x7fffff);
    }
  }
  emit(context, R4K_NONLIN2_X_SPACE, 0x26e, offsets[0]);
  emit(context, R4K_NONLIN2_X_SPACE, 0x26f, 0x4000);
  for (unsigned stage = 1; stage < 8; ++stage) {
    emit(context, R4K_NONLIN2_X_SPACE, 0x270 + stage - 1, offsets[stage]);
  }
  return true;
}

/* 0x44438: the 128-tap character curve and its two 128-word stage-offset
 * tables. Word 10 selects the position/value blocks, words 5..7 set the three
 * ramp breakpoints in samples. The value pointer does not advance on the zero
 * branch, so the tail values reuse earlier entries. */
static bool nonlin2_character(r4k_nonlin2_emit emit, void *context,
                              const r4k_nonlin2_preset *preset, float rate_khz) {
  const unsigned layout = nonlin2_value_word(preset, 10);
  if (layout >= 20) {
    return false;
  }
  const uint16_t *positions = r4k_tables_nonlin2_curve_positions[layout];
  const uint32_t *values_bits = r4k_tables_nonlin2_curve_values[layout];
  const int32_t p11 = nonlin2_value_signed(preset, 5);
  const int32_t p12 = nonlin2_value_signed(preset, 6);
  const int32_t p13 = nonlin2_value_signed(preset, 7);
  const int32_t start = nonlin2_truncate(r4k_swf_mul((float)p11, rate_khz));
  const int32_t middle = nonlin2_truncate(r4k_swf_mul((float)(p11 + p12), rate_khz));
  const int32_t end = nonlin2_truncate(r4k_swf_mul((float)(p11 + p12 + p13), rate_khz));
  float curve[128];
  unsigned value_index = 0;
  for (unsigned i = 0; i < 128; ++i) {
    const int32_t position = (int32_t)positions[2 * i];
    float value = 0.0f;
    if (position < start) {
      if (start > 0) {
        value = r4k_swf_mul(r4k_swf_div((float)position, (float)start),
                            nonlin2_float_bits(values_bits[value_index]));
      }
      ++value_index;
    } else if (position <= middle) {
      value = nonlin2_float_bits(values_bits[value_index]);
      ++value_index;
    } else if (position <= end && end > middle) {
      value = r4k_swf_mul(r4k_swf_div((float)(end - position), (float)(end - middle)),
                          nonlin2_float_bits(values_bits[value_index]));
      ++value_index;
    }
    curve[i] = value;
  }
  for (unsigned i = 0; i < 64; ++i) {
    const int32_t first = r4k_swf_q23(r4k_swf_mul(curve[2 * i], 0.5f));
    const int32_t second = r4k_swf_q23(r4k_swf_mul(curve[2 * i + 1], 0.5f));
    emit(context, R4K_NONLIN2_Y_SPACE, 0x163 + 2 * i, first);
    emit(context, R4K_NONLIN2_Y_SPACE, 0x164 + 2 * i, first);
    emit(context, R4K_NONLIN2_Y_SPACE, 0x1e3 + 2 * i, second);
    emit(context, R4K_NONLIN2_Y_SPACE, 0x1e4 + 2 * i, second);
  }
  int32_t channel[2][128];
  for (unsigned ch = 0; ch < 2; ++ch) {
    for (unsigned i = 0; i < 64; ++i) {
      channel[ch][2 * i] = positions[4 * i + 2 * ch];
      channel[ch][2 * i + 1] = positions[4 * i + 2 * ch + 1];
    }
  }
  for (unsigned ch = 0; ch < 2; ++ch) {
    const int32_t *line = channel[ch];
    const unsigned base = 0x16e + 128 * ch;
    if (ch == 0) {
      emit(context, R4K_NONLIN2_X_SPACE, base + 0, line[0]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 1, line[1]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 2, line[2]);
    } else {
      emit(context, R4K_NONLIN2_X_SPACE, base + 0, line[0] - channel[0][125]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 1, line[1] - channel[0][126]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 2, line[2] - channel[0][127]);
    }
    for (unsigned k = 1; k <= 41; ++k) {
      emit(context, R4K_NONLIN2_X_SPACE, base + 3 * k, line[3 * k] - line[3 * k - 3]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 3 * k + 1, line[3 * k + 1] - line[3 * k - 2]);
      emit(context, R4K_NONLIN2_X_SPACE, base + 3 * k + 2, line[3 * k + 2] - line[3 * k - 1]);
    }
    emit(context, R4K_NONLIN2_X_SPACE, base + 126, line[126] - line[123]);
    emit(context, R4K_NONLIN2_X_SPACE, base + 127, line[127] - line[124]);
  }
  return true;
}

/* 0x44e30: the 80 stage offsets X:0x11e..0x16d. The character index selects
 * the packed q/p word pairs; each word is a difference between two entries of
 * the interleaved q/p sequence. */
static int32_t nonlin2_offset_word(const uint16_t *low, const uint16_t *high, unsigned index) {
  return (index & 1u) != 0 ? (int32_t)high[index / 2] : (int32_t)low[index / 2];
}

static bool nonlin2_diffusion_offsets(r4k_nonlin2_emit emit, void *context,
                                      const r4k_nonlin2_preset *preset) {
  const unsigned character = nonlin2_value_word(preset, 12);
  if (character >= 20) {
    return false;
  }
  const uint16_t *low = r4k_tables_nonlin2_offset_q[character];
  const uint16_t *high = r4k_tables_nonlin2_offset_p[character];
  emit(context, R4K_NONLIN2_X_SPACE, 0x11e, nonlin2_offset_word(low, high, 0));
  emit(context, R4K_NONLIN2_X_SPACE, 0x11f, nonlin2_offset_word(low, high, 1));
  emit(context, R4K_NONLIN2_X_SPACE, 0x120, nonlin2_offset_word(low, high, 2));
  for (unsigned k = 1; k <= 25; ++k) {
    emit(context, R4K_NONLIN2_X_SPACE, 0x11e + 3 * k,
         nonlin2_offset_word(low, high, 3 * k) - nonlin2_offset_word(low, high, 3 * k - 3));
    emit(context, R4K_NONLIN2_X_SPACE, 0x11f + 3 * k,
         nonlin2_offset_word(low, high, 3 * k + 1) - nonlin2_offset_word(low, high, 3 * k - 2));
    emit(context, R4K_NONLIN2_X_SPACE, 0x120 + 3 * k,
         nonlin2_offset_word(low, high, 3 * k + 2) - nonlin2_offset_word(low, high, 3 * k - 1));
  }
  emit(context, R4K_NONLIN2_X_SPACE, 0x16c,
       nonlin2_offset_word(low, high, 78) - nonlin2_offset_word(low, high, 75));
  emit(context, R4K_NONLIN2_X_SPACE, 0x16d,
       nonlin2_offset_word(low, high, 79) - nonlin2_offset_word(low, high, 76));
  return true;
}

/* 0x4512a: the pre-delay the host uploads to Y:0xd, word 4 times the sample
 * rate in kHz, capped at 120000 samples. */
static void nonlin2_predelay(r4k_nonlin2_emit emit, void *context, const r4k_nonlin2_preset *preset,
                             float rate_khz) {
  const int16_t predelay = nonlin2_value_signed(preset, 4);
  int32_t samples = nonlin2_truncate(r4k_swf_mul((float)predelay, rate_khz));
  if (samples > 120000) {
    samples = 120000;
  }
  emit(context, R4K_NONLIN2_Y_SPACE, 0x00d, samples);
}

static int nonlin2_params_configure(const r4k_nonlin2_preset *preset, unsigned hz,
                                    r4k_nonlin2_emit emit, void *context) {
  const unsigned rate = nonlin2_rate_from_hz(hz);
  if (preset == NULL || emit == NULL || rate == NONLIN2_RATE_INVALID) {
    return -1;
  }
  /* 0x4e584 reports the rate in 100 Hz units; 0x43c74 picks the near family
   * and flags rates above 48 kHz as dual. */
  static const unsigned units[4] = {441, 480, 882, 960};
  static const float nominal[4] = {44100.0f, 48000.0f, 44100.0f, 48000.0f};
  const unsigned rate_units = units[rate];
  const float rate_float = nominal[rate];
  const float minus_two_pi = -0x1.921fb6p+2f;

  nonlin2_init_nodes(emit, context, rate_units > 480);
  nonlin2_halfband(emit, context, rate);
  nonlin2_trims(emit, context);
  nonlin2_gains(emit, context, nonlin2_value_signed(preset, 3), nonlin2_value_signed(preset, 2));
  if (!nonlin2_diffusion(emit, context, preset)) {
    return -1;
  }
  if (!nonlin2_envelope(emit, context, preset)) {
    return -1;
  }
  nonlin2_time(emit, context, preset, rate_float, minus_two_pi);
  if (!nonlin2_stages(emit, context, preset)) {
    return -1;
  }
  if (!nonlin2_character(emit, context, preset, r4k_swf_div(rate_float, 1000.0f))) {
    return -1;
  }
  if (!nonlin2_diffusion_offsets(emit, context, preset)) {
    return -1;
  }
  nonlin2_predelay(emit, context, preset, r4k_swf_div((float)rate_units, 10.0f));
  return 0;
}

const r4k_nonlin2_coef_span r4k_nonlin2_coef_spans[R4K_NONLIN2_COEF_SPANS] = {
    {0x009, R4K_NONLIN2_LONG_START, 2, false},
    {0x11e, R4K_NONLIN2_DIFFUSER_OFFSETS, 80, false},
    {0x16e, R4K_NONLIN2_ENVELOPE_OFFSETS, 256, false},
    {0x26e, R4K_NONLIN2_LATE_OFFSETS, 9, false},
    {0x4c8, R4K_NONLIN2_INTERPOLATOR, 151, false},
    {0x00d, R4K_NONLIN2_PRE_DELAY, 2, true},
    {0x100, R4K_NONLIN2_DIFFUSER_LAYOUT, 10, true},
    {0x10b, R4K_NONLIN2_DIFFUSER, 80, true},
    {0x15b, R4K_NONLIN2_ENVELOPE_RATES, 8, true},
    {0x163, R4K_NONLIN2_ENVELOPE_LEVELS, 256, true},
    {0x263, R4K_NONLIN2_LATE_FILTER, 22, true},
    {0x304, R4K_NONLIN2_DECIMATOR, 151, true},
    {0x510, R4K_NONLIN2_GAIN_TARGETS, 6, true},
    {0x518, R4K_NONLIN2_LEVEL_TRIMS, 5, true},
    {0x548, R4K_NONLIN2_OUTPUT_FILTER, 1, true},
};

typedef struct {
  r4k_nonlin2_config *config;
  bool ok;
} nonlin2_builder;

static void nonlin2_builder_emit(void *context, int space, uint32_t address, int32_t word) {
  nonlin2_builder *builder = context;
  const unsigned index = r4k_nonlin2_coef_index(space == R4K_NONLIN2_Y_SPACE, address);
  if (index >= R4K_NONLIN2_COEFS) {
    builder->ok = false;
    return;
  }
  builder->config->coef[index] = r4k_s24((uint32_t)word);
}

int r4k_nonlin2_setup_config(const r4k_context *context, const r4k_nonlin2_setup_raw *raw,
                             r4k_nonlin2_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  r4k_nonlin2_preset preset = {0};
  const int dry_level = r4k_clamp_raw(raw->dry_level, dry_level_MIN, dry_level_MAX);
  preset.word[2] = (uint16_t)(int16_t)(raw->dry_enabled ? dry_level : dry_level_MIN);
  preset.word[3] = (uint16_t)(int16_t)r4k_clamp_raw(raw->wet_level, wet_level_MIN, wet_level_MAX);
  preset.word[4] = (uint16_t)(int16_t)r4k_clamp_raw(raw->pre_delay, pre_delay_MIN, pre_delay_MAX);
  int attack = r4k_clamp_raw(raw->attack, attack_MIN, attack_MAX);
  const int hold = r4k_clamp_raw(raw->hold, hold_MIN, hold_MAX);
  const int release = r4k_clamp_raw(raw->release, release_MIN, release_MAX);
  /* Attack is checked first, so it absorbs any excess, including below zero. */
  const int room = attack_MAX - hold - release;
  if (attack > room) {
    attack = room;
  }
  preset.word[5] = (uint16_t)(int16_t)attack;
  preset.word[6] = (uint16_t)(int16_t)hold;
  preset.word[7] = (uint16_t)(int16_t)release;
  preset.word[8] = (uint16_t)(int16_t)r4k_clamp_raw(raw->lo_cut, lo_cut_MIN, lo_cut_MAX);
  preset.word[9] = (uint16_t)(int16_t)r4k_clamp_raw(raw->hi_cut, hi_cut_MIN, hi_cut_MAX);
  preset.word[10] = (uint16_t)(int16_t)r4k_clamp_raw(raw->style, style_MIN, style_MAX);
  preset.word[11] = (uint16_t)(int16_t)r4k_clamp_raw(raw->diffuse, diffuse_MIN, diffuse_MAX);
  preset.word[12] =
      (uint16_t)(int16_t)r4k_clamp_raw(raw->twist_type, twist_type_MIN, twist_type_MAX);
  preset.word[13] =
      (uint16_t)(int16_t)r4k_clamp_raw(raw->twist_ratio, twist_ratio_MIN, twist_ratio_MAX);
  preset.word[14] = (uint16_t)(int16_t)r4k_clamp_raw(raw->width, width_MIN, width_MAX);

  memset(config, 0, sizeof(*config));
  config->sample_rate = rate;
  nonlin2_builder builder = {.config = config, .ok = true};
  if (nonlin2_params_configure(&preset, rate, nonlin2_builder_emit, &builder) != 0 || !builder.ok) {
    return -1;
  }
  return 0;
}
