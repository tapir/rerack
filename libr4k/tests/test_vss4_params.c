/* Fixture check for the VSS-4 host parameter translation.
 *
 * The fixtures were recorded from the H8 firmware: reverse_engineering's
 * r4k_record runs the real init/load routines with the xemu DSP behind the
 * write port, so the CSV holds the DSP transport as the host emitted it. The
 * module rebuilds the taps, the generated tank program and the X/Y tables from
 * the preset payload alone, so a fixture is a payload plus FNV-1a hashes of each
 * group.
 *
 * The map a preset stages is the boot words every load restores followed by the
 * preset's own, which is what state_init stages before it settles.
 *
 *   test_vss4_params                             replay tests/fixtures/vss4-params.bin
 *   test_vss4_params writes.csv payload.hex hz   full map for one capture
 */
#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"
#include "r4k_vss4_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static const char fixture_magic[] = "R4K4M001";

typedef struct {
  const char *name;
  unsigned hz;
  const unsigned char *payload; /* 33 preset words the host reads */
  unsigned taps;
  uint64_t order;
  uint64_t program;
  uint64_t tail_a;
  uint64_t tail_b;
  uint64_t tables; /* every X and Y word the module emits */
  unsigned table_words;
} fixture;

/* case: preset index, hz, taps, five FNV-1a hashes, table words */
enum {
  CASE_BYTES = 4 + 4 + 2 + 5 * 8 + 2,
  PRESET_BYTES = R4K_PARAMS_NAME + R4K_VSS4_PAYLOAD_BYTES,
  MAX_LOG_WORDS = 4096,
  EXPECTED_PRESETS = 44,
};

static const unsigned k_rates[] = {44100, 48000, 88200, 96000};

static fixture load_case(const r4k_params_fixture *file, uint32_t index) {
  const unsigned char *record = r4k_params_case(file, index);
  const unsigned char *preset = r4k_params_preset(file, r4k_params_u32(record));
  return (fixture){
      .name = (const char *)preset,
      .hz = r4k_params_u32(record + 4),
      .payload = preset + R4K_PARAMS_NAME,
      .taps = r4k_params_u16(record + 8),
      .order = r4k_params_u64(record + 10),
      .program = r4k_params_u64(record + 18),
      .tail_a = r4k_params_u64(record + 26),
      .tail_b = r4k_params_u64(record + 34),
      .tables = r4k_params_u64(record + 42),
      .table_words = r4k_params_u16(record + 50),
  };
}

static uint64_t hash_words(uint64_t hash, const uint32_t *words, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    const unsigned char bytes[] = {(unsigned char)(words[i] >> 24), (unsigned char)(words[i] >> 16),
                                   (unsigned char)(words[i] >> 8), (unsigned char)words[i]};
    hash = r4k_test_hash_bytes(hash, bytes, sizeof(bytes));
  }
  return hash;
}

typedef struct {
  uint32_t key;
  uint32_t word;
} log_word;

typedef struct {
  log_word items[MAX_LOG_WORDS];
  size_t count;
  bool overflow;
} word_log;

/* Collect one word per address; the firmware may write a slot more than once
 * and the finished memory holds the last value. */
static void log_word_emit(void *context, unsigned space, uint32_t address, uint32_t word) {
  word_log *log = context;
  const uint32_t key = (uint32_t)space << 24 | address;
  for (size_t i = 0; i < log->count; ++i) {
    if (log->items[i].key == key) {
      log->items[i].word = word & 0xffffffu;
      return;
    }
  }
  if (log->count < MAX_LOG_WORDS) {
    log->items[log->count].key = key;
    log->items[log->count].word = word & 0xffffffu;
    ++log->count;
  } else {
    log->overflow = true;
  }
}

static uint32_t log_find(const word_log *log, uint32_t key) {
  for (size_t i = 0; i < log->count; ++i) {
    if (log->items[i].key == key) {
      return log->items[i].word;
    }
  }
  return 0;
}

