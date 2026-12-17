/* Reverb 4000 VSS-4 setup: the preset record the host reads and the words its
 * load stages, then the named knobs that fill it.
 *
 *   P:0x252a0   the boot registers and the mixer defaults every load restores
 *   P:0x2af02   the early and reverb level words and the predelay gain
 *   P:0x2856a   the long filter bank (r4k_vss4_long_emit)
 *   P:0x2e53c   the modulation ring's line tables and their level words
 *   P:0x29c1c   the diffusion slots and the feedback pair of both tanks
 *   P:0x2b1c0   the reflection modulation's profiles
 *   P:0x2a...   the decay coefficients of the seven line lengths
 *   P:0x26720   the early filters and the short output trims
 *   P:0x2a8a0   the diffuse field's raised-cosine window
 *   P:0x2a1c8   the tap descriptors' gains, from the location's geometry
 *   P:0x2c728   the tank program, and P:0x2c3e8 its tail block
 *
 * A config holds the words one preset stages, in the order the load writes
 * them, and the reflection plan its two source positions select. Program memory
 * stays out: the native tank runs the C translation of the same text, and the
 * reference test builds it on its own. The words no knob selects are
 * r4k_vss4_boot_emit()'s, which state_init stages once.
 */
#include "r4k_vss4_setup.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_swf.h"
#include "r4k_tables.h"
#include "r4k_vss4_internal.h"

#define COUNT(array) (unsigned)(sizeof(array) / sizeof(*array))

