/* The Reverb 4 tank fixtures: each case seeds every X/Y word the engine reads,
 * calls it with one input pair and compares the returned pair and the hashes of
 * the words the call leaves. R4K_LIVE_REFERENCE records the cases in the
 * emulator instead of reading them.
 */
#include "r4k_dsp_math.h"
#include "r4k_preset_io.h"
#include "r4k_reverb4_internal.h"
#include "r4k_test_hash.h"

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char fixture_magic[] = "R4KE001";

enum { STATE_WORDS = R4K_REVERB4_X_WORDS + R4K_REVERB4_Y_WORDS };

typedef struct {
  uint32_t words[STATE_WORDS];
  uint32_t input[2];
  uint32_t output[2];
  uint64_t hashes[3];
} engine_case;

static uint32_t delay_word(uint32_t *seed) {
  *seed = 1664525u * *seed + 1013904223u;
  return *seed >> 8;
}

static uint64_t fnv_word(uint64_t hash, uint32_t word) {
  const unsigned char bytes[] = {(unsigned char)word, (unsigned char)(word >> 8),
                                 (unsigned char)(word >> 16)};
  return r4k_test_hash_bytes(hash, bytes, sizeof(bytes));
}

static bool read_hash(FILE *file, uint64_t *hash) {
  uint8_t bytes[8];
  if (fread(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
    return false;
  }
  *hash = 0;
  for (unsigned i = 0; i < sizeof(bytes); ++i) {
    *hash |= (uint64_t)bytes[i] << (8 * i);
  }
  return true;
}

static bool read_case(FILE *file, engine_case *fixture) {
  char magic[8];
  if (fread(magic, 1, sizeof(magic), file) != sizeof(magic) ||
      memcmp(magic, fixture_magic, sizeof(magic)) != 0) {
    return false;
  }
  for (size_t i = 0; i < STATE_WORDS; ++i) {
    if (!r4k_preset_read_word(file, &fixture->words[i])) {
      return false;
    }
  }
  if (!r4k_preset_read_word(file, &fixture->input[0]) ||
      !r4k_preset_read_word(file, &fixture->input[1]) ||
      !r4k_preset_read_word(file, &fixture->output[0]) ||
      !r4k_preset_read_word(file, &fixture->output[1])) {
    return false;
  }
  for (size_t i = 0; i < 3; ++i) {
    if (!read_hash(file, &fixture->hashes[i])) {
      return false;
    }
  }
  return fgetc(file) == EOF && !ferror(file);
}

#ifdef R4K_LIVE_REFERENCE
static uint64_t dsp_hash(const r4k_dsp *dsp, Dsp56300MemSpace space, uint32_t base,
                         unsigned count) {
  uint64_t hash = R4K_TEST_HASH_SEED;
  for (unsigned i = 0; i < count; ++i) {
    hash = fnv_word(hash, r4k_dsp_read(dsp, space, base + i));
  }
  return hash;
}

static bool verify_engine(const engine_case *fixture, const char *image, uint32_t output[2],
                          uint64_t hashes[3]) {
  enum { START = 0x312, END = 0x533 };
  r4k_dsp *dsp = r4k_dsp_create(image);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0 ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, START) != 0x62df00 ||
      r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, END) != 0x00000c) {
    r4k_dsp_destroy(dsp);
    return false;
  }
  for (unsigned i = 0; i < R4K_REVERB4_X_WORDS; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, i, fixture->words[i]);
  }
  for (unsigned i = 0; i < R4K_REVERB4_Y_WORDS; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, i, fixture->words[R4K_REVERB4_X_WORDS + i]);
  }
  uint32_t seed = 0x12345678u;
  for (unsigned i = 0; i < R4K_REVERB4_ARENA_WORDS; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, R4K_REVERB4_ARENA_BASE + i, delay_word(&seed));
  }
  Dsp56300State state;
  r4k_dsp_get_state(dsp, &state);
  state.pc = START;
  state.registers[DSP56300_REG_A0] = 0;
  state.registers[DSP56300_REG_B0] = 0;
  state.registers[DSP56300_REG_A1] = fixture->input[0];
  state.registers[DSP56300_REG_B1] = fixture->input[1];
  state.registers[DSP56300_REG_A2] = fixture->input[0] & 0x800000u ? 0xff : 0;
  state.registers[DSP56300_REG_B2] = fixture->input[1] & 0x800000u ? 0xff : 0;
  /* The fragment starts after the interrupt has set up the output belt. */
  state.registers[DSP56300_REG_R7] = 0x32a;
  for (unsigned i = DSP56300_REG_M0; i <= DSP56300_REG_M7; ++i) {
    state.registers[i] = 0xffffff;
  }
  state.registers[DSP56300_REG_M1] = 0x3f;
  const bool ok = r4k_dsp_fragment(dsp, &state, END) == 0;
  if (ok) {
    output[0] = state.registers[DSP56300_REG_A1] & 0xffffffu;
    output[1] = state.registers[DSP56300_REG_B1] & 0xffffffu;
    hashes[0] = dsp_hash(dsp, DSP56300_MEM_SPACE_X, 0, R4K_REVERB4_X_WORDS);
    hashes[1] = dsp_hash(dsp, DSP56300_MEM_SPACE_Y, 0, R4K_REVERB4_Y_WORDS);
    hashes[2] =
        dsp_hash(dsp, DSP56300_MEM_SPACE_X, R4K_REVERB4_ARENA_BASE, R4K_REVERB4_ARENA_WORDS);
  }
  r4k_dsp_destroy(dsp);
  return ok;
}
#else
static uint16_t encoded_address(size_t index) {
  return (uint16_t)(index < R4K_REVERB4_X_WORDS ? index : 0x8000u + index - R4K_REVERB4_X_WORDS);
}

