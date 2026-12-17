/* Tank sections against captured live state pairs from build/presets/dvr2-*.
 * Each fixture is a magic followed by four blocks of R4K_DVR2_WORDS u24 words:
 * entry X, entry Y, return X, return Y. */
#include "r4k_dvr2.h"
#include "r4k_dvr2_internal.h"
#include "r4k_preset_io.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

enum { R4K_DVR2_TANK_WORDS = 0x800, R4K_DVR2_TANK_MAGIC = 8 };

static int read_words(FILE *file, int32_t words[R4K_DVR2_TANK_WORDS]) {
  for (int i = 0; i < R4K_DVR2_TANK_WORDS; ++i) {
    uint32_t word;
    if (!r4k_preset_read_word(file, &word)) {
      return -1;
    }
    words[i] = (int32_t)word;
  }
  return 0;
}

#ifdef R4K_LIVE_REFERENCE
static bool verify_tank(const char *image, unsigned section, const int32_t *before,
                        const int32_t *after) {
  r4k_dsp *dsp = r4k_dsp_create(image);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0) {
    r4k_dsp_destroy(dsp);
    return false;
  }
  Dsp56300State state;
  r4k_dsp_get_state(dsp, &state);
  state.registers[DSP56300_REG_SR] = 0xc00000;
  for (unsigned i = DSP56300_REG_M0; i <= DSP56300_REG_M7; ++i) {
    state.registers[i] = 0xffffff;
  }
  uint32_t stop;
  if (section == 1) {
    state.pc = 0x30d;
    state.registers[DSP56300_REG_R2] = 0xfe;
    state.registers[DSP56300_REG_R5] = 0x652;
    state.registers[DSP56300_REG_R7] = 0x0a;
    state.registers[DSP56300_REG_N2] = 2;
    stop = 0x32c;
  } else if (section == 2) {
    /* Enter at DO to restore its loop context before the first interpolation. */
    state.pc = 0x2fa;
    state.registers[DSP56300_REG_R1] = 0x60c;
    state.registers[DSP56300_REG_R2] = 0xf4;
    state.registers[DSP56300_REG_R5] = 0x639;
    stop = 0x30d;
  } else {
    state.pc = 0x2f1;
    state.registers[DSP56300_REG_R6] = 0x43;
    stop = section >= 5 ? 0x36f : 0x353;
    if (section == 3 || section == 5) {
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, 0x34e, 0x208f00);
    }
  }
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (unsigned i = 0; i < R4K_DVR2_TANK_WORDS; ++i) {
      r4k_dsp_write(dsp, (Dsp56300MemSpace)bank, i,
                    (uint32_t)before[bank * R4K_DVR2_TANK_WORDS + i]);
    }
  }
  bool ok = r4k_dsp_fragment(dsp, &state, stop) == 0;
  for (unsigned bank = 0; ok && bank < 2; ++bank) {
    for (unsigned i = 0; ok && i < R4K_DVR2_TANK_WORDS; ++i) {
      const uint32_t got = r4k_dsp_read(dsp, (Dsp56300MemSpace)bank, i);
      ok = got == (uint32_t)after[bank * R4K_DVR2_TANK_WORDS + i];
      if (!ok) {
        fprintf(stderr, "%c:%03x firmware %06x != fixture %06x\n", bank ? 'Y' : 'X', i, got,
                (uint32_t)after[bank * R4K_DVR2_TANK_WORDS + i]);
      }
    }
  }
  r4k_dsp_destroy(dsp);
  return ok;
}
#else
typedef struct {
  const char *magic;
  const char *description;
  void (*run)(r4k_dvr2_state *state);
} tank_section;

static void run_ramp(r4k_dvr2_state *state) {
  /* Registers the interpolator leaves at P:0x030d in the captured call. */
  r4k_dvr2_tank_ramp(state, 0xfe, 0x652, 0x0a);
}

static void run_stage(r4k_dvr2_state *state) {
  /* Crystal Hall is a normal layout preset (word 16 = 0). */
  r4k_dvr2_tank_prologue(state, false);
}

static void run_seam(r4k_dvr2_state *state) {
  static r4k_dvr2_late_registers regs;
  memset(&regs, 0, sizeof regs);
  regs.m0 = regs.m1 = regs.m2 = regs.m3 = regs.m4 = regs.m5 = regs.m6 = regs.m7 = 0xffffff;
  r4k_dvr2_tank_prologue_regs(state, &regs, false);
  r4k_dvr2_tank_lattice(state, &regs);
}

static void run_seam_lo_res(r4k_dvr2_state *state) {
  static r4k_dvr2_late_registers regs;
  memset(&regs, 0, sizeof regs);
  regs.m0 = regs.m1 = regs.m2 = regs.m3 = regs.m4 = regs.m5 = regs.m6 = regs.m7 = 0xffffff;
  r4k_dvr2_tank_prologue_regs(state, &regs, true);
  r4k_dvr2_tank_lattice(state, &regs);
}

static void run_stage_lo_res(r4k_dvr2_state *state) {
  /* EMT 250 is a low resolution layout preset (word 16 = 1). */
  r4k_dvr2_tank_prologue(state, true);
}

