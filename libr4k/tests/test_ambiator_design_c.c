/* Fixture check for the Ambiator type 4 cascade design (ROM 0x2125a).
 *
 * Every expected word below was recorded from the H8 firmware in the GNU
 * h8300 simulator: rate, frequency, gain and order are seeded into
 * 0x21bd2c/34/3e/3c, the routine is called at 0x2125a and the five results are
 * read back from 0x21bd42/46/4a/4e/52. material_N rows use band B quality from
 * ROM 0xd7560 + 0x22*N + 0x12, band C frequency + 0x16, gain + 0x1a and the
 * order float + 0x1e mapped as the staging code does, 3 to 0, 6 to 1, else 2.
 */
#include "r4k_ambiator_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  const char *name;
  float rate;
  float freq;
  float gain;
  float quality;
  unsigned order;
  uint32_t expected[5];
} design_case;

static const design_case cases[] = {
    {"material_0_44100",
     44100.0f,
     800.0f,
     -30.0f,
     2.0f,
     2,
     {0x3d1edce9, 0xbd72a4d8, 0x3cb9a895, 0xbff41cf0, 0x3f68caa6}},
    {"material_0_48000",
     48000.0f,
     800.0f,
     -30.0f,
     2.0f,
     2,
     {0x3d1c699d, 0xbd7445e2, 0x3cbf0c84, 0xbff50f7f, 0x3f6a999d}},
    {"material_1_44100",
     44100.0f,
     800.0f,
     -30.0f,
     3.2f,
     1,
     {0x3d295d4a, 0xbd6e2b77, 0x3c9b5fa5, 0xbfef9c9f, 0x3f5fc758}},
    {"material_1_48000",
     48000.0f,
     800.0f,
     -30.0f,
     3.2f,
     1,
     {0x3d2626c0, 0xbd701d21, 0x3ca2fded, 0xbff0e34f, 0x3f623f28}},
    {"material_2_44100",
     44100.0f,
     1550.0f,
     -30.0f,
     3.2f,
     0,
     {0x3d8839f6, 0xbda8c98e, 0x3ca4dc59, 0xbfe42c59, 0x3f496da2}},
    {"material_2_48000",
     48000.0f,
     1550.0f,
     -30.0f,
     3.2f,
     0,
     {0x3d81f984, 0xbda2de14, 0x3ca2db2f, 0xbfe5546f, 0x3f4ba326}},
    {"material_3_44100",
     44100.0f,
     1210.0f,
     -30.0f,
     3.2f,
     0,
     {0x3d6d80e2, 0xbd97eebc, 0x3c9e76a9, 0xbfe76cbf, 0x3f4fa76a}},
    {"material_3_48000",
     48000.0f,
     1210.0f,
     -30.0f,
     3.2f,
     0,
     {0x3d629b14, 0xbd9279b8, 0x3c9bf0bc, 0xbfe87378, 0x3f51a0f0}},
    {"material_4_44100",
     44100.0f,
     800.0f,
     -30.0f,
     2.5f,
     2,
     {0x3d1edce9, 0xbd72a4d8, 0x3cb9a895, 0xbff41cf0, 0x3f68caa6}},
    {"material_4_48000",
     48000.0f,
     800.0f,
     -30.0f,
     2.5f,
     2,
     {0x3d1c699d, 0xbd7445e2, 0x3cbf0c84, 0xbff50f7f, 0x3f6a999d}},
    {"material_5_44100",
     44100.0f,
     1000.0f,
     -23.5f,
     3.2f,
     2,
     {0x3da2a608, 0xbdfc071e, 0x3d470390, 0xbff01a20, 0x3f617856}},
    {"material_5_48000",
     48000.0f,
     1000.0f,
     -23.5f,
     3.2f,
     2,
     {0x3da07da7, 0xbdfe1a7a, 0x3d4c668c, 0xbff15f01, 0x3f63d0d0}},
    {"fold_44k_order2",
     44100.0f,
     21000.0f,
     -30.0f,
     3.2f,
     2,
     {0x3ee034e8, 0x3e915b19, 0x3db9383b, 0xbeaa97b1, 0x3e14eb7d}},
    {"guard_edge_44k",
     44100.0f,
     19500.0f,
     -30.0f,
     3.2f,
     2,
     {0x3ece1eda, 0x3e7b6cd7, 0x3d9e3024, 0xbedb9bc6, 0x3e1dfa29}},
    {"fold_48k_order0",
     48000.0f,
     20000.0f,
     -30.0f,
     3.2f,
     0,
     {0x3e823dbe, 0xbe37823c, 0xbb68b459, 0xbfa4e772, 0x3eb848fe}},
    {"fold_48k_positive_gain",
     48000.0f,
     20000.0f,
     6.0f,
     3.2f,
     0,
     {0x3f98633e, 0x3ebd0cc7, 0xbe092ae2, 0x3efb41e7, 0xbd84f66a}},
    {"fold_44k_order3",
     44100.0f,
     21600.0f,
     -200.0f,
     2.0f,
     3,
     {0x39289476, 0x37dccfd8, 0xb8cccee5, 0xbff54f93, 0x3f6aa504}},
    {"band_edge_48k",
     48000.0f,
     24000.0f,
     -30.0f,
     3.2f,
     1,
     {0x3ec2eac2, 0x3d85131a, 0xbc6825b4, 0xbf21d27c, 0x3d824d54}},
    {"low_clamp_44k",
     44100.0f,
     23000.0f,
     -0.1f,
     3.2f,
     2,
     {0x3f7fffc8, 0x3fff6e3e, 0x3f7edd5a, 0x3fff6e3d, 0x3f7edd22}},
    {"order_one",
     44100.0f,
     1000.0f,
     -30.0f,
     3.2f,
     1,
     {0x3d333aa1, 0xbd67eead, 0x3c84c149, 0xbfebbdb9, 0x3f58563c}},
    {"order_three",
     44100.0f,
     1000.0f,
     -30.0f,
     3.2f,
     3,
     {0x3d1d19ea, 0xbd714722, 0x3cc4cdbd, 0xbff53d78, 0x3f6b5e8b}},
    {"order_default",
     44100.0f,
     1000.0f,
     -30.0f,
     3.2f,
     4,
     {0x3d55b156, 0xbd8be0e8, 0x3c98992f, 0xbfe9acdd, 0x3f53fd7d}},
    {"order_far_default",
     48000.0f,
     1210.0f,
     -12.0f,
     0.5f,
     7,
     {0x3e931c34, 0xbedaa65e, 0x3e1a35b0, 0xbfdbb061, 0x3f3a2919}},
    {"gain_floor",
     44100.0f,
     1550.0f,
     -200.0f,
     3.2f,
     0,
     {0x363351e3, 0xb6b2bc5d, 0x363226d7, 0xbfffffa6, 0x3f7fff4c}},
    {"gain_ceiling",
     44100.0f,
     1550.0f,
     -0.1f,
     3.2f,
     0,
     {0x3f7d6d08, 0xbfbf562f, 0x3f0ad3ef, 0xbfc19478, 0x3f0cbd89}},
    {"quality_ignored",
     48000.0f,
     800.0f,
     -30.0f,
     1234.5f,
     2,
     {0x3d1c699d, 0xbd7445e2, 0x3cbf0c84, 0xbff50f7f, 0x3f6a999d}},
};

static bool compare(const design_case *test) {
  float out[5];
  r4k_ambiator_design_c(test->rate, test->freq, test->gain, test->quality, test->order, out);
  uint32_t actual[5];
  memcpy(actual, out, sizeof(actual));
  bool ok = true;
  for (unsigned i = 0; i < 5; ++i) {
    float want;
    memcpy(&want, &test->expected[i], sizeof(want));
    if (actual[i] != test->expected[i]) {
      fprintf(stderr, "%s: coefficient %u is %08x (%g), reference %08x (%g)\n", test->name, i,
              actual[i], (double)out[i], test->expected[i], (double)want);
      ok = false;
    }
  }
  return ok;
}

int main(void) {
  bool ok = true;
  for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
    ok = compare(&cases[i]) && ok;
  }
  if (ok) {
    printf("%zu type 4 Ambiator cascade designs match the H8 reference\n",
           sizeof(cases) / sizeof(*cases));
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