static bool verify_engine(const engine_case *fixture, const char *image, uint32_t output[2],
                          uint64_t hashes[3]) {
  (void)image;
  static r4k_reverb4_state state;
  for (size_t i = 0; i < STATE_WORDS; ++i) {
    r4k_reverb4_word_set(&state, encoded_address(i), r4k_s24(fixture->words[i]));
  }
  uint32_t seed = 0x12345678u;
  for (unsigned i = 0; i < R4K_REVERB4_ARENA_WORDS; ++i) {
    state.tank.delay[i] = r4k_s24(delay_word(&seed));
  }
  int32_t left = (int32_t)fixture->input[0];
  int32_t right = (int32_t)fixture->input[1];
  r4k_reverb4_engine_process(&state, &left, &right);
  output[0] = (uint32_t)left & 0xffffffu;
  output[1] = (uint32_t)right & 0xffffffu;
  /* The DSP hashes include unchanged words the native engine does not model. */
  for (size_t i = 0; i < STATE_WORDS; ++i) {
    const uint16_t encoded = encoded_address(i);
    const uint32_t word = r4k_reverb4_word_known(&state, encoded)
                              ? (uint32_t)r4k_reverb4_word_get(&state, encoded)
                              : fixture->words[i];
    const unsigned bank = i < R4K_REVERB4_X_WORDS ? 0 : 1;
    hashes[bank] = fnv_word(hashes[bank], word);
  }
  for (unsigned i = 0; i < R4K_REVERB4_ARENA_WORDS; ++i) {
    hashes[2] = fnv_word(hashes[2], (uint32_t)state.tank.delay[i]);
  }
  return true;
}
#endif

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_reverb4.be24.bin fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[2], *image = argv[1];
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[1], *image = NULL;
#endif
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return EXIT_FAILURE;
  }
  engine_case fixture;
  const bool valid = read_case(file, &fixture);
  if (fclose(file) != 0 || !valid) {
    fprintf(stderr, "%s: invalid Reverb4 engine fixture\n", path);
    return EXIT_FAILURE;
  }
  uint32_t output[2] = {0};
  uint64_t hashes[3] = {R4K_TEST_HASH_SEED, R4K_TEST_HASH_SEED, R4K_TEST_HASH_SEED};
  if (!verify_engine(&fixture, image, output, hashes) ||
      memcmp(output, fixture.output, sizeof output) != 0 ||
      memcmp(hashes, fixture.hashes, sizeof hashes) != 0) {
    fprintf(stderr, "%s: Reverb4 engine mismatch: out %06x/%06x\n", path, output[0], output[1]);
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