static float vss4_from_bits(uint32_t bits) {
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

static uint32_t vss4_to_bits(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  return bits;
}

static int vss4_param(const r4k_vss4_preset *preset, unsigned word) {
  return (int16_t)preset->word[word];
}

/* The knob windows: the manual's ranges and, where the load accepts more, the
 * windows its own formulas vss4_clamp to. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_VSS4_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* The group layout of the single and double images: the only place the load's
 * firmware addresses appear. The values live in config->coef[] at `index`. */
const r4k_vss4_coef_span r4k_vss4_coef_spans[] = {
    /* X space */
    {0x00c, R4K_VSS4_MOD_FLAGS, {2, 2, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x010, R4K_VSS4_GROUP_FLAG, {1, 0, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x018, R4K_VSS4_GROUP_FLAG, {0, 1, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x0d0, R4K_VSS4_MOD_LEVEL, {4, 4, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x0d4, R4K_VSS4_REFLECT_PHASE, {1, 1, 0}, 2, 14, R4K_VSS4_X_SPACE},
    {0x0d5, R4K_VSS4_REFLECT_DELAY, {1, 1, 0}, 2, 14, R4K_VSS4_X_SPACE},
    {0x0f0, R4K_VSS4_REFLECT_INCREMENT, {14, 14, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x400, R4K_VSS4_REFLECT_RING, {14, 0, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x500, R4K_VSS4_REFLECT_RING, {0, 14, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x43b, R4K_VSS4_TAP_GAIN, {120, 0, 0}, 0, 1, R4K_VSS4_X_SPACE},
    {0x53b, R4K_VSS4_TAP_GAIN, {0, 60, 0}, 0, 1, R4K_VSS4_X_SPACE},
    /* Y space */
    {0x041, R4K_VSS4_MOD_INPUT, {24, 24, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x05b, R4K_VSS4_MOD_OFFSET, {4, 4, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x05f, R4K_VSS4_FEEDBACK, {6, 6, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x065, R4K_VSS4_DIFFUSION, {6, 6, 0}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x06b, R4K_VSS4_LINE_FILTER, {10, 10, 0}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x075, R4K_VSS4_DIFFUSION_POLARITY, {1, 1, 0}, 17, 14, R4K_VSS4_Y_SPACE},
    {0x153, R4K_VSS4_LINE_LEVEL, {6, 6, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x159, R4K_VSS4_FEEDBACK_PAIR, {4, 4, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x15d, R4K_VSS4_MOD_RAMP, {2, 2, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x160, R4K_VSS4_MOD_CURSOR, {7, 7, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x167, R4K_VSS4_MOD_LINE, {34, 34, 0}, 0x23, 2, R4K_VSS4_Y_SPACE},
    {0x400, R4K_VSS4_MOD_MIRROR, {7, 0, 0}, 7, 2, R4K_VSS4_Y_SPACE},
    {0x500, R4K_VSS4_MOD_MIRROR, {0, 7, 0}, 7, 2, R4K_VSS4_Y_SPACE},
    {0x1ad, R4K_VSS4_TANK_POINTER, {2, 2, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1db, R4K_VSS4_PREDELAY, {2, 1, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1dc, R4K_VSS4_SHORT_LENGTH, {0, 3, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1dd, R4K_VSS4_SHORT_LENGTH, {6, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1df, R4K_VSS4_SHORT_CORNER, {0, 3, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1e3, R4K_VSS4_SHORT_CORNER, {3, 0, 0}, 0x1e, 2, R4K_VSS4_Y_SPACE},
    {0x1fa, R4K_VSS4_SHORT_LEVEL, {0, 3, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1fd, R4K_VSS4_SHORT_WRITER, {0, 6, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1fe, R4K_VSS4_SHORT_LEVEL, {3, 0, 0}, 0x1e, 2, R4K_VSS4_Y_SPACE},
    {0x20b, R4K_VSS4_LEVEL, {0, 2, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x20d, R4K_VSS4_PREDELAY_GAIN, {0, 1, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x20e, R4K_VSS4_TAP_OFFSET, {0, 60, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x21f, R4K_VSS4_SHORT_WRITER, {12, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x233, R4K_VSS4_LEVEL, {2, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x235, R4K_VSS4_PREDELAY_GAIN, {2, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x237, R4K_VSS4_TAP_OFFSET, {120, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x43b, R4K_VSS4_TAP_GAIN, {120, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x53b, R4K_VSS4_TAP_GAIN, {0, 60, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x600, R4K_VSS4_WINDOW, {256, 0, 0}, 0, 1, R4K_VSS4_Y_SPACE},
    {0x1b0100, R4K_VSS4_WINDOW, {0, 256, 0}, 0, 1, R4K_VSS4_Y_SPACE},
};
const unsigned r4k_vss4_coef_span_count =
    (unsigned)(sizeof(r4k_vss4_coef_spans) / sizeof(*r4k_vss4_coef_spans));

/* The decoder's own state: the X:0x11E block the load stages before X:0x0005
 * asks the image to copy it into Y. */
typedef struct {
  r4k_vss4_config *config;
  r4k_vss4_image image;
  bool overflow;
  int32_t stage[R4K_VSS4_STAGE_DATA + R4K_VSS4_SHORT_WORDS - 1 - R4K_VSS4_STAGE_BASE + 1];
  uint32_t destination;
} r4k_vss4_decoder;

/* One staged word into the group the tables name. */
static bool vss4_stage_coef(r4k_vss4_config *config, r4k_vss4_image image, unsigned space,
                            uint32_t address, int32_t value) {
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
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

/* X:0x0005 closes one staged block; the destination names the round it holds. */
static void vss4_stage_commit(r4k_vss4_decoder *decoder) {
  const int32_t *block = decoder->stage;
  const int32_t count = block[R4K_VSS4_STAGE_COUNT - R4K_VSS4_STAGE_BASE];
  if (count == R4K_VSS4_SHORT_WORDS) {
    for (unsigned stage = 0; stage < r4k_vss4_short_stages(decoder->image); ++stage) {
      if (decoder->destination == r4k_vss4_short_destination(decoder->image, stage)) {
        for (unsigned i = 0; i < R4K_VSS4_SHORT_WORDS; ++i) {
          decoder->config->short_stage[stage][i] = block[i == 0 ? 0 : i + 1];
        }
        return;
      }
    }
  } else if (count == R4K_VSS4_TRIM_WORDS) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      if (decoder->destination == r4k_vss4_trim_destination(decoder->image, channel)) {
        decoder->config->trim_stage[channel][0] = block[0];
        decoder->config->trim_stage[channel][1] = block[R4K_VSS4_STAGE_DATA - R4K_VSS4_STAGE_BASE];
        return;
      }
    }
  }
  decoder->overflow = true;
}

static void vss4_stage_config(void *context, unsigned space, uint32_t address, uint32_t word) {
  r4k_vss4_decoder *decoder = context;
  if (space == R4K_VSS4_P_SPACE) {
    return;
  }
  const int32_t value = r4k_s24(word);
  if (space == R4K_VSS4_X_SPACE && address >= R4K_VSS4_STAGE_BASE &&
      address <= R4K_VSS4_STAGE_DATA + R4K_VSS4_SHORT_WORDS - 1) {
    decoder->stage[address - R4K_VSS4_STAGE_BASE] = value;
    return;
  }
  if (space == R4K_VSS4_X_SPACE && address == R4K_VSS4_STAGE_DESTINATION) {
    decoder->destination = (uint32_t)value;
    return;
  }
  if (space == R4K_VSS4_X_SPACE && address == R4K_VSS4_STAGE_HANDSHAKE) {
    vss4_stage_commit(decoder);
    return;
  }
  if (vss4_stage_coef(decoder->config, decoder->image, space, address, value)) {
    return;
  }
  decoder->overflow = true;
}

/* Emits one config's words in the load's own order, for the fixtures. The
 * staged Y copies are not part of the write log, so only the X block appears. */
void r4k_vss4_config_emit(const r4k_vss4_config *config, r4k_vss4_emit emit, void *context) {
  if (config == NULL || emit == NULL) {
    return;
  }
  const r4k_vss4_image image = r4k_vss4_config_image(config->sample_rate);
  for (unsigned i = 0; i < r4k_vss4_coef_span_count; ++i) {
    const r4k_vss4_coef_span *span = &r4k_vss4_coef_spans[i];
    const unsigned words = span->words[image];
    if (words == 0) {
      continue;
    }
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      for (unsigned word = 0; word < words; ++word) {
        emit(context, span->space, span->address + lane * span->stride + word,
             (uint32_t)config->coef[span->index + lane * words + word] & 0xffffffu);
      }
    }
  }
  for (unsigned stage = 0; stage < r4k_vss4_short_stages(image); ++stage) {
    const int32_t *block = config->short_stage[stage];
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_BASE, (uint32_t)block[0] & 0xffffffu);
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_COUNT, R4K_VSS4_SHORT_WORDS);
    for (unsigned i = 1; i < R4K_VSS4_SHORT_WORDS; ++i) {
      emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_DATA + i - 1, (uint32_t)block[i] & 0xffffffu);
    }
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_DESTINATION,
         r4k_vss4_short_destination(image, stage));
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_HANDSHAKE, R4K_VSS4_STAGE_TAG);
  }
  for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_BASE,
         (uint32_t)config->trim_stage[channel][0] & 0xffffffu);
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_COUNT, R4K_VSS4_TRIM_WORDS);
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_DATA,
         (uint32_t)config->trim_stage[channel][1] & 0xffffffu);
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_DESTINATION,
         r4k_vss4_trim_destination(image, channel));
    emit(context, R4K_VSS4_X_SPACE, R4K_VSS4_STAGE_HANDSHAKE, R4K_VSS4_STAGE_TAG);
  }
}

static void vss4_mod_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                          void *context);
static void vss4_diffusion_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                                void *context);
static void vss4_reflect_delay_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                                    void *context);
static void vss4_decay_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                            void *context);
static void vss4_short_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                            void *context);
static void vss4_image_start(r4k_vss4_emit emit, void *context, unsigned sample_rate, bool dual);

enum {
  HZ_44100 = 44100,
  HZ_48000 = 48000,
  HZ_88200 = 88200,
  HZ_96000 = 96000,
  POSITION_SLOTS = 64,
  /* Mac instruction with its operand fetch, x-space and y-space forms. The
   * address register is added in bits 8..9 (x) or 13..14 (y). */
  MAC_FETCH_X = 0xf088d2,
  MAC_FETCH_Y = 0xd09cd2,
  MAC_LAST_X = 0xf080d2,
  MAC_LAST_Y = 0xc09cd2,
  PREFETCH_X = 0xf08813,
  PREFETCH_Y = 0xd09c13,
  /* move y:(r5)+,n0 with the register added in bits 16..17. */
  STEP_MOVE = 0x78dd00,
  /* clr a with a,x:(r3)+: stores the accumulated tap and starts the next one. */
  ACC_RESET = 0x565b13,
  /* mac +y0,x0,a with no operand fetch: the last accumulation of a program. */
  MAC_CLOSE = 0x2000d2,
  /* jmp >$xxxx, the tail block's continuation. */
  JUMP = 0x0c0000,
  TAIL_JUMP_OFFSET = 0x2a,
  TAIL_CYCLES = 8,
  TAIL_MIN_RESET = 0x14,
  SINE_WORDS = 256,
  SINE_441_BASE = 0x0500,
  SINE_882_BASE = 0x1b0000,
  WINDOW_441_BASE = 0x0600,
  WINDOW_882_BASE = 0x1b0100,
};

/* 16-bit words at ROM 0x74c28, indexed by 3 * array + field. Zero means the tap
 * reads Y memory, one means X memory; the rest of the table is the arithmetic
 * that follows it and never reaches the program builder. */
static const uint16_t k_space[] = {
    0x0001, 0x0000, 0x0001, 0x0000, 0x0001, 0x0000, 0x0001, 0x0000, 0x0001,
    0x0000, 0x0001, 0x0000, 0x0000, 0x0000, 0x3f80, 0x0000, 0x0000, 0x0000,
    0x3f33, 0x3333, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,
};

/* The two program addresses and the two tail addresses, per image family.
 * Index 0 is 44.1/48 kHz, index 1 is 88.2/96 kHz. */
typedef struct {
  uint32_t program[2];
  uint32_t tail[2];
} program_layout;

static const program_layout k_layout[2] = {
    {{0x080b, 0x06a9}, {0x090c, 0x07be}},
    {{0x0807, 0x071b}, {0x0892, 0x07ba}},
};

/* ROM 0x4ff98 (sin) and 0x50f16 (cos) share the core at 0x514c2: reduce the
 * angle to quarter turns with 2/pi, fold the fraction into the first quadrant
 * and evaluate one minimax polynomial of the quarter-turn fraction. */
static float vss4_quarter_sine(float turns, unsigned offset) {
  const int whole = (int)turns;
  float fraction = turns - (float)whole;
  const unsigned quadrant = ((unsigned)whole + offset) & 3u;
  if ((quadrant & 1u) != 0) {
    fraction = r4k_swf_add(1.0f, -fraction);
  }
  if (quadrant > 1 && fraction != 0.0f) {
    fraction = -fraction;
  }
  const float square = r4k_swf_mul(fraction, fraction);
  float series = r4k_swf_mul(square, vss4_from_bits(0x391ed7fb));
  series = r4k_swf_add(series, vss4_from_bits(0xbb992665));
  series = r4k_swf_add(r4k_swf_mul(series, square), vss4_from_bits(0x3da33458));
  series = r4k_swf_add(r4k_swf_mul(series, square), vss4_from_bits(0xbf255de1));
  series = r4k_swf_add(r4k_swf_mul(series, square), vss4_from_bits(0x3fc90fdb));
  return r4k_swf_mul(series, fraction);
}

static float vss4_h8_sin(float radians) {
  return vss4_quarter_sine(r4k_swf_mul(fabsf(radians), vss4_from_bits(0x3f22f983)),
                           radians < 0.0f ? 2u : 0u);
}

static float vss4_h8_cos(float radians) {
  return vss4_quarter_sine(r4k_swf_mul(fabsf(radians), vss4_from_bits(0x3f22f983)), 1u);
}

/* ROM 0x2a8a0: a raised-cosine window over the diffuse field, one axis per
 * call. `k` comes from the host's location table (0x7c0d8 records, 0x74c54 for
 * the first entry); the firmware memoises it in 0x21d8a4 and skips the upload
 * when the location and position have not changed. */
static void vss4_emit_window_table(r4k_vss4_emit emit, void *context, bool dual, int k) {
  const uint32_t base = dual ? WINDOW_882_BASE : WINDOW_441_BASE;
  const float width = r4k_swf_div((float)k, 100.0f);
  const float half = r4k_swf_mul(width, 0.5f);
  const float low = r4k_swf_add(half != 0.0f ? -half : 0.0f, 0.5f);
  const float high = r4k_swf_add(half, 0.5f);
  for (unsigned i = 0; i < SINE_WORDS; ++i) {
    const float fraction = r4k_swf_div((float)i, 256.0f);
    float value;
    if (!(low <= fraction)) {
      value = 0.0f;
    } else if (!(high > fraction)) {
      value = 1.0f;
    } else {
      const float angle = r4k_swf_div(
          r4k_swf_mul(r4k_swf_add(r4k_swf_add(half, fraction), -0.5f), vss4_from_bits(0x4048f5c3)),
          width);
      float cosine = vss4_h8_cos(angle);
      if (cosine != 0.0f) {
        cosine = -cosine;
      }
      value = r4k_swf_mul(r4k_swf_add(cosine, 1.0f), 0.5f);
    }
    emit(context, R4K_VSS4_Y_SPACE, base + i, (uint32_t)r4k_swf_q23(value) & 0xffffffu);
  }
}

/* 0x2cbe2: a 256-entry sine table, index over one period. */
static void vss4_emit_sine_table(r4k_vss4_emit emit, void *context, bool dual) {
  const uint32_t base = dual ? SINE_882_BASE : SINE_441_BASE;
  for (unsigned i = 0; i < SINE_WORDS; ++i) {
    const float turns = r4k_swf_mul(r4k_swf_div((float)i, 256.0f), vss4_from_bits(0x40c90fdb));
    emit(context, R4K_VSS4_Y_SPACE, base + i,
         (uint32_t)r4k_swf_q23(vss4_h8_sin(turns)) & 0xffffffu);
  }
}

/* Window width per location and position, read from the two host tables at
 * 0x74c54 and 0x7c0d8; the width is in percent of the diffuse field axis. */

/* 0x252a0 and 0x266d0: the boot registers the firmware restores before every
 * load. The Y:0x00 write is a read-modify-write over the DSP's boot state,
 * which is zero, so the value is the constant it sets. */
static void vss4_emit_boot_words(r4k_vss4_emit emit, void *context, bool dual) {
  emit(context, R4K_VSS4_Y_SPACE, 0x0000, 0x10);
  emit(context, R4K_VSS4_Y_SPACE, 0x0007, 0);
  emit(context, R4K_VSS4_X_SPACE, dual ? 0x0018 : 0x0010, 0x100);
  emit(context, R4K_VSS4_X_SPACE, dual ? 0x0019 : 0x0011, dual ? 0x3000 : 0x5000);
}

/* 0x2af02: the reverb and early level words. A preset stores -100 for "off";
 * otherwise the single-rate image holds full scale and the dual image holds the
 * firmware's -3 dB working point. */
static void vss4_emit_levels(r4k_vss4_emit emit, void *context, const r4k_vss4_preset *preset,
                             bool dual) {
  const bool off = (int16_t)preset->word[4] == -100;
  if (!dual) {
    const uint32_t word = off ? 0 : 0x800000;
    emit(context, R4K_VSS4_Y_SPACE, 0x0233, word);
    emit(context, R4K_VSS4_Y_SPACE, 0x0234, word);
    return;
  }
  float gain = r4k_swf_pow_db(vss4_from_bits(0xc0400000));
  if (gain != 0.0f) {
    gain = -gain;
  }
  const uint32_t word = off ? 0 : (uint32_t)r4k_swf_q23(gain) & 0xffffffu;
  emit(context, R4K_VSS4_Y_SPACE, 0x020b, word);
  emit(context, R4K_VSS4_Y_SPACE, 0x020c, word);
}

static void vss4_emit_predelay(r4k_vss4_emit emit, void *context, const r4k_vss4_preset *preset,
                               unsigned hz, bool dual) {
  const unsigned rate = dual ? hz / 2 : hz;
  const int ms = (int16_t)preset->word[3];
  const float frames = r4k_swf_mul(r4k_swf_div((float)rate, 1000.0f), (float)(ms > 0 ? ms : 0));
  /* Every location starts both predelay channels one sample into the ring. */
  const unsigned position = 1u + (unsigned)r4k_swf_add(frames, 0.5f);
  emit(context, R4K_VSS4_Y_SPACE, 0x01db, position < 0x4000u ? position : 0x3fffu);
  if (!dual) {
    emit(context, R4K_VSS4_Y_SPACE, 0x01dc, 0);
  }

  const int level = (int16_t)preset->word[4];
  const float db = level <= -100 ? -200.0f
                   : level < -80 ? (float)((level + 80) * 3 - 40)
                   : level < 0   ? r4k_swf_mul((float)level, 0.5f)
                                 : 0.0f;
  const float makeup = r4k_swf_pow_db(r4k_swf_mul(dual ? -3.0f : -6.0f, 0x1.00e102p0f));
  const uint32_t gain = (uint32_t)r4k_swf_q23(r4k_swf_mul(r4k_swf_pow_db(db), makeup));
  emit(context, R4K_VSS4_Y_SPACE, dual ? 0x020d : 0x0235, gain);
  if (!dual) {
    emit(context, R4K_VSS4_Y_SPACE, 0x0236, gain);
  }
}

static void vss4_emit_diffuse_defaults(r4k_vss4_emit emit, void *context, bool dual) {
  const uint32_t ring = dual ? 0x500 : 0x400;
  const uint32_t positions[] = {ring, 0x167, 0xfe, 0x65, 0xd4, 0xfe, 0xf0, ring};
  emit(context, R4K_VSS4_Y_SPACE, 8, 0);
  for (unsigned i = 0; i < sizeof(positions) / sizeof(*positions); ++i) {
    emit(context, R4K_VSS4_X_SPACE, 0x4f + i, positions[i]);
  }
  for (unsigned i = 0; i < 14; ++i) {
    emit(context, R4K_VSS4_X_SPACE, 0xfe + 2 * i, 0);
    emit(context, R4K_VSS4_X_SPACE, 0xff + 2 * i, 0);
  }
  emit(context, R4K_VSS4_Y_SPACE, 0x15f, 1);
}

void r4k_vss4_scheduler_emit(r4k_vss4_emit emit, void *context, unsigned hz) {
  vss4_emit_diffuse_defaults(emit, context, r4k_rate_is_double(hz));
}

static void vss4_emit_resampler(r4k_vss4_emit emit, void *context) {
  /* Both phases use the same symmetric Q23 kernel from the host ROM. */
  static const uint32_t half[] = {
      0xfff906, 0xffe981, 0xfff0ba, 0x001a8e, 0x0035a2, 0xfffb3f, 0xff9c77, 0xffba80, 0x007116,
      0x00c360, 0xffda35, 0xfeb793, 0xff5513, 0x0176a8, 0x01fc86, 0xff2f43, 0xfc8637, 0xfedcc2,
      0x046f03, 0x04c955, 0xfc4cb1, 0xf5271e, 0xfe896f, 0x1914c5, 0x310e61,
  };
  enum { HALF = sizeof(half) / sizeof(*half), LENGTH = 2 * HALF };
  emit(context, R4K_VSS4_Y_SPACE, 0x24a, LENGTH);
  emit(context, R4K_VSS4_X_SPACE, 0x3c8, HALF);
  for (unsigned i = 0; i < LENGTH; ++i) {
    const uint32_t coefficient = half[i < HALF ? i : LENGTH - 1 - i];
    emit(context, R4K_VSS4_Y_SPACE, 0x24b + i, coefficient);
    emit(context, R4K_VSS4_X_SPACE, 0x3c9 + i, coefficient);
  }
}

/* Per location: the position table at bank+0x35 (0xff marks a position the
 * location does not offer) and the tap descriptors the position bytes select,
 * packed as space selector << 4 | accumulator reset count. */

/* The two descriptor groups the preset's source positions select. The tap byte
 * the firmware sorts carries the row in bits 0..1 and the slot in bits 2..7. */
typedef struct {
  unsigned location;
  uint8_t group[2];
} tap_source;

static uint8_t vss4_tap_descriptor(const tap_source *source, uint8_t tap) {
  return r4k_tables_vss4_descriptor[source->location][source->group[tap & 1]][(tap >> 2) & 0x3f];
}

static int16_t vss4_tap_space(uint8_t tap, uint8_t descriptor) {
  return (int16_t)k_space[3 * (tap & 1) + (descriptor >> 4)];
}

static unsigned vss4_tap_rank(uint8_t tap, uint8_t descriptor) {
  return (unsigned)(descriptor & 0x0f) << 16 | (unsigned)(descriptor >> 4) << 12 |
         (unsigned)(tap & 1) << 6 | (unsigned)((tap >> 2) & 0x3f);
}

/* Unavailable codes try a neighboring slot, then walk toward the center. */
static int vss4_position_resolve(const uint8_t table[POSITION_SLOTS], int position) {
  if (position < 0 || position >= POSITION_SLOTS) {
    return -1;
  }
  if (table[position] != 0xff) {
    return position;
  }
  int step;
  if (position < 8) {
    step = position & 1;
  } else if (position < 0x29) {
    step = (position - 8) % 3;
  } else {
    step = (position - 0x29) & 1;
  }
  if (step == 0 && position + 1 < POSITION_SLOTS && table[position + 1] != 0xff) {
    return position + 1;
  }
  if (step == 2 && position > 0 && table[position - 1] != 0xff) {
    return position - 1;
  }
  if (position < 0x18) {
    for (++position; position <= 0x18; ++position) {
      if (table[position] != 0xff) {
        return position;
      }
    }
  } else {
    for (--position; position >= 0x18; --position) {
      if (table[position] != 0xff) {
        return position;
      }
    }
  }
  return -1;
}

static bool vss4_tap_source_select(tap_source *source, const r4k_vss4_preset *preset) {
  source->location = preset->word[9] <= 10 ? preset->word[9] : 0;
  const uint8_t *table = r4k_tables_vss4_position[source->location];
  for (unsigned row = 0; row < 2; ++row) {
    const int slot = vss4_position_resolve(table, (int16_t)preset->word[11 + row]);
    if (slot < 0 || table[slot] >= R4K_TABLES_VSS4_DESCRIPTOR_GROUPS) {
      return false;
    }
    source->group[row] = table[slot];
  }
  return true;
}

static unsigned vss4_scale_tap_offset(unsigned offset, unsigned hz) {
  return (offset * hz + 22050u) / 44100u;
}

static float vss4_tap_color(int value) {
  if (value < 25) {
    return r4k_swf_div(r4k_swf_mul((float)value, 10.0f), 25.0f);
  }
  if (value < 75) {
    return r4k_swf_add(r4k_swf_div(r4k_swf_mul((float)(value - 25), 10.0f), 50.0f), 10.0f);
  }
  return r4k_swf_add(r4k_swf_div(r4k_swf_mul((float)(value - 75), 80.0f), 25.0f), 20.0f);
}

static void vss4_emit_tap_data(const r4k_vss4_preset *preset, unsigned hz, bool dual,
                               const uint8_t *taps, unsigned count, r4k_vss4_emit emit,
                               void *context) {
  static const int banks[2][3] = {{0, 0, 1}, {1, 2, 2}};
  static const float damping[] = {0.0f, 1.0f, 0.0f, 0.7f, 0.0f, 0.0f};
  tap_source source;
  if (!vss4_tap_source_select(&source, preset)) {
    return;
  }
  const unsigned core_rate = dual ? hz / 2 : hz;
  const float color = vss4_tap_color((int16_t)preset->word[20]);
  const uint32_t offsets = dual ? 0x20e : 0x237;
  const uint32_t gains = dual ? 0x53b : 0x43b;
  int previous_bank[3] = {0};
  int previous_offset[3] = {0};
  for (unsigned i = 0; i < count; ++i) {
    const uint8_t tap = taps[i];
    const unsigned row = tap & 1;
    const unsigned slot = tap >> 2;
    const r4k_tables_vss4_tap_geometry *const geometry =
        &r4k_tables_vss4_geometry[source.location][source.group[row]];
    const r4k_tables_vss4_tap_slot *const entry = &geometry->slots[slot];
    const unsigned segment = entry->flags & 15u;
    const int bank = banks[row][segment];
    int offset = (int)vss4_scale_tap_offset(entry->offset, core_rate);
    if (segment == 1) {
      offset -= (int)vss4_scale_tap_offset(geometry->first_lengths[0], core_rate);
    } else if (segment == 2) {
      offset -= (int)vss4_scale_tap_offset(geometry->first_lengths[1], core_rate);
      offset -= (int)vss4_scale_tap_offset(geometry->first_lengths[2], core_rate);
    }
    offset = (int16_t)offset;
    const unsigned lane = i % 3;
    const int delta = offset - previous_offset[lane];
    int bank_delta = bank - previous_bank[lane];
    /* Crossing a bank boundary needs one extra step when the offset has the opposite sign. */
    if (i >= 3 && bank_delta > 0 && delta < 0) {
      ++bank_delta;
    } else if (i >= 3 && bank_delta < 0 && delta >= 0) {
      --bank_delta;
    }
    emit(context, R4K_VSS4_Y_SPACE, offsets + i,
         (uint32_t)(bank_delta * 32768 + delta) & 0xffffffu);
    previous_bank[lane] = bank;
    previous_offset[lane] = offset;

    uint32_t gain = 0;
    const int first = geometry->count * (int16_t)preset->word[2] / 100;
    const int end = geometry->count * (int16_t)preset->word[13] / 100;
    if ((int)slot >= first && (int)slot < end) {
      const unsigned field = entry->flags >> 4;
      const float db =
          r4k_swf_add(r4k_swf_div((float)entry->level, 10.0f), -r4k_swf_mul(color, damping[field]));
      gain = (uint32_t)r4k_swf_q23(r4k_swf_pow_db(db));
    }
    emit(context, R4K_VSS4_X_SPACE, gains + i, gain);
    emit(context, R4K_VSS4_Y_SPACE, gains + i, gain);
  }
}

void r4k_vss4_preset_decode(r4k_vss4_preset *preset,
                            const uint8_t payload[R4K_VSS4_PAYLOAD_BYTES]) {
  for (unsigned i = 0; i < R4K_VSS4_PRESET_WORDS; ++i) {
    preset->word[i] = (uint16_t)((uint16_t)payload[2 * i] << 8 | payload[2 * i + 1]);
  }
}

unsigned r4k_vss4_taps_build(uint8_t taps[R4K_VSS4_TAPS], const r4k_vss4_preset *preset,
                             bool dual) {
  tap_source source;
  if (!vss4_tap_source_select(&source, preset)) {
    return 0;
  }
  const unsigned rows = dual ? 1 : 2;
  const unsigned count = rows * R4K_TABLES_VSS4_TAPS_PER_ARRAY;
  for (unsigned row = 0; row < rows; ++row) {
    for (unsigned slot = 0; slot < R4K_TABLES_VSS4_TAPS_PER_ARRAY; ++slot) {
      taps[row * R4K_TABLES_VSS4_TAPS_PER_ARRAY + slot] = (uint8_t)(row | slot << 2);
    }
  }
  /* The firmware's merge sort compares a total order, so any sort gives the
   * same sequence; keep the insertion sort small and obvious. */
  unsigned rank[R4K_VSS4_TAPS];
  for (unsigned i = 0; i < count; ++i) {
    rank[i] = vss4_tap_rank(taps[i], vss4_tap_descriptor(&source, taps[i]));
  }
  for (unsigned i = 1; i < count; ++i) {
    const uint8_t tap = taps[i];
    const unsigned key = rank[i];
    unsigned j = i;
    while (j > 0 && rank[j - 1] > key) {
      taps[j] = taps[j - 1];
      rank[j] = rank[j - 1];
      --j;
    }
    taps[j] = tap;
    rank[j] = key;
  }
  return count;
}

static bool vss4_reflection_plan_build(r4k_vss4_reflection_plan *plan,
                                       const r4k_vss4_preset *preset, bool dual) {
  tap_source source;
  uint8_t taps[R4K_VSS4_TAPS];
  plan->count = r4k_vss4_taps_build(taps, preset, dual);
  if (plan->count == 0 || !vss4_tap_source_select(&source, preset)) {
    return false;
  }
  for (unsigned i = 0; i < plan->count; ++i) {
    const uint8_t descriptor = vss4_tap_descriptor(&source, taps[i]);
    plan->tap[i].use_x = vss4_tap_space(taps[i], descriptor) != 0;
    plan->tap[i].output = descriptor & 0x0f;
  }
  return true;
}

static bool vss4_push(uint32_t words[R4K_VSS4_PROGRAM_WORDS], unsigned *out, uint32_t word) {
  if (*out == R4K_VSS4_PROGRAM_WORDS) {
    return false;
  }
  words[(*out)++] = word;
  return true;
}

unsigned r4k_vss4_program_build(uint32_t words[R4K_VSS4_PROGRAM_WORDS],
                                const uint8_t taps[R4K_VSS4_TAPS], unsigned count,
                                const r4k_vss4_preset *preset) {
  if (count == 0) {
    return 0;
  }
  tap_source source;
  if (!vss4_tap_source_select(&source, preset)) {
    return 0;
  }
  unsigned out = 0;
  uint8_t descriptor = vss4_tap_descriptor(&source, taps[0]);
  bool ok =
      vss4_push(words, &out, vss4_tap_space(taps[0], descriptor) != 0 ? PREFETCH_X : PREFETCH_Y) &&
      vss4_push(words, &out, STEP_MOVE);
  int fill = (int)(descriptor & 0x0f);
  while (ok && fill-- > 0) {
    ok = vss4_push(words, &out, ACC_RESET);
  }
  for (unsigned i = 1; ok && i < count; ++i) {
    const uint8_t next = vss4_tap_descriptor(&source, taps[i]);
    const int16_t space = vss4_tap_space(taps[i], next);
    const unsigned step = i % 3;
    const uint32_t address = space != 0 ? step << 8 : step << 13;
    if (i < count - 6) {
      ok = vss4_push(words, &out, address | (space != 0 ? MAC_FETCH_X : MAC_FETCH_Y)) &&
           vss4_push(words, &out, STEP_MOVE | step << 16);
    } else if (i < count - 3) {
      ok = vss4_push(words, &out, address | (space != 0 ? MAC_FETCH_X : MAC_FETCH_Y));
    } else {
      ok = vss4_push(words, &out, address | (space != 0 ? MAC_LAST_X : MAC_LAST_Y));
    }
    int before = (int)(descriptor & 0x0f);
    const int after = (int)(next & 0x0f);
    while (ok && after > before) {
      ok = vss4_push(words, &out, ACC_RESET);
      ++before;
    }
    descriptor = next;
  }
  if (!ok || !vss4_push(words, &out, MAC_CLOSE)) {
    return 0;
  }
  fill = (int)(vss4_tap_descriptor(&source, taps[count - 1]) & 0x0f);
  bool padded = true;
  while (padded && fill < TAIL_MIN_RESET) {
    padded = vss4_push(words, &out, ACC_RESET);
    ++fill;
  }
  /* Nothing exceeds the firmware's own buffer for a real descriptor set; a
   * caller that hands over a wrong table gets no program instead of a partial
   * one. */
  return padded ? out : 0;
}

unsigned r4k_vss4_tail_build(uint32_t words[R4K_VSS4_TAIL_WORDS], uint32_t address) {
  unsigned out = 0;
  for (unsigned i = 0; i < TAIL_CYCLES; ++i) {
    const unsigned step = (i + 1) % 3;
    words[out++] = MAC_FETCH_X | step << 8;
    words[out++] = STEP_MOVE | step << 16;
  }
  words[out++] = ACC_RESET;
  for (unsigned i = 0; i < TAIL_CYCLES; ++i) {
    const unsigned step = i % 3;
    words[out++] = MAC_FETCH_X | step << 8;
    words[out++] = STEP_MOVE | step << 16;
  }
  words[out++] = MAC_CLOSE;
  words[out++] = ACC_RESET;
  words[out++] = JUMP | (address + TAIL_JUMP_OFFSET);
  return out;
}

static void vss4_emit_factory_mixer(r4k_vss4_emit emit, void *context, bool dual) {
  const uint32_t base = dual ? 0x490 : 0x2d0;
  const uint32_t levels[] = {0x800000, 0x800000, 0xa57d87, 0, 0xa57d87, 0};
  for (unsigned i = 0; i < sizeof(levels) / sizeof(*levels); ++i) {
    emit(context, R4K_VSS4_Y_SPACE, base + i, levels[i]);
  }
  const uint32_t trim[] = {0x09278b, 0x09278b, 0xef7bbe, 0xef7bbe, 0x800000};
  for (unsigned i = 0; i < sizeof(trim) / sizeof(*trim); ++i) {
    emit(context, R4K_VSS4_Y_SPACE, base + 8 + i, trim[i]);
  }
  emit(context, R4K_VSS4_Y_SPACE, base + 0x38, 0x0f9e4a);
}

static void vss4_emit_crossfeed_defaults(r4k_vss4_emit emit, void *context, bool dual) {
  const uint32_t base = dual ? 0x203 : 0x22b;
  for (unsigned i = 0; i < 4; ++i) {
    emit(context, R4K_VSS4_Y_SPACE, base + i, 0);
  }
  emit(context, R4K_VSS4_Y_SPACE, 0x1d9, 0);
  emit(context, R4K_VSS4_Y_SPACE, 0x1da, 0);
}

/* The words every load stages before the preset's: the boot registers, the
 * mixer and crossfeed defaults, the sine table, the diffuse field's ring
 * pointers, the half-rate resampler and the long filter bank. A knob never
 * moves them, so state_init stages them and a config change leaves them in
 * place. */
void r4k_vss4_boot_emit(r4k_vss4_emit emit, void *context, unsigned hz) {
  bool dual;
  switch (hz) {
  case HZ_44100:
  case HZ_48000:
    dual = false;
    break;
  case HZ_88200:
  case HZ_96000:
    dual = true;
    break;
  default:
    return;
  }
  vss4_emit_boot_words(emit, context, dual);
  vss4_emit_factory_mixer(emit, context, dual);
  vss4_emit_crossfeed_defaults(emit, context, dual);
  vss4_emit_sine_table(emit, context, dual);
  vss4_emit_diffuse_defaults(emit, context, dual);
  if (dual) {
    vss4_emit_resampler(emit, context);
  }
  r4k_vss4_long_emit(emit, context, hz);
}

/* One config's words: the levels, the predelay, the stages the knobs steer,
 * the diffuse field's window and the reflection taps. Program memory is not
 * staged: the native tank runs the C translation of the same text, and the
 * reference test builds it with r4k_vss4_program_build(). */
int r4k_vss4_config_build(r4k_vss4_config *config, const r4k_vss4_preset *preset, unsigned hz) {
  if (config == NULL || preset == NULL) {
    return R4K_VSS4_UNSUPPORTED_POSITION;
  }
  bool dual;
  switch (hz) {
  case HZ_44100:
  case HZ_48000:
    dual = false;
    break;
  case HZ_88200:
  case HZ_96000:
    dual = true;
    break;
  default:
    return R4K_VSS4_UNSUPPORTED_RATE;
  }
  const program_layout *program = &k_layout[dual ? 1 : 0];
  memset(config, 0, sizeof *config);
  config->sample_rate = hz;
  config->location = (unsigned)r4k_clamp_raw(vss4_param(preset, 9), location_MIN, location_MAX);
  config->df_size = (unsigned)r4k_clamp_raw(vss4_param(preset, 1), df_size_MIN, df_size_MAX);
  r4k_vss4_decoder decoder = {
      .config = config,
      .image = r4k_vss4_config_image(hz),
      .overflow = false,
  };
  const r4k_vss4_emit emit = vss4_stage_config;
  void *const context = &decoder;

  vss4_emit_levels(emit, context, preset, dual);
  vss4_emit_predelay(emit, context, preset, hz, dual);
  vss4_mod_emit(preset, hz, emit, context);
  vss4_diffusion_emit(preset, hz, emit, context);
  vss4_reflect_delay_emit(preset, hz, emit, context);
  vss4_decay_emit(preset, hz, emit, context);
  vss4_short_emit(preset, hz, emit, context);
  /* 0x2a39e: the diffuse-field window, one axis per call. */
  const unsigned location = preset->word[9] <= 10 ? preset->word[9] : 0;
  int position = (int16_t)preset->word[15];
  position = position < 0 ? 0 : position > 9 ? 9 : position;
  vss4_emit_window_table(emit, context, dual, r4k_tables_vss4_window[location][position]);

  uint8_t taps[R4K_VSS4_TAPS];
  uint32_t words[R4K_VSS4_PROGRAM_WORDS];
  const unsigned taps_used = r4k_vss4_taps_build(taps, preset, dual);
  if (taps_used == 0) {
    return R4K_VSS4_UNSUPPORTED_POSITION;
  }
  if (!vss4_reflection_plan_build(&config->reflections, preset, dual)) {
    return R4K_VSS4_UNSUPPORTED_POSITION;
  }
  vss4_emit_tap_data(preset, hz, dual, taps, taps_used, emit, context);
  const unsigned program_text = r4k_vss4_program_build(words, taps, taps_used, preset);
  if (program_text == 0) {
    return R4K_VSS4_INVALID_TABLES;
  }
  /* 0x27e72 and 0x2c3ce: both tanks run the same text, the second build
   * overwrites the first and Y:0x01ad ends up holding the last address. */
  for (unsigned tank = 0; tank < 2; ++tank) {
    emit(context, R4K_VSS4_Y_SPACE, 0x01ad, program->program[tank]);
  }
  for (unsigned tank = 0; tank < 2; ++tank) {
    if (r4k_vss4_tail_build(words, program->tail[tank]) == 0) {
      return R4K_VSS4_INVALID_TABLES;
    }
    emit(context, R4K_VSS4_Y_SPACE, 0x01ae, program->tail[tank]);
  }
  return decoder.overflow ? R4K_VSS4_INVALID_TABLES : R4K_VSS4_OK;
}

/* ---- the long filter bank ---- */
enum {
  BANDS = 20,
  /* The 0x1af group holds gains, the 0x1c3 group the breakpoint differences. */
  GAIN_BASE = 0x01af,
  DIFFERENCE_BASE = 0x01c3,
  TAIL_POINTER = 0x01ae,
  TAIL_FIRST_441 = 0x090c,
  TAIL_FIRST_882 = 0x0892,
  TAIL_SECOND_441 = 0x07be,
  TAIL_SECOND_882 = 0x07ba,
  CLEAR_441 = 0x07ae,
  CLEAR_882 = 0x07aa,
  /* A level at or below this is silence; the firmware tests the raw word. */
  LEVEL_OFF = -1001,
};

/* The twenty records at ROM 0x7e4f0, six bytes each: the level in tenths of a
 * decibel, a breakpoint index, a second flag byte, the polarity flag and a
 * spare. The records are flash constants; no preset word selects them. */

/* 0x1267c: scale by 2^23 into fixed point, vss4_clamp the scaled value and vss4_convert. */
static int32_t vss4_to_fixed(float value) {
  float scaled = r4k_swf_mul(value, 0x1p23f);
  if (scaled < -0x1p23f) {
    scaled = -0x1p23f;
  }
  if (scaled > 0x1.fffffep22f) {
    scaled = 0x1.fffffep22f;
  }
  if (!(scaled == scaled)) {
    return 0;
  }
  return (int32_t)scaled;
}

/* 0x288da: the polarity byte clears the gain's sign bit through the exponent
 * word and leaves a zero exponent alone. */
static float vss4_apply_polarity(float gain, uint8_t polarity) {
  uint32_t bits;
  memcpy(&bits, &gain, sizeof(bits));
  if (polarity == 0 && (bits >> 16) != 0) {
    bits ^= 0x80000000u;
    memcpy(&gain, &bits, sizeof(gain));
  }
  return gain;
}

/* The firmware moves bytes and words through signed registers, so the top bit
 * sign-extends. */
static int vss4_signed_byte(uint8_t value) {
  return value < 0x80 ? (int)value : (int)value - 0x100;
}

static int vss4_band_level(const uint8_t record[6]) {
  const int value = ((int)record[0] << 8) | record[1];
  return value < 0x8000 ? value : value - 0x10000;
}

static void vss4_long_word(r4k_vss4_emit emit, void *context, unsigned space, uint32_t address,
                           uint32_t word) {
  emit(context, space, address, word & 0xffffffu);
}

void r4k_vss4_long_emit(r4k_vss4_emit emit, void *context, unsigned hz) {
  /* The band records are flash constants, so no knob selects a word in this
   * block; only the rate class selects the program addresses. */
  if (emit == NULL) {
    return;
  }
  bool dual;
  switch (hz) {
  case HZ_44100:
  case HZ_48000:
    dual = false;
    break;
  case HZ_88200:
  case HZ_96000:
    dual = true;
    break;
  default:
    return;
  }

  /* 0x285dc: both programs write the gain group, so the host clears it first. */
  for (unsigned band = 0; band < BANDS; ++band) {
    vss4_long_word(emit, context, R4K_VSS4_Y_SPACE, GAIN_BASE + band, 0);
  }

  /* 0x28630: a three band lag difference describes the filter breakpoints. */
  for (unsigned band = 0; band < BANDS; ++band) {
    const int value = band < 3 ? vss4_signed_byte(r4k_tables_vss4_band[band][2])
                               : vss4_signed_byte((uint8_t)(r4k_tables_vss4_band[band][2] -
                                                            r4k_tables_vss4_band[band - 3][2]));
    vss4_long_word(emit, context, R4K_VSS4_Y_SPACE, DIFFERENCE_BASE + band,
                   (uint32_t)(int32_t)value);
  }

  /* 0x28718 and 0x2880a: each generated tail block replaces the filter
   * pointer; the second write is the one the finished memory keeps. */
  vss4_long_word(emit, context, R4K_VSS4_Y_SPACE, TAIL_POINTER,
                 dual ? TAIL_FIRST_882 : TAIL_FIRST_441);
  vss4_long_word(emit, context, R4K_VSS4_Y_SPACE, TAIL_POINTER,
                 dual ? TAIL_SECOND_882 : TAIL_SECOND_441);

  /* 0x2884c: drop the first word of the second program. */
  vss4_long_word(emit, context, R4K_VSS4_P_SPACE, dual ? CLEAR_882 : CLEAR_441, 0);

  /* 0x28882: half scale band gains from the level words. The level is in
   * tenths of a decibel, so it is divided by ten before the gain step. */
  for (unsigned band = 0; band < BANDS; ++band) {
    const int level = vss4_band_level(r4k_tables_vss4_band[band]);
    float gain = 0.0f;
    if (level > LEVEL_OFF) {
      gain = r4k_vss4_level_gain(r4k_swf_div((float)level, 10.0f));
    }
    gain = vss4_apply_polarity(gain, r4k_tables_vss4_band[band][4]);
    gain = r4k_swf_mul(gain, 0.5f);
    vss4_long_word(emit, context, R4K_VSS4_Y_SPACE, GAIN_BASE + band,
                   (uint32_t)vss4_to_fixed(gain));
  }
}

/* ---- the diffusion slots ---- */
enum {
  CHANNELS = 2,
  SLOTS = 7,
  /* 0x11 words per slot, the first at Y:0x0065, the polarity word at +0x10. */
  SLOT_STRIDE = 0x11,
  SLOT_BASE = 0x65,
  SLOT_POLARITY = 0x10,
  FEEDBACK_BASE = 0x0159,
  DIFFUSION_BASE = 0x005f,
  ROOMS = 11,
  SIZE_LIMIT = 15,
};

/* 0x29c1c: the diffusion records. Every 66-byte record at ROM 0x7ac38 holds the
 * seven first coefficients, the seven second coefficients and a seven-bit
 * polarity mask; only these ten blocks occur in that table. */

/* The record each value of preset word 21 selects. The firmware keeps four
 * twenty-record halves of that table; the two the rate family skips read the
 * same blocks, so only the word 21 halves matter here. */

/* 0x25b2c: the record pair per room and size, the first two bytes of the 26-byte
 * entries at the room record plus 0x64. The rest of those entries holds the
 * per-channel gain the decay setup reads. */

/* 0x2a1f4 and 0x2a2ce flip the sign through the exponent word and skip the flip
 * when that word is zero, so a positive zero stays positive. */
static float vss4_negate_exponent(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  if ((bits >> 16) == 0) {
    return value;
  }
  bits ^= 0x80000000u;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

/* 0x25a44: a room word outside the eleven records falls back to the first, while
 * the size word is clamped to the entries each room record holds. */
static unsigned vss4_room_index(int room) {
  return room < 0 || room >= ROOMS ? 0u : (unsigned)room;
}

static unsigned vss4_size_index(int size) {
  return size < 0 ? 0u : size > SIZE_LIMIT ? (unsigned)SIZE_LIMIT : (unsigned)size;
}

/* 0x12e10: a time word in 1/80-decade steps around 100 ms. */
static float vss4_time_word(uint16_t word) {
  const float steps = r4k_swf_mul((float)(unsigned)(word + 0x18u), 0x1.99999ap-7f);
  return r4k_swf_pow(10.0f, r4k_swf_add(steps, 1.0f));
}

static void vss4_diffusion_word(r4k_vss4_emit emit, void *context, uint32_t address,
                                uint32_t word) {
  emit(context, R4K_VSS4_Y_SPACE, address, word);
}

static void vss4_diffusion_q23(r4k_vss4_emit emit, void *context, uint32_t address, float value) {
  vss4_diffusion_word(emit, context, address, (uint32_t)r4k_swf_q23(value) & 0xffffffu);
}

/* 0x29c1c: the seven slots of one tank. */
static void vss4_emit_slots(r4k_vss4_emit emit, void *context, unsigned channel,
                            const uint8_t *record) {
  for (unsigned slot = 0; slot < SLOTS; ++slot) {
    const uint32_t base = SLOT_STRIDE * (SLOTS * channel + slot) + SLOT_BASE;
    const float first = r4k_swf_div((float)(int8_t)record[slot], 100.0f);
    const float second = r4k_swf_div((float)(int8_t)record[SLOTS + slot], 100.0f);
    vss4_diffusion_word(emit, context, base, 0x7fffff);
    vss4_diffusion_word(emit, context, base + 1, 0);
    vss4_diffusion_q23(emit, context, base + 2, first);
    vss4_diffusion_q23(emit, context, base + 3, r4k_swf_mul(first, first));
    vss4_diffusion_q23(emit, context, base + 4, second);
    vss4_diffusion_q23(emit, context, base + 5, r4k_swf_mul(second, second));
    /* The mask bit selects which of the two full scale words the slot runs. */
    const bool positive = (record[2 * SLOTS] >> slot) & 1u;
    vss4_diffusion_word(emit, context, base + SLOT_POLARITY, positive ? 0x7fffffu : 0x800000u);
  }
}

/* 0x29fb6: one tank's feedback pair and diffusion coefficients. Words 22 and 24
 * scale the decay and the delay, word 23 sets the feedback. */
static void vss4_emit_feedback(r4k_vss4_emit emit, void *context, unsigned channel, float rate,
                               const r4k_vss4_preset *preset) {
  const float delay = vss4_time_word(preset->word[24]);
  const float decay = vss4_time_word(preset->word[22]);
  const float feedback = r4k_swf_div((float)vss4_param(preset, 23), 2.0f);

  /* A bilinear split of the delay: (t - rate) / (t + rate). */
  const float turn = r4k_swf_div(r4k_swf_mul(delay, 0x1.921fb6p+1f), rate);
  const float tangent = r4k_swf_mul(r4k_swf_tan(turn), rate);
  const float feedback_word = r4k_swf_div(r4k_swf_sub(tangent, rate), r4k_swf_add(tangent, rate));
  vss4_diffusion_q23(emit, context, FEEDBACK_BASE + CHANNELS * channel,
                     r4k_swf_div(r4k_swf_add(feedback_word, 1.0f), 2.0f));
  vss4_diffusion_q23(emit, context, FEEDBACK_BASE + CHANNELS * channel + 1, feedback_word);

  const float level = r4k_vss4_level_gain(feedback);
  const float period = r4k_swf_div(decay, r4k_swf_sqrt(level));
  const float vss4_pole = vss4_negate_exponent(
      r4k_swf_exp_12882(r4k_swf_div(r4k_swf_mul(period, -0x1.921fb6p+2f), rate)));
  float upper = r4k_swf_add(r4k_swf_mul(r4k_swf_sub(level, 1.0f), vss4_pole), level);
  upper = r4k_swf_mul(r4k_swf_add(upper, 1.0f), 0.5f);
  float lower = r4k_swf_add(r4k_swf_mul(r4k_swf_add(level, 1.0f), vss4_pole), level);
  lower = r4k_swf_mul(r4k_swf_sub(lower, 1.0f), 0.5f);
  const uint32_t base = DIFFUSION_BASE + 3u * channel;
  vss4_diffusion_q23(emit, context, base, upper);
  vss4_diffusion_q23(emit, context, base + 1, lower);
  vss4_diffusion_q23(emit, context, base + 2, vss4_negate_exponent(vss4_pole));
}

static void vss4_diffusion_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                                void *context) {
  float rate;
  switch (hz) {
  case HZ_44100:
  case HZ_88200:
    rate = 44100.0f;
    break;
  case HZ_48000:
  case HZ_96000:
    rate = 48000.0f;
    break;
  default:
    return;
  }

  const uint8_t *const records =
      r4k_tables_vss4_room_record[vss4_room_index(vss4_param(preset, 9))]
                                 [vss4_size_index(vss4_param(preset, 1))];
  const uint8_t *const blocks = r4k_tables_vss4_record_block[vss4_param(preset, 21) != 0];
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    vss4_emit_slots(emit, context, channel, r4k_tables_vss4_diffusion[blocks[records[channel]]]);
  }
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    vss4_emit_feedback(emit, context, channel, rate, preset);
  }
}

/* ---- the decay coefficients ---- */
static float vss4_decay_seconds(int value) {
  return r4k_swf_div((float)(value < 10 ? 10 : value <= 100 ? value : 10 * value - 900), 100.0f);
}

static float vss4_pole(unsigned word, unsigned rate) {
  const unsigned band = word > 241 ? 241 : word;
  const float exponent = 1.0f + r4k_swf_mul((float)(band + 24u), 0x1.99999ap-7f);
  const float frequency = r4k_vss4_clamp(r4k_swf_pow(10.0f, exponent), 20.0f, 20000.0f);
  return r4k_swf_exp_12882(r4k_swf_div(r4k_swf_mul(frequency, -0x1.921fb6p2f), (float)rate));
}

static float vss4_attenuation(float exponent) {
  return r4k_swf_exp_12882(r4k_swf_mul(exponent, 0x1.26bb1cp1f));
}

static float vss4_density(unsigned type, float delay) {
  static const float short_times[] = {1.0f, 2.5f, 5.0f};
  static const float short_coeff[] = {0.2f, 0.3f, 0.5f};
  static const float long_times[] = {0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
  static const float long_coeff[] = {0.15f, 0.16f, 0.3f, 0.35f, 0.4f, 0.53f, 0.57f};
  const bool wide = r4k_tables_vss4_decay_curve[type] != 0;
  const float *time = wide ? long_times : short_times;
  const float *coeff = wide ? long_coeff : short_coeff;
  const unsigned length =
      wide ? sizeof(long_times) / sizeof(*long_times) : sizeof(short_times) / sizeof(*short_times);
  if (delay <= time[0]) {
    return coeff[0];
  }
  for (unsigned i = 1; i < length; ++i) {
    if (delay <= time[i]) {
      const float mix = r4k_swf_div(delay - time[i - 1], time[i] - time[i - 1]);
      return r4k_swf_mul(mix, coeff[i] - coeff[i - 1]) + coeff[i - 1];
    }
  }
  return coeff[length - 1];
}

static float vss4_high_cut_ratio(float high_decay, float color) {
  float cutoff = high_decay > 81.0f ? r4k_swf_mul(high_decay, 0x1.e5a1cap0f) - 95.0f
                                    : r4k_swf_mul(high_decay, 0x1.7b645ap-1f) + 1.8f;
  if (color > 0) {
    cutoff += r4k_swf_mul(r4k_swf_div(color, 50.0f), cutoff);
  } else {
    cutoff +=
        r4k_swf_div(r4k_swf_mul(r4k_swf_mul(cutoff, -4.0f), r4k_swf_div(-color, 50.0f)), 5.0f);
  }
  return r4k_swf_div(r4k_vss4_clamp(cutoff, 10.0f, 250.0f), 100.0f);
}

static void vss4_decay_word(r4k_vss4_emit emit, void *context, unsigned address, float value) {
  emit(context, 1, address, (uint32_t)r4k_swf_q23(value) & 0xffffffu);
}

static void vss4_decay_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                            void *context) {
  const unsigned rate = r4k_rate_is_double(hz) ? hz / 2 : hz;
  const unsigned room = preset->word[9] < 11 ? preset->word[9] : 0;
  const unsigned size = (unsigned)r4k_vss4_clamp((float)vss4_param(preset, 1), 0.0f, 15.0f);
  const uint8_t *profile = r4k_tables_vss4_room_decay[room][size];
  const unsigned bank = (r4k_rate_is_44k(rate) ? 2u : 0u) + (vss4_param(preset, 21) != 0);
  const float seconds =
      r4k_swf_mul(1.15f, r4k_vss4_clamp(vss4_decay_seconds(vss4_param(preset, 0)), 0.1f,
                                        vss4_decay_seconds(r4k_tables_vss4_max_decay[room])));
  const float high_decay = r4k_vss4_clamp((float)vss4_param(preset, 29), 10.0f, 500.0f);
  const float ratios[] = {
      r4k_swf_div(r4k_vss4_clamp((float)vss4_param(preset, 26), 10.0f, 500.0f), 100.0f),
      r4k_swf_div(r4k_vss4_clamp((float)vss4_param(preset, 27), 10.0f, 500.0f), 100.0f),
      r4k_swf_div(r4k_vss4_clamp((float)vss4_param(preset, 28), 10.0f, 500.0f), 100.0f),
      r4k_swf_div(high_decay, 100.0f),
      vss4_high_cut_ratio(high_decay, (float)vss4_param(preset, 25)),
  };
  const float low = vss4_pole(preset->word[30], rate);
  const float mid = vss4_pole(preset->word[31], rate);
  const float high = vss4_pole(preset->word[32], rate);
  const float spread = r4k_swf_div((float)vss4_param(preset, 14), 50.0f);
  for (unsigned channel = 0; channel < 2; ++channel) {
    const unsigned type = profile[channel];
    const r4k_tables_vss4_decay_geometry *const geometry =
        &r4k_tables_vss4_tank_geometry[bank][type];
    const float channel_seconds =
        r4k_swf_mul(seconds, r4k_swf_div((float)profile[2 + channel], 100.0f));
    const float length = r4k_swf_mul(channel_seconds, (float)rate);
    for (unsigned lane = 0; lane < 7; ++lane) {
      const float delay = r4k_swf_mul(-3.0f, (float)geometry->length[lane]);
      float gain[5];
      for (unsigned band = 0; band < 5; ++band) {
        gain[band] = vss4_attenuation(r4k_swf_div(delay, r4k_swf_mul(length, ratios[band])));
      }
      const float coefficients[] = {
          r4k_swf_mul(gain[3] + gain[4], 0.5f),
          low,
          r4k_swf_mul(gain[0] - gain[1], 1.0f - low),
          r4k_swf_mul(gain[3] - gain[4], 0.5f),
          mid,
          1.0f - mid,
          gain[1] - gain[2],
          high,
          1.0f - high,
          gain[2] - gain[3],
      };
      for (unsigned step = 0; step < 10; ++step) {
        vss4_decay_word(emit, context, 0x6b + 17 * (7 * channel + lane) + step, coefficients[step]);
      }
    }
    const float base = vss4_density(type, channel_seconds);
    const float adjusted =
        spread > 0.0f ? r4k_swf_mul(0.7f - base, spread) + base : r4k_swf_mul(1.0f + spread, base);
    const float diffuseness = adjusted > 0.7f ? 0.7f : adjusted;
    for (unsigned i = 0; i < 3; ++i) {
      const unsigned mask = geometry->signs >> i;
      const float gain = (mask & 8) == 0 ? 0.0f : (mask & 1) == 0 ? -diffuseness : diffuseness;
      vss4_decay_word(emit, context, 0x153 + channel + 2 * i, gain);
    }
  }
}

/* ---- the reflection modulation ---- */
static void vss4_reflect_delay_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                                    void *context) {
  const unsigned room = preset->word[9] < 11 ? preset->word[9] : 0;
  const int type = (int16_t)preset->word[15];
  const unsigned index = type < 0 ? 0 : type > 9 ? 9 : (unsigned)type;
  const r4k_tables_vss4_reflect_profile *const profile =
      r4k_tables_vss4_reflect_profiles[r4k_tables_vss4_room_profile[room][index]];
  const bool dual = r4k_rate_is_double(hz);
  const unsigned rate = dual ? hz / 2 : hz;
  const uint32_t base = dual ? 0x500 : 0x400;
  const int scale = (int16_t)preset->word[16];
  const float speed =
      r4k_swf_div(r4k_swf_mul((float)(int16_t)preset->word[17], 2.0f) + 100.0f, 100.0f);
  const float increment = r4k_swf_mul(speed < 0.01f ? 0.01f : speed, 0x1.cp32f);
  for (unsigned side = 0; side < 2; ++side) {
    for (unsigned lane = 0; lane < 7; ++lane) {
      const unsigned slot = 7 * side + lane;
      const unsigned phase = (((uint32_t)profile[side].degrees[lane] << 23) + 180u) / 360u;
      const unsigned delay = (profile[side].depth[lane] * rate + 22050u) / 44100u;
      const float period =
          r4k_swf_mul(r4k_swf_mul((float)profile[side].period[lane], 0.1f), (float)rate);
      emit(context, 0, base + slot, profile[side].enabled ? 3 : 0);
      emit(context, 0, 0xd5 + 2 * slot, (uint32_t)((int)delay * scale / 100) & 0xffffffu);
      emit(context, 0, 0xd4 + 2 * slot, phase);
      emit(context, 0, 0xf0 + slot, (uint32_t)r4k_swf_div(increment, period) & 0xffffffu);
    }
  }
}

/* ---- the short output filters ---- */
enum {
  GROUPS = 16,
  GROUP_NONE = 0xff,
  RATE_ROWS = 3,
  STAGED_WORDS = 6,
  BLOCK_WORDS = 3,
  DESIGN_ROUNDS = 4,
  /* Staging destination the DSP copies to Y: 6 words per round, 0x1e per
   * channel. The single-rate image starts at 0x1e6, the dual image at 0x1e2. */
  STAGE_SINGLE_BASE = 0x1e6,
  STAGE_DUAL_BASE = 0x1e2,
  STAGE_STRIDE = 6,
  CHANNEL_STRIDE = 0x1e,
  /* X:0x0005 tells the DSP how many words the staged block holds. */
  STAGE_TAG = 0x120,
  /* The trim block stages two words and a count instead of a biquad. */
  TRIM_COUNT = 2,
  TRIM_SINGLE_BASE = 0x22f,
  TRIM_DUAL_BASE = 0x207,
  TRIM_STRIDE = 2,
};

/* `mov.w e6,e6` tests the upper half of the word, the firmware's "not
 * effectively zero" test before a sign flip. */
static float vss4_negate_unless_tiny(float value) {
  return (vss4_to_bits(value) & 0xffff0000u) != 0 ? -value : value;
}

/* ROM 0x12e68: natural logarithm from one minimax rational pair over a
 * mantissa in [0.5, 1), with ln 2 split in two. */
static float vss4_log_12e68(float value) {
  if (!(value > 0.0f)) {
    return vss4_from_bits(0xff7fffff);
  }
  const uint32_t bits = vss4_to_bits(value);
  const uint32_t upper = bits >> 16;
  /* The firmware shifts the upper word, adds 0x82 to its high byte and sign
   * extends the low byte, which yields the exponent of the [0.5, 1) mantissa. */
  int exponent = (int8_t)(uint8_t)((((upper << 1) & 0xffffu) >> 8) + 0x82u);
  const float mantissa = vss4_from_bits(((upper & 0x807fu) | 0x3f00u) << 16 | (bits & 0xffffu));
  float numerator;
  float half;
  if (mantissa > vss4_from_bits(0x3f3504f3)) {
    numerator = r4k_swf_sub(mantissa, 1.0f);
    half = mantissa;
  } else {
    /* Below the pivot the polynomial runs on the corner itself, so the
     * denominator halves the difference instead of the mantissa. */
    exponent -= 1;
    numerator = r4k_swf_sub(mantissa, 0.5f);
    half = numerator;
  }
  const float denominator = r4k_swf_add(r4k_swf_mul(half, 0.5f), 0.5f);
  const float ratio = r4k_swf_div(numerator, denominator);
  const float square = r4k_swf_mul(ratio, ratio);
  float pair = r4k_swf_add(square, vss4_from_bits(0xc20eac02));
  pair = r4k_swf_add(r4k_swf_mul(pair, square), vss4_from_bits(0x439c0420));
  pair = r4k_swf_add(r4k_swf_mul(pair, square), vss4_from_bits(0xc4405ff5));
  float trail =
      r4k_swf_add(r4k_swf_mul(square, vss4_from_bits(0xbf4a20ae)), vss4_from_bits(0x41831251));
  trail = r4k_swf_add(r4k_swf_mul(trail, square), vss4_from_bits(0xc2803ff9));
  const float series = r4k_swf_mul(r4k_swf_mul(r4k_swf_div(trail, pair), square), ratio);
  const float poly = r4k_swf_add(series, ratio);
  const float scale = (float)exponent;
  return r4k_swf_add(r4k_swf_add(r4k_swf_mul(scale, vss4_from_bits(0xb95e8083)), poly),
                     r4k_swf_mul(scale, vss4_from_bits(0x3f318000)));
}

/* ROM 0x12e4e: exp(log base * exponent). */
static float vss4_pow_12e4e(float base, float exponent) {
  return r4k_swf_exp_12882(r4k_swf_mul(vss4_log_12e68(base), exponent));
}

/* ROM 0x2cffe: one vss4_curve byte as a float. The kinds are the vss4_curve flavours:
 * plain byte, level in quarter-dB steps, half-octaves, octaves and
 * percentages, signed where the image stores them signed. */
static float vss4_convert(unsigned value, unsigned kind) {
  switch (kind) {
  case 0:
    return (float)value;
  case 1:
    /* 0x12e10: pow(10, 1 + (value + 24) / 80). */
    return r4k_swf_pow(10.0f, r4k_swf_add(r4k_swf_mul((float)(value + 24u), 0.0125f), 1.0f));
  case 2:
    return r4k_swf_div((float)(int8_t)(uint8_t)value, 10.0f);
  case 3:
    return r4k_swf_div((float)(int8_t)(uint8_t)value, 2.0f);
  case 4:
    return r4k_swf_div((float)value, 10.0f);
  default:
    return r4k_swf_div((float)(int8_t)(uint8_t)value, 100.0f);
  }
}

/* 0x2d12a and 0x2d22a: vss4_blend two vss4_curve values. Levels vss4_blend geometrically and
 * only while both ends are positive; every other kind is linear. */
static float vss4_blend(float from, float to, int x_from, int x_to, int selector, unsigned kind) {
  const float fraction = r4k_swf_div((float)(selector - x_from), (float)(x_to - x_from));
  if (kind == 1 || kind == 4) {
    if (!(from > 0.0f) || !(to > 0.0f)) {
      return from;
    }
    return r4k_swf_mul(from, vss4_pow_12e4e(r4k_swf_div(to, from), fraction));
  }
  return r4k_swf_add(from, r4k_swf_mul(fraction, r4k_swf_sub(to, from)));
}

/* ROM 0x2d0a8: walk one six-byte vss4_curve record. `value` is the vss4_curve's own byte
 * and `selector` picks where on the vss4_curve the preset sits. */
static float vss4_curve(unsigned value, const uint8_t *record, int selector, unsigned kind) {
  const int low_x = (int8_t)record[0];
  const int inner_x = (int8_t)record[1];
  const int upper_x = (int8_t)record[3];
  const int outer_x = (int8_t)record[4];
  float result = vss4_convert(value, kind);
  const float first = vss4_convert(record[2], kind);
  const float second = vss4_convert(record[5], kind);
  if (inner_x < selector && inner_x < 50) {
    result = low_x > selector ? vss4_blend(result, first, inner_x, low_x, selector, kind) : first;
  }
  if (outer_x > selector && outer_x > -50) {
    result =
        upper_x >= selector ? second : vss4_blend(result, second, outer_x, upper_x, selector, kind);
  }
  return result;
}

/* ROM 0x250b8: max(min(value, high), low). */
static float vss4_clamp3(float value, float low, float high) {
  float result = value < high ? value : high;
  return result < low ? low : result;
}

/* ROM 0x25188: rescale a 44.1 kHz sample count to the image's base rate,
 * rounding to nearest. */
static unsigned vss4_rate_scale(unsigned value, unsigned rate_code) {
  if (rate_code == 1) {
    return value;
  }
  return (unsigned)((value * 48000u + HZ_44100 / 2u) / HZ_44100);
}

/* The eight (x, x, y) vss4_curve breakpoints at 0x14..0x43 of a filter record;
 * the image carries six distinct copies. */

/* Bytes 0x00..0x13 of the per-(location, group) filter record: the eight
 * vss4_curve inputs the design reads, the two selector bytes and the spare
 * bytes that only the writer reaches. */

/* Bytes 0x4e..0x56: three 44.1 kHz sample counts the writer rescales,
 * then three int8 percentages for the short-output gains. */

/* Index into r4k_tables_vss4_record for each (location, group). */

/* Offsets 0x33..0x72 of each location table: the descriptor group a
 * source position selects, 0xff when the location does not offer it. */

/* ROM 0x25d8a: a preset position walks to the nearest slot its location
 * offers, because the tables mark missing slots with 0xff. */

/* The group a source position selects. A position whose slot holds a byte past
 * the sixteen record groups would hand the firmware a pointer outside the
 * image, so this module declines instead of guessing. */
static unsigned vss4_group_of(unsigned location, int position) {
  const int slot = vss4_position_resolve(r4k_tables_vss4_position[location], position);
  if (slot < 0) {
    return GROUP_NONE;
  }
  const unsigned group = r4k_tables_vss4_position[location][slot];
  return group < GROUPS ? group : GROUP_NONE;
}

/* The selector byte of a record picks the preset word that steers its curves:
 * zero takes the first, one the second, anything else zero. */
static int vss4_selector_for(uint8_t byte, int first, int second) {
  if (byte == 0) {
    return first;
  }
  return byte == 1 ? second : 0;
}

typedef struct {
  float value[RATE_ROWS][RATE_ROWS];
} rate_rows;

/* The rate tables at 0x74bc8 (44.1 kHz family) and 0x74bec (48 kHz family).
 * Each holds the three biquad rows built from the image's doubled base rate. */
static const rate_rows k_rate_441 = {{{1.0f, 88200.0f, 7779239936.0f},
                                      {2.0f, 0.0f, -15558479872.0f},
                                      {1.0f, -88200.0f, 7779239936.0f}}};
static const rate_rows k_rate_48 = {{{1.0f, 96000.0f, 9216000000.0f},
                                     {2.0f, 0.0f, -18432000000.0f},
                                     {1.0f, -96000.0f, 9216000000.0f}}};

/* One staged block: ROM 0x2b02a writes the six words to X:0x011e, inserts the
 * word count after the first one, then points X:0x0004 at the destination and
 * X:0x0005 at the tag word. */
static void vss4_emit_staged(r4k_vss4_emit emit, void *context, uint32_t destination,
                             unsigned count, const uint32_t words[STAGED_WORDS]) {
  uint32_t address = 0x11e;
  for (unsigned i = 0; i < count; ++i) {
    emit(context, R4K_VSS4_X_SPACE, address++, words[i]);
    if (i == 0) {
      emit(context, R4K_VSS4_X_SPACE, address++, count);
    }
  }
  emit(context, R4K_VSS4_X_SPACE, 0x004, destination);
  emit(context, R4K_VSS4_X_SPACE, 0x005, STAGE_TAG);
}

/* ROM 0x26720: design the four staged blocks of one channel and emit them,
 * then the six channel words. `head` is the record's vss4_curve header and
 * `record` its breakpoints. */
static void vss4_emit_design(r4k_vss4_emit emit, void *context, const uint8_t head[0x14],
                             const uint8_t record[48], const rate_rows *rows, int first_selector,
                             int second_selector, float rate, unsigned channel, bool dual) {
  float warped[DESIGN_ROUNDS];
  float gain[DESIGN_ROUNDS];
  float tail[DESIGN_ROUNDS];
  float percent[DESIGN_ROUNDS];
  /* The corners read the color knobs directly even if a biquad swaps them. */
  const float first =
      vss4_clamp3(vss4_curve(head[0], record + 0x00, first_selector, 1), 10.0f, 1000.0f);
  const float last =
      vss4_clamp3(vss4_curve(head[0x11], record + 0x2a, second_selector, 1), 500.0f, 20000.0f);
  const int first_band = vss4_selector_for(head[0x12], first_selector, second_selector);
  const int second_band = vss4_selector_for(head[0x13], first_selector, second_selector);
  gain[0] = vss4_clamp3(vss4_curve(head[1], record + 0x06, first_band, 2), -100.0f, 18.0f);
  gain[1] = vss4_clamp3(vss4_curve(head[5], record + 0x18, second_band, 2), -100.0f, 18.0f);
  warped[0] = vss4_clamp3(vss4_curve(head[2], record + 0x0c, first_band, 1), 100.0f, 10000.0f);
  warped[1] = vss4_clamp3(vss4_curve(head[6], record + 0x1e, second_band, 1), 100.0f, 10000.0f);
  tail[0] = vss4_clamp3(vss4_curve(head[3], record + 0x12, first_band, 4), 0.05f, 50.0f);
  tail[1] = vss4_clamp3(vss4_curve(head[7], record + 0x24, second_band, 4), 0.05f, 50.0f);
  warped[2] = vss4_convert(head[0x0a], 1);
  warped[3] = vss4_convert(head[0x0e], 1);
  gain[2] = vss4_convert(head[9], 2);
  gain[3] = vss4_convert(head[0x0d], 2);
  tail[2] = vss4_convert(head[0x0b], 4);
  tail[3] = vss4_convert(head[0x0f], 4);
  percent[0] = vss4_convert(head[4], 5);
  percent[1] = vss4_convert(head[8], 5);
  percent[2] = vss4_convert(head[0x0c], 5);
  percent[3] = vss4_convert(head[0x10], 5);

  const float two_pi = vss4_from_bits(0x40c90fdb);
  const float pi = vss4_from_bits(0x40490fdb);
  /* exp(-2 pi f / rate) - 1, the corner both channel words carry. */
  const float corner = r4k_swf_sub(-1.0f, vss4_negate_unless_tiny(r4k_swf_exp_12882(
                                              r4k_swf_div(r4k_swf_mul(first, -two_pi), rate))));
  /* The shelf corner travels through the rate-scaled tangent. */
  const float tangent = r4k_swf_tan(r4k_swf_div(r4k_swf_mul(last, pi), rate));
  const float scaled = r4k_swf_mul(tangent, rate);
  const float bend = r4k_swf_div(r4k_swf_sub(scaled, rate), r4k_swf_add(scaled, rate));
  const float level = r4k_swf_div(r4k_swf_add(bend, 1.0f), 2.0f);
  const float prewarp = r4k_swf_div(rate, pi);
  for (unsigned i = 0; i < DESIGN_ROUNDS; ++i) {
    warped[i] = r4k_swf_mul(prewarp, r4k_swf_tan(r4k_swf_div(r4k_swf_mul(warped[i], pi), rate)));
  }

  for (unsigned i = 0; i < DESIGN_ROUNDS; ++i) {
    const float weight = r4k_swf_pow_db(fabsf(gain[i]));
    const float angle = r4k_swf_mul(warped[i], two_pi);
    const float pole = r4k_swf_mul(
        vss4_pow_12e4e(weight, r4k_swf_div(vss4_negate_unless_tiny(percent[i]), 4.0f)), angle);
    const float radius = r4k_swf_div(r4k_swf_mul(angle, angle), pole);
    const float peak =
        r4k_swf_mul(vss4_pow_12e4e(weight, r4k_swf_sub(fabsf(percent[i]), 1.0f)), tail[i]);
    /* A positive damping term inverts the ratio of the quadratic forms. */
    const float ratio = percent[i] > 0.0f
                            ? r4k_swf_div(r4k_swf_mul(radius, radius), r4k_swf_mul(pole, pole))
                            : 1.0f;
    const float numerator[RATE_ROWS] = {r4k_swf_mul(r4k_swf_mul(pole, pole), ratio),
                                        r4k_swf_mul(r4k_swf_div(pole, peak), ratio), ratio};
    const float denominator[RATE_ROWS] = {r4k_swf_mul(radius, radius), r4k_swf_div(radius, tail[i]),
                                          1.0f};
    float matrix[RATE_ROWS][2];
    for (unsigned row = 0; row < RATE_ROWS; ++row) {
      matrix[row][0] = gain[i] > 0.0f ? numerator[row] : denominator[row];
      matrix[row][1] = gain[i] > 0.0f ? denominator[row] : numerator[row];
    }
    float out[RATE_ROWS][2];
    for (unsigned row = 0; row < RATE_ROWS; ++row) {
      for (unsigned column = 0; column < 2; ++column) {
        out[row][column] =
            r4k_swf_add(r4k_swf_add(r4k_swf_mul(matrix[2][column], rows->value[row][2]),
                                    r4k_swf_mul(matrix[1][column], rows->value[row][1])),
                        r4k_swf_mul(matrix[0][column], rows->value[row][0]));
      }
    }
    const float divisor = out[0][1];
    for (unsigned row = 0; row < RATE_ROWS; ++row) {
      for (unsigned column = 0; column < 2; ++column) {
        out[row][column] = r4k_swf_div(out[row][column], divisor);
      }
    }
    out[1][1] = r4k_swf_div(out[1][1], -2.0f);
    out[2][1] = r4k_swf_mul(out[2][1], -1.0f);
    float reach = r4k_swf_mul(weight, 2.0f);
    if (gain[i] > 0.0f) {
      for (unsigned row = 0; row < RATE_ROWS; ++row) {
        out[row][0] = r4k_swf_div(out[row][0], reach);
      }
      reach = r4k_swf_mul(reach, 0.0625f);
    } else {
      for (unsigned row = 0; row < RATE_ROWS; ++row) {
        out[row][0] = r4k_swf_div(out[row][0], 2.0f);
      }
      reach = 0.125f;
    }
    /* The DSP block wants the numerators first, then the outer denominator,
     * the inner denominator and the reach word. */
    uint32_t staged[STAGED_WORDS];
    staged[0] = (uint32_t)r4k_swf_q23(out[0][0]) & 0xffffffu;
    staged[1] = (uint32_t)r4k_swf_q23(out[2][0]) & 0xffffffu;
    staged[2] = (uint32_t)r4k_swf_q23(out[1][0]) & 0xffffffu;
    staged[3] = (uint32_t)r4k_swf_q23(out[2][1]) & 0xffffffu;
    staged[4] = (uint32_t)r4k_swf_q23(out[1][1]) & 0xffffffu;
    staged[5] = (uint32_t)r4k_swf_q23(reach) & 0xffffffu;
    const uint32_t base = dual ? STAGE_DUAL_BASE : STAGE_SINGLE_BASE;
    vss4_emit_staged(emit, context,
                     base + (uint32_t)(STAGE_STRIDE * i) + (uint32_t)(CHANNEL_STRIDE * channel),
                     STAGED_WORDS, staged);
  }

  const uint32_t offset = (uint32_t)(CHANNEL_STRIDE * channel);
  const uint32_t corner_word = (uint32_t)r4k_swf_q23(corner) & 0xffffffu;
  const uint32_t vss4_level_word = (uint32_t)r4k_swf_q23(level) & 0xffffffu;
  const uint32_t bend_word = (uint32_t)r4k_swf_q23(bend) & 0xffffffu;
  if (dual) {
    emit(context, R4K_VSS4_Y_SPACE, 0x1df + offset, corner_word);
    emit(context, R4K_VSS4_Y_SPACE, 0x1e0 + offset, corner_word);
    emit(context, R4K_VSS4_Y_SPACE, 0x1e1 + offset, 0x7fffff);
    emit(context, R4K_VSS4_Y_SPACE, 0x1fa + offset, vss4_level_word);
    emit(context, R4K_VSS4_Y_SPACE, 0x1fb + offset, vss4_level_word);
    emit(context, R4K_VSS4_Y_SPACE, 0x1fc + offset, bend_word);
    return;
  }
  emit(context, R4K_VSS4_Y_SPACE, 0x1e3 + offset, corner_word);
  emit(context, R4K_VSS4_Y_SPACE, 0x1e4 + offset, corner_word);
  emit(context, R4K_VSS4_Y_SPACE, 0x1e5 + offset, 0x7fffff);
  emit(context, R4K_VSS4_Y_SPACE, 0x1fe + offset, vss4_level_word);
  emit(context, R4K_VSS4_Y_SPACE, 0x1ff + offset, vss4_level_word);
  emit(context, R4K_VSS4_Y_SPACE, 0x200 + offset, bend_word);
}

/* ROM 0x274b0: three short-output gain pairs per channel, then the six scaled
 * sample counts from both channel blocks. */
static void vss4_emit_writer(r4k_vss4_emit emit, void *context, const uint8_t *const tail[CHANNELS],
                             bool dual, unsigned rate_code) {
  const unsigned channels = dual ? 1u : CHANNELS;
  for (unsigned channel = 0; channel < channels; ++channel) {
    const uint8_t *block = tail[channel];
    for (unsigned index = 0; index < BLOCK_WORDS; ++index) {
      const float value = r4k_swf_div((float)(int8_t)block[6 + index], 100.0f);
      const uint32_t gain = (uint32_t)r4k_swf_q23(value) & 0xffffffu;
      const uint32_t square = (uint32_t)r4k_swf_q23(r4k_swf_mul(value, value)) & 0xffffffu;
      if (dual) {
        emit(context, R4K_VSS4_Y_SPACE, 0x1fd + 2u * index + 6u * channel, gain);
        emit(context, R4K_VSS4_Y_SPACE, 0x1fe + 2u * index + 6u * channel, square);
        continue;
      }
      emit(context, R4K_VSS4_Y_SPACE, 0x21f + 2u * index + 6u * channel, gain);
      emit(context, R4K_VSS4_Y_SPACE, 0x220 + 2u * index + 6u * channel, square);
    }
  }
  unsigned length[CHANNELS][BLOCK_WORDS];
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    for (unsigned index = 0; index < BLOCK_WORDS; ++index) {
      const uint8_t *block = tail[channel] + 2u * index;
      length[channel][index] = vss4_rate_scale((unsigned)block[0] << 8 | block[1], rate_code);
    }
  }
  if (dual) {
    emit(context, R4K_VSS4_Y_SPACE, 0x1dc, length[0][0]);
    emit(context, R4K_VSS4_Y_SPACE, 0x1dd, length[0][1]);
    emit(context, R4K_VSS4_Y_SPACE, 0x1de, length[0][2]);
    return;
  }
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    for (unsigned index = 0; index < BLOCK_WORDS; ++index) {
      emit(context, R4K_VSS4_Y_SPACE, 0x1dd + 3u * channel + index, length[channel][index]);
    }
  }
}

/* ROM 0x25e68: the trim block after the design. It stages the same corner word
 * twice with a count of two, and points X:0x0004 at a per-channel slot. */
static void vss4_emit_trim(r4k_vss4_emit emit, void *context, float rate, bool dual) {
  const float corner =
      r4k_swf_sub(r4k_swf_exp(r4k_swf_div(vss4_from_bits(0xc1490fda), rate)), 1.0f);
  const uint32_t word = (uint32_t)r4k_swf_q23(corner) & 0xffffffu;
  const uint32_t staged[STAGED_WORDS] = {word, word, 0, 0, 0, 0};
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    const uint32_t base = dual ? TRIM_DUAL_BASE : TRIM_SINGLE_BASE;
    vss4_emit_staged(emit, context, base + TRIM_STRIDE * channel, TRIM_COUNT, staged);
  }
}

void vss4_short_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit,
                     void *context) {
  if (preset == NULL || emit == NULL) {
    return;
  }
  bool dual;
  float rate;
  unsigned rate_code;
  const rate_rows *rows;
  switch (hz) {
  case HZ_44100:
    dual = false;
    rate = 44100.0f;
    rate_code = 1;
    rows = &k_rate_441;
    break;
  case HZ_88200:
    dual = true;
    rate = 44100.0f;
    rate_code = 1;
    rows = &k_rate_441;
    break;
  case HZ_48000:
    dual = false;
    rate = 48000.0f;
    rate_code = 2;
    rows = &k_rate_48;
    break;
  case HZ_96000:
    dual = true;
    rate = 48000.0f;
    rate_code = 2;
    rows = &k_rate_48;
    break;
  default:
    return;
  }
  const unsigned location = preset->word[9] <= 10 ? preset->word[9] : 0;
  const int first_selector = (int16_t)preset->word[18];
  const int second_selector = (int16_t)preset->word[19];
  const int position[CHANNELS] = {(int16_t)preset->word[11], (int16_t)preset->word[12]};
  unsigned group[CHANNELS];
  const uint8_t *record[CHANNELS];
  const uint8_t *tail[CHANNELS];
  for (unsigned channel = 0; channel < CHANNELS; ++channel) {
    group[channel] = vss4_group_of(location, position[channel]);
    if (group[channel] == GROUP_NONE) {
      return;
    }
    record[channel] =
        r4k_tables_vss4_record[r4k_tables_vss4_record_index[location][group[channel]]];
    tail[channel] = r4k_tables_vss4_tail[location][group[channel]];
  }

  const unsigned channels = dual ? 1u : CHANNELS;
  for (unsigned channel = 0; channel < channels; ++channel) {
    const uint8_t *head = r4k_tables_vss4_head[location][group[channel]];
    vss4_emit_design(emit, context, head, record[channel], rows, first_selector, second_selector,
                     rate, channel, dual);
  }
  vss4_emit_writer(emit, context, tail, dual, rate_code);
  vss4_emit_trim(emit, context, rate, dual);
}

/* ---- the modulation ring ---- */
enum {
  R4K_VSS4_MOD_LINES = 17,
  R4K_VSS4_MOD_SCALE_RATE = 44100,
  R4K_VSS4_MOD_RATE_441K = 44100,
  R4K_VSS4_MOD_RATE_48K = 48000,
  R4K_VSS4_MOD_LINE_WORDS = 7,
  R4K_VSS4_MOD_LINE_GROUPS = 5,
  R4K_VSS4_MOD_CHANNEL_STRIDE = 0x23,
  /* 0x28eb0 and 0x2922c round the base rate over 1000 into the line delays. */
  R4K_VSS4_MOD_RATE_DIVISOR = 1000,
};

/* A 0x42-byte tank line record: the signed level word at +0, three runs of
 * seven Q23 words, the three delay words 0x2996c copies and the flags byte at
 * +0x3b. */
typedef struct {
  int16_t level;
  uint16_t a[R4K_VSS4_MOD_LINE_WORDS];
  uint16_t b[R4K_VSS4_MOD_LINE_WORDS];
  uint16_t c[R4K_VSS4_MOD_LINE_WORDS];
  uint16_t delay[3];
  uint8_t flags;
} r4k_vss4_mod_line;

/* Per location and size word: the tank line record each channel reads. */

/* Per location and size word: the level trim byte each channel starts from. */

/* Per location and size word: the predelay offset in 1/44100 s units. */

/* The tank line records, one block per rate family and size class: ROM
 * 0x7b160/0x7bbb0 hold the 48 kHz words and 0x7ac38/0x7b688 the 44.1 kHz
 * copies the load routine picks when the rate code is 1. Each record is a
 * signed level word, three runs of seven Q23 words, the three delay words
 * 0x2996c copies and the flags byte at +0x3b. */
static const r4k_vss4_mod_line k_lines[2][2][R4K_VSS4_MOD_LINES] = {
    {
        {
            {-100,
             {1727, 1780, 1978, 2229, 2368, 2601, 2734},
             {784, 799, 808, 884, 959, 1156, 959},
             {436, 399, 403, 442, 478, 577, 478},
             {372, 840, 733},
             0x0d},
            {-100,
             {1727, 1780, 1978, 2229, 2368, 2601, 2734},
             {784, 799, 808, 884, 959, 1156, 959},
             {436, 399, 403, 442, 478, 577, 478},
             {1291, 840, 733},
             0x3c},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {358, 970, 777},
             0x0b},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {374, 970, 777},
             0x0a},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {420, 970, 777},
             0x0a},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {426, 970, 777},
             0x0b},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {352, 970, 777},
             0x0b},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {361, 970, 777},
             0x0a},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {1302, 970, 777},
             0x3b},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {1206, 970, 777},
             0x3b},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {1302, 1056, 775},
             0x38},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {1206, 1056, 775},
             0x39},
            {-90,
             {1907, 1972, 2208, 2427, 2646, 2875, 2954},
             {821, 876, 967, 1066, 1147, 1259, 1379},
             {410, 438, 483, 533, 570, 630, 689},
             {1302, 1056, 868},
             0x3c},
            {-100,
             {1949, 2019, 2211, 2461, 2697, 2905, 2965},
             {771, 824, 1036, 1099, 1207, 1109, 1157},
             {378, 410, 519, 550, 604, 554, 578},
             {380, 883, 726},
             0x0d},
            {-100,
             {1949, 2019, 2211, 2461, 2697, 2905, 2965},
             {771, 824, 1036, 1099, 1207, 1109, 1157},
             {378, 410, 519, 550, 604, 554, 578},
             {1308, 882, 801},
             0x3d},
            {-100,
             {2097, 2158, 2404, 2672, 2890, 3138, 3348},
             {908, 914, 1050, 1167, 1194, 1368, 1433},
             {452, 457, 520, 583, 571, 685, 713},
             {366, 913, 726},
             0x0b},
            {-100,
             {2097, 2158, 2404, 2672, 2890, 3138, 3348},
             {908, 914, 1050, 1167, 1194, 1368, 1433},
             {455, 457, 520, 583, 571, 685, 713},
             {1428, 913, 726},
             0x3b},
        },
        {
            {-100,
             {1744, 1795, 1997, 2251, 2392, 2627, 2761},
             {800, 803, 807, 907, 960, 1166, 976},
             {444, 401, 401, 453, 473, 583, 489},
             {368, 848, 740},
             0x0d},
            {-100,
             {1744, 1795, 1997, 2251, 2392, 2627, 2761},
             {800, 803, 807, 907, 960, 1166, 976},
             {444, 401, 401, 453, 473, 583, 489},
             {1304, 848, 740},
             0x3c},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 877, 974, 1060, 1157, 1251, 1355},
             {397, 435, 482, 528, 591, 624, 682},
             {356, 960, 769},
             0x0b},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {368, 960, 769},
             0x0a},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {422, 960, 769},
             0x0a},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {427, 960, 769},
             0x09},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {356, 960, 769},
             0x09},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {367, 960, 769},
             0x08},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 877, 974, 1060, 1157, 1251, 1355},
             {397, 435, 482, 528, 591, 624, 682},
             {1289, 960, 769},
             0x3b},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 876, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {1194, 960, 769},
             0x3b},
            {-90,
             {1888, 1954, 2186, 2403, 2620, 2846, 2924},
             {798, 877, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {1289, 1046, 771},
             0x38},
            {-90,
             {1888, 1953, 2186, 2403, 2620, 2846, 2924},
             {798, 877, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {1213, 1057, 771},
             0x39},
            {-90,
             {1888, 1953, 2186, 2403, 2620, 2846, 2924},
             {798, 877, 974, 1060, 1157, 1251, 1355},
             {397, 435, 481, 528, 591, 624, 682},
             {1296, 1090, 859},
             0x3c},
            {-100,
             {1967, 2039, 2231, 2483, 2722, 2931, 2998},
             {778, 817, 1041, 1105, 1208, 1119, 1162},
             {381, 417, 405, 552, 610, 559, 583},
             {384, 891, 808},
             0x0d},
            {-100,
             {1967, 2039, 2231, 2483, 2722, 2931, 2998},
             {778, 817, 1041, 1105, 1208, 1119, 1162},
             {381, 417, 405, 552, 610, 559, 583},
             {1320, 891, 808},
             0x3d},
            {-100,
             {2080, 2140, 2384, 2649, 2865, 3114, 3320},
             {911, 894, 1041, 1154, 1179, 1357, 1413},
             {448, 446, 516, 577, 564, 679, 707},
             {361, 905, 720},
             0x0b},
            {-100,
             {2080, 2140, 2384, 2649, 2865, 3114, 3320},
             {911, 894, 1041, 1154, 1179, 1357, 1413},
             {448, 446, 516, 577, 564, 679, 707},
             {1416, 905, 720},
             0x3b},
        },
    },
    {
        {
            {-100,
             {1587, 1635, 1817, 2048, 2176, 2390, 2512},
             {720, 734, 742, 812, 881, 1062, 881},
             {401, 367, 370, 406, 439, 530, 439},
             {342, 772, 673},
             0x0d},
            {-100,
             {1587, 1635, 1817, 2048, 2176, 2390, 2512},
             {720, 734, 742, 812, 881, 1062, 881},
             {401, 367, 370, 406, 439, 530, 439},
             {1186, 772, 673},
             0x3c},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {329, 891, 714},
             0x0b},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {344, 891, 714},
             0x0a},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {386, 891, 714},
             0x0a},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {391, 891, 714},
             0x0b},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {323, 891, 714},
             0x0b},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {332, 891, 714},
             0x0a},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {1196, 891, 714},
             0x3b},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {1108, 891, 714},
             0x3b},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {1196, 970, 712},
             0x38},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {1108, 970, 712},
             0x39},
            {-90,
             {1752, 1812, 2029, 2230, 2431, 2641, 2714},
             {754, 805, 888, 979, 1054, 1157, 1267},
             {377, 402, 444, 490, 524, 579, 633},
             {1196, 970, 797},
             0x3c},
            {-100,
             {1791, 1855, 2031, 2261, 2478, 2669, 2724},
             {708, 757, 952, 1010, 1109, 1019, 1063},
             {347, 377, 477, 505, 555, 509, 531},
             {349, 811, 667},
             0x0d},
            {-100,
             {1791, 1855, 2031, 2261, 2478, 2669, 2724},
             {708, 757, 952, 1010, 1109, 1019, 1063},
             {347, 377, 477, 505, 555, 509, 531},
             {1202, 811, 736},
             0x3d},
            {-100,
             {1927, 1983, 2209, 2455, 2655, 2883, 3076},
             {834, 840, 965, 1072, 1097, 1257, 1317},
             {415, 420, 478, 536, 525, 629, 655},
             {336, 839, 667},
             0x0b},
            {-100,
             {1927, 1983, 2209, 2455, 2655, 2883, 3076},
             {834, 840, 965, 1072, 1097, 1257, 1317},
             {418, 420, 478, 536, 525, 629, 655},
             {1312, 839, 667},
             0x3b},
        },
        {
            {-100,
             {1603, 1649, 1835, 2068, 2197, 2413, 2536},
             {735, 738, 741, 833, 882, 1071, 897},
             {408, 368, 368, 416, 435, 535, 449},
             {338, 780, 680},
             0x0d},
            {-100,
             {1603, 1649, 1835, 2068, 2197, 2413, 2536},
             {735, 738, 741, 833, 882, 1071, 897},
             {408, 368, 368, 416, 435, 535, 449},
             {1198, 780, 680},
             0x3c},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 806, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {327, 882, 707},
             0x0b},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {338, 882, 707},
             0x0a},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {388, 882, 707},
             0x0a},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {392, 882, 707},
             0x09},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {327, 882, 707},
             0x09},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {337, 882, 707},
             0x08},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 806, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {1184, 882, 707},
             0x3b},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 805, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {1097, 882, 707},
             0x3b},
            {-90,
             {1734, 1795, 2009, 2208, 2407, 2615, 2687},
             {733, 806, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {1184, 961, 708},
             0x38},
            {-90,
             {1734, 1794, 2009, 2208, 2407, 2615, 2687},
             {733, 806, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {1115, 971, 708},
             0x39},
            {-90,
             {1734, 1794, 2009, 2208, 2407, 2615, 2687},
             {733, 806, 895, 974, 1063, 1149, 1245},
             {365, 400, 442, 485, 543, 573, 627},
             {1191, 1001, 789},
             0x3c},
            {-100,
             {1807, 1873, 2049, 2282, 2501, 2693, 2754},
             {715, 751, 956, 1015, 1110, 1028, 1068},
             {350, 383, 372, 507, 560, 514, 536},
             {353, 818, 743},
             0x0d},
            {-100,
             {1807, 1873, 2049, 2282, 2501, 2693, 2754},
             {715, 751, 956, 1015, 1110, 1028, 1068},
             {350, 383, 372, 507, 560, 514, 536},
             {1213, 818, 743},
             0x3d},
            {-100,
             {1911, 1966, 2190, 2434, 2633, 2861, 3050},
             {837, 821, 957, 1060, 1083, 1246, 1298},
             {412, 410, 474, 530, 518, 624, 649},
             {332, 832, 661},
             0x0b},
            {-100,
             {1911, 1966, 2190, 2434, 2633, 2861, 3050},
             {837, 821, 957, 1060, 1083, 1246, 1298},
             {412, 410, 474, 530, 518, 624, 649},
             {1301, 832, 661},
             0x3b},
        },
    },
};

