#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss4_internal.h"

#include <stdlib.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

static const char fixture_magic[] = "R4KV4001";

enum { BLOCKS = 16 };

struct r4k_dsp;

/* One state of the fixture's own: no config, no boot words, just the seeded
 * memory the capture holds. */
static r4k_vss4_state *state_new(void) {
  r4k_vss4_state *state = calloc(1, sizeof(*state));
  return state;
}

static uint32_t next_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

static int32_t x_word(r4k_vss4_core_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_x_bank(state), address);
}

static int32_t y_word(r4k_vss4_core_state *state, unsigned address) {
  return r4k_vss4_load(r4k_vss4_core_y_bank(state), address);
}

static bool seed_word(FILE *file, int32_t *slot, uint32_t dsp_value) {
#ifdef R4K_LIVE_REFERENCE
  *slot = r4k_s24(dsp_value);
  return r4k_fixture_check_word(file, "VSS4 seed", 0, (uint32_t)*slot & 0xffffffu, dsp_value);
#else
  (void)dsp_value;
  uint32_t word;
  if (!r4k_preset_read_word(file, &word)) {
    fputs("VSS4 fixture: incomplete seed\n", stderr);
    return false;
  }
  *slot = r4k_s24(word);
  return true;
#endif
}

static bool check_seed(FILE *file, r4k_vss4_state *native, struct r4k_dsp *dsp) {
  (void)dsp;
  for (unsigned address = 0; address < R4K_VSS4_X_WORDS; ++address) {
    uint32_t expected = 0;
#ifdef R4K_LIVE_REFERENCE
    expected = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, address);
#endif
    int32_t value = 0;
    if (!seed_word(file, &value, expected)) {
      return false;
    }
    r4k_vss4_store(r4k_vss4_core_x_bank(&native->core), address, value);
  }
  for (unsigned address = 0; address < R4K_VSS4_Y_WORDS; ++address) {
    uint32_t expected = 0;
#ifdef R4K_LIVE_REFERENCE
    expected = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, address);
#endif
    int32_t value = 0;
    if (!seed_word(file, &value, expected)) {
      return false;
    }
    r4k_vss4_store(r4k_vss4_core_y_bank(&native->core), address, value);
  }
  return true;
}

/* The words r4k_vss4_wet_init claims are the image's own, checked against the
 * booted firmware through the fixture's seed. */
static const struct {
  unsigned address;
  int32_t value;
} x_init[] = {
    {0x02, 0x740},      {0x03, 0x700}, {0x14, 0x180000}, {0x15, -1},    {0x16, 0x5101},
    {0x18, 0x740},      {0x19, 0x700}, {0x1a, 0x161},    {0x1b, 0x2c0}, {0x15d, 0xbac7},
    {0x15e, -0x540000}, {0x15f, 0},    {0x160, 0x1234},
};

static const struct {
  unsigned address;
  int32_t value;
} y_init[] = {
    {0x05, -0x894},
    {0x2f4, 0x0b2d9d},
    {0x2f5, 0x361963},
};

static bool check_init(const char *what, r4k_vss4_state *native) {
  for (size_t i = 0; i < sizeof(x_init) / sizeof(*x_init); ++i) {
    if (x_word(&native->core, x_init[i].address) != x_init[i].value) {
      fprintf(stderr, "VSS4 %s X[%03x]: C %06x != DSP %06x\n", what, x_init[i].address,
              (unsigned)x_word(&native->core, x_init[i].address) & 0xffffffu,
              (unsigned)x_init[i].value & 0xffffffu);
      return false;
    }
  }
  for (size_t i = 0; i < sizeof(y_init) / sizeof(*y_init); ++i) {
    if (y_word(&native->core, y_init[i].address) != y_init[i].value) {
      fprintf(stderr, "VSS4 %s Y[%03x]: C %06x != DSP %06x\n", what, y_init[i].address,
              (unsigned)y_word(&native->core, y_init[i].address) & 0xffffffu,
              (unsigned)y_init[i].value & 0xffffffu);
      return false;
    }
  }
  return true;
}

/* Where the shipped image and this C differ, if they ever do: the aperture
 * streams, the two working pairs and the eight coefficient groups around them.
 * X:0x13/0x14/0x17 and the Y:0x180000 arena belong to the host-patched tank,
 * which has no hook here. */
