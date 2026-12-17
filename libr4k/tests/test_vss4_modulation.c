#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4_internal.h"

#include <stdlib.h>
#include <string.h>

enum {
  LOW_WORDS = 0x800,
  ARENA_BASE = 0x180000,
  ARENA_WORDS = 0x80000,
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
  int32_t *steps[] = {&r->n0, &r->n1, &r->n2, &r->n3, &r->n4, &r->n5, &r->n6, &r->n7};
  for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); ++i) {
    uint32_t value;
    if (!r4k_preset_read_word(file, &value)) {
      return false;
    }
    *steps[i] = r4k_s24(value);
  }
  return r4k_preset_read_word(file, sr);
}

static r4k_vss4_bank bank_of(r4k_vss4_core_state *state, uint32_t bank) {
  return bank == 0 ? r4k_vss4_core_x_bank(state) : r4k_vss4_core_y_bank(state);
}

static bool apply_word(r4k_vss4_core_state *state, uint32_t bank, uint32_t address, uint32_t word) {
  if (bank > 1 || r4k_vss4_slot(bank_of(state, bank), address) == NULL) {
    return false;
  }
  r4k_vss4_store(bank_of(state, bank), address, r4k_s24(word));
  return true;
}

static bool check_word(const char *what, unsigned index, uint32_t got, uint32_t want) {
  if ((got & WORD_MASK) == (want & WORD_MASK)) {
    return true;
  }
  fprintf(stderr, "VSS4 modulation case %u: %s %06x != %06x\n", index, what, got & WORD_MASK,
          want & WORD_MASK);
  return false;
}

static bool read_case(FILE *file, unsigned index) {
  static r4k_vss4_core_state entry, settled;
  uint32_t image;
  r4k_vss4_tank_registers regs = {0};
  r4k_vss4_tank_registers want = {0};
  uint32_t sr = 0, want_sr = 0;
  if (!r4k_preset_read_word(file, &image) || image > 1 || !read_registers(file, &regs, &sr)) {
    return false;
  }
  memset(&entry, 0, sizeof entry);
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < LOW_WORDS; ++i) {
      uint32_t word;
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
      r4k_vss4_store(bank_of(&entry, bank), i, r4k_s24(word));
    }
  }
  uint32_t count;
  if (!r4k_preset_read_word(file, &count) || count > 1024) {
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t bank, address, word;
    if (!r4k_preset_read_word(file, &bank) || !r4k_preset_read_word(file, &address) ||
        !r4k_preset_read_word(file, &word) || !apply_word(&entry, bank, address, word)) {
      return false;
    }
  }
  settled = entry;
  if (!r4k_preset_read_word(file, &count) || count > 64) {
    return false;
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t bank, address, word;
    if (!r4k_preset_read_word(file, &bank) || !r4k_preset_read_word(file, &address) ||
        !r4k_preset_read_word(file, &word) || !apply_word(&settled, bank, address, word)) {
      return false;
    }
  }
  if (!read_registers(file, &want, &want_sr)) {
    return false;
  }

  r4k_vss4_modulation(&entry, &regs, &sr, image != 0 ? R4K_VSS4_DOUBLE : R4K_VSS4_SINGLE);

  bool ok = regs.a == want.a && regs.b == want.b;
  if (!ok) {
    fprintf(stderr, "VSS4 modulation case %u: accumulators differ\n", index);
  }
  const struct {
    const char *name;
    int32_t got, want;
  } values[] = {{"X0", regs.x0, want.x0}, {"X1", regs.x1, want.x1}, {"Y0", regs.y0, want.y0},
                {"Y1", regs.y1, want.y1}, {"N0", regs.n0, want.n0}, {"N1", regs.n1, want.n1},
                {"N2", regs.n2, want.n2}, {"N3", regs.n3, want.n3}, {"N4", regs.n4, want.n4},
                {"N5", regs.n5, want.n5}, {"N6", regs.n6, want.n6}, {"N7", regs.n7, want.n7}};
  for (size_t i = 0; i < sizeof(values) / sizeof(*values); ++i) {
    ok = check_word(values[i].name, index, (uint32_t)values[i].got, (uint32_t)values[i].want) && ok;
  }
  const uint32_t got_addresses[] = {regs.r0, regs.r1, regs.r2, regs.r3,
                                    regs.r4, regs.r5, regs.r6, regs.r7};
  const uint32_t want_addresses[] = {want.r0, want.r1, want.r2, want.r3,
                                     want.r4, want.r5, want.r6, want.r7};
  for (unsigned i = 0; i < 8; ++i) {
    ok = check_word("R", index, got_addresses[i], want_addresses[i]) && ok;
  }
  ok = check_word("SR", index, sr, want_sr) && ok;

  for (unsigned i = 0; i < LOW_WORDS; ++i) {
    const uint32_t xl = (uint32_t)r4k_vss4_load(r4k_vss4_core_x_bank(&entry), i);
    const uint32_t yl = (uint32_t)r4k_vss4_load(r4k_vss4_core_y_bank(&entry), i);
    const uint32_t rxl = (uint32_t)r4k_vss4_load(r4k_vss4_core_x_bank(&settled), i);
    const uint32_t ryl = (uint32_t)r4k_vss4_load(r4k_vss4_core_y_bank(&settled), i);
    if ((xl & WORD_MASK) != (rxl & WORD_MASK) || (yl & WORD_MASK) != (ryl & WORD_MASK)) {
      fprintf(stderr, "VSS4 modulation case %u: X/Y %03x: %06x %06x != %06x %06x\n", index, i,
              xl & WORD_MASK, yl & WORD_MASK, rxl & WORD_MASK, ryl & WORD_MASK);
      return false;
    }
  }
  for (unsigned i = 0; i < ARENA_WORDS; ++i) {
    const uint32_t xa = (uint32_t)entry.x_delay[i];
    const uint32_t ya = (uint32_t)entry.y_delay[i];
    if ((xa & WORD_MASK) != ((uint32_t)settled.x_delay[i] & WORD_MASK) ||
        (ya & WORD_MASK) != ((uint32_t)settled.y_delay[i] & WORD_MASK)) {
      fprintf(stderr, "VSS4 modulation case %u: arena %03x differs\n", index, i);
      return false;
    }
  }
  return ok;
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s vss4-modulation.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return EXIT_FAILURE;
  }
  enum { CASES = 16 };
  bool ok = r4k_fixture_header(file, "R4KVM001");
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
    fprintf(stderr, "%s: VSS4 modulation fixture failed\n", argv[1]);
    return EXIT_FAILURE;
  }
  printf("VSS4 modulation: %u captured calls match\n", cases);
  return EXIT_SUCCESS;
}
