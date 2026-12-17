#include "h35k_fixed_math.h"

#include "h35k_dsp_math.h"

#include <stddef.h>

static void mul_q15_parts(int16_t a, int16_t b, int16_t *high, int16_t *low) {
  const uint16_t ua = a < 0 ? (uint16_t)(-(int32_t)a) : (uint16_t)a;
  const uint16_t ub = b < 0 ? (uint16_t)(-(int32_t)b) : (uint16_t)b;
  const uint32_t product = (uint32_t)ua * (uint32_t)ub;
  uint16_t hi = (uint16_t)(product >> 15);
  uint16_t lo = (uint16_t)(product & 0x7FFFu);

  if ((a < 0) != (b < 0)) {
    hi = (uint16_t)(0u - hi);
    lo = (uint16_t)(0u - lo);
  }
  *high = h35k_s16(hi);
  *low = h35k_s16(lo);
}

int16_t h35k_mul_u16_lo(int16_t a, int16_t b) {
  return h35k_s16((uint16_t)((uint32_t)(uint16_t)a * (uint32_t)(uint16_t)b));
}

int16_t h35k_q15_mul_frac(int16_t a, int16_t b) {
  int16_t high;
  int16_t low;

  mul_q15_parts(a, b, &high, &low);
  (void)high;
  return low;
}

int16_t h35k_q15_mul(int16_t a, int16_t b) {
  int16_t high;
  int16_t low;
  int32_t rounded;

  mul_q15_parts(a, b, &high, &low);
  rounded = high;
  if (rounded >= 0) {
    if (low >= 16384) {
      rounded += 1;
    }
  } else if (low <= -16384) {
    rounded -= 1;
  }
  return h35k_s16((uint16_t)rounded);
}

int16_t h35k_add_i16(int16_t a, int16_t b) {
  return h35k_s16((uint16_t)((uint16_t)a + (uint16_t)b));
}

int16_t h35k_percent_q15(int16_t value) {
  return h35k_add_i16(h35k_q15_mul_frac(value, 327), h35k_q15_mul(value, 21954));
}

int16_t h35k_percent_q15_low(int16_t value) {
  return h35k_add_i16(h35k_q15_mul_frac(value, 327), h35k_q15_mul(value, 21953));
}

int16_t h35k_scale_q15(int16_t value) {
  return h35k_add_i16(h35k_q15_mul_frac(value, 32), h35k_q15_mul(value, 25132));
}

int16_t h35k_rate_q15(int16_t value) {
  return h35k_add_i16(h35k_q15_mul_frac(value, 3), h35k_q15_mul(value, 9067));
}

int16_t h35k_ms_to_samples(int16_t milliseconds) {
  return h35k_add_i16(h35k_mul_u16_lo(milliseconds, 44), h35k_q15_mul(milliseconds, 3277));
}

int16_t h35k_tenth_ms_to_samples(int16_t tenths) {
  return h35k_add_i16(h35k_mul_u16_lo(tenths, 4), h35k_q15_mul(tenths, 13434));
}

int16_t h35k_table_interp(const int16_t *table, unsigned exponent, int16_t phase) {
  const unsigned position = (uint16_t)phase;
  const unsigned shift = 15u - exponent;
  const unsigned index = position >> shift;
  const int16_t fraction = (int16_t)((position & ((1u << shift) - 1u)) << exponent);
  const int16_t step = (int16_t)((uint16_t)table[index + 1u] - (uint16_t)table[index]);

  return h35k_add_i16(table[index], h35k_q15_mul(step, fraction));
}

uint16_t h35k_div_u16(uint16_t dividend, uint16_t divisor, uint16_t *remainder) {
  if (divisor == 0u) {
    if (remainder != NULL) {
      *remainder = dividend;
    }
    return 0xFFFFu;
  }
  if (remainder != NULL) {
    *remainder = (uint16_t)(dividend % divisor);
  }
  return (uint16_t)(dividend / divisor);
}

