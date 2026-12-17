/* The H8 type 1 bell design at P:0x20348: each case seeds the rate, frequency,
 * gain and quality and compares the five coefficient words against the
 * recorded result.
 */
#include "r4k_ambiator_internal.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The first twelve cases are the six material bands at both kernel rates.
 * The remaining H8 0x20348 captures also cover the Nyquist folding branch. */
static const struct {
  uint32_t parameters[4];
  unsigned order;
  uint32_t expected[5];
} cases[] = {
    {{0x472c4400, 0x447a0000, 0xbdcccccd, 0x40000000},
     0,
     {0x3f7fb441, 0xbfe4ded5, 0x3f4eb628, 0xbfe4e1f7, 0x3f4e70ab}},
    {{0x472c4400, 0x435f0000, 0xc1580000, 0x404ccccd},
     0,
     {0x3f6e6559, 0xbfe9aa74, 0x3f652bf6, 0xbfea0f52, 0x3f545b0f}},
    {{0x472c4400, 0x435f0000, 0xc1580000, 0x404ccccd},
     0,
     {0x3f6e6559, 0xbfe9aa74, 0x3f652bf6, 0xbfea0f52, 0x3f545b0f}},
    {{0x472c4400, 0x442c4000, 0xc0c00000, 0x404ccccd},
     0,
     {0x3f6ad814, 0xbfd5b241, 0x3f429cc8, 0xbfd6d4f0, 0x3f2fba3b}},
    {{0x472c4400, 0x43e60000, 0xc1f00000, 0x40200000},
     0,
     {0x3f3ab566, 0xbfb834d1, 0x3f367f26, 0xbfbd01ef, 0x3ef59d8a}},
    {{0x472c4400, 0x43e60000, 0xbdcccccd, 0x404ccccd},
     0,
     {0x3f7fc091, 0xbfea9712, 0x3f566f96, 0xbfea9943, 0x3f56348a}},
    {{0x473b8000, 0x447a0000, 0xbdcccccd, 0x40000000},
     0,
     {0x3f7fba10, 0xbfe70b24, 0x3f525702, 0xbfe70dd0, 0x3f521668}},
    {{0x473b8000, 0x435f0000, 0xc1580000, 0x404ccccd},
     0,
     {0x3f6fbd25, 0xbfeb5edb, 0x3f6733ed, 0xbfebb49f, 0x3f579c9c}},
    {{0x473b8000, 0x435f0000, 0xc1580000, 0x404ccccd},
     0,
     {0x3f6fbd25, 0xbfeb5edb, 0x3f6733ed, 0xbfebb49f, 0x3f579c9c}},
    {{0x473b8000, 0x442c4000, 0xc0c00000, 0x404ccccd},
     0,
     {0x3f6c60d7, 0xbfd8c1cb, 0x3f46e6f5, 0xbfd9babe, 0x3f3539b3}},
    {{0x473b8000, 0x43e60000, 0xc1f00000, 0x40200000},
     0,
     {0x3f3f2101, 0xbfbccdbb, 0x3f3b29f5, 0xbfc0f6ec, 0x3f029d59}},
    {{0x473b8000, 0x43e60000, 0xbdcccccd, 0x404ccccd},
     0,
     {0x3f7fc57a, 0xbfec3b61, 0x3f598c96, 0xbfec3d3f, 0x3f5955ce}},
    {{0x473b8000, 0x46f4851c, 0xc10f0ea1, 0x3fe6f349},
     0,
     {0x3f2fdf33, 0x3f6a4b9e, 0x3e6ee255, 0x3f696528, 0xbd9c0e06}},
    {{0x46fa0000, 0x47144c03, 0xbf51aab9, 0x406182bb},
     0,
     {0x3f6f4bbc, 0xbf876f36, 0x3dfc957e, 0xbf90e374, 0x3e071b9e}},
    {{0x473b8000, 0x4701e6e1, 0xc1e4e7b7, 0x3f4c32e0},
     0,
     {0x3f475044, 0x3fb4f231, 0x3f233cc3, 0x3fb46170, 0x3ed75d0f}},
    {{0x46fa0000, 0x46d9805e, 0xc19b6575, 0x3f71c3cc},
     0,
     {0x3f693270, 0x3fce1ea0, 0x3f34ba7f, 0x3fcdb4c9, 0x3f1ec09e}},
    {{0x47bb8000, 0x46b148cd, 0xc06d7e00, 0x3f8a489f},
     0,
     {0x3f576a90, 0xbe0f5db7, 0x3eaeee15, 0xbe4609ce, 0x3e723280}},
    {{0x473b8000, 0x46018372, 0xc1a6f18b, 0x40040589},
     0,
     {0x3e8c83be, 0xbe5611a0, 0x3e2b3716, 0xbf1b61d8, 0xbe244bae}},
    {{0x47bb8000, 0x4687fd01, 0xc232cfa3, 0x403007c7},
     0,
     {0x3d3b3e10, 0xbd0fc487, 0x3d1ba3eb, 0xbf31cc88, 0xbe838340}},
    {{0x47bb8000, 0x468d8e56, 0xc1730060, 0x3f1681ac},
     0,
     {0x3f2cac0a, 0xbeec9dda, 0x3f0d6890, 0xbf090a16, 0x3e999f84}},
    {{0x472c4400, 0x4723f5a6, 0xc233d490, 0x3f0698ea},
     0,
     {0x3f676514, 0x3fda4790, 0x3f4df319, 0x3fd9c120, 0x3f36650f}},
    {{0x472c4400, 0x47211a93, 0xc19a9c4c, 0x3ff802ac},
     0,
     {0x3f2b2fcd, 0x3f83342d, 0x3eba5e3f, 0x3f821a61, 0x3d29283b}},
    {{0x47bb8000, 0x4642c56c, 0xbfef127a, 0x40275469},
     0,
     {0x3f63b13b, 0xbf42ea6c, 0x3e32eea9, 0xbf4fd593, 0x3deac06b}},
    {{0x47bb8000, 0x471551a1, 0xc10469e6, 0x3fb1cb32},
     0,
     {0x3f1c0f96, 0x3f0736a6, 0x3e216e82, 0x3ec6ef59, 0xbdbeae7c}},
    {{0x47bb8000, 0x460afd87, 0xc16007a6, 0x4006687b},
     0,
     {0x3f0c0cda, 0xbf42d009, 0x3eb99ab3, 0xbf6d77a5, 0x3d9c0e73}},
    {{0x473b8000, 0x471e9c0b, 0xc2124573, 0x4018610e},
     0,
     {0x3ea6c461, 0x3f0977a9, 0x3e5aa4b3, 0x3f05dbfb, 0xbee4b1ed}},
};

int main(void) {
  const size_t count = sizeof(cases) / sizeof(*cases);
  for (size_t i = 0; i < count; ++i) {
    float parameters[4];
    memcpy(parameters, cases[i].parameters, sizeof(parameters));
    float result[5];
    r4k_ambiator_design_b(parameters[0], parameters[1], parameters[2], parameters[3],
                          cases[i].order, result);
    for (size_t j = 0; j < sizeof(result) / sizeof(*result); ++j) {
      uint32_t actual;
      memcpy(&actual, result + j, sizeof(actual));
      if (actual != cases[i].expected[j]) {
        fprintf(stderr,
                "Ambiator bell case %zu coefficient %zu: got %08" PRIx32 ", expected %08" PRIx32
                "\n",
                i, j, actual, cases[i].expected[j]);
        return EXIT_FAILURE;
      }
    }
  }
  printf("%zu type 1 Ambiator designs match the H8 reference\n", count);
  return EXIT_SUCCESS;
}