/* ROM 0x25188: the offsets are stored at 44100 Hz and converted to the rate the
 * writers run at, rounded to nearest. The 44.1 kHz image already matches. */
static uint32_t vss4_offset_word(unsigned value, unsigned code) {
  if (code == 1) {
    return value;
  }
  return (value * R4K_VSS4_MOD_RATE_48K + R4K_VSS4_MOD_SCALE_RATE / 2) / R4K_VSS4_MOD_SCALE_RATE;
}

/* ROM 0x1267c: binary32 to the DSP's Q23 word. */
static uint32_t vss4_to_q23(float value) { return (uint32_t)r4k_swf_q23(value) & 0xffffffu; }

/* ROM 0x1307e: the level parameter's half-dB vss4_curve. Positive input is full
 * scale, -100 or lower is the off sentinel. */
static float vss4_level_curve(int value) {
  if (value > 0) {
    return 0.0f;
  }
  if (value >= -80) {
    return (float)value * 0.5f;
  }
  if (value > -100) {
    return (float)(3 * value + 200);
  }
  return -200.0f;
}

/* ROM 0x28eb0's pan trim (0x2beac) always takes the branch that returns zero:
 * every comparison it makes is against its own constants, so the level words
 * only carry the payload's level word and the location's trim byte. */
static uint32_t vss4_level_word(const r4k_vss4_mod_line *line, int trim_byte) {
  float db = (float)line->level / 10.0f;
  db += (float)trim_byte / 10.0f;
  db += -6.0f;
  if (db > 0.0f) {
    db = 0.0f;
  }
  return vss4_to_q23(r4k_swf_pow_db(db));
}

