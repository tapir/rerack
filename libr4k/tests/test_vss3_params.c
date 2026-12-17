#include "r4k_params_fixture.h"
#include "r4k_test_hash.h"
#include "r4k_vss3_internal.h"

#include <inttypes.h>

#define MAX_WORDS 2048u

typedef struct {
  int space;
  uint32_t address;
  uint32_t word;
} emitted;

typedef struct {
  emitted map[MAX_WORDS];
  unsigned count;
  uint64_t staged_hash;
} preset_writes;

static uint64_t hash_word(uint64_t hash, emitted item) {
  const unsigned char bytes[] = {(unsigned char)item.space,
                                 (unsigned char)(item.address >> 16),
                                 (unsigned char)(item.address >> 8),
                                 (unsigned char)item.address,
                                 (unsigned char)(item.word >> 16),
                                 (unsigned char)(item.word >> 8),
                                 (unsigned char)item.word};
  return r4k_test_hash_bytes(hash, bytes, sizeof bytes);
}

static void collect(void *context, int space, uint32_t address, uint32_t word) {
  preset_writes *writes = context;
  const emitted item = {space, address, word & 0xffffffu};
  if (space == 0 && address >= 0x5b && address <= 0x60) {
    writes->staged_hash = hash_word(writes->staged_hash, item);
  }
  for (unsigned i = 0; i < writes->count; ++i) {
    if (writes->map[i].space == space && writes->map[i].address == address) {
      writes->map[i] = item;
      return;
    }
  }
  if (writes->count == MAX_WORDS) {
    fputs("VSS-3 write map overflow\n", stderr);
    exit(EXIT_FAILURE);
  }
  writes->map[writes->count++] = item;
}

static int compare(const void *left, const void *right) {
  const emitted *a = left;
  const emitted *b = right;
  if (a->space != b->space) {
    return a->space - b->space;
  }
  if (a->address != b->address) {
    return a->address < b->address ? -1 : 1;
  }
  return 0;
}

static uint64_t hash_map(preset_writes *writes) {
  qsort(writes->map, writes->count, sizeof *writes->map, compare);
  uint64_t hash = writes->staged_hash;
  for (unsigned i = 0; i < writes->count; ++i) {
    hash = hash_word(hash, writes->map[i]);
  }
  return hash;
}

static bool check_case(const r4k_params_fixture *fixture, uint32_t index) {
  const unsigned char *record = r4k_params_case(fixture, index);
  const unsigned char *preset = r4k_params_preset(fixture, r4k_params_u32(record));
  const unsigned rate = r4k_params_u32(record + 4);
  const uint64_t expected = r4k_params_u64(record + 8);
  r4k_vss3_params params;
  r4k_vss3_params_decode(&params, preset + R4K_PARAMS_NAME);
  preset_writes writes;
  writes.count = 0;
  writes.staged_hash = R4K_TEST_HASH_SEED;
  if (r4k_vss3_params_configure(&params, rate, collect, &writes) != 0) {
    fprintf(stderr, "%.*s: rejected %u Hz\n", (int)R4K_PARAMS_NAME, (const char *)preset, rate);
    return false;
  }
  const uint64_t actual = hash_map(&writes);
  if (actual != expected) {
    fprintf(stderr, "%.*s: %u Hz hash %016" PRIx64 ", expected %016" PRIx64 "\n",
            (int)R4K_PARAMS_NAME, (const char *)preset, rate, actual, expected);
    return false;
  }
  return true;
}

int main(void) {
  static const unsigned rates[] = {44100, 48000, 88200, 96000};
  r4k_params_fixture fixture;
  if (!r4k_params_fixture_open(&fixture, "vss3-params.bin", "R4K3M001",
                               R4K_PARAMS_NAME + R4K_VSS3_VALUE_BYTES, 16u)) {
    return EXIT_FAILURE;
  }
  bool ok = r4k_params_fixture_covers(&fixture, 43, rates, sizeof rates / sizeof *rates);
  for (uint32_t i = 0; ok && i < fixture.case_count; ++i) {
    ok = check_case(&fixture, i);
  }
  r4k_params_fixture_close(&fixture);
  if (ok) {
    puts("VSS-3 params: 43 factory presets x 4 rates match H8 setup");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
