#include "r4k_dsp_math.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_vss3_internal.h"

#include <stdlib.h>

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

struct r4k_dsp;

static uint32_t next_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return *state >> 8;
}

#ifdef R4K_LIVE_REFERENCE
static bool seed_fir(struct r4k_dsp *dsp, const char *path) {
  FILE *file = fopen(path, "rb");
  if (file == NULL) {
    perror(path);
    return false;
  }
  enum { BANK_WORDS = 0x800, DECIMATOR = 0x277, INTERPOLATOR = 0x2c8, MAX_TAPS = 0x100 };
  char magic[8];
  uint32_t taps[MAX_TAPS], count, phases;
  bool ok = fread(magic, 1, sizeof magic, file) == sizeof magic &&
            memcmp(magic, "R4KXY001", sizeof magic) == 0 && fseek(file, 0, SEEK_END) == 0 &&
            ftell(file) == 8 + 6 * BANK_WORDS &&
            fseek(file, 8 + 3 * (BANK_WORDS + DECIMATOR), SEEK_SET) == 0 &&
            r4k_preset_read_word(file, &count) && count >= 2 && count <= MAX_TAPS && count % 2 == 0;
  for (uint32_t i = 0; ok && i < count; ++i) {
    ok = r4k_preset_read_word(file, &taps[i]);
  }
  ok = ok && fseek(file, 8 + 3 * INTERPOLATOR, SEEK_SET) == 0 &&
       r4k_preset_read_word(file, &phases) && phases == count / 2;
  for (uint32_t i = 0; ok && i < count; ++i) {
    uint32_t word;
    ok = r4k_preset_read_word(file, &word) && word == taps[i];
  }
  if (fclose(file) != 0 || !ok) {
    fprintf(stderr, "%s: invalid VSS3 firmware FIR snapshot\n", path);
    return false;
  }
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x16, 1);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_P, 0x2e5, 0);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, DECIMATOR, count);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, INTERPOLATOR, phases);
  for (uint32_t i = 0; i < count; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, DECIMATOR + 1 + i, taps[i]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, INTERPOLATOR + 1 + i, taps[i]);
  }
  return true;
}
#endif

static bool seed_state(FILE *file, r4k_vss3_state *native, struct r4k_dsp *dsp) {
#ifdef R4K_LIVE_REFERENCE
  if (dsp == NULL) {
    return false;
  }
  uint32_t seed = 999;
  for (uint32_t i = 0x480; i < 0x4d0; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, i, next_word(&seed) >> 4);
  }
  for (uint32_t i = 0x380; i <= 0x463; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, i, next_word(&seed) >> 8);
  }
  for (uint32_t i = 0x390; i < 0x396; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, i, next_word(&seed) >> 4);
  }
  for (uint32_t i = 0x480; i < 0x490; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, i, next_word(&seed) >> 2);
  }
#else
  (void)dsp;
#endif
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < R4K_VSS3_WORDS; ++i) {
      uint32_t word;
#ifdef R4K_LIVE_REFERENCE
      word =
          r4k_dsp_read(dsp, bank == 0 ? DSP56300_MEM_SPACE_X : DSP56300_MEM_SPACE_Y, (uint32_t)i);
      if (!r4k_preset_write_word(file, word)) {
        return false;
      }
#else
      if (!r4k_preset_read_word(file, &word)) {
        return false;
      }
#endif
      *r4k_vss3_low_mut(native, bank != 0, (unsigned)i) = r4k_s24(word);
    }
  }
  native->cleared = (*r4k_vss3_low(native, false, 0x16) & 1) != 0;
  return true;
}

static bool check_state(FILE *file, const r4k_vss3_state *native, struct r4k_dsp *dsp,
                        unsigned block) {
  (void)dsp;
  for (unsigned bank = 0; bank < 2; ++bank) {
    for (size_t i = 0; i < R4K_VSS3_WORDS; ++i) {
      if (bank == 0 ? i == 0x1c
                    : (i != 5 && (i < 0x380 || (i > 0x463 && i < 0x470) || i > 0x4d0))) {
        continue;
      }
      uint32_t expected = 0;
#ifdef R4K_LIVE_REFERENCE
      expected =
          r4k_dsp_read(dsp, bank == 0 ? DSP56300_MEM_SPACE_X : DSP56300_MEM_SPACE_Y, (uint32_t)i);
#endif
      if (!r4k_fixture_check_word(
              file, bank == 0 ? "VSS3 X state" : "VSS3 Y state", block * R4K_VSS3_WORDS + i,
              (uint32_t)*r4k_vss3_low(native, bank != 0, (unsigned)i) & 0xffffffu, expected)) {
        return false;
      }
    }
  }
  return true;
}

static bool check_blocks(FILE *file, r4k_vss3_state *native, struct r4k_dsp *dsp) {
  uint32_t seed = 0x12345678;
  for (unsigned block = 0; block < 24; ++block) {
    int32_t frames[R4K_CHUNK_FRAMES * 2];
    int32_t output[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES];
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_input input = {0};
    r4k_dsp_output expected = {0};
#endif
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      for (unsigned ch = 0; ch < 2; ++ch) {
        const uint32_t word = next_word(&seed);
        frames[frame * 2 + ch] = r4k_s24(word);
#ifdef R4K_LIVE_REFERENCE
        input.samples[ch][frame] = word;
#endif
      }
    }
#ifdef R4K_LIVE_REFERENCE
    if (r4k_dsp_block(dsp, &input, &expected) != 0) {
      return false;
    }
#endif
    r4k_vss3_aperture_read(native, output);
    r4k_vss3_audio_block(native, NULL, false, frames);
    for (unsigned ch = 0; ch < R4K_VSS3_STREAMS; ++ch) {
      for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
        const size_t i = ch * R4K_CHUNK_FRAMES + frame;
        uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
        word = expected.samples[ch][frame];
#endif
        if (!r4k_fixture_check_word(file, "VSS3 aperture", block * 32 + i,
                                    (uint32_t)output[i] & 0xffffffu, word)) {
          return false;
        }
      }
    }
    if (!check_state(file, native, dsp, block)) {
      return false;
    }
  }
  return true;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3 && argc != 4) {
    fprintf(stderr, "usage: %s dsp_vss3.be24.bin fixture.u24be [fir-snapshot.u24be]\n", argv[0]);
    return EXIT_FAILURE;
  }
  r4k_dsp *dsp = r4k_dsp_create(argv[1]);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0 ||
      (argc == 4 && !seed_fir(dsp, argv[3]))) {
    r4k_dsp_destroy(dsp);
    return EXIT_FAILURE;
  }
  FILE *file = fopen(argv[2], "wb");
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture.u24be\n", argv[0]);
    return EXIT_FAILURE;
  }
  struct r4k_dsp *dsp = NULL;
  FILE *file = fopen(argv[1], "rb");
#endif
  static r4k_vss3_state native;
  const bool ok = file != NULL && r4k_fixture_header(file, "R4KVS301") &&
                  seed_state(file, &native, dsp) && check_blocks(file, &native, dsp) &&
                  r4k_fixture_end(file);
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  if (file == NULL || fclose(file) != 0 || !ok) {
    fputs("VSS3 shared interrupt fixture failed\n", stderr);
    return EXIT_FAILURE;
  }
  puts("VSS3 fixture: all four aperture streams match the DSP outside the tank");
  return EXIT_SUCCESS;
}
