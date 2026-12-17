/* Fixture check for the Ambiator setup's write map.
 *
 * The map was recorded from the H8 firmware: reverse_engineering's r4k_record
 * runs the preset's init, bind, load and mute routines with the xemu DSP behind
 * the write port, so the CSV holds the DSP transport as the host emitted it.
 * r4k_ambiator_setup_emit stages the same words, and this test folds both to
 * the last word of every address: the 425-word map collapses to 354 words at
 * the single rates, and the half-rate FIR brings the double rates to 655 at
 * 88.2 kHz and 576 at 96 kHz.
 *
 * The six words the system trim path (H8:0x4dbe2 calculate, H8:0x4dd72 apply)
 * stages for every effect are not the Ambiator's, so the capture drops them:
 * Y:0x5c8 and the effect's gain-bank trims at Y:0x598..0x59c. The regenerator
 * drops them by caller and fails if a row it drops is anything else.
 *
 *   test_ambiator_params                              replay tests/fixtures/ambiator-params.bin
 *   test_ambiator_params writes.csv payload.hex hz dry   one fresh capture
 */
#include "r4k_ambiator_internal.h"
#include "r4k_ambiator_setup.h"
#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char fixture_magic[] = "R4KAM001";

/* A record is the nine preset words and the System Kill Dry switch; a case is
 * its record, the rate and the FNV-1a hash of the folded map. */
enum {
  RECORD_BYTES = 2 * R4K_AMBIATOR_PARAM_COUNT + 1,
  CASE_BYTES = 4 + 4 + 8,
  EXPECTED_RECORDS = 16,
  MAX_MAP = R4K_AMBIATOR_SETUP_WORDS,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};

/* The system trim path computes and applies the mixer trims of every effect:
 * Y:0x5c8 and the five gain-bank words at Y:0x598..0x59c, nothing else. */
static const uint32_t system_trim_caller[] = {0x04dde8, 0x04de14, 0x04de40,
                                              0x04df2c, 0x04df58, 0x04df84};

static const struct {
  unsigned space;
  uint32_t address;
} system_trim_word[] = {
    {1, 0x5c8}, {1, 0x598}, {1, 0x599}, {1, 0x59a}, {1, 0x59b}, {1, 0x59c},
};

/* Descriptor entry 9: bind 0x45c4c, init 0x45d18, load 0x45fcc, the design,
 * level and resampler helpers up to 0x486cc, and mute 0x466b6. A row from
 * outside them is a job write the map does not model. */
enum { AMBIATOR_ROUTINE_FIRST = 0x45c4c, AMBIATOR_ROUTINE_LAST = 0x48700 };

typedef struct {
  unsigned space;
  uint32_t address;
  uint32_t word;
} map_word;

typedef struct {
  map_word items[MAX_MAP];
  size_t count;
  bool overflow;
} word_map;

/* Collect one word per address: the firmware may write a slot more than once
 * and the finished memory holds the last value. */
static void map_put(word_map *map, unsigned space, uint32_t address, uint32_t word) {
  for (size_t i = 0; i < map->count; ++i) {
    if (map->items[i].space == space && map->items[i].address == address) {
      map->items[i].word = word & 0xffffffu;
      return;
    }
  }
  if (map->count == MAX_MAP) {
    map->overflow = true;
    return;
  }
  map->items[map->count++] = (map_word){space, address, word & 0xffffffu};
}

static int compare_word(const void *a, const void *b) {
  const map_word *left = a;
  const map_word *right = b;
  if (left->space != right->space) {
    return left->space < right->space ? -1 : 1;
  }
  if (left->address != right->address) {
    return left->address < right->address ? -1 : 1;
  }
  return 0;
}

static void map_sort(word_map *map) {
  qsort(map->items, map->count, sizeof(map->items[0]), compare_word);
}

static uint64_t map_hash(const word_map *map) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (size_t i = 0; i < map->count; ++i) {
    const map_word *word = &map->items[i];
    const unsigned char bytes[] = {(unsigned char)word->space,
                                   (unsigned char)(word->address >> 16),
                                   (unsigned char)(word->address >> 8),
                                   (unsigned char)word->address,
                                   (unsigned char)(word->word >> 16),
                                   (unsigned char)(word->word >> 8),
                                   (unsigned char)word->word};
    hash = r4k_test_hash_bytes(hash, bytes, sizeof(bytes));
  }
  return hash;
}

