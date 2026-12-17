/* The recorder's stand-in for the device: the self-test effect's words and audio
 * pass, written as an independent implementation so a fixture recorded from it
 * cannot agree with the native module by construction. It keeps its own copy of the
 * knob descriptors, stages the words from the unit's 34-byte value array and
 * computes the percent words by adding two parts where the native setup divides.
 * Nothing here is a DP/4 algorithm. */
#include "dp4_record.h"

#include "dp4_effect.h"
#include "dp4_selftest.h"

#include <stdlib.h>
#include <string.h>

#define FIRMWARE_DELAY_FRAMES 16u
#define FIRMWARE_GAIN_OFFSET 1u
#define FIRMWARE_DELAY_OFFSET 2u
#define FIRMWARE_VOLUME_OFFSET 32u
#define FIRMWARE_MIX_OFFSET 33u
#define FIRMWARE_GAIN_MAX 127
#define FIRMWARE_DELAY_MAX 15
#define FIRMWARE_PERCENT_MAX 100

typedef struct {
  int min;
  int max;
  int def;
  unsigned offset;
  unsigned bytes;
} firmware_parameter;

static const firmware_parameter k_parameters[] = {
    {0, FIRMWARE_GAIN_MAX, 64, FIRMWARE_GAIN_OFFSET, 1u},
    {0, FIRMWARE_DELAY_MAX, 2, FIRMWARE_DELAY_OFFSET, 1u},
    {0, FIRMWARE_PERCENT_MAX, 100, FIRMWARE_MIX_OFFSET, 1u},
    {0, FIRMWARE_PERCENT_MAX, 100, FIRMWARE_VOLUME_OFFSET, 1u},
};

#define PARAMETERS (sizeof k_parameters / sizeof k_parameters[0])

struct dp4_firmware {
  int32_t values[DP4_EFFECT_VALUES_BYTES]; /* the unit's value array, byte 0 the algorithm */
  int32_t words[DP4_SELFTEST_WORDS];       /* what the parameter code staged so far */
  int32_t history[DP4_CHANNELS][FIRMWARE_DELAY_FRAMES];
  unsigned pos;
};

/* A knob's value in the value array; a two-byte value is big-endian there. */
static int firmware_value(const dp4_firmware *firmware, unsigned knob) {
  const firmware_parameter *parameter = &k_parameters[knob];
  unsigned value = (unsigned)(uint32_t)firmware->values[parameter->offset];
  if (parameter->bytes == 2u) {
    value = (value << 8) | (unsigned)(uint32_t)firmware->values[parameter->offset + 1u];
  }
  return (int)value;
}

static void firmware_store(dp4_firmware *firmware, unsigned knob, int value) {
  const firmware_parameter *parameter = &k_parameters[knob];
  const unsigned word = (unsigned)value;
  if (parameter->bytes == 2u) {
    firmware->values[parameter->offset] = (int32_t)((word >> 8) & 0xFFu);
    firmware->values[parameter->offset + 1u] = (int32_t)(word & 0xFFu);
  } else {
    firmware->values[parameter->offset] = (int32_t)(word & 0xFFu);
  }
}

/* A percent of full scale as a Q15 word, in two added parts: 0x7FFF / 100 is
 * 327 + 67/100, and 327 * p is an integer, so the second part is a plain floor. */
static int32_t firmware_percent(int percent) {
  return (int32_t)(percent * 327 + (percent * 67) / 100);
}

static void firmware_stage(dp4_firmware *firmware) {
  const int gain = firmware_value(firmware, 0u);
  const int mix = firmware_value(firmware, 2u);
  const int volume = firmware_value(firmware, 3u);
  firmware->words[DP4_SELFTEST_GAIN_WORD] = gain * 0x10000;
  firmware->words[DP4_SELFTEST_WET_WORD] = firmware_percent(mix);
  firmware->words[DP4_SELFTEST_DRY_WORD] = firmware_percent(FIRMWARE_PERCENT_MAX - mix);
  firmware->words[DP4_SELFTEST_VOLUME_WORD] = firmware_percent(volume);
}

