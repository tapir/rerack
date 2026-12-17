/* Fixture check for the VSS-4 long filter bank (host ROM 0x2856a..0x28970).
 *
 * The fixtures were recorded from the H8 firmware: r4k_record runs the real
 * init/load routines with the xemu DSP behind the write port, so the CSV holds
 * the transport as the host emitted it. The fixture holds every factory preset
 * at both rate families: the payload the host reads, FNV-1a hashes of the
 * ordered writes and of the finished Y and P words this module owns, and both
 * counts.
 *
 *   test_vss4_long_params                              replay tests/fixtures/vss4-long-params.bin
 *   test_vss4_long_params writes.csv payload.hex hz    full map for one capture
 */
#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"
#include "r4k_vss4_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static const char fixture_magic[] = "R4K4L001";

enum {
  MAX_LOG_WORDS = 256,
  MAX_ORDER_WORDS = 128,
  EXPECTED_WORDS = 42,
  EXPECTED_WRITES = 63,
  EXPECTED_PRESETS = 44,
  /* case: preset index, hz, memory hash, sequence hash, words, writes */
  CASE_BYTES = 4 + 4 + 8 + 8 + 2 + 2,
  PRESET_BYTES = R4K_PARAMS_NAME + R4K_VSS4_PAYLOAD_BYTES,
};

static const unsigned k_rates[] = {48000, 96000};

typedef struct {
  const char *name;
  unsigned hz;
  const unsigned char *payload;
  uint64_t memory;
  uint64_t sequence;
  unsigned words;
  unsigned writes;
} fixture;

static fixture load_case(const r4k_params_fixture *file, uint32_t index) {
  const unsigned char *record = r4k_params_case(file, index);
  const unsigned char *preset = r4k_params_preset(file, r4k_params_u32(record));
  return (fixture){
      .name = (const char *)preset,
      .hz = r4k_params_u32(record + 4),
      .payload = preset + R4K_PARAMS_NAME,
      .memory = r4k_params_u64(record + 8),
      .sequence = r4k_params_u64(record + 16),
      .words = r4k_params_u16(record + 24),
      .writes = r4k_params_u16(record + 26),
  };
}

typedef struct {
  uint32_t key;
  uint32_t word;
} log_word;

typedef struct {
  log_word items[MAX_LOG_WORDS];  /* final value per address */
  log_word order[MAX_ORDER_WORDS]; /* every write, in firmware order */
  size_t count;
  size_t order_count;
  uint64_t sequence;
  bool bad_space;
  bool overflow;
} word_log;

static uint64_t hash_word(uint64_t hash, uint32_t key, uint32_t word) {
  const unsigned char bytes[] = {(unsigned char)(key >> 24),  (unsigned char)(key >> 16),
                                 (unsigned char)(key >> 8),   (unsigned char)key,
                                 (unsigned char)(word >> 24), (unsigned char)(word >> 16),
                                 (unsigned char)(word >> 8),  (unsigned char)word};
  return r4k_test_hash_bytes(hash, bytes, sizeof(bytes));
}

/* The firmware may write an address more than once and the finished memory
 * holds the last value, so the ordered stream and the final map are both kept. */
static void log_word_emit(void *context, unsigned space, uint32_t address, uint32_t word) {
  word_log *log = context;
  if (space != 1 && space != 2) {
    log->bad_space = true;
  }
  const uint32_t key = (uint32_t)space << 24 | (address & 0xffffffu);
  const uint32_t value = word & 0xffffffu;
  log->sequence = hash_word(log->sequence, key, value);
  if (log->order_count < MAX_ORDER_WORDS) {
    log->order[log->order_count] = (log_word){key, value};
  } else {
    log->overflow = true;
  }
  ++log->order_count;
  for (size_t i = 0; i < log->count; ++i) {
    if (log->items[i].key == key) {
      log->items[i].word = value;
      return;
    }
  }
  if (log->count < MAX_LOG_WORDS) {
    log->items[log->count] = (log_word){key, value};
    ++log->count;
  } else {
    log->overflow = true;
  }
}

static int compare_word(const void *a, const void *b) {
  const log_word *left = a;
  const log_word *right = b;
  return left->key < right->key ? -1 : left->key > right->key ? 1 : 0;
}

static uint64_t hash_memory(word_log *log) {
  qsort(log->items, log->count, sizeof(log->items[0]), compare_word);
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (size_t i = 0; i < log->count; ++i) {
    hash = hash_word(hash, log->items[i].key, log->items[i].word);
  }
  return hash;
}

static bool is_owned_key(uint32_t key) {
  const unsigned space = key >> 24;
  const uint32_t address = key & 0xffffffu;
  if (space == 1) {
    return (address >= 0x1af && address <= 0x1d6) || address == 0x1ae;
  }
  return space == 2 && (address == 0x7aa || address == 0x7ae);
}

