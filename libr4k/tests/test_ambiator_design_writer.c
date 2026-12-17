/* The Ambiator line writer: the fixture holds a location, line, Shade,
 * Diffusion, gain and staged coefficients per case, and the check compares the
 * eighteen words r4k_ambiator_line_coefficients folds from them.
 */
#include "r4k_ambiator_internal.h"
#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"

#include <string.h>

static bool read_floats(FILE *file, float *values, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    uint32_t bits;
    if (!r4k_preset_read_be32(file, &bits)) {
      return false;
    }
    memcpy(values + i, &bits, sizeof(bits));
  }
  return true;
}

static bool check(FILE *file) {
  enum { WORDS = 18, CASES = 64 };
  if (!r4k_fixture_header(file, "R4KAC001")) {
    return false;
  }
  for (size_t i = 0; i < CASES; ++i) {
    uint8_t params[4];
    float gain[3], staged[15];
    int32_t words[WORDS];
    const bool ok = fread(params, 1, sizeof(params), file) == sizeof(params) &&
                    read_floats(file, gain, 3) && read_floats(file, staged, 15);
    if (!ok || !r4k_ambiator_line_coefficients(params[0], params[1], params[2] - 30, params[3] != 0,
                                               gain, staged, words)) {
      fprintf(stderr, "invalid Ambiator design fixture case %zu\n", i);
      return false;
    }
    for (size_t word = 0; word < WORDS; ++word) {
      if (!r4k_fixture_check_word(file, "Ambiator line design", i * WORDS + word,
                                  (uint32_t)words[word] & 0xffffffu, 0)) {
        return false;
      }
    }
  }
  return r4k_fixture_end(file);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s ambiator-design.u24be\n", argv[0]);
    return 1;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return 1;
  }
  const bool ok = check(file);
  if (fclose(file) != 0 || !ok) {
    return 1;
  }
  puts("Ambiator line design: 64 H8 coefficient and diffusion cases match");
  return 0;
}
