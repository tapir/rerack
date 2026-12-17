#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss3_internal.h"

#include <stdlib.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

struct r4k_dsp;

#define CASES 7
#define ARENA_BASE 0x180000u
#define ARENA_WORDS 0x20000u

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
static uint64_t acc56(const Dsp56300State *state, const unsigned regs[3]) {
  return (uint64_t)state->registers[regs[0]] << 48 | (uint64_t)state->registers[regs[1]] << 24 |
         state->registers[regs[2]];
}

static bool load_fragment(FILE *file, r4k_dsp *dsp, Dsp56300State *state, unsigned index) {
  const unsigned regs[] = {DSP56300_REG_A2, DSP56300_REG_A1, DSP56300_REG_A0, DSP56300_REG_B2,
                           DSP56300_REG_B1, DSP56300_REG_B0, DSP56300_REG_X0, DSP56300_REG_Y0,
                           DSP56300_REG_N0, DSP56300_REG_N1, DSP56300_REG_N2, DSP56300_REG_R0,
                           DSP56300_REG_R1, DSP56300_REG_R2, DSP56300_REG_R3, DSP56300_REG_R4,
                           DSP56300_REG_R5, DSP56300_REG_R6};
  static const uint32_t status[CASES] = {0xc00014, 0xc00014, 0xc00011, 0xc00014,
                                         0xc00014, 0xc00010, 0xc00011};
  r4k_dsp_get_state(dsp, state);
  state->pc = 0x481;
  for (size_t i = 0; i < sizeof regs / sizeof *regs; ++i) {
    if (!r4k_preset_read_word(file, &state->registers[regs[i]])) {
      return false;
    }
  }
  state->registers[DSP56300_REG_SR] = status[index];
  state->registers[DSP56300_REG_R7] = 0x491;
  state->registers[DSP56300_REG_N3] = 2;
  state->registers[DSP56300_REG_N4] = 2;
  state->registers[DSP56300_REG_N5] = 2;
  state->registers[DSP56300_REG_N6] = 5;
  state->registers[DSP56300_REG_N7] = 0;
  for (unsigned i = 0; i < 8; ++i) {
    state->registers[DSP56300_REG_M0 + i] = i < 3 || i == 7 ? 0x7fff : 0xffffff;
  }
  return r4k_dsp_read(dsp, DSP56300_MEM_SPACE_P, state->pc) == 0x6ddc00;
}

static bool load_voice_program(r4k_dsp *dsp, const char *path) {
  FILE *program = fopen(path, "rb");
  if (program == NULL) {
    perror(path);
    return false;
  }
  bool ok = fseek(program, 3 * 0x491, SEEK_SET) == 0;
  for (unsigned i = 0x491; ok && i < 0x491 + 105; ++i) {
    uint32_t word;
    ok = r4k_preset_read_word(program, &word);
    if (ok) {
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, i, word);
    }
  }
  return fclose(program) == 0 && ok;
}
#else
static bool read_registers(FILE *file, r4k_vss3_tail_registers *r) {
  if (!read_acc(file, &r->a) || !read_acc(file, &r->b)) {
    return false;
  }
  int32_t *samples[] = {&r->x0, &r->y0, &r->n0, &r->n1, &r->n2};
  for (size_t i = 0; i < sizeof(samples) / sizeof(*samples); ++i) {
    uint32_t value;
    if (!r4k_preset_read_word(file, &value)) {
      return false;
    }
    *samples[i] = r4k_s24(value);
  }
  uint32_t *addresses[] = {&r->r0, &r->r1, &r->r2, &r->r3, &r->r4, &r->r5, &r->r6};
  for (size_t i = 0; i < sizeof(addresses) / sizeof(*addresses); ++i) {
    if (!r4k_preset_read_word(file, addresses[i])) {
      return false;
    }
  }
  return true;
}
#endif

static bool check_case(FILE *file, unsigned index, struct r4k_dsp *dsp) {
  uint8_t values[R4K_VSS3_VALUE_BYTES];
  if (fread(values, 1, sizeof(values), file) != sizeof(values)) {
    return false;
  }
#ifdef R4K_LIVE_REFERENCE
  Dsp56300State state;
  if (dsp == NULL || !load_fragment(file, dsp, &state, index)) {
    return false;
  }
#else
  (void)dsp;
  static r4k_vss3_state state;
  memset(&state, 0, sizeof(state));
  int32_t *const arena[] = {state.delay[0], state.delay[1]};
  r4k_vss3_tail_registers regs;
  if (!read_registers(file, &regs)) {
    return false;
  }
#endif
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < R4K_VSS3_WORDS; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, (Dsp56300MemSpace)bank, (uint32_t)i, word);
#else
      *r4k_vss3_low_mut(&state, bank != 0, (unsigned)i) = r4k_s24(word);