static r4k_ambiator_params params_from(const unsigned char *record, unsigned hz) {
  r4k_ambiator_params params = {0};
  for (unsigned i = 0; i < R4K_AMBIATOR_PARAM_COUNT; ++i) {
    params.value[i] = (int16_t)r4k_params_u16(record + 2 * i);
  }
  if (record[2 * R4K_AMBIATOR_PARAM_COUNT] == 0) {
    /* The system keeps the dry path muted, so the level code stages a zero pair. */
    params.value[R4K_AMBIATOR_PARAM_DRY_LEVEL] = -100;
  }
  params.half_rate = hz > 48000;
  params.sample_rate = params.half_rate ? hz / 2 : hz;
  return params;
}

static void map_emit(const r4k_ambiator_params *params, word_map *map) {
  static r4k_ambiator_write writes[R4K_AMBIATOR_SETUP_WORDS];
  const size_t count = r4k_ambiator_setup_emit(params, writes);
  map->count = 0;
  map->overflow = count > R4K_AMBIATOR_SETUP_WORDS;
  for (size_t i = 0; i < count && !map->overflow; ++i) {
    map_put(map, writes[i].space, writes[i].address, writes[i].word);
  }
}

/* The config's word for a staged address. Every address the setup stages has to
 * land in a field the kernel reads it from; the job constants and the system
 * trims have no word here and are checked by the preset fixture. */
static bool config_word(const r4k_ambiator_config *config, unsigned space, uint32_t address,
                        uint32_t *word) {
  if (space == R4K_AMBIATOR_SPACE_X) {
    if (address >= 0x200 && address < 0x200 + R4K_AMBIATOR_COEFS) {
      *word = (uint32_t)config->coef[address - 0x200] & 0xffffffu;
      return true;
    }
    if (address >= 0x10d && address < 0x10d + 15u * R4K_AMBIATOR_LINES &&
        (address - 0x10d) % 15 == 0) {
      *word = config->lag[(address - 0x10d) / 15];
      return true;
    }
    if (address == 0x4c8) {
      *word = config->fir_count / 2;
      return true;
    }
    if (address > 0x4c8 && address - 0x4c9 < R4K_AMBIATOR_DECIMATOR_WORDS) {
      *word = (uint32_t)config->fir[address - 0x4c9] & 0xffffffu;
      return true;
    }
    if (address == 0x00a) {
      *word = (uint32_t)config->ramp_speed & 0xffffffu;
      return true;
    }
    if (address == 0x00b) {
      *word = (uint32_t)config->ramp_threshold & 0xffffffu;
      return true;
    }
    if (address == 0x009) {
      *word = config->half_rate;
      return true;
    }
    if (address == 0x004) {
      *word = 0; /* the load gate the loader closes again */
      return true;
    }
  } else if (space == R4K_AMBIATOR_SPACE_Y) {
    if (address >= 0x10f && address < 0x10f + 15u * R4K_AMBIATOR_LINES &&
        (address - 0x10f) % 15 < R4K_AMBIATOR_DIFFUSERS) {
      *word = config->allpass[(address - 0x10f) / 15][(address - 0x10f) % 15] - 1;
      return true;
    }
    if (address == 0x394) {
      *word = config->fir_count;
      return true;
    }
    if (address > 0x394 && address - 0x395 < R4K_AMBIATOR_DECIMATOR_WORDS) {
      *word = (uint32_t)config->fir[address - 0x395] & 0xffffffu;
      return true;
    }
    if (address >= 0x590 && address - 0x590 < R4K_JOB_GAIN_WORDS) {
      *word = (uint32_t)config->gain[address - 0x590] & 0xffffffu;
      return true;
    }
    if (address == 0x007) {
      *word = 0;
      return true;
    }
  }
  return false;
}