void vss4_mod_emit(const r4k_vss4_preset *preset, unsigned hz, r4k_vss4_emit emit, void *context) {
  /* ROM 0x79708 and 0x7a148, entries every factory preset selects. */
  static const uint32_t k_diffuser[12] = {0x7fffff, 0,        0, 0, 0x7fffff, 0,
                                          0,        0x7fffff, 0, 0, 0x200000, 0};
  /* ROM 0x250e2: the writers run at the image's base rate. The load routine
   * keys the line table on the rate code: 1 is the 44.1 kHz family, everything
   * else the 48 kHz words. */
  const unsigned rate = r4k_rate_is_double(hz) ? hz / 2 : hz;
  const unsigned code = rate == R4K_VSS4_MOD_RATE_441K ? 1 : 2;
  const int32_t rate_step = (int32_t)((float)rate / (float)R4K_VSS4_MOD_RATE_DIVISOR + 0.5f);
  const unsigned dual = r4k_rate_is_double(hz);
  const unsigned location = preset->word[9] <= 10 ? preset->word[9] : 0;
  const unsigned size = preset->word[1] <= 15 ? preset->word[1] : 15;
  const uint32_t copy = dual ? 0x500 : 0x400;
  const r4k_vss4_mod_line *lines = k_lines[code == 1][preset->word[21] != 0];
  const r4k_vss4_mod_line *line[2];

  for (unsigned channel = 0; channel < 2; ++channel) {
    line[channel] = &lines[r4k_tables_vss4_line_index[location][size][channel]];
  }

  for (unsigned channel = 0; channel < 2; ++channel) {
    for (unsigned i = 0; i < 12; ++i) {
      emit(context, R4K_VSS4_Y_SPACE, 0x41 + 12 * channel + i, k_diffuser[i]);
    }
  }

  const uint32_t ramp = vss4_to_q23(r4k_swf_pow_db(vss4_level_curve((int16_t)preset->word[5])));
  const float frames = (float)(int16_t)preset->word[3] * ((float)rate / 1000.0f);
  const int32_t predelay = (int32_t)(frames + 0.5f);
  for (unsigned channel = 0; channel < 2; ++channel) {
    for (unsigned group = 0; group < 2; ++group) {
      const r4k_vss4_mod_line *trim = &lines[r4k_tables_vss4_line_index[location][size][group]];
      emit(context, R4K_VSS4_X_SPACE, 0xd0 + 2 * group + channel,
           vss4_level_word(trim, (int8_t)r4k_tables_vss4_trim_byte[location][size][group]));
    }
    emit(context, R4K_VSS4_Y_SPACE, 0x15e - channel, ramp);
    int32_t previous = 0;
    for (unsigned group = 0; group < 2; ++group) {
      int32_t offset =
          (int32_t)vss4_offset_word(r4k_tables_vss4_offset_441[location][size][group], code) +
          predelay;
      if (offset > 0x7fff) {
        offset = 0x7fff;
      }
      if (offset < 0) {
        offset = 0;
      }
      emit(context, R4K_VSS4_Y_SPACE, 0x5b + 2 * group + channel,
           (uint32_t)(offset - previous) & 0xffffffu);
      previous = offset;
    }
    emit(context, R4K_VSS4_X_SPACE, dual ? 0x18 : 0x10, 0x100);
  }

  for (unsigned channel = 0; channel < 2; ++channel) {
    int32_t a[R4K_VSS4_MOD_LINE_WORDS];
    int32_t b[R4K_VSS4_MOD_LINE_WORDS];
    int32_t c[R4K_VSS4_MOD_LINE_WORDS];
    int32_t d[R4K_VSS4_MOD_LINE_WORDS];
    for (unsigned k = 0; k < R4K_VSS4_MOD_LINE_WORDS; ++k) {
      a[k] = (int16_t)line[channel]->a[k];
      b[k] = (int16_t)line[channel]->b[k];
      c[k] = (int16_t)line[channel]->c[k];
      d[k] = a[k] - b[k] - c[k] - 1;
    }
    const uint32_t base = 0x167 + R4K_VSS4_MOD_CHANNEL_STRIDE * channel;
    const uint32_t mirror = copy + 7 * channel;
    emit(context, R4K_VSS4_Y_SPACE, base + 0, (uint32_t)(-1 - d[0]) & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 1, (uint32_t)b[0] & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 2, (uint32_t)c[0] & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 3, (uint32_t)(d[1] + rate_step + 1) & 0xffffffu);
    /* Each line adds the next line's delay and the previous line's end, so the
     * five words are one running cascade: the H8 keeps the sum in er0. */
    int32_t carry = -(b[0] + c[0] + d[1] + rate_step + 3);
    emit(context, R4K_VSS4_Y_SPACE, base + 4, (uint32_t)carry & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, mirror + 0, (uint32_t)(-1 - d[0]) & 0xffffffu);
    for (unsigned k = 1; k <= R4K_VSS4_MOD_LINE_GROUPS; ++k) {
      emit(context, R4K_VSS4_Y_SPACE, base + 5 * k + 0, (uint32_t)(-1 - d[k]) & 0xffffffu);
      emit(context, R4K_VSS4_Y_SPACE, base + 5 * k + 1, (uint32_t)(b[k] - carry) & 0xffffffu);
      emit(context, R4K_VSS4_Y_SPACE, base + 5 * k + 2, (uint32_t)c[k] & 0xffffffu);
      emit(context, R4K_VSS4_Y_SPACE, base + 5 * k + 3,
           (uint32_t)(d[k + 1] + rate_step + 1) & 0xffffffu);
      carry = -(b[k] + c[k] + d[k + 1] + rate_step + 3);
      emit(context, R4K_VSS4_Y_SPACE, base + 5 * k + 4, (uint32_t)carry & 0xffffffu);
      emit(context, R4K_VSS4_Y_SPACE, mirror + k, (uint32_t)(-1 - d[k]) & 0xffffffu);
    }
    emit(context, R4K_VSS4_Y_SPACE, base + 30, (uint32_t)(-1 - d[6]) & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 31, (uint32_t)(b[6] - carry) & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 32, (uint32_t)c[6] & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, base + 33, (uint32_t)(-(b[6] + c[6] + 2)) & 0xffffffu);
    emit(context, R4K_VSS4_Y_SPACE, mirror + 6, (uint32_t)(-1 - d[6]) & 0xffffffu);
  }

  emit(context, R4K_VSS4_Y_SPACE, 0x160, 0x2000);
  for (unsigned channel = 0; channel < 2; ++channel) {
    for (unsigned i = 0; i < 3; ++i) {
      emit(context, R4K_VSS4_Y_SPACE, 0x161 + 2 * i + channel, (uint32_t)line[channel]->delay[i]);
    }
  }
  for (unsigned channel = 0; channel < 2; ++channel) {
    emit(context, R4K_VSS4_X_SPACE, 0xc + channel, (line[channel]->flags & 0x30) != 0 ? 0 : 1);
  }
}

