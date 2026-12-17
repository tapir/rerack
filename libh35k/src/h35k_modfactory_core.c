#include "h35k_modfactory_core.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"

/* Destinations both effects number alike. */
enum { MIX_1B_IN = 3, MIX_2A_IN = 4, AM_1_IN = 10 };

/* Sources both effects number alike. */
enum { BUS_MIX = 3, BUS_AM = 7 };

/* $7A11 program $0AD4..$0BD4. */
const int16_t h35k_modfactory_core_env_curve[257] = {
    -32768, -16384, -14336, -13138, -12288, -11629, -11090, -10635, -10240, -9892, -9581, -9299,
    -9042,  -8805,  -8587,  -8383,  -8192,  -8013,  -7844,  -7684,  -7533,  -7389, -7251, -7120,
    -6994,  -6873,  -6757,  -6646,  -6539,  -6435,  -6335,  -6238,  -6144,  -6053, -5965, -5879,
    -5796,  -5715,  -5636,  -5559,  -5485,  -5412,  -5341,  -5271,  -5203,  -5137, -5072, -5008,
    -4946,  -4885,  -4825,  -4767,  -4709,  -4653,  -4598,  -4544,  -4491,  -4438, -4387, -4336,
    -4287,  -4238,  -4190,  -4143,  -4096,  -4050,  -4005,  -3961,  -3917,  -3874, -3831, -3789,
    -3748,  -3707,  -3667,  -3627,  -3588,  -3550,  -3511,  -3474,  -3437,  -3400, -3364, -3328,
    -3293,  -3258,  -3223,  -3189,  -3155,  -3122,  -3089,  -3056,  -3024,  -2992, -2960, -2929,
    -2898,  -2867,  -2837,  -2807,  -2777,  -2748,  -2719,  -2690,  -2661,  -2633, -2605, -2577,
    -2550,  -2523,  -2496,  -2469,  -2443,  -2416,  -2390,  -2364,  -2339,  -2313, -2288, -2263,
    -2239,  -2214,  -2190,  -2166,  -2142,  -2118,  -2095,  -2071,  -2048,  -2025, -2002, -1980,
    -1957,  -1935,  -1913,  -1891,  -1869,  -1847,  -1826,  -1804,  -1783,  -1762, -1741, -1721,
    -1700,  -1680,  -1659,  -1639,  -1619,  -1599,  -1579,  -1560,  -1540,  -1521, -1502, -1482,
    -1463,  -1445,  -1426,  -1407,  -1389,  -1370,  -1352,  -1334,  -1316,  -1298, -1280, -1262,
    -1245,  -1227,  -1210,  -1192,  -1175,  -1158,  -1141,  -1124,  -1107,  -1090, -1074, -1057,
    -1041,  -1024,  -1008,  -992,   -976,   -960,   -944,   -928,   -912,   -897,  -881,  -865,
    -850,   -835,   -819,   -804,   -789,   -774,   -759,   -744,   -729,   -715,  -700,  -685,
    -671,   -656,   -642,   -628,   -613,   -599,   -585,   -571,   -557,   -543,  -529,  -516,
    -502,   -488,   -475,   -461,   -448,   -434,   -421,   -408,   -395,   -381,  -368,  -355,
    -342,   -329,   -316,   -304,   -291,   -278,   -265,   -253,   -240,   -228,  -215,  -203,
    -191,   -178,   -166,   -154,   -142,   -130,   -118,   -106,   -94,    -82,   -70,   -58,
    -47,    -35,    -23,    -12,    0,
};

/* $7A11 program $0BD5..$0CD5. */
const int16_t h35k_modfactory_core_duck_curve[257] = {
    0,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
    1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,
    2,     2,     2,     2,     2,     2,     2,     2,     2,     2,     2,     2,     3,
    3,     3,     3,     3,     3,     3,     4,     4,     4,     4,     4,     4,     5,
    5,     5,     5,     5,     6,     6,     6,     6,     7,     7,     7,     8,     8,
    8,     9,     9,     10,    10,    10,    11,    11,    12,    12,    13,    13,    14,
    15,    15,    16,    17,    17,    18,    19,    20,    21,    22,    23,    24,    25,
    26,    27,    28,    29,    31,    32,    33,    35,    36,    38,    40,    41,    43,
    45,    47,    49,    52,    54,    56,    59,    61,    64,    67,    70,    73,    76,
    79,    83,    87,    91,    95,    99,    103,   108,   112,   117,   123,   128,   134,
    140,   146,   152,   159,   166,   173,   181,   189,   197,   206,   215,   225,   235,
    245,   256,   267,   279,   292,   304,   318,   332,   347,   362,   378,   395,   412,
    431,   450,   469,   490,   512,   535,   558,   583,   609,   636,   664,   693,   724,
    756,   790,   825,   861,   899,   939,   981,   1024,  1069,  1117,  1166,  1218,  1272,
    1328,  1387,  1448,  1512,  1579,  1649,  1722,  1798,  1878,  1961,  2048,  2139,  2233,
    2332,  2435,  2543,  2656,  2773,  2896,  3024,  3158,  3298,  3444,  3597,  3756,  3922,
    4096,  4277,  4467,  4664,  4871,  5086,  5312,  5547,  5792,  6049,  6317,  6596,  6888,
    7193,  7512,  7844,  8192,  8554,  8933,  9329,  9742,  10173, 10623, 11094, 11585, 12098,
    12633, 13193, 13777, 14387, 15024, 15689, 16384, 17109, 17866, 18657, 19483, 20346, 21247,
    22187, 23170, 24196, 25267, 26385, 27554, 28774, 30047, 31378, 32767,
};