static void run_interpolator(r4k_dvr2_state *state) {
  /* Registers the preamble leaves at P:0x02fc in the captured call. */
  r4k_dvr2_tank_interpolate(state, 0x60c, 0xf4, 0x639);
}

static const tank_section sections[] = {
    {"R4KDT001", "Tank ramp fixture: P:0x030d..P:0x032b matches", run_ramp},
    {"R4KDT002", "Tank interpolator fixture: P:0x02fc..P:0x030c matches", run_interpolator},
    {"R4KDT003", "Tank stage fixture: P:0x02f1..P:0x0353 matches", run_stage},
    {"R4KDT005", "Tank seam fixture: P:0x02f1..P:0x036f matches", run_seam},
    {"R4KDT006", "Tank seam fixture, low resolution layout: P:0x02f1..P:0x036f matches",
     run_seam_lo_res},
    {"R4KDT004", "Tank stage fixture, low resolution layout: P:0x02f1..P:0x0353 matches",
     run_stage_lo_res},
};
#endif

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_dvr2.be24.bin fixture\n", argv[0]);
    return 1;
  }
  const char *path = argv[2];
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture\n", argv[0]);
    return 1;
  }
  const char *path = argv[1];
#endif
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return 1;
  }
  char header[R4K_DVR2_TANK_MAGIC];
  if (fread(header, 1, sizeof(header), file) != sizeof(header)) {
    fclose(file);
    return 1;
  }
#ifdef R4K_LIVE_REFERENCE
  if (memcmp(header, "R4KDT00", 7) != 0 || header[7] < '1' || header[7] > '6') {
    fprintf(stderr, "%s: unknown tank fixture\n", path);
    fclose(file);
    return 1;
  }
#else
  const tank_section *section = NULL;
  for (size_t i = 0; i < sizeof(sections) / sizeof(*sections); ++i) {
    if (memcmp(header, sections[i].magic, sizeof(header)) == 0) {
      section = &sections[i];
    }
  }
  if (section == NULL) {
    fprintf(stderr, "%s: unknown tank fixture\n", path);
    fclose(file);
    return 1;
  }
#endif
  static int32_t before[2][R4K_DVR2_TANK_WORDS];
  static int32_t after[2][R4K_DVR2_TANK_WORDS];
  int ok = read_words(file, before[0]) == 0 && read_words(file, before[1]) == 0 &&
           read_words(file, after[0]) == 0 && read_words(file, after[1]) == 0;
  if (ok && (fgetc(file) != EOF || ferror(file))) {
    fprintf(stderr, "%s: invalid data after the tank blocks\n", path);
    ok = 0;
  }
  if (fclose(file) != 0) {
    ok = 0;
  }
  if (!ok) {
    return 1;
  }
#ifdef R4K_LIVE_REFERENCE
  if (!verify_tank(argv[1], (unsigned)(header[7] - '0'), before[0], after[0])) {
    fprintf(stderr, "%s: DVR2 tank firmware verification failed\n", path);
    return 1;
  }
  printf("%s: both firmware banks match\n", path);
#else
  static r4k_dvr2_state state;
  for (int space = 0; space < 2; ++space) {
    for (int i = 0; i < R4K_DVR2_TANK_WORDS; ++i) {
      if (r4k_dvr2_bank_mapped(&state, space, (uint32_t)i)) {
        r4k_dvr2_bank_write(&state, space, (uint32_t)i, before[space][i]);
      }
    }
  }
  /* Every word of every state group must have a map entry: a short range would
   * otherwise be skipped below and hide a regression. */
  enum { MAP_WORDS_X = 579, MAP_WORDS_Y = 633 };
  size_t mapped[2] = {0, 0};
  for (int space = 0; space < 2; ++space) {
    for (int i = 0; i < R4K_DVR2_TANK_WORDS; ++i) {
      mapped[space] += r4k_dvr2_bank_mapped(&state, space, (uint32_t)i) ? 1u : 0u;
    }
  }
  section->run(&state);
  int failures = 0;
  if (mapped[0] != MAP_WORDS_X || mapped[1] != MAP_WORDS_Y) {
    fprintf(stderr, "mapped %zu X and %zu Y words, expected %d and %d\n", mapped[0], mapped[1],
            MAP_WORDS_X, MAP_WORDS_Y);
    ++failures;
  }
  /* The fixture holds the firmware's whole low banks; only the words the port
   * models are compared. Everything else is memory no native section reads. */
  for (int space = 0; space < 2; ++space) {
    for (int i = 0; i < R4K_DVR2_TANK_WORDS; ++i) {
      if (!r4k_dvr2_bank_mapped(&state, space, (uint32_t)i)) {
        continue;
      }
      const uint32_t got = (uint32_t)r4k_dvr2_bank_read(&state, space, (uint32_t)i) & 0xffffffu;
      const uint32_t want = (uint32_t)after[space][i] & 0xffffffu;
      if (got != want) {
        if (failures < 8) {
          fprintf(stderr, "%c:%03x native %06x dsp %06x\n", space ? 'Y' : 'X', i, got, want);
        }
        ++failures;
      }
    }
  }
  if (failures != 0) {
    fprintf(stderr, "%d mismatched words\n", failures);
    return 1;
  }
  puts(section->description);
#endif
  return 0;
}