static const unsigned x_check[] = {
    0x02,  0x03,  0x1b,  0x15d, 0x15e, 0x15f, 0x160, 0x161, 0x162, 0x163,
    0x164, 0x165, 0x166, 0x167, 0x168, 0x169, 0x16a, 0x16b, 0x16c, 0x16d,
    0x16e, 0x16f, 0x170, 0x700, 0x701, 0x708, 0x710, 0x718, 0x720, 0x728,
    0x730, 0x738, 0x740, 0x741, 0x748, 0x770, 0x778, 0x779, 0x781, 0x782,
};

static const unsigned y_check[] = {
    0x0a,  0x0c,  0x2c0, 0x2c1, 0x2c2, 0x2c3, 0x2c4, 0x2c5, 0x2c8, 0x2c9, 0x2ca,
    0x2cb, 0x2cc, 0x2d0, 0x2d8, 0x2e0, 0x2e1, 0x2e2, 0x2e3, 0x2e4, 0x2e5, 0x2ec,
    0x2ed, 0x2f4, 0x2f5, 0x2f6, 0x2f7, 0x2f8, 0x2f9, 0x300, 0x308, 0x781, 0x782,
};

static unsigned x_slot(r4k_vss4_image image, unsigned address) {
  if (image == R4K_VSS4_SINGLE) {
    return address;
  }
  const bool dual = image == R4K_VSS4_DOUBLE;
  if (address == 0x1b) {
    return dual ? 0x22 : 0x1e;
  }
  if (address >= 0x15d && address <= 0x170) {
    return address - 0x15d + (dual ? 0x490 : 0x690);
  }
  return address;
}

static unsigned y_slot(r4k_vss4_image image, unsigned address) {
  if (image == R4K_VSS4_TS) {
    if (address < 0x2c0) {
      return address - 2;
    }
  }
  if (address >= 0x2c0 && address <= 0x308) {
    return address - 0x2c0 +
           (image == R4K_VSS4_DOUBLE ? 0x480
            : image == R4K_VSS4_TS   ? 0x580
                                     : 0x2c0);
  }
  return address;
}

static bool check_blocks(FILE *file, r4k_vss4_state *native, r4k_vss4_image image,
                         struct r4k_dsp *dsp) {
  (void)dsp;
  uint32_t seed = 0xb8f31a4d;
  for (unsigned block = 0; block < BLOCKS; ++block) {
    int32_t input[R4K_VSS4_FRAMES * 2];
    for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      switch (block % 4) {
      case 0:
        input[2 * frame] = frame == 0 ? 0x400000 : 0;
        input[2 * frame + 1] = frame == 1 ? -0x400000 : 0;
        break;
      case 1:
        input[2 * frame] = 0x7fffff;
        input[2 * frame + 1] = -0x800000;
        break;
      case 2:
        input[2 * frame] = (int32_t)next_word(&seed) - 0x800000;
        input[2 * frame + 1] = (int32_t)next_word(&seed) - 0x800000;
        break;
      default:
        input[2 * frame] = 0;
        input[2 * frame + 1] = 0;
        break;
      }
    }
    int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES] = {0};
    // cppcheck-suppress constVariable -- memcpy fills it in the live reference build
    uint32_t expected[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES] = {0};
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_input dsp_input = {0};
    r4k_dsp_output dsp_output = {0};
    for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
      dsp_input.samples[0][frame] = (uint32_t)input[2 * frame] & 0xffffffu;
      dsp_input.samples[1][frame] = (uint32_t)input[2 * frame + 1] & 0xffffffu;
    }
    if (r4k_dsp_block(dsp, &dsp_input, &dsp_output) != 0) {
      fprintf(stderr, "firmware did not finish VSS4 block %u\n", block);
      return false;
    }
    memcpy(expected, dsp_output.samples, sizeof(expected));
#endif
    r4k_vss4_accumulator accumulator = {0, 0};
    /* The tank is the host-patched part; this fixture checks the interrupt
     * around it, so the accumulator pair is all the tank leaves. */
    r4k_vss4_wet_process(&native->core, image, NULL, NULL, input, output, &accumulator);
    for (size_t i = 0; i < R4K_VSS4_STREAMS * R4K_VSS4_FRAMES; ++i) {
      if (!r4k_fixture_check_word(file, "VSS4 aperture", block * 32 + i,
                                  (uint32_t)output[i] & 0xffffffu, expected[i])) {
        return false;
      }
    }
    for (size_t i = 0; i < sizeof(x_check) / sizeof(*x_check); ++i) {
      const unsigned address = x_slot(image, x_check[i]);
      uint32_t expected_word = 0;
#ifdef R4K_LIVE_REFERENCE
      expected_word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, address);