/* $7A12 program $0C18..$0D9D and $7A15's $0BA9..$0D2E: six 65-word LFO
 * waveforms at offsets 0, 65, .., 325. */
const int16_t h35k_modfactory_core_lfo_wave[390] = {
    0,     79,    315,   705,   1247,  1935,  2761,  3719,  4799,  5990,  7281,  8660,  10114,
    11628, 13187, 14778, 16383, 17989, 19580, 21139, 22653, 24107, 25486, 26777, 27968, 29048,
    30006, 30832, 31520, 32062, 32452, 32688, 32767, 32688, 32452, 32062, 31520, 30832, 30006,
    29048, 27968, 26777, 25486, 24107, 22653, 21139, 19580, 17989, 16384, 14778, 13187, 11628,
    10114, 8660,  7281,  5990,  4799,  3719,  2761,  1935,  1247,  705,   315,   79,    0,
    0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
    0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,     0,
    0,     0,     0,     0,     0,     0,     32767, 32767, 32767, 32767, 32767, 32767, 32767,
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767,
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 0,
    0,     520,   1040,  1560,  2080,  2601,  3121,  3641,  4161,  4681,  5201,  5721,  6241,
    6761,  7282,  7802,  8322,  8842,  9362,  9882,  10402, 10922, 11442, 11963, 12483, 13003,
    13523, 14043, 14563, 15083, 15603, 16123, 16644, 17164, 17684, 18204, 18724, 19244, 19764,
    20284, 20804, 21325, 21845, 22365, 22885, 23405, 23925, 24445, 24965, 25485, 26006, 26526,
    27046, 27566, 28086, 28606, 29126, 29646, 30166, 30687, 31207, 31727, 32247, 32767, 0,
    0,     1024,  2048,  3072,  4096,  5120,  6144,  7168,  8192,  9216,  10240, 11264, 12288,
    13312, 14336, 15360, 16384, 17407, 18431, 19455, 20479, 21503, 22527, 23551, 24575, 25599,
    26623, 27647, 28671, 29695, 30719, 31743, 32767, 31743, 30719, 29695, 28671, 27647, 26623,
    25599, 24575, 23551, 22527, 21503, 20479, 19455, 18431, 17407, 16384, 15360, 14336, 13312,
    12288, 11264, 10240, 9216,  8192,  7168,  6144,  5120,  4096,  3072,  2048,  1024,  0,
    0,     8,     33,    74,    132,   206,   297,   405,   528,   669,   826,   999,   1189,
    1395,  1618,  1858,  2113,  2386,  2675,  2980,  3302,  3641,  3996,  4367,  4755,  5160,
    5581,  6018,  6472,  6943,  7430,  7934,  8454,  8990,  9544,  10113, 10699, 11302, 11921,
    12557, 13209, 13878, 14563, 15265, 15983, 16718, 17469, 18237, 19021, 19822, 20639, 21473,
    22324, 23190, 24074, 24974, 25890, 26823, 27772, 28738, 29721, 30720, 31735, 32767, 0,
    0,     32,    128,   288,   512,   800,   1152,  1568,  2048,  2592,  3200,  3872,  4608,
    5408,  6272,  7200,  8192,  9248,  10368, 11552, 12800, 14112, 15488, 16927, 18431, 19999,
    21631, 23327, 25087, 26911, 28799, 30751, 32767, 30751, 28799, 26911, 25087, 23327, 21631,
    19999, 18431, 16927, 15488, 14112, 12800, 11552, 10368, 9248,  8192,  7200,  6272,  5408,
    4608,  3872,  3200,  2592,  2048,  1568,  1152,  800,   512,   288,   128,   32,    0,
};

int16_t h35k_modfactory_core_src(const h35k_modfactory_core_state *state,
                                 const h35k_modfactory_core_config *config, unsigned dest) {
  return state->bus[config->dest[dest]];
}

int16_t h35k_modfactory_core_interp_acc(uint16_t frac, int16_t a, int16_t b, int32_t *acc_out) {
  const int16_t t = (int16_t)frac;
  int32_t acc = h35k_acc_from_q15(a, 15u);
  acc = h35k_sat_sub32(acc, h35k_mul16(t, a));
  acc = h35k_sat_add32(acc, h35k_mul16(t, b));
  *acc_out = acc;
  return h35k_q15_from_acc(acc, 1u);
}