#endif
    }
  }
  uint32_t delay_words;
  if (!r4k_preset_read_word(file, &delay_words) || delay_words > 2 * ARENA_WORDS) {
    return false;
  }
  for (uint32_t i = 0; i < delay_words; ++i) {
    uint32_t key, word;
    if (!r4k_preset_read_word(file, &key) || !r4k_preset_read_word(file, &word)) {
      return false;
    }
    const uint32_t address = (key & 0x7fffff) - ARENA_BASE;
    if (address >= ARENA_WORDS) {
      return false;
    }
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, (Dsp56300MemSpace)(key >> 23), ARENA_BASE + address, word);
#else
    arena[key >> 23][address] = r4k_s24(word);
#endif
  }
  int64_t a, b;
  if (!read_acc(file, &a) || !read_acc(file, &b)) {
    return false;
  }
#ifdef R4K_LIVE_REFERENCE
  const unsigned acc_a[] = {DSP56300_REG_A2, DSP56300_REG_A1, DSP56300_REG_A0};
  const unsigned acc_b[] = {DSP56300_REG_B2, DSP56300_REG_B1, DSP56300_REG_B0};
  const uint64_t mask = UINT64_C(0xffffffffffffff);
  if (r4k_dsp_fragment(dsp, &state, 0x546) != 0 || acc56(&state, acc_a) != ((uint64_t)a & mask) ||
      acc56(&state, acc_b) != ((uint64_t)b & mask)) {
#else
  r4k_vss3_params preset;
  r4k_vss3_params_decode(&preset, values);
  const r4k_vss3_reflection_plan plan = r4k_vss3_plan(&preset);
  r4k_vss3_reflection_tail(&state, &plan, &regs);
  if (regs.a != a || regs.b != b) {
#endif
    fprintf(stderr, "VSS3 tank tail case %u: accumulator mismatch\n", index);
    return false;
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < R4K_VSS3_WORDS; ++i) {
#ifdef R4K_LIVE_REFERENCE
      const uint32_t got = r4k_dsp_read(dsp, (Dsp56300MemSpace)bank, (uint32_t)i);
      uint32_t want;
      if (!r4k_preset_read_word(file, &want) || got != want) {
        fprintf(stderr, "VSS3 tail case %u: firmware %c:%03zx differs\n", index, bank ? 'Y' : 'X',
                i);
#else
      if (!r4k_fixture_check_word(
              file, bank ? "VSS3 tail Y" : "VSS3 tail X", index * R4K_VSS3_WORDS + i,
              (uint32_t)*r4k_vss3_low(&state, bank != 0, (unsigned)i) & 0xffffffu, 0)) {
#endif
        return false;
      }
    }
  }
  return true;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 7) {
    fprintf(stderr,
            "usage: %s dsp_vss3.be24.bin fixture program-{04f294,04f494,052294,0560d4}.bin\n",
            argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[2];
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s vss3-tail.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  const char *path = argv[1];
#endif
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return EXIT_FAILURE;
  }
  char magic[8];
  bool ok = fread(magic, 1, sizeof magic, file) == sizeof magic &&
            memcmp(magic, "R4K3T002", sizeof magic) == 0;
  for (unsigned i = 0; ok && i < CASES; ++i) {
    struct r4k_dsp *dsp = NULL;
#ifdef R4K_LIVE_REFERENCE
    static const unsigned programs[CASES] = {3, 3, 3, 4, 5, 6, 3};
    dsp = r4k_dsp_create(argv[1]);
    ok = dsp != NULL && r4k_dsp_boot(dsp) == 0 && r4k_dsp_start(dsp) == 0 &&
         load_voice_program(dsp, argv[programs[i]]);
#endif
    ok = ok && check_case(file, i, dsp);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_destroy(dsp);
#endif
  }
  ok = ok && fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: VSS3 tank tail fixture failed\n", path);
    return EXIT_FAILURE;
  }
  printf("VSS3 tank reflections and output: %d captured calls match\n", CASES);
  return EXIT_SUCCESS;
}