#endif
      if (!r4k_fixture_check_word(
              file, "VSS4 X state", block * sizeof(x_check) / sizeof(*x_check) + i,
              (uint32_t)x_word(&native->core, address) & 0xffffffu, expected_word)) {
        return false;
      }
    }
    for (size_t i = 0; i < sizeof(y_check) / sizeof(*y_check); ++i) {
      const unsigned address = y_slot(image, y_check[i]);
      uint32_t expected_word = 0;
#ifdef R4K_LIVE_REFERENCE
      expected_word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, address);
#endif
      if (!r4k_fixture_check_word(
              file, "VSS4 Y state", block * sizeof(y_check) / sizeof(*y_check) + i,
              (uint32_t)y_word(&native->core, address) & 0xffffffu, expected_word)) {
        return false;
      }
    }
  }
  return true;
}

#ifdef R4K_LIVE_REFERENCE
static void seed_variant(r4k_dsp *dsp, r4k_vss4_image image) {
  const uint32_t routine = image == R4K_VSS4_DOUBLE ? 0x269 : 0x200;
  /* Replace only the tank call with a repeated copy of its incoming A/B pair. */
  const uint32_t stub[] = {0x618300, 0x060880, routine + 5, 0x565900, 0x575900, 0x040161, 0x00000c};
  for (size_t i = 0; i < sizeof(stub) / sizeof(*stub); ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, routine + (uint32_t)i, stub[i]);
  }
  const uint32_t bank = y_slot(image, 0x2c0);
  const uint32_t gains[] = {0xc00000, 0xd00000, 0xf00000, 0xc80000, 0xf00000, 0xc00000, 0,
                            0,        0xf00000, 0xf80000, 0x200000, 0x200000, 0xf00000};
  for (size_t i = 0; i < sizeof(gains) / sizeof(*gains); ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, bank + (uint32_t)i, gains[i]);
    const uint32_t target = gains[i] + (i % 2 == 0 ? 0x26000u : 7u);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, bank + 0x10 + (uint32_t)i, target);
  }
}
#endif

static bool check(const char *fixture, const char *image, r4k_vss4_image variant) {
  struct r4k_dsp *dsp = NULL;
#ifdef R4K_LIVE_REFERENCE
  dsp = r4k_dsp_create(image);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0) {
    r4k_dsp_destroy(dsp);
    fputs("could not start VSS4 firmware\n", stderr);
    return false;
  }
  if (variant != R4K_VSS4_SINGLE) {
    seed_variant(dsp, variant);
  }
  FILE *file = fopen(fixture, "wb");
#else
  (void)image;
  FILE *file = fopen(fixture, "rb");
#endif
  r4k_vss4_state *native = state_new();
  bool ok = file != NULL && native != NULL && r4k_fixture_header(file, fixture_magic);
  if (!ok) {
    fprintf(stderr, "%s: invalid VSS4 fixture header\n", fixture);
  } else {
    r4k_vss4_wet_init(&native->core, variant);
    /* The seed replaces every low word, so the C's own boot values are checked
     * before it lands and the capture's after it. */
    ok = (variant != R4K_VSS4_SINGLE || check_init("boot", native)) &&
         check_seed(file, native, dsp) &&
         (variant != R4K_VSS4_SINGLE || check_init("seed", native)) &&
         check_blocks(file, native, variant, dsp) && r4k_fixture_end(file);
  }
  if (file != NULL && fclose(file) != 0) {
    ok = false;
  }
  free(native);
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  return ok;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  const int count = 3;
  const char *const prefix = "image ";
  const char *input = argc >= count ? argv[1] : NULL;
#else
  const int count = 2;
  const char *const prefix = "";
  const char *input = NULL;
#endif
  r4k_vss4_image variant = R4K_VSS4_SINGLE;
  if (argc == count + 1 && strcmp(argv[count], "96") == 0) {
    variant = R4K_VSS4_DOUBLE;
  } else if (argc == count + 1 && strcmp(argv[count], "ts") == 0) {
    variant = R4K_VSS4_TS;
  } else if (argc != count) {
    fprintf(stderr, "usage: %s %sfixture [96|ts]\n", argv[0], prefix);
    return EXIT_FAILURE;
  }
  if (!check(argv[count - 1], input, variant)) {
    return EXIT_FAILURE;
  }
  puts("VSS4 fixture: the interrupt outside the tank is bit-exact");
  return EXIT_SUCCESS;
}