int16_t h35k_modfactory_core_interp(uint16_t frac, int16_t a, int16_t b) {
  int32_t acc;
  return h35k_modfactory_core_interp_acc(frac, a, b, &acc);
}

/* An envelope stays within 0..$7FFF and a negative Ratio keeps the gain
 * level at or below 0, so the index never leaves 0..255. */
int16_t h35k_modfactory_core_curve(const int16_t *table, int32_t acc) {
  const unsigned i = (uint16_t)h35k_q15_from_acc(acc, 1u) & 0xFFu;
  return h35k_modfactory_core_interp((uint16_t)(acc & 0x7FFF), table[i], table[i + 1u]);
}

/* A mixer reads the next mixer's A input before storing its own output. */
void h35k_modfactory_core_mixers(h35k_modfactory_core_state *state,
                                 const h35k_modfactory_core_config *config) {
  int32_t p = state->mix_product;
  int32_t acc = p;
  for (unsigned m = 0; m < 4u; m++) {
    const int16_t b = h35k_modfactory_core_src(state, config, MIX_1B_IN + 2u * m);
    acc = h35k_sat_add32(acc, p);
    p = h35k_mul16(b, config->mix_amount[2u * m + 1u]);
    acc = h35k_sat_add32(acc, p);
    const int16_t next_a = m < 3u ? h35k_modfactory_core_src(state, config, MIX_2A_IN + 2u * m) : 0;
    acc = h35k_sat_add32(acc, p);
    state->bus[BUS_MIX + m] = h35k_q15_from_acc(acc, 0u);
    if (m < 3u) {
      p = h35k_mul16(next_a, config->mix_amount[2u * m + 2u]);
      acc = p;
    }
  }
  for (unsigned k = 0; k < 2u; k++) {
    p = h35k_mul16(state->am_gain[k], h35k_modfactory_core_src(state, config, AM_1_IN + 2u * k));
    acc = h35k_sat_add32(h35k_sat_add32(h35k_sat_add32(p, p), p), p);
    state->bus[BUS_AM + k] = h35k_q15_from_acc(acc, 0u);
  }
}

/* Input plus twice the feedback times the matching output. */
void h35k_modfactory_core_delay_fill(int16_t block[4], int16_t feedback, const int16_t in[4],
                                     const int16_t out[4]) {
  for (unsigned i = 0; i < 4u; i++) {
    const int32_t p = h35k_mul16(feedback, out[i]);
    block[i] =
        h35k_q15_from_acc(h35k_sat_add32(h35k_sat_add32(h35k_acc_from_high(in[i]), p), p), 0u);
  }
}

void h35k_modfactory_core_lfo_set_phase(int16_t *phase, uint16_t *phase_lo, int32_t acc) {
  *phase = h35k_q15_from_acc(acc, 1u);
  *phase_lo = (uint16_t)(acc & 0x7FFF);
}

/* The phase accumulator runs modulo 2^31: its 16-bit whole part wraps and the
 * 15-bit fraction carries into it. */
void h35k_modfactory_core_lfo_align(int16_t *phase, uint16_t *phase_lo, int16_t rate,
                                    uint64_t loops) {
  const uint32_t turned = (uint32_t)(loops * (uint64_t)((int64_t)rate * 16)) & 0x7FFFFFFFu;
  h35k_modfactory_core_lfo_set_phase(
      phase, phase_lo, h35k_s32(turned >= 0x40000000u ? turned | 0x80000000u : turned));
}

int h35k_modfactory_core_ramp_align(int16_t *phase, uint16_t *phase_lo, int16_t rate,
                                    uint64_t loops) {
  const int64_t step = (int64_t)rate * 16;
  const int64_t end = (int64_t)H35K_MODFACTORY_CORE_LFO_MASK * 32768;
  /* the first step that leaves the phase at the mask or beyond it, or below zero, which
   * reads as beyond; a ramp at rate 0 never gets there */
  const uint64_t last = step > 0 ? (uint64_t)((end + step - 1) / step) : step < 0 ? 1u : UINT64_MAX;
  const int held = loops >= last;
  const int64_t acc = (int64_t)(held ? last : loops) * step;

  h35k_modfactory_core_lfo_set_phase(phase, phase_lo, h35k_s32((uint32_t)(uint64_t)acc));
  if (held) {
    *phase = H35K_MODFACTORY_CORE_LFO_MASK;
  }
  return held;
}

void h35k_modfactory_core_noise_align(int16_t *noise, uint16_t *carry, uint64_t loops) {
  uint16_t word = H35K_MODFACTORY_CORE_NOISE_REST;
  *carry = H35K_MODFACTORY_CORE_NOISE_CARRY_REST;
  h35k_align_fibonacci(carry, &word, loops);
  *noise = h35k_s16(word);
}
