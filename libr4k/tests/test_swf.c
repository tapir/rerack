#include "r4k_fixture_stream.h"
#include "r4k_preset_io.h"
#include "r4k_swf.h"

#include <inttypes.h>
#include <string.h>

static bool check_math(FILE *file) {
  const struct {
    const char *name;
    float (*convert)(float);
  } operations[] = {
      {"dB to gain", r4k_swf_db_to_gain},
      {"Q23", NULL},
      {"exp", r4k_swf_exp},
      {"log", r4k_swf_log},
      {"log10", r4k_swf_log10},
      {"dB power", r4k_swf_pow_db},
  };
  for (size_t mode = 0; mode < sizeof(operations) / sizeof(*operations); ++mode) {
    for (unsigned sample = 0; sample < 64; ++sample) {
      uint32_t bits, expected, actual;
      if (!r4k_preset_read_be32(file, &bits) || !r4k_preset_read_be32(file, &expected)) {
        fputs("truncated H8 math fixture\n", stderr);
        return false;
      }
      float argument;
      memcpy(&argument, &bits, sizeof(argument));
      if (operations[mode].convert != NULL) {
        const float result = operations[mode].convert(argument);
        memcpy(&actual, &result, sizeof(actual));
      } else {
        actual = (uint32_t)r4k_swf_q23(argument);
      }
      if (actual != expected) {
        fprintf(stderr, "H8 %s(%08" PRIx32 "): C %08" PRIx32 " != H8 %08" PRIx32 "\n",
                operations[mode].name, bits, actual, expected);
        return false;
      }
    }
  }
  return r4k_fixture_end(file);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: %s host-math.be32\n", argv[0]);
    return 1;
  }
  FILE *file = fopen(argv[1], "rb");
  if (file == NULL) {
    perror(argv[1]);
    return 1;
  }
  const bool ok = r4k_fixture_header(file, "R4KHM003") && check_math(file);
  if (fclose(file) != 0 || !ok) {
    return 1;
  }
  puts("H8 math fixture: 384 gain, Q23 and exp/log cases match");
  return 0;
}