/* ---- the image start code ---- */
/* The double-rate image fills the unwritten low-memory slots with A1 = 2 at startup. */
typedef struct {
  uint16_t address;
  uint16_t count;
  int32_t value;
} factory_word;

typedef struct {
  const factory_word *words;
  unsigned count;
} factory_table;

typedef struct {
  factory_table x;
  factory_table y;
  const factory_word *copies;
  unsigned copy_count;
} factory_layout;

static const factory_word single_x[] = {
    {0x000005, 1, 0x000000}, {0x000011, 1, 0x004fc4}, {0x000017, 1, 0x000709},
    {0x00001b, 1, 0x0002c4}, {0x000041, 1, 0x000087}, {0x000042, 1, 0x000059},
    {0x000043, 1, 0x000041}, {0x000044, 1, 0x198000}, {0x000045, 1, 0x0000d0},
    {0x000046, 1, 0x00005b}, {0x000047, 1, 0x00000a}, {0x000048, 1, 0x00005f},
    {0x000049, 1, 0x000167}, {0x00004a, 1, 0x000094}, {0x00004b, 1, 0x198000},
    {0x00004c, 1, 0x1a0000}, {0x00004d, 1, 0x000160}, {0x00004e, 1, 0x1b0000},
    {0x000053, 1, 0x0000d4}, {0x000054, 1, 0x0000fe}, {0x000055, 1, 0x0000f0},
    {0x000056, 1, 0x000400}, {0x000059, 1, 0x0000d4}, {0x00005a, 1, 0x0000fe},
    {0x00005b, 1, 0x0000f0}, {0x00005c, 1, 0x000400}, {0x00005e, 1, 0x000006},
    {0x00005f, 1, 0x000235}, {0x000060, 1, 0x007fff}, {0x000061, 1, 0x003fff},
    {0x000062, 1, 0x1a8000}, {0x000063, 1, 0x008000}, {0x000064, 1, 0x0001e3},
    {0x000065, 1, 0x00013d}, {0x000066, 1, 0x000415}, {0x000067, 1, 0x000135},
    {0x000068, 1, 0x180000}, {0x000069, 1, 0x1ac000}, {0x00006a, 1, 0x0001ad},
    {0x00006b, 1, 0x00043b}, {0x00006c, 1, 0x000237}, {0x00006d, 1, 0x00013f},
    {0x00006e, 1, 0x0001ae}, {0x00006f, 1, 0x0001c3}, {0x000070, 1, 0x0001af},
    {0x000071, 1, 0x000008}, {0x000072, 1, 0x00013f}, {0x00007c, 1, 0x000233},
    {0x00007d, 1, 0x000008}, {0x00007e, 1, 0x000006}, {0x00007f, 1, 0x00022b},
    {0x000080, 1, 0x0004b3}, {0x00015f, 1, -0x8a698}, {0x000160, 1, 0x68161c},
};