static int compare_word(const void *a, const void *b) {
  const log_word *left = a;
  const log_word *right = b;
  if (left->key != right->key) {
    return left->key < right->key ? -1 : 1;
  }
  return 0;
}

static uint64_t hash_table_word(uint64_t hash, uint32_t key, uint32_t word) {
  const unsigned char bytes[] = {(unsigned char)(key >> 24),  (unsigned char)(key >> 16),
                                 (unsigned char)(key >> 8),   (unsigned char)key,
                                 (unsigned char)(word >> 16), (unsigned char)(word >> 8),
                                 (unsigned char)word};
  return r4k_test_hash_bytes(hash, bytes, sizeof bytes);
}

static int check(const fixture *f) {
  r4k_vss4_preset preset;
  uint8_t taps[R4K_VSS4_TAPS];
  uint32_t words[R4K_VSS4_PROGRAM_WORDS];
  int failures = 0;
  r4k_vss4_preset_decode(&preset, f->payload);
  const bool dual = f->hz > 48000;
  const unsigned count = r4k_vss4_taps_build(taps, &preset, dual);
  if (count != f->taps) {
    fprintf(stderr, "%.24s: expected %u taps, got %u\n", f->name, f->taps, count);
    return 1;
  }
  const uint64_t order = r4k_test_hash_bytes(R4K_TEST_HASH_SEED, taps, count);
  if (order != f->order) {
    fprintf(stderr, "%.24s: tap order %016llx, expected %016llx\n", f->name,
            (unsigned long long)order, (unsigned long long)f->order);
    ++failures;
  }
  const unsigned program = r4k_vss4_program_build(words, taps, count, &preset);
  const uint64_t program_hash = hash_words(R4K_TEST_HASH_SEED, words, program);
  if (program_hash != f->program) {
    fprintf(stderr, "%.24s: program %016llx, expected %016llx\n", f->name,
            (unsigned long long)program_hash, (unsigned long long)f->program);
    ++failures;
  }
  const uint32_t tail_address = dual ? 0x07ba : 0x07be;
  const uint32_t tail_second_address = dual ? 0x0892 : 0x090c;
  const unsigned tail = r4k_vss4_tail_build(words, tail_address);
  const uint64_t tail_hash = hash_words(R4K_TEST_HASH_SEED, words, tail);
  if (tail_hash != f->tail_a) {
    fprintf(stderr, "%.24s: tail %016llx, expected %016llx\n", f->name,
            (unsigned long long)tail_hash, (unsigned long long)f->tail_a);
    ++failures;
  }
  const unsigned tail_second = r4k_vss4_tail_build(words, tail_second_address);
  const uint64_t tail_second_hash = hash_words(R4K_TEST_HASH_SEED, words, tail_second);
  if (tail_second_hash != f->tail_b) {
    fprintf(stderr, "%.24s: second tail %016llx, expected %016llx\n", f->name,
            (unsigned long long)tail_second_hash, (unsigned long long)f->tail_b);
    ++failures;
  }

  word_log log = {0};
  static r4k_vss4_config config;
  r4k_vss4_boot_emit(log_word_emit, &log, f->hz);
  const int status = r4k_vss4_config_build(&config, &preset, f->hz);
  if (status != R4K_VSS4_OK) {
    fprintf(stderr, "%.24s: status %d\n", f->name, status);
    return failures + 1;
  }
  r4k_vss4_config_emit(&config, log_word_emit, &log);
  qsort(log.items, log.count, sizeof(log.items[0]), compare_word);
  uint64_t table_hash = R4K_TEST_HASH_SEED;
  unsigned table_words = 0;
  for (size_t i = 0; i < log.count; ++i) {
    if ((log.items[i].key >> 24) == 2) {
      continue;
    }
    table_hash = hash_table_word(table_hash, log.items[i].key, log.items[i].word);
    ++table_words;
  }
  if (table_hash != f->tables || table_words != f->table_words) {
    fprintf(stderr, "%.24s: tables %016llx (%u words), expected %016llx (%u words)\n", f->name,
            (unsigned long long)table_hash, table_words, (unsigned long long)f->tables,
            f->table_words);
    ++failures;
  }
  return failures;
}

