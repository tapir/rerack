#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4ts_internal.h"

#include <stdlib.h>
#include <string.h>

enum {
  DATA_WORDS = 0x200000,
  LOW_WORDS = 0x800,
  ARENA_BASE = 0x180000,
  WORD_MASK = 0xFFFFFF,
};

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

static bool read_registers(FILE *file, r4k_vss4_tank_registers *r, uint32_t *sr) {
  if (!read_acc(file, &r->a) || !read_acc(file, &r->b)) {
    return false;
  }
  int32_t *samples[] = {&r->x0, &r->x1, &r->y0, &r->y1};
  for (size_t i = 0; i < sizeof(samples) / sizeof(*samples); ++i) {
    uint32_t value;
    if (!r4k_preset_read_word(file, &value)) {
      return false;
    }
    *samples[i] = r4k_s24(value);
  }
  uint32_t *addresses[] = {&r->r0, &r->r1, &r->r2, &r->r3, &r->r4, &r->r5, &r->r6, &r->r7};
  for (size_t i = 0; i < sizeof(addresses) / sizeof(*addresses); ++i) {
    if (!r4k_preset_read_word(file, addresses[i])) {
      return false;
    }
  }
  int32_t *steps[] = {&r->n1, &r->n5};
  for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); ++i) {
    uint32_t value;
    if (!r4k_preset_read_word(file, &value)) {
      return false;
    }
    *steps[i] = r4k_s24(value);
  }
  return r4k_preset_read_word(file, sr);
}

static bool check_word(const char *what, unsigned index, uint32_t got, uint32_t want) {
  if ((got & WORD_MASK) == (want & WORD_MASK)) {
    return true;
  }
  fprintf(stderr, "VSS4TS tail case %u: %s %06x != %06x\n", index, what, got & WORD_MASK,
          want & WORD_MASK);
  return false;
}

static r4k_vss4_bank bank_of(r4k_vss4_core_state *state, uint32_t bank) {
  return bank == 0 ? r4k_vss4_core_x_bank(state) : r4k_vss4_core_y_bank(state);
}

static bool stage_word(r4k_vss4_core_state *state, uint32_t bank, uint32_t address, uint32_t word) {
  if (bank > 1 || r4k_vss4_slot(bank_of(state, bank), address) == NULL) {
    return false;
  }
  r4k_vss4_store(bank_of(state, bank), address, r4k_s24(word));
  return true;
}