static const factory_word single_y[] = {
    {0x000008, 1, 0x000018},  {0x0001f1, 1, 0x100000},  {0x0001f7, 1, 0x100000},
    {0x0001fd, 1, 0x100000},  {0x00020f, 1, 0x100000},  {0x000215, 1, 0x100000},
    {0x00021b, 1, 0x100000},  {0x0002c0, 1, -0x800000}, {0x0002c1, 1, -0x800000},
    {0x0002c2, 1, -0x5a8279}, {0x0002c8, 1, 0x09278b},  {0x0002c9, 1, 0x09278b},
    {0x0002ca, 1, -0x108442}, {0x0002cb, 1, -0x108442}, {0x0002cc, 1, -0x800000},
};

static const factory_word double_x[] = {
    {0x000005, 1, 0x000000},   {0x000014, 1, 0x000200},  {0x000015, 1, 0x000300},
    {0x000016, 1, 0x000380},   {0x000017, 1, 0x000400},  {0x000019, 1, 0x002fc8},
    {0x00001e, 1, 0x000709},   {0x000022, 1, 0x000488},  {0x000041, 1, 0x000087},
    {0x000042, 1, 0x000059},   {0x000043, 1, 0x000041},  {0x000044, 1, 0x198000},
    {0x000045, 1, 0x00005b},   {0x000046, 1, 0x0000d0},  {0x000047, 1, 0x00000a},
    {0x000048, 1, 0x00005f},   {0x000049, 1, 0x000167},  {0x00004a, 1, 0x000094},
    {0x00004b, 1, 0x198000},   {0x00004c, 1, 0x1a0000},  {0x00004d, 1, 0x000160},
    {0x00004e, 1, 0x1ac000},   {0x00004f, 1, 0x000500},  {0x000050, 1, 0x000167},
    {0x000051, 1, 0x0000fe},   {0x000052, 1, 0x000065},  {0x000053, 1, 0x0000d4},
    {0x000054, 1, 0x0000fe},   {0x000055, 1, 0x0000f0},  {0x000056, 1, 0x000500},
    {0x000057, 1, 0x000002},   {0x000058, 1, 0x000002},  {0x000059, 1, 0x0000d4},
    {0x00005a, 1, 0x0000fe},   {0x00005b, 1, 0x0000f0},  {0x00005c, 1, 0x000500},
    {0x00005d, 1, 0x000002},   {0x00005e, 1, 0x000006},  {0x00005f, 1, 0x00020d},
    {0x000060, 1, 0x007fff},   {0x000061, 1, 0x003fff},  {0x000062, 1, 0x1b0000},
    {0x000063, 1, 0x008000},   {0x000064, 1, 0x0001df},  {0x000065, 1, 0x000139},
    {0x000066, 1, 0x000515},   {0x000067, 1, 0x000135},  {0x000068, 1, 0x180000},
    {0x000069, 1, 0x1a8000},   {0x00006a, 1, 0x0001ad},  {0x00006b, 1, 0x00053b},
    {0x00006c, 1, 0x00020e},   {0x00006d, 1, 0x00013a},  {0x00006e, 1, 0x0001ae},
    {0x00006f, 1, 0x0001c3},   {0x000070, 1, 0x0001af},  {0x000071, 1, 0x000008},
    {0x000072, 1, 0x00013a},   {0x00007c, 1, 0x00020b},  {0x00007d, 1, 0x000008},
    {0x00007e, 1, 0x000006},   {0x00007f, 1, 0x000203},  {0x000080, 1, 0x000577},
    {0x000006, 6, 0x000002},   {0x00000e, 2, 0x000002},  {0x000087, 73, 0x000002},
    {0x000135, 25, 0x000002},  {0x000515, 19, 0x000002}, {0x0003fb, 1, 0x0a0063},
    {0x000492, 1, 0x740030},   {0x000493, 1, -0x34929c}, {0x000073, 9, 0x000002},
    {0x000081, 6, 0x000002},   {0x00011a, 4, 0x000002},  {0x000125, 16, 0x000002},
    {0x00014e, 178, 0x000002}, {0x0002c8, 56, 0x000002}, {0x0003fc, 148, 0x000002},
    {0x0004a4, 92, 0x000002},  {0x00050e, 7, 0x000002},  {0x000528, 19, 0x000002},
    {0x000579, 391, 0x000002},
};

