/* The magic, word and end checks every stage fixture shares. */
#ifndef R4K_FIXTURE_STREAM_H
#define R4K_FIXTURE_STREAM_H

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "r4k_preset_io.h"

static inline bool r4k_fixture_header(FILE *file, const char magic[8]) {
#ifdef R4K_LIVE_REFERENCE
  return fwrite(magic, 1, 8, file) == 8;
#else
  char header[8];
  return fread(header, 1, sizeof(header), file) == sizeof(header) && memcmp(header, magic, 8) == 0;
#endif
}

static inline bool r4k_fixture_check_word(FILE *file, const char *stage, size_t index,
                                          uint32_t native, uint32_t expected) {
#ifdef R4K_LIVE_REFERENCE
  const uint8_t bytes[] = {(uint8_t)(expected >> 16), (uint8_t)(expected >> 8), (uint8_t)expected};
  if (fwrite(bytes, 1, sizeof(bytes), file) != sizeof(bytes)) {
    perror("write fixture");
    return false;
  }
#else
  if (!r4k_preset_read_word(file, &expected)) {
    fprintf(stderr, "%s word %zu: incomplete fixture\n", stage, index);
    return false;
  }
#endif
  if (native != expected) {
    fprintf(stderr, "%s word %zu: C %06" PRIx32 " != DSP %06" PRIx32 "\n", stage, index, native,
            expected);
    return false;
  }
  return true;
}

static inline bool r4k_fixture_end(FILE *file) {
#ifdef R4K_LIVE_REFERENCE
  return !ferror(file);
#else
  if (fgetc(file) != EOF || ferror(file)) {
    fputs("expected end of fixture\n", stderr);
    return false;
  }
  return true;
#endif
}

#endif /* R4K_FIXTURE_STREAM_H */
