#include "r4k_dsp_math.h"
#include "r4k_preset_io.h"
#include "r4k_vss4_internal.h"

#include <stdlib.h>
#include <string.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

struct r4k_dsp;

static bool read_acc(FILE *file, int64_t *value) {
  uint32_t high, middle, low;
  if (!r4k_preset_read_word(file, &high) || high > 255 || !r4k_preset_read_word(file, &middle) ||
      !r4k_preset_read_word(file, &low)) {
    return false;
  }
  const int64_t extension = (int64_t)(high ^ 0x80) - 0x80;
  *value = extension * (INT64_C(1) << 48) + (int64_t)middle * R4K_ACC_STEP + low;
  return true;
}

#ifdef R4K_LIVE_REFERENCE
static bool check_fragment(struct r4k_dsp *dsp, unsigned index, uint32_t stage,
                           const r4k_vss4_accumulator *pair) {
  static const uint32_t section[][2] = {
      {0x273, 0x2a0}, {0x2a2, 0x2e0}, {0x2e1, 0x30e}, {0x310, 0x34f}};
  const unsigned phase = index % 4;
  const uint32_t entry = section[phase][0];
  const uint32_t opcode = stage == 0 ? 0x61f000 : 0x60f000;
  if (r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, entry) != opcode) {
    return false;
  }
  Dsp56300State state;
  r4k_dsp_get_state(dsp, &state);
  state.pc = entry;
  for (unsigned i = DSP56300_REG_M0; i <= DSP56300_REG_M7; ++i) {
    state.registers[i] = 0xffffff;
  }
  state.registers[DSP56300_REG_M1] = 0x3f;
  state.registers[DSP56300_REG_N1] = 8;
  const unsigned regs[] = {DSP56300_REG_A2, DSP56300_REG_A1, DSP56300_REG_A0,
                           DSP56300_REG_B2, DSP56300_REG_B1, DSP56300_REG_B0};
  const uint64_t a = (uint64_t)pair->a, b = (uint64_t)pair->b;
  const uint32_t words[] = {(uint32_t)(a >> 48) & 0xff,     (uint32_t)(a >> 24) & 0xffffff,
                            (uint32_t)a & 0xffffff,         (uint32_t)(b >> 48) & 0xff,
                            (uint32_t)(b >> 24) & 0xffffff, (uint32_t)b & 0xffffff};
  for (unsigned i = 0; stage != 0 && i < sizeof regs / sizeof *regs; ++i) {
    state.registers[regs[i]] = words[i];
  }
  if (r4k_dsp_fragment(dsp, &state, section[phase][1]) != 0) {
    return false;
  }
  for (unsigned i = 0; stage == 0 && i < sizeof regs / sizeof *regs; ++i) {
    if (state.registers[regs[i]] != words[i]) {
      fprintf(stderr, "VSS4 FIR case %u: firmware decimator accumulator mismatch\n", index);
      return false;
    }
  }
  return true;
}
#endif

static bool check_case(FILE *file, unsigned index, struct r4k_dsp *dsp) {
#ifdef R4K_LIVE_REFERENCE
  if (dsp == NULL) {
    return false;
  }
#else
  (void)dsp;
  static r4k_vss4_state state;
  memset(&state, 0, sizeof state);
  const r4k_vss4_bank banks[] = {r4k_vss4_core_x_bank(&state.core),
                                 r4k_vss4_core_y_bank(&state.core)};
#endif
  static const uint32_t stages[] = {0, 1, 0, 2};
  uint32_t stage;
  if (!r4k_preset_read_word(file, &stage) || stage != stages[index % 4]) {
    return false;
  }
  /* One pair: the accumulators an interpolation case comes in with, or the pair
   * the decimator returns. The unused side is not recorded. */
  r4k_vss4_accumulator pair = {0, 0};
  if (!read_acc(file, &pair.a) || !read_acc(file, &pair.b)) {
    return false;
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < R4K_VSS4_X_WORDS; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, (Dsp56300MemSpace)bank, (uint32_t)i, word);
#else
      r4k_vss4_store(banks[bank], (uint32_t)i, r4k_s24(word));
#endif
    }
  }
#ifdef R4K_LIVE_REFERENCE
  if (!check_fragment(dsp, index, stage, &pair)) {
    return false;
  }
#else
  if (stage == 0) {
    r4k_vss4_accumulator acc = {0, 0};
    r4k_vss4_decimate(&state.core, &acc);
    if (acc.a != pair.a || acc.b != pair.b) {
      fprintf(stderr, "VSS4 FIR case %u: decimator accumulator mismatch\n", index);
      return false;
    }
  } else {
    const uint32_t pos = (uint32_t)state.core.x.output_cursor - (stage == 2 ? 1 : 0);
    if (pos >= R4K_VSS4_X_WORDS - 0x40) {
      return false;
    }
    int32_t result[2][2];
    r4k_vss4_interpolate(&state.core, &pair, result);
    for (unsigned phase = 0; phase < 2; ++phase) {
      const uint32_t at = (pos & ~63u) | ((pos + 8 * phase) & 63);
      r4k_vss4_store(banks[0], at, result[0][phase]);
      r4k_vss4_store(banks[0], at + 1, result[1][phase]);
    }
    state.core.x.output_cursor = (int32_t)((pos & ~63u) | ((pos + (stage == 1 ? 17 : 16)) & 63));
  }
#endif
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < R4K_VSS4_X_WORDS; ++i) {
#ifdef R4K_LIVE_REFERENCE
      const uint32_t got = r4k_dsp_read(dsp, (Dsp56300MemSpace)bank, i);
#else
      const uint32_t got = (uint32_t)r4k_vss4_load(banks[bank], i) & 0xffffffu;
#endif
      uint32_t want;
      if (!r4k_preset_read_word(file, &want) || got != want) {
        fprintf(stderr, "VSS4 FIR case %u: %c:%03x does not match\n", index, bank ? 'Y' : 'X', i);
        return false;
      }
    }
  }
  return true;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_vss4_96k.be24.bin fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[2];
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s vss4-96k-fir.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[1];
#endif
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return EXIT_FAILURE;
  }
  enum { CASES = 12 };
  char magic[8];
  bool ok = fread(magic, 1, sizeof magic, file) == sizeof magic &&
            memcmp(magic, "R4K4F002", sizeof magic) == 0;
  for (unsigned i = 0; ok && i < CASES; ++i) {
    struct r4k_dsp *dsp = NULL;
#ifdef R4K_LIVE_REFERENCE
    dsp = r4k_dsp_create(argv[1]);
    ok = dsp != NULL && r4k_dsp_boot(dsp) == 0 && r4k_dsp_start(dsp) == 0;
#endif
    ok = ok && check_case(file, i, dsp);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_destroy(dsp);
#endif
  }
  ok = ok && fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: VSS4 resampler fixture failed\n", path);
    return EXIT_FAILURE;
  }
  printf("VSS4 half-rate resampler: %d captured calls match\n", CASES);
  return EXIT_SUCCESS;
}