static const factory_word double_y[] = {
    {0x000008, 1, 0x00003c},   {0x000059, 1, 0x000002},  {0x00005a, 1, 0x000002},
    {0x000189, 1, 0x000002},   {0x0001ac, 1, 0x000002},  {0x0001d7, 1, 0x000002},
    {0x0001d8, 1, 0x000002},   {0x0001ed, 1, 0x100000},  {0x0001f3, 1, 0x100000},
    {0x0001f9, 1, 0x100000},   {0x00027d, 1, 0x0a0063},  {0x000480, 1, -0x800000},
    {0x000481, 1, -0x800000},  {0x000482, 1, -0x5a8279}, {0x000484, 1, -0x5a8279},
    {0x000486, 1, 0x000002},   {0x000487, 1, 0x000002},  {0x000488, 1, 0x09278b},
    {0x000489, 1, 0x09278b},   {0x00048a, 1, -0x108442}, {0x00048b, 1, -0x108442},
    {0x00048c, 1, -0x800000},  {0x00048d, 1, 0x000002},  {0x00048e, 1, 0x000002},
    {0x00048f, 1, 0x000002},   {0x000496, 1, 0x000002},  {0x000497, 1, 0x000002},
    {0x00027e, 258, 0x000002}, {0x0003e4, 28, 0x000002}, {0x000464, 28, 0x000002},
    {0x00049d, 7, 0x000002},   {0x0004c9, 55, 0x000002}, {0x000579, 391, 0x000002},
};