static int run_fixtures(void) {
  r4k_params_fixture file;
  if (!r4k_params_fixture_open(&file, "vss4-params.bin", fixture_magic, PRESET_BYTES, CASE_BYTES)) {
    return 2;
  }
  if (!r4k_params_fixture_covers(&file, EXPECTED_PRESETS, k_rates,
                                 sizeof k_rates / sizeof *k_rates)) {
    r4k_params_fixture_close(&file);
    return 2;
  }
  size_t failures = 0;
  for (uint32_t i = 0; i < file.case_count; ++i) {
    const fixture item = load_case(&file, i);
    failures += (size_t)check(&item);
  }
  printf("%u fixtures, %zu failures\n", file.case_count, failures);
  r4k_params_fixture_close(&file);
  return failures == 0 ? 0 : 1;
}

/* Compare one recorded write log. The H8 log holds every group; only the words
 * this module owns are checked, and an address it never wrote reads as zero. */
static bool capture_row(void *context, const r4k_params_write *write) {
  log_word_emit(context, write->space, write->address, write->word);
  return true;
}

static bool load_capture(const char *path, word_log *out) {
  return r4k_params_capture_read(path, false, capture_row, out) && !out->overflow;
}
static int run_capture(const char *writes, const char *payload_hex, unsigned hz) {
  word_log reference = {0};
  if (!load_capture(writes, &reference)) {
    return 2;
  }
  uint8_t payload[R4K_VSS4_PAYLOAD_BYTES];
  r4k_vss4_preset preset;
  if (!r4k_params_hex(payload_hex, payload, sizeof payload)) {
    fputs("payload must be 132 hex digits\n", stderr);
    return 2;
  }
  r4k_vss4_preset_decode(&preset, payload);
  word_log native = {0};
  static r4k_vss4_config config;
  r4k_vss4_boot_emit(log_word_emit, &native, hz);
  const int status = r4k_vss4_config_build(&config, &preset, hz);
  if (status != R4K_VSS4_OK) {
    fprintf(stderr, "status %d\n", status);
    return 2;
  }
  r4k_vss4_config_emit(&config, log_word_emit, &native);
  if (native.count == 0) {
    fprintf(stderr, "%u Hz: the config emitted no words\n", hz);
    return 1;
  }
  size_t failures = 0;
  uint64_t reference_hash = R4K_TEST_HASH_SEED;
  unsigned table_words = 0;
  qsort(native.items, native.count, sizeof native.items[0], compare_word);
  for (size_t i = 0; i < native.count; ++i) {
    const uint32_t key = native.items[i].key;
    const uint32_t expected = log_find(&reference, key);
    if ((key >> 24) != 2) {
      reference_hash = hash_table_word(reference_hash, key, expected);
      ++table_words;
    }
    if (expected != native.items[i].word) {
      if (failures < 16) {
        fprintf(stderr, "space %u address %04x: expected %06x, got %06x\n",
                (unsigned)(native.items[i].key >> 24), (unsigned)(native.items[i].key & 0xffffffu),
                expected, native.items[i].word);
      }
      ++failures;
    }
  }
  printf("%zu words checked, %zu mismatches\n", native.count, failures);
  printf("reference %016llx, %u words\n", (unsigned long long)reference_hash, table_words);
  return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv) {
  if (r4k_params_capture_selfcheck() != 0) {
    return 1;
  }
  if (argc == 4) {
    return run_capture(argv[1], argv[2], (unsigned)strtoul(argv[3], NULL, 0));
  }
  if (argc != 1) {
    fprintf(stderr, "usage: %s [writes.csv payload.hex hz]\n", argv[0]);
    return 2;
  }
  return run_fixtures();
}