static bool read_case(FILE *file, unsigned index) {
  static r4k_vss4_core_state state, expected;
  memset(&state, 0, sizeof state);
  memset(&expected, 0, sizeof expected);
  r4k_vss4_tank_registers regs = {0};
  r4k_vss4_tank_registers want = {0};
  uint32_t sr = 0, want_sr = 0;
  if (!read_registers(file, &regs, &sr)) {
    return false;
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < LOW_WORDS; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
      r4k_vss4_store(bank_of(&state, bank), i, r4k_s24(word));
    }
  }
  uint32_t count;
  if (!r4k_preset_read_word(file, &count) || count > 16) {
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t bank, address, word;
    if (!r4k_preset_read_word(file, &bank) || !r4k_preset_read_word(file, &address) ||
        !r4k_preset_read_word(file, &word) || !stage_word(&state, bank, address, word)) {
      return false;
    }
  }
  expected = state;
  if (!r4k_preset_read_word(file, &count) || count > 64) {
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t bank, address, word;
    if (!r4k_preset_read_word(file, &bank) || !r4k_preset_read_word(file, &address) ||
        !r4k_preset_read_word(file, &word) || !stage_word(&expected, bank, address, word)) {
      return false;
    }
  }
  if (!read_registers(file, &want, &want_sr)) {
    return false;
  }

  r4k_vss4ts_tail_block(&state, &regs, &sr);

  bool ok = true;
  if (regs.a != want.a) {
    fprintf(stderr, "VSS4TS tail case %u: A %011llx != %011llx\n", index,
            (unsigned long long)regs.a & INT64_C(0xFFFFFFFFFFFFFF),
            (unsigned long long)want.a & INT64_C(0xFFFFFFFFFFFFFF));
    ok = false;
  }
  if (regs.b != want.b) {
    fprintf(stderr, "VSS4TS tail case %u: B %011llx != %011llx\n", index,
            (unsigned long long)regs.b & INT64_C(0xFFFFFFFFFFFFFF),
            (unsigned long long)want.b & INT64_C(0xFFFFFFFFFFFFFF));
    ok = false;
  }
  const struct {
    const char *name;
    int32_t got, want;
  } samples[] = {{"X0", regs.x0, want.x0}, {"X1", regs.x1, want.x1}, {"Y0", regs.y0, want.y0},
                 {"Y1", regs.y1, want.y1}, {"N1", regs.n1, want.n1}, {"N5", regs.n5, want.n5}};
  for (size_t i = 0; i < sizeof(samples) / sizeof(*samples); ++i) {
    ok = check_word(samples[i].name, index, (uint32_t)samples[i].got, (uint32_t)samples[i].want) &&
         ok;
  }
  const char *const address_names[] = {"R0", "R1", "R2", "R3", "R4", "R5", "R6", "R7"};
  const uint32_t addresses[][2] = {{regs.r0, want.r0}, {regs.r1, want.r1}, {regs.r2, want.r2},
                                   {regs.r3, want.r3}, {regs.r4, want.r4}, {regs.r5, want.r5},
                                   {regs.r6, want.r6}, {regs.r7, want.r7}};
  for (unsigned i = 0; i < 8; ++i) {
    ok = check_word(address_names[i], index, addresses[i][0], addresses[i][1]) && ok;
  }
  ok = check_word("SR", index, sr, want_sr) && ok;

  for (unsigned bank = 0; bank < 2; ++bank) {
    const r4k_vss4_bank space = bank_of(&state, bank);
    const r4k_vss4_bank target = bank_of(&expected, bank);
    for (unsigned i = 0; i < LOW_WORDS; ++i) {
      if (r4k_vss4_load(space, i) != r4k_vss4_load(target, i)) {
        fprintf(stderr, "VSS4TS tail case %u: %s %03x: %06x != %06x\n", index,
                bank == 0 ? "X" : "Y", i, (uint32_t)r4k_vss4_load(space, i) & WORD_MASK,
                (uint32_t)r4k_vss4_load(target, i) & WORD_MASK);
        return false;
      }
    }
    for (unsigned i = 0; i < R4K_VSS4_ARENA_WORDS; ++i) {
      const int32_t got = bank == 0 ? state.x_delay[i] : state.y_delay[i];
      const int32_t expect = bank == 0 ? expected.x_delay[i] : expected.y_delay[i];
      if ((got & WORD_MASK) != (expect & WORD_MASK)) {
        fprintf(stderr, "VSS4TS tail case %u: %s %06x: %06x != %06x\n", index,
                bank == 0 ? "Xa" : "Ya", (unsigned)(ARENA_BASE + i), (uint32_t)got & WORD_MASK,
                (uint32_t)expect & WORD_MASK);
        return false;
      }
    }
  }
  return ok;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s vss4ts-tail.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return EXIT_FAILURE;
  }
  enum { CASES = 7 };
  bool ok = r4k_fixture_header(file, "R4KVT001");
  uint32_t cases = 0;
  ok = ok && r4k_preset_read_word(file, &cases);
  if (ok && cases != CASES) {
    fprintf(stderr, "%s: %u cases, expected %d\n", argv[1], (unsigned)cases, CASES);
    ok = false;
  }
  for (uint32_t i = 0; ok && i < cases; ++i) {
    ok = read_case(file, i);
  }
  ok = ok && r4k_fixture_end(file);
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: VSS4TS tank tail fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("VSS4TS tank tail: %u captured calls match\n", cases);
  return EXIT_SUCCESS;
}