static size_t check_config(const unsigned char *record, unsigned hz, const word_map *map) {
  const r4k_ambiator_setup_raw raw = {
      .size = (int16_t)r4k_params_u16(record),
      .shade = (int16_t)r4k_params_u16(record + 2),
      .dry_level = (int16_t)r4k_params_u16(record + 4),
      .wet_level = (int16_t)r4k_params_u16(record + 6),
      .diffusion = (int16_t)r4k_params_u16(record + 8),
      .location = (int16_t)r4k_params_u16(record + 10),
      .material = (int16_t)r4k_params_u16(record + 12),
      .position = (int16_t)r4k_params_u16(record + 14),
      .dry_enabled = record[2 * R4K_AMBIATOR_PARAM_COUNT] != 0,
  };
  r4k_context context;
  r4k_ambiator_config config;
  if (r4k_context_init(&context, hz) != 0 ||
      r4k_ambiator_setup_config(&context, &raw, &config) != 0) {
    fprintf(stderr, "%u Hz: the setup rejected the recorded knobs\n", hz);
    return 1;
  }
  size_t failures = 0;
  for (size_t i = 0; i < map->count; ++i) {
    const map_word *word = &map->items[i];
    uint32_t expected;
    if (!config_word(&config, word->space, word->address, &expected)) {
      fprintf(stderr, "%u Hz: space %u address %03x has no config word\n", hz, word->space,
              word->address);
      ++failures;
    } else if (expected != word->word) {
      fprintf(stderr, "%u Hz: space %u address %03x staged %06x, the config holds %06x\n", hz,
              word->space, word->address, word->word, expected);
      ++failures;
    }
  }
  if (config.sample_rate != hz) {
    fprintf(stderr, "%u Hz: the config kept rate %u\n", hz, config.sample_rate);
    ++failures;
  }
  return failures;
}

static size_t check_cancel_resize(void) {
  static r4k_ambiator_state state;
  r4k_context context;
  r4k_ambiator_config initial, changed;
  r4k_ambiator_setup_raw raw = {.size = 100, .dry_level = -100, .diffusion = 1};
  if (r4k_context_init(&context, 48000) != 0 ||
      r4k_ambiator_setup_config(&context, &raw, &initial) != 0) {
    return 1;
  }
  raw.diffusion = 3;
  if (r4k_ambiator_setup_config(&context, &raw, &changed) != 0) {
    return 1;
  }
  r4k_ambiator_state_init(&state, &initial);
  const int32_t in[R4K_CHUNK_FRAMES * R4K_CHANNELS] = {0};
  int32_t out[R4K_CHUNK_FRAMES * R4K_CHANNELS];
  for (unsigned block = 0; block < 1024 && state.stage != R4K_AMBIATOR_STAGE_PRE_GAIN; ++block) {
    r4k_ambiator_process_interleaved(&state, &changed, in, out, R4K_CHUNK_FRAMES);
  }
  if (state.stage != R4K_AMBIATOR_STAGE_PRE_GAIN ||
      state.lines[0].allpass[0].words == initial.allpass[0][0]) {
    fputs("Ambiator cancel: the edit did not resize the delay rings\n", stderr);
    return 1;
  }
  r4k_ambiator_process_interleaved(&state, &initial, in, out, R4K_CHUNK_FRAMES);
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
      if (state.lines[line].allpass[stage].words != initial.allpass[line][stage]) {
        fputs("Ambiator cancel: a resized delay ring kept its staged length\n", stderr);
        return 1;
      }
    }
  }
  return 0;
}

static int run_fixtures(void) {
  r4k_params_fixture file;
  if (!r4k_params_fixture_open(&file, "ambiator-params.bin", fixture_magic, RECORD_BYTES,
                               CASE_BYTES)) {
    return 2;
  }
  if (!r4k_params_fixture_covers(&file, EXPECTED_RECORDS, k_rates,
                                 sizeof k_rates / sizeof *k_rates)) {
    r4k_params_fixture_close(&file);
    return 2;
  }
  size_t failures = check_cancel_resize();
  for (uint32_t i = 0; i < file.case_count; ++i) {
    const unsigned char *record = r4k_params_case(&file, i);
    const unsigned char *preset = r4k_params_preset(&file, r4k_params_u32(record));
    const unsigned hz = r4k_params_u32(record + 4);
    const uint64_t expected = r4k_params_u64(record + 8);
    word_map map = {0};
    const r4k_ambiator_params params = params_from(preset, hz);
    map_emit(&params, &map);
    map_sort(&map);
    if (map.overflow) {
      fprintf(stderr, "case %u: the setup staged more than %u words\n", i, (unsigned)MAX_MAP);
      ++failures;
      continue;
    }
    const uint64_t actual = map_hash(&map);
    if (actual != expected) {
      fprintf(stderr, "case %u (%u Hz): expected %016llx, got %016llx over %zu words\n", i, hz,
              (unsigned long long)expected, (unsigned long long)actual, map.count);
      ++failures;
      continue;
    }
    failures += check_config(preset, hz, &map);
  }
  printf("%u Ambiator setup maps, %zu failures\n", file.case_count, failures);
  r4k_params_fixture_close(&file);
  return failures == 0 ? 0 : 1;
}