static const factory_word single_copy_words[] = {
    {0x00022f, 1, -0x00894},
    {0x000230, 1, -0x00894},
    {0x000231, 1, -0x00894},
    {0x000232, 1, -0x00894},
};

static const factory_word double_copy_words[] = {
    {0x000207, 1, -0x00894},
    {0x000208, 1, -0x00894},
    {0x000209, 1, -0x00894},
    {0x00020a, 1, -0x00894},
};

static const int32_t copy_44k[] = {
    -0x00956,
    -0x00956,
    -0x00956,
    -0x00956,
};

_Static_assert(COUNT(copy_44k) >= COUNT(single_copy_words) &&
                   COUNT(copy_44k) >= COUNT(double_copy_words),
               "one 44.1 kHz entry per de-emphasis copy");

static const factory_layout layouts[] = {
    [R4K_VSS4_SINGLE] =
        {
            {single_x, COUNT(single_x)},
            {single_y, COUNT(single_y)},
            single_copy_words,
            COUNT(single_copy_words),
        },
    [R4K_VSS4_DOUBLE] =
        {
            {double_x, COUNT(double_x)},
            {double_y, COUNT(double_y)},
            double_copy_words,
            COUNT(double_copy_words),
        },
};

static void vss4_image_table(r4k_vss4_emit emit, void *context, unsigned space,
                             const factory_table *table) {
  for (unsigned i = 0; i < table->count; ++i) {
    const factory_word *entry = &table->words[i];
    for (unsigned n = 0; n < entry->count; ++n) {
      emit(context, space, entry->address + n, (uint32_t)entry->value);
    }
  }
}

static void vss4_image_family(r4k_vss4_emit emit, void *context, const factory_word *words,
                              unsigned count, const int32_t *family_44k, bool family) {
  for (unsigned i = 0; i < count; ++i) {
    emit(context, R4K_VSS4_Y_SPACE, words[i].address,
         (uint32_t)(family ? family_44k[i] : words[i].value));
  }
}

static void vss4_image_start(r4k_vss4_emit emit, void *context, unsigned sample_rate, bool dual) {
  const factory_layout *layout = &layouts[dual ? R4K_VSS4_DOUBLE : R4K_VSS4_SINGLE];
  const bool family_44k = r4k_rate_is_44k(sample_rate);
  /* 44100 and 88200 share one base rate, the 48 kHz images the other. */
  vss4_image_table(emit, context, R4K_VSS4_X_SPACE, &layout->x);
  vss4_image_table(emit, context, R4K_VSS4_Y_SPACE, &layout->y);
  vss4_image_family(emit, context, layout->copies, layout->copy_count, copy_44k, family_44k);
}

void r4k_vss4_state_boot(r4k_vss4_core_state *state, unsigned hz) {
  bool dual;
  switch (hz) {
  case HZ_44100:
  case HZ_48000:
    dual = false;
    break;
  case HZ_88200:
  case HZ_96000:
    dual = true;
    break;
  default:
    return;
  }
  if (state == NULL) {
    return;
  }
  vss4_image_start(r4k_vss4_core_stage_state, state, hz, dual);
  r4k_vss4_boot_emit(r4k_vss4_core_stage_state, state, hz);
}

/* The load stores the master decay in hundredths of a second up to one second
 * and as ten times the seconds above it. */
static int vss4_decay_control(int ms) {
  const int clamped = r4k_clamp_raw(ms, decay_MIN, decay_MAX);
  return clamped <= 1000 ? clamped / 10 : (clamped + 9000) / 100;
}

/* The named knobs into the record's words. The system trims stay fixed. */
static void vss4_setup_record(r4k_vss4_preset *preset, const r4k_vss4_setup_raw *raw) {
  memset(preset, 0, sizeof *preset);
  preset->word[0] = (uint16_t)(int16_t)vss4_decay_control(raw->decay);
  preset->word[1] = (uint16_t)r4k_clamp_raw(raw->df_size, df_size_MIN, df_size_MAX);
  preset->word[2] = (uint16_t)r4k_clamp_raw(raw->early_start, early_start_MIN, early_start_MAX);
  preset->word[3] = (uint16_t)r4k_clamp_raw(raw->pre_delay, pre_delay_MIN, pre_delay_MAX);
  preset->word[4] =
      (uint16_t)(int16_t)r4k_clamp_raw(raw->early_level, early_level_MIN, early_level_MAX);
  preset->word[5] = (uint16_t)(int16_t)r4k_clamp_raw(raw->df_level, df_level_MIN, df_level_MAX);
  preset->word[9] = (uint16_t)r4k_clamp_raw(raw->location, location_MIN, location_MAX);
  preset->word[11] = (uint16_t)r4k_clamp_raw(raw->position_a, position_a_MIN, position_a_MAX);
  preset->word[12] = (uint16_t)r4k_clamp_raw(raw->position_b, position_b_MIN, position_b_MAX);
  preset->word[13] = (uint16_t)r4k_clamp_raw(raw->early_stop, early_stop_MIN, early_stop_MAX);
  preset->word[14] = (uint16_t)(int16_t)r4k_clamp_raw(raw->diffuse, diffuse_MIN, diffuse_MAX);
  preset->word[15] = (uint16_t)r4k_clamp_raw(raw->mod_type, mod_type_MIN, mod_type_MAX);
  preset->word[16] = (uint16_t)r4k_clamp_raw(raw->mod_depth, mod_depth_MIN, mod_depth_MAX);
  preset->word[17] = (uint16_t)(int16_t)r4k_clamp_raw(raw->mod_rate, mod_rate_MIN, mod_rate_MAX);
  preset->word[18] =
      (uint16_t)(int16_t)r4k_clamp_raw(raw->early_lo_color, early_lo_color_MIN, early_lo_color_MAX);
  preset->word[19] =
      (uint16_t)(int16_t)r4k_clamp_raw(raw->early_hi_color, early_hi_color_MIN, early_hi_color_MAX);
  preset->word[20] =
      (uint16_t)r4k_clamp_raw(raw->early_reduction, early_reduction_MIN, early_reduction_MAX);
  preset->word[21] = (uint16_t)r4k_clamp_raw(raw->reverb_type, reverb_type_MIN, reverb_type_MAX);
  preset->word[22] = (uint16_t)r4k_clamp_raw(raw->lo_cut, lo_cut_MIN, lo_cut_MAX);
  preset->word[23] = (uint16_t)(int16_t)r4k_clamp_raw(raw->lo_damp, lo_damp_MIN, lo_damp_MAX);
  preset->word[24] = (uint16_t)r4k_clamp_raw(raw->hi_cut, hi_cut_MIN, hi_cut_MAX);
  preset->word[25] = (uint16_t)(int16_t)r4k_clamp_raw(raw->hi_soften, hi_soften_MIN, hi_soften_MAX);
  preset->word[26] = (uint16_t)r4k_clamp_raw(raw->lo_decay, lo_decay_MIN, lo_decay_MAX);
  preset->word[27] = (uint16_t)r4k_clamp_raw(raw->lo_mid_decay, lo_mid_decay_MIN, lo_mid_decay_MAX);
  preset->word[28] = (uint16_t)r4k_clamp_raw(raw->hi_mid_decay, hi_mid_decay_MIN, hi_mid_decay_MAX);
  preset->word[29] = (uint16_t)r4k_clamp_raw(raw->hi_decay, hi_decay_MIN, hi_decay_MAX);
  preset->word[30] = (uint16_t)r4k_clamp_raw(raw->lo_xover, lo_xover_MIN, lo_xover_MAX);
  preset->word[31] = (uint16_t)r4k_clamp_raw(raw->mid_xover, mid_xover_MIN, mid_xover_MAX);
  preset->word[32] = (uint16_t)r4k_clamp_raw(raw->hi_xover, hi_xover_MIN, hi_xover_MAX);
}

static void vss4_setup_dry(r4k_vss4_config *config, const r4k_vss4_preset *preset, int level,
                           bool pan) {
  if (level <= dry_level_MIN) {
    return;
  }
  if (!pan) {
    config->dry = r4k_swf_q23(-r4k_swf_pow_db(r4k_swf_mixer_db(level)));
    return;
  }
  tap_source source;
  if (!vss4_tap_source_select(&source, preset)) {
    return;
  }
  const unsigned channels = r4k_rate_is_double(config->sample_rate) ? 1u : R4K_CHANNELS;
  const float level_db = r4k_swf_level_db(level);
  for (unsigned input = 0; input < channels; ++input) {
    const unsigned row = r4k_tables_vss4_dry_pan[source.location][source.group[input]];
    for (unsigned output = 0; output < R4K_CHANNELS; ++output) {
      const float db = r4k_swf_add(level_db, (float)r4k_tables_vss4_dry_pan_db[row][output]);
      if (db >= -100.0f) {
        const float gain = (row == 0 && output == 0 ? 0.5f : -0.5f) * r4k_swf_pow_db(db);
        config->dry_pan[output][input] = r4k_swf_q23(gain);
      }
    }
  }
}

int r4k_vss4_setup_config(const r4k_context *context, const r4k_vss4_setup_raw *raw,
                          r4k_vss4_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  r4k_vss4_preset preset;
  vss4_setup_record(&preset, raw);
  if (r4k_vss4_config_build(config, &preset, rate) != R4K_VSS4_OK) {
    return -1;
  }
  const int level = r4k_clamp_raw(raw->dry_level, dry_level_MIN, dry_level_MAX);
  if (raw->dry_enabled) {
    vss4_setup_dry(config, &preset, level, raw->dry_pan);
  }
  return 0;
}