static int32_t firmware_saturate(int32_t value) {
  return value > 0x7FFF ? 0x7FFF : value < -0x8000 ? -0x8000 : value;
}

/* value / 2^15 rounded toward positive infinity, without shifting a negative
 * number to the right. */
static int32_t firmware_shift15(int64_t value) {
  const int64_t half = INT64_C(0x4000);
  if (value >= -half) {
    return (int32_t)((value + half) >> 15);
  }
  return (int32_t)(-((half - INT64_C(1) - value) >> 15));
}

static int32_t firmware_scale(int32_t sample, int32_t word) {
  return firmware_saturate(firmware_shift15((int64_t)sample * word));
}

static int32_t firmware_q15(int32_t value) {
  const int32_t word = value & 0x7FFF;
  return (value & 0x8000) != 0 ? word - 0x8000 : word;
}

static dp4_firmware *firmware_open(void) {
  dp4_firmware *firmware = malloc(sizeof *firmware);
  if (firmware == NULL) {
    return NULL;
  }
  memset(firmware, 0, sizeof *firmware);
  for (unsigned knob = 0; knob < PARAMETERS; knob++) {
    firmware_store(firmware, knob, k_parameters[knob].def);
  }
  firmware_stage(firmware);
  return firmware;
}

static int firmware_set_knob(dp4_firmware *firmware, unsigned knob, int value) {
  if (firmware == NULL || knob >= PARAMETERS) {
    return -1;
  }
  const firmware_parameter *parameter = &k_parameters[knob];
  if (value < parameter->min) {
    value = parameter->min;
  } else if (value > parameter->max) {
    value = parameter->max;
  }
  firmware_store(firmware, knob, value);
  firmware_stage(firmware);
  return 0;
}

// cppcheck-suppress constParameterCallback -- the ops signature fixes the pointer
static int firmware_words(dp4_firmware *firmware, int32_t *words) {
  if (firmware == NULL || words == NULL) {
    return -1;
  }
  memcpy(words, firmware->words, sizeof firmware->words);
  return 0;
}

static int firmware_frame(dp4_firmware *firmware, int32_t left, int32_t right, int32_t *out_left,
                          int32_t *out_right) {
  if (firmware == NULL || out_left == NULL || out_right == NULL) {
    return -1;
  }
  const int32_t in[DP4_CHANNELS] = {left, right};
  const int32_t gain = firmware->words[DP4_SELFTEST_GAIN_WORD] >> 8;
  const unsigned delay = (unsigned)firmware_value(firmware, 1u);
  for (unsigned channel = 0; channel < DP4_CHANNELS; channel++) {
    const int32_t sample = firmware_q15(in[channel]);
    firmware->history[channel][firmware->pos] = sample;
    const unsigned read = (firmware->pos - delay) & (FIRMWARE_DELAY_FRAMES - 1u);
    const int32_t wet = firmware_scale(firmware_scale(firmware->history[channel][read], gain),
                                       firmware->words[DP4_SELFTEST_WET_WORD]);
    const int32_t dry = firmware_scale(sample, firmware->words[DP4_SELFTEST_DRY_WORD]);
    const int32_t blend = firmware_saturate(wet + dry);
    if (channel == 0u) {
      *out_left = firmware_scale(blend, firmware->words[DP4_SELFTEST_VOLUME_WORD]);
    } else {
      *out_right = firmware_scale(blend, firmware->words[DP4_SELFTEST_VOLUME_WORD]);
    }
  }
  firmware->pos = (firmware->pos + 1u) & (FIRMWARE_DELAY_FRAMES - 1u);
  return 0;
}

static void firmware_close(dp4_firmware *firmware) { free(firmware); }

const dp4_firmware_ops dp4_firmware_selftest = {
    .effect = &dp4_effect_selftest,
    .open = firmware_open,
    .set_knob = firmware_set_knob,
    .words = firmware_words,
    .frame = firmware_frame,
    .close = firmware_close,
};