static int check(const fixture *f) {
  r4k_vss4_preset preset;
  r4k_vss4_preset_decode(&preset, f->payload);
  word_log log = {0};
  log.sequence = R4K_TEST_HASH_SEED;
  r4k_vss4_long_emit(log_word_emit, &log, f->hz);
  if (log.bad_space) {
    fprintf(stderr, "%.24s: group must land in Y or P space\n", f->name);
    return 1;
  }
  if (log.count != f->words || log.count != EXPECTED_WORDS) {
    fprintf(stderr, "%.24s: %zu words, expected %u\n", f->name, log.count, f->words);
    return 1;
  }
  if (log.order_count != f->writes || log.order_count != EXPECTED_WRITES) {
    fprintf(stderr, "%.24s: %zu writes, expected %u\n", f->name, log.order_count, f->writes);
    return 1;
  }
  for (size_t i = 0; i < log.order_count; ++i) {
    if (!is_owned_key(log.order[i].key)) {
      fprintf(stderr, "%.24s: unexpected write %06x\n", f->name, log.order[i].key & 0xffffffu);
      return 1;
    }
  }
  const uint64_t memory = hash_memory(&log);
  if (memory != f->memory) {
    fprintf(stderr, "%.24s: memory %016llx, expected %016llx\n", f->name,
            (unsigned long long)memory, (unsigned long long)f->memory);
    return 1;
  }
  if (log.sequence != f->sequence) {
    fprintf(stderr, "%.24s: sequence %016llx, expected %016llx\n", f->name,
            (unsigned long long)log.sequence, (unsigned long long)f->sequence);
    return 1;
  }
  return 0;
}

static int run_fixtures(void) {
  r4k_params_fixture file;
  if (!r4k_params_fixture_open(&file, "vss4-long-params.bin", fixture_magic, PRESET_BYTES,
                               CASE_BYTES)) {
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

/* Replay one captured write log. Only the words this module owns are compared,
 * in the order the capture recorded them. */
static bool capture_row(void *context, const r4k_params_write *write) {
  if ((write->space == 1 || write->space == 2) && write->pc >= 0x2856a && write->pc <= 0x28970) {
    log_word_emit(context, write->space, write->address, write->word);
  }
  return true;
}

static int run_capture(const char *writes, const char *payload_hex, unsigned hz) {
  uint8_t payload[R4K_VSS4_PAYLOAD_BYTES];
  r4k_vss4_preset preset;
  if (!r4k_params_hex(payload_hex, payload, sizeof payload)) {
    fputs("payload must be 132 hex digits\n", stderr);
    return 2;
  }
  r4k_vss4_preset_decode(&preset, payload);
  word_log reference = {0};
  reference.sequence = R4K_TEST_HASH_SEED;
  if (!r4k_params_capture_read(writes, true, capture_row, &reference) || reference.overflow) {
    return 2;
  }
  word_log native = {0};
  native.sequence = R4K_TEST_HASH_SEED;
  r4k_vss4_long_emit(log_word_emit, &native, hz);
  if (native.bad_space) {
    fputs("group must land in Y or P space\n", stderr);
    return 2;
  }
  if (native.order_count == 0 || reference.order_count == 0) {
    fprintf(stderr, "%u Hz: %zu writes, capture has %zu\n", hz, native.order_count,
            reference.order_count);
    return 1;
  }
  size_t failures = 0;
  if (native.order_count != reference.order_count) {
    fprintf(stderr, "%zu writes, capture has %zu\n", native.order_count, reference.order_count);
    ++failures;
  }
  const size_t common =
      native.order_count < reference.order_count ? native.order_count : reference.order_count;
  for (size_t i = 0; i < common; ++i) {
    if (native.order[i].key != reference.order[i].key ||
        native.order[i].word != reference.order[i].word) {
      if (failures < 16) {
        fprintf(stderr, "write %zu: expected space %u address %04x word %06x, got %u %04x %06x\n",
                i, (unsigned)(reference.order[i].key >> 24),
                (unsigned)(reference.order[i].key & 0xffffffu), reference.order[i].word,
                (unsigned)(native.order[i].key >> 24), (unsigned)(native.order[i].key & 0xffffffu),
                native.order[i].word);
      }
      ++failures;
    }
  }
  printf("%s: %zu writes, %zu failures\n", writes, native.order_count, failures);
  return failures == 0 ? 0 : 1;
}

static int run_edges(void) {
  word_log log = {0};
  log.sequence = R4K_TEST_HASH_SEED;
  r4k_vss4_long_emit(log_word_emit, &log, 44100);
  r4k_vss4_long_emit(NULL, NULL, 48000);
  r4k_vss4_long_emit(log_word_emit, &log, 32000);
  r4k_vss4_long_emit(log_word_emit, &log, 48000);
  const int failures = log.count == EXPECTED_WORDS ? 0 : 1;
  if (failures != 0) {
    fprintf(stderr, "unsupported rates must emit nothing, got %zu words\n", log.count);
  }
  return failures;
}

int main(int argc, char **argv) {
  if (r4k_params_capture_selfcheck() != 0) {
    return 1;
  }
  if (argc == 4) {
    return run_capture(argv[1], argv[2], (unsigned)strtoul(argv[3], NULL, 10));
  }
  if (argc != 1) {
    fputs("usage: test_vss4_long_params [writes.csv payload.hex hz]\n", stderr);
    return 2;
  }
  return run_fixtures() | run_edges();
}