typedef struct {
  word_map *map;
  size_t dropped;
} capture;

static bool capture_row(void *context, const r4k_params_write *write) {
  capture *state = context;
  for (size_t i = 0; i < sizeof system_trim_caller / sizeof *system_trim_caller; ++i) {
    if (write->pc == system_trim_caller[i]) {
      bool known = false;
      for (size_t k = 0; k < sizeof system_trim_word / sizeof *system_trim_word; ++k) {
        known = known || (write->space == system_trim_word[k].space &&
                          write->address == system_trim_word[k].address);
      }
      if (!known) {
        fprintf(stderr, "the trim path wrote space %u address %03x\n", write->space,
                write->address);
        return false;
      }
      ++state->dropped;
      return true;
    }
  }
  if (write->space > 1 || write->pc < AMBIATOR_ROUTINE_FIRST ||
      write->pc >= AMBIATOR_ROUTINE_LAST) {
    fprintf(stderr, "space %u address %03x came from %06x, not the Ambiator routines\n",
            write->space, write->address, write->pc);
    return false;
  }
  /* The bridge numbers X and Y 2 and 4 in r6, the emulator 0 and 1. */
  map_put(state->map, write->space == 0 ? R4K_AMBIATOR_SPACE_X : R4K_AMBIATOR_SPACE_Y,
          write->address, write->word);
  return !state->map->overflow;
}

static int run_capture(const char *path, const char *hex, unsigned hz, bool dry) {
  uint8_t payload[2 * R4K_AMBIATOR_PARAM_COUNT];
  if (!r4k_params_hex(hex, payload, sizeof payload)) {
    fputs("payload must be 36 hex digits\n", stderr);
    return 2;
  }
  word_map reference = {0};
  capture state = {.map = &reference};
  if (!r4k_params_capture_read(path, true, capture_row, &state) || reference.overflow) {
    return 2;
  }
  unsigned char record[RECORD_BYTES];
  memcpy(record, payload, sizeof payload);
  record[2 * R4K_AMBIATOR_PARAM_COUNT] = dry ? 1 : 0;
  word_map native = {0};
  const r4k_ambiator_params params = params_from(record, hz);
  map_emit(&params, &native);
  map_sort(&reference);
  map_sort(&native);
  size_t checked = 0;
  size_t failures = 0;
  for (size_t i = 0; i < native.count; ++i) {
    const map_word *word = &native.items[i];
    uint32_t expected = 0;
    for (size_t k = 0; k < reference.count; ++k) {
      if (reference.items[k].space == word->space && reference.items[k].address == word->address) {
        expected = reference.items[k].word;
        break;
      }
    }
    ++checked;
    if (expected != word->word) {
      if (failures < 16) {
        fprintf(stderr, "space %u address %03x: staged %06x, the capture holds %06x\n", word->space,
                word->address, word->word, expected);
      }
      ++failures;
    }
  }
  if (checked != reference.count) {
    fprintf(stderr, "the capture holds %zu addresses, the setup stages %zu\n", reference.count,
            checked);
    ++failures;
  }
  printf("%zu words checked, %zu mismatches\n", checked, failures);
  return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (r4k_params_capture_selfcheck() != 0) {
    return 1;
  }
  if (argc == 5) {
    return run_capture(argv[1], argv[2], (unsigned)strtoul(argv[3], NULL, 0),
                       strtoul(argv[4], NULL, 0) != 0);
  }
  if (argc != 1) {
    fprintf(stderr, "usage: %s [writes.csv payload.hex hz dry]\n", argv[0]);
    return 2;
  }
  return run_fixtures();
}
