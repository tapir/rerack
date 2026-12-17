/* P:0x5B9..0x6A8 (44.1/48 kHz) and P:0x68B..0x71A (88.2/96 kHz) against
 * captured live state pairs. First argument is `single` or `double`, the rest
 * are prefixes as R4K_BREAK_PREFIX writes them. */
#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4_internal.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum {
  LOW_WORDS = R4K_VSS4_X_WORDS,
  ARENA_WORDS = R4K_VSS4_ARENA_WORDS,
  REGISTERS = 64,
  A0 = 8,
  A2 = 10,
  A1 = 12,
  X0 = 4,
  R0 = 16,
  N0 = 24,
};

static bool read_snapshot(const char *prefix, const char *phase, r4k_vss4_core_state *state) {
  char path[512];
  snprintf(path, sizeof(path), "%s-%s.u24be", prefix, phase);
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  bool ok = r4k_fixture_header(file, "R4KXY002");
  for (unsigned bank = 0; ok && bank < 2; ++bank) {
    const r4k_vss4_bank space =
        bank == 0 ? r4k_vss4_core_x_bank(state) : r4k_vss4_core_y_bank(state);
    for (unsigned i = 0; ok && i < LOW_WORDS; ++i) {
      uint32_t word = 0;
      ok = r4k_preset_read_word(file, &word);
      r4k_vss4_store(space, i, r4k_s24(word));
    }
  }
  for (unsigned bank = 0; ok && bank < 2; ++bank) {
    int32_t *arena = bank == 0 ? state->x_delay : state->y_delay;
    for (unsigned i = 0; ok && i < ARENA_WORDS; ++i) {
      uint32_t word = 0;
      ok = r4k_preset_read_word(file, &word);
      arena[i] = r4k_s24(word);
    }
  }
  return fclose(file) == 0 && ok;
}

static bool read_registers(const char *prefix, const char *phase, uint32_t regs[REGISTERS]) {
  char path[512];
  snprintf(path, sizeof(path), "%s-%s.u24be.regs", prefix, phase);
  FILE *file = fopen(path, "r");
  if (file == NULL) {
    perror(path);
    return false;
  }
  bool ok = true;
  char line[128];
  while (ok && fgets(line, sizeof(line), file) != NULL) {
    unsigned index, value;
    if (sscanf(line, "%u %x", &index, &value) == 2) {
      if (index < REGISTERS) {
        regs[index] = value;
      } else {
        ok = false;
      }
    }
  }
  return fclose(file) == 0 && ok;
}

/* A2:A1:A0 as a 56-bit two's complement value. */
static int64_t accumulator(const uint32_t *regs, unsigned channel) {
  const uint64_t pattern = (uint64_t)(regs[A2 + channel] & 0xffu) << 48 |
                           (uint64_t)(regs[A1 + channel] & 0xffffffu) << 24 |
                           (uint64_t)(regs[A0 + channel] & 0xffffffu);
  return pattern >= (UINT64_C(1) << 55) ? (int64_t)(pattern - (UINT64_C(1) << 56))
                                        : (int64_t)pattern;
}

static int64_t masked56(int64_t value) {
  return (int64_t)((uint64_t)value & UINT64_C(0xffffffffffffff));
}

static bool same_word(int32_t word, uint32_t expected) {
  return ((uint32_t)word & 0xffffffu) == (expected & 0xffffffu);
}