static void prng_step(uint8_t state[3]) {
  const uint8_t top = state[2];
  const uint32_t bit = (uint32_t)(((top >> 3) ^ top) & 1u);
  const uint32_t next =
      ((((uint32_t)state[2] << 16) | ((uint32_t)state[1] << 8) | state[0]) << 1) | bit;

  state[0] = (uint8_t)next;
  state[1] = (uint8_t)(next >> 8);
  state[2] = (uint8_t)(next >> 16);
}

int16_t h35k_prng_range(uint8_t state[3], int bound) {
  uint16_t value;

  if (bound == 0) {
    value = (uint16_t)(((uint16_t)state[0] << 8) | state[1]);
  } else {
    int negative = 0;
    uint16_t limit;

    if (bound < 0) {
      negative = 1;
      bound = -bound;
    }
    limit = (uint16_t)bound;
    if (limit == 1u) {
      value = (uint16_t)(state[0] & 1u);
    } else {
      if (limit < 32767u) {
        limit++;
      }
      if ((limit >> 8) != 0u) {
        const unsigned r = (((unsigned)state[0] << 8) | (unsigned)state[1]) & 0x7FFFu;
        value = (uint16_t)(((uint32_t)limit * (uint32_t)r) >> 15);
      } else {
        const uint16_t product = (uint16_t)((uint16_t)state[1] * limit);
        uint16_t high = (uint16_t)(product >> 8);
        if ((product & 0x80u) != 0u) {
          high++;
        }
        value = high;
      }
    }
    if (negative != 0) {
      value = (uint16_t)(0u - value);
    }
  }
  prng_step(state);
  return h35k_s16(value);
}

const int16_t h35k_decay_table[75] = {
    0x023E, 0x1072, 0x1FF6, 0x2C8D, 0x3661, 0x3E1B, 0x4449, 0x4953, 0x4D7F, 0x5102, 0x53FF,
    0x5692, 0x58D0, 0x5AC7, 0x5C85, 0x5E11, 0x5F75, 0x60B5, 0x61D7, 0x62E0, 0x63D1, 0x64AF,
    0x657A, 0x6637, 0x66E5, 0x6787, 0x681E, 0x68AB, 0x692F, 0x69AA, 0x6A8C, 0x6B55, 0x6C08,
    0x6CAA, 0x6D3B, 0x6DC1, 0x6E3A, 0x6EAA, 0x6F10, 0x6F6E, 0x703E, 0x70EC, 0x7181, 0x7200,
    0x726F, 0x72D0, 0x7327, 0x7373, 0x73B9, 0x73F6, 0x7584, 0x764C, 0x76C5, 0x7716, 0x777B,
    0x77B8, 0x77E1, 0x77FE, 0x7814, 0x7825, 0x7833, 0x7870, 0x7884, 0x788F, 0x7895, 0x7899,
    0x789C, 0x789F, 0x78A6, 0x78AE, 0x78E6, 0x794A, 0x79E0, 0x7A4D, 0x7FFF,
};

void h35k_mix_codes(int mix, int16_t *dry_code, int16_t *wet_code) {
  const int16_t delta = (int16_t)(100 - mix);
  const int16_t doubled = (int16_t)((uint16_t)delta << 1);
  const uint8_t low =
      (uint8_t)((uint16_t)h35k_add_i16(h35k_q15_mul(0x4666, delta), doubled) & 0xFFu);

  *dry_code = (int16_t)(((uint16_t)low * 0xE4u) >> 8);
  *wet_code = (int16_t)((((uint16_t)(uint8_t)~low) * 0xE4u) >> 8);
}

int16_t h35k_mix_sample(int16_t wet, int16_t dry, int16_t wet_code, int16_t dry_code) {
  const int32_t sum = (int32_t)wet * wet_code + (int32_t)dry * dry_code;
  const int32_t scaled = sum >> 8;
  return (int16_t)(scaled > 32767 ? 32767 : scaled < -32768 ? -32768 : scaled);
}

