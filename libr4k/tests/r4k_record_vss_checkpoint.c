#include "r4k_dsp.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_record_stage.h"

#include <stdlib.h>
#include <string.h>

#define X DSP56300_MEM_SPACE_X
#define Y DSP56300_MEM_SPACE_Y
#define P DSP56300_MEM_SPACE_P

enum { LOW_WORDS = 0x800, ARENA = 0x180000, ARENA_WORDS = 0x80000 };

typedef uint32_t memory[2][LOW_WORDS + ARENA_WORDS];

static bool read_registers(FILE *file, Dsp56300State *state, bool ts) {
  static const unsigned acc[] = {DSP56300_REG_A2, DSP56300_REG_A1, DSP56300_REG_A0,
                                 DSP56300_REG_B2, DSP56300_REG_B1, DSP56300_REG_B0};
  for (size_t i = 0; i < sizeof acc / sizeof *acc; ++i) {
    if (!r4k_preset_read_word(file, &state->registers[acc[i]])) {
      return false;
    }
  }
  for (unsigned i = DSP56300_REG_X0; i <= DSP56300_REG_Y1; ++i) {
    if (!r4k_preset_read_word(file, &state->registers[i])) {
      return false;
    }
  }
  for (unsigned i = DSP56300_REG_R0; i <= DSP56300_REG_N7; ++i) {
    if ((!ts || i <= DSP56300_REG_R7 || i == DSP56300_REG_N1 || i == DSP56300_REG_N5) &&
        !r4k_preset_read_word(file, &state->registers[i])) {
      return false;
    }
  }
  return r4k_preset_read_word(file, &state->registers[DSP56300_REG_SR]);
}

static bool read_sparse(FILE *file, r4k_dsp *dsp, memory words, unsigned limit) {
  uint32_t n;
  if (!r4k_preset_read_word(file, &n) || n > limit) {
    return false;
  }
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t bank, address, word;
    if (!r4k_preset_read_word(file, &bank) || bank > 1 || !r4k_preset_read_word(file, &address) ||
        (address >= LOW_WORDS && address - ARENA >= ARENA_WORDS) ||
        !r4k_preset_read_word(file, &word)) {
      return false;
    }
    if (dsp != NULL) {
      r4k_dsp_write(dsp, bank == 0 ? X : Y, address, word);
    }
    words[bank][address < LOW_WORDS ? address : LOW_WORDS + address - ARENA] = word;
  }
  return true;
}

static uint32_t prepare_fragment(Dsp56300State *state, unsigned index, bool ts, bool dual) {
  if (ts) {
    state->pc = 0x5b3;
    for (unsigned i = 0; i < 8; ++i) {
      state->registers[DSP56300_REG_M0 + i] = i < 4 || index >= 5 ? 0x7fff : 0xffffff;
    }
    return 0x5e2;
  }
  state->pc = dual ? 0x5e0 : 0x50d;
  const uint32_t modulus[] = {0x3fff, 0xffffff, 0x7fff, 0x3fff, 0x7fff, 0x7fff, 0xffffff, 0xffffff};
  memcpy(state->registers + DSP56300_REG_M0, modulus, sizeof modulus);
  /* The wrap and branch cases enter with the previous tank call's shorter ring. */
  if ((index >= 3 && index <= 6) || (index >= 9 && index <= 12)) {
    state->registers[DSP56300_REG_M7] = 0x7fff;
  }
  return dual ? 0x68b : 0x5b9;
}

static bool verify_case(FILE *file, r4k_dsp *dsp, unsigned index, bool ts, bool dual) {
  static memory words;
  memset(words, 0, sizeof words);
  Dsp56300State state;
  r4k_dsp_get_state(dsp, &state);
  Dsp56300State want = {0};
  if (!read_registers(file, &state, ts)) {
    return false;
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < LOW_WORDS; ++i) {
      if (!r4k_preset_read_word(file, &words[bank][i])) {
        return false;
      }
      r4k_dsp_write(dsp, bank == 0 ? X : Y, i, words[bank][i]);
    }
  }
  if (!read_sparse(file, dsp, words, ts ? 16 : 1024) || !read_sparse(file, NULL, words, 64) ||
      !read_registers(file, &want, ts)) {
    return false;
  }
  const uint32_t stop = prepare_fragment(&state, index, ts, dual);
  if (r4k_dsp_read(dsp, P, state.pc) != (ts ? 0x0a0880u : 0x0a0c80u) ||
      r4k_dsp_fragment(dsp, &state, stop) != 0) {
    return false;
  }
  for (unsigned i = DSP56300_REG_X0; i <= DSP56300_REG_SR; ++i) {
    if ((i > DSP56300_REG_B1 && i < DSP56300_REG_R0) ||
        (i >= DSP56300_REG_M0 && i < DSP56300_REG_SR) ||
        (ts && i >= DSP56300_REG_N0 && i <= DSP56300_REG_N7 && i != DSP56300_REG_N1 &&
         i != DSP56300_REG_N5)) {
      continue;
    }
    if ((state.registers[i] & 0xffffffu) != want.registers[i]) {
      fprintf(stderr, "VSS checkpoint case %u: firmware register %u differs\n", index, i);
      return false;
    }
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < LOW_WORDS + ARENA_WORDS; ++i) {
      const uint32_t address = i < LOW_WORDS ? i : ARENA + i - LOW_WORDS;
      if (r4k_dsp_read(dsp, bank == 0 ? X : Y, address) != words[bank][i]) {
        fprintf(stderr, "VSS checkpoint case %u: firmware %c:%06x differs\n", index,
                bank == 0 ? 'X' : 'Y', address);
        return false;
      }
    }
  }
  return true;
}

int r4k_record_vss_checkpoint(int argc, char **argv) {
  if (argc != 3 && argc != 4) {
    fprintf(stderr,
            "usage: %s dsp_vss4ts.be24.bin fixture | dsp_vss4_48k.be24.bin "
            "dsp_vss4_96k.be24.bin fixture\n",
            argv[0]);
    return EXIT_FAILURE;
  }
  const bool ts = argc == 3;
  const char *path = argv[argc - 1];
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return EXIT_FAILURE;
  }
  uint32_t cases;
  bool ok = r4k_fixture_header(file, ts ? "R4KVT001" : "R4KVM001") &&
            r4k_preset_read_word(file, &cases) && cases == (ts ? 7u : 16u);
  for (unsigned i = 0; ok && i < cases; ++i) {
    uint32_t image = 0;
    ok = ts || (r4k_preset_read_word(file, &image) && image <= 1);
    r4k_dsp *dsp = ok ? r4k_dsp_create(argv[1 + image]) : NULL;
    ok = dsp != NULL && r4k_dsp_boot(dsp) == 0 && r4k_dsp_start(dsp) == 0 &&
         verify_case(file, dsp, i, ts, image != 0);
    r4k_dsp_destroy(dsp);
  }
  ok = ok && fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: firmware checkpoint verification failed\n", path);
    return EXIT_FAILURE;
  }
  printf("%s: %u firmware checkpoint cases match\n", path, cases);
  return EXIT_SUCCESS;
}