static bool check_case(const char *prefix, r4k_vss4_image image) {
  static r4k_vss4_core_state entry, settled;
  uint32_t start[REGISTERS] = {0};
  uint32_t expected[REGISTERS] = {0};
  memset(&entry, 0, sizeof entry);
  memset(&settled, 0, sizeof settled);
  if (!read_snapshot(prefix, "entry", &entry) || !read_registers(prefix, "entry", start) ||
      !read_snapshot(prefix, "return", &settled) || !read_registers(prefix, "return", expected)) {
    return false;
  }
  r4k_vss4_tank_registers regs = {
      .a = accumulator(start, 0),
      .b = accumulator(start, 1),
      .x0 = r4k_s24(start[X0]),
      .x1 = r4k_s24(start[X0 + 1]),
      .y0 = r4k_s24(start[X0 + 2]),
      .y1 = r4k_s24(start[X0 + 3]),
      .r0 = start[R0],
      .r1 = start[R0 + 1],
      .r2 = start[R0 + 2],
      .r3 = start[R0 + 3],
      .r4 = start[R0 + 4],
      .r5 = start[R0 + 5],
      .r6 = start[R0 + 6],
      .r7 = start[R0 + 7],
      .n0 = r4k_s24(start[N0]),
      .n1 = r4k_s24(start[N0 + 1]),
      .n2 = r4k_s24(start[N0 + 2]),
      .n3 = r4k_s24(start[N0 + 3]),
      .n4 = r4k_s24(start[N0 + 4]),
      .n5 = r4k_s24(start[N0 + 5]),
      .n6 = r4k_s24(start[N0 + 6]),
      .n7 = r4k_s24(start[N0 + 7]),
  };
  r4k_vss4_reflection_input(&entry, image, &regs);

  unsigned failures = 0;
  if (masked56(regs.a) != masked56(accumulator(expected, 0)) ||
      masked56(regs.b) != masked56(accumulator(expected, 1))) {
    fprintf(stderr, "A/B native %014llx/%014llx dsp %014llx/%014llx\n",
            (unsigned long long)masked56(regs.a), (unsigned long long)masked56(regs.b),
            (unsigned long long)masked56(accumulator(expected, 0)),
            (unsigned long long)masked56(accumulator(expected, 1)));
    ++failures;
  }
  const int32_t samples[] = {regs.x0, regs.x1, regs.y0, regs.y1};
  for (unsigned i = 0; i < 4; ++i) {
    if (!same_word(samples[i], expected[X0 + i])) {
      fprintf(stderr, "X%u/Y register %u native %06x dsp %06x\n", i % 2, i,
              (uint32_t)samples[i] & 0xffffffu, expected[X0 + i] & 0xffffffu);
      ++failures;
    }
  }
  const uint32_t addresses[] = {regs.r0, regs.r1, regs.r2, regs.r3,
                                regs.r4, regs.r5, regs.r6, regs.r7};
  for (unsigned i = 0; i < 8; ++i) {
    if (addresses[i] != (expected[R0 + i] & 0xffffffu)) {
      fprintf(stderr, "R%u native %06x dsp %06x\n", i, addresses[i], expected[R0 + i] & 0xffffffu);
      ++failures;
    }
  }
  const int32_t offsets[] = {regs.n0, regs.n1, regs.n2, regs.n3,
                             regs.n4, regs.n5, regs.n6, regs.n7};
  for (unsigned i = 0; i < 8; ++i) {
    if (!same_word(offsets[i], expected[N0 + i])) {
      fprintf(stderr, "N%u native %06x dsp %06x\n", i, (uint32_t)offsets[i] & 0xffffffu,
              expected[N0 + i] & 0xffffffu);
      ++failures;
    }
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    const r4k_vss4_bank space =
        bank == 0 ? r4k_vss4_core_x_bank(&entry) : r4k_vss4_core_y_bank(&entry);
    const r4k_vss4_bank want =
        bank == 0 ? r4k_vss4_core_x_bank(&settled) : r4k_vss4_core_y_bank(&settled);
    for (unsigned i = 0; i < LOW_WORDS; ++i) {
      if (r4k_vss4_load(space, i) != r4k_vss4_load(want, i)) {
        if (failures < 8) {
          fprintf(stderr, "%s:%06x native %06x dsp %06x\n", bank == 0 ? "X" : "Y", i,
                  (uint32_t)r4k_vss4_load(space, i) & 0xffffffu,
                  (uint32_t)r4k_vss4_load(want, i) & 0xffffffu);
        }
        ++failures;
      }
    }
    for (unsigned i = 0; i < ARENA_WORDS; ++i) {
      const int32_t got = bank == 0 ? entry.x_delay[i] : entry.y_delay[i];
      const int32_t expect = bank == 0 ? settled.x_delay[i] : settled.y_delay[i];
      if (got != expect) {
        if (failures < 8) {
          fprintf(stderr, "%s:%06x native %06x dsp %06x\n", bank == 0 ? "Xa" : "Ya",
                  (unsigned)(R4K_VSS4_ARENA_BASE + i), (uint32_t)got & 0xffffffu,
                  (uint32_t)expect & 0xffffffu);
        }
        ++failures;
      }
    }
  }
  if (failures != 0) {
    fprintf(stderr, "%s: %u words differ\n", prefix, failures);
    return false;
  }
  printf("%s: reflection input matches\n", prefix);
  return true;
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s single|double <prefix>...\n", argv[0]);
    return 1;
  }
  r4k_vss4_image image;
  if (strcmp(argv[1], "single") == 0) {
    image = R4K_VSS4_SINGLE;
  } else if (strcmp(argv[1], "double") == 0) {
    image = R4K_VSS4_DOUBLE;
  } else {
    fprintf(stderr, "%s: image must be single or double\n", argv[1]);
    return 1;
  }
  bool ok = true;
  for (int i = 2; i < argc; ++i) {
    ok = check_case(argv[i], image) && ok;
  }
  return ok ? 0 : 1;
}