uint8_t h35k_feedback_code(int feedback) {
  const int16_t v = (int16_t)h35k_clamp(feedback, 0, 100);
  const int16_t sum = h35k_add_i16(h35k_add_i16(v, v), h35k_q15_mul(0x4666, v));
  return (uint8_t)(((unsigned)(uint8_t)sum * 255u) >> 8);
}

/* $18FC + $4C: a synthesizer's period, 4096 minus its divide word, at each semitone from -24. */
static const int16_t k_synth_coarse[39] = {
    3525, 3328, 3141, 2965, 2799, 2641, 2493, 2353, 2221, 2097, 1979, 1868, 1763,
    1664, 1571, 1482, 1399, 1321, 1247, 1177, 1111, 1048, 989,  934,  881,  832,
    785,  741,  700,  660,  623,  588,  555,  524,  495,  467,  441,  416,  392,
};

/* 1000 * 2^(semitones / 12) at each semitone from -48. */
static const int16_t k_pitch_coarse[86] = {
    63,   66,   70,   74,   79,   84,   89,   94,   99,   105,  111,  118,  125,  133,  140,
    149,  158,  167,  177,  188,  198,  210,  223,  236,  250,  265,  281,  297,  315,  334,
    354,  375,  397,  420,  445,  472,  500,  530,  561,  595,  630,  667,  707,  749,  794,
    841,  891,  944,  1000, 1059, 1122, 1189, 1260, 1335, 1414, 1498, 1587, 1682, 1782, 1888,
    2000, 2119, 2244, 2378, 2520, 2670, 2828, 2996, 3174, 3364, 3564, 3776, 4000, 4238, 4488,
    4756, 5040, 5340, 5656, 5992, 6348, 6728, 7128, 7552, 8000, 8476,
};

/* $1996: 2^(-cents / 1200) in Q15, the fraction of a semitone both tables are scaled by. */
static const int16_t k_pitch_fine[101] = {
    32767, 32748, 32729, 32710, 32691, 32672, 32653, 32634, 32615, 32597, 32578, 32569, 32540,
    32521, 32503, 32484, 32465, 32446, 32428, 32409, 32390, 32371, 32353, 32334, 32315, 32297,
    32278, 32259, 32241, 32222, 32204, 32185, 32166, 32148, 32129, 32111, 32082, 32074, 32055,
    32037, 32018, 32000, 31981, 31963, 31944, 31926, 31907, 31889, 31870, 31852, 31834, 31816,
    31797, 31779, 31761, 31742, 31724, 31706, 31687, 31669, 31651, 31632, 31614, 31596, 31578,
    31559, 31541, 31523, 31505, 31487, 31468, 31450, 31432, 31414, 31396, 31378, 31359, 31341,
    31323, 31305, 31287, 31269, 31251, 31233, 31215, 31197, 31179, 31161, 31143, 31125, 31107,
    31089, 31071, 31053, 31035, 31017, 30999, 30981, 30963, 30946, 30928,
};

int16_t h35k_synth_divide(int cents) {
  const int c = cents < -2400 ? -2400 : cents > 1200 ? 1200 : cents;
  const unsigned u = (unsigned)(c + 2400);
  const unsigned q = u / 100u;
  const unsigned r = u % 100u;
  const unsigned index = r > 0u ? q + 1u : q;
  const unsigned fine = r > 0u ? r : 100u;
  const int16_t period = h35k_q15_mul(k_synth_coarse[index], k_pitch_fine[fine]);
  return (int16_t)(4096 - period);
}

int16_t h35k_pitch_ratio(int cents) {
  const int quotient = cents / 100;
  const int remainder = cents % 100;
  const unsigned phase = remainder > 0 ? (unsigned)(100 - remainder) : (unsigned)-remainder;
  const unsigned index = (unsigned)(48 + quotient + (remainder > 0 ? 1 : 0));
  return h35k_q15_mul(k_pitch_coarse[index], k_pitch_fine[phase]);
}
