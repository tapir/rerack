#include "h35k_vocoder.h"

#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum { VOCODER_LAGS = 20 };

/* 7 kHz anti-aliasing and reconstruction biquad coefficients. */
enum {
  BIQUAD_A1 = 0x7D85,
  BIQUAD_A2 = -0x34BA,
  BIQUAD_B0 = 0x1B9A,
  BIQUAD_B1 = 0x3734,
  BIQUAD_B2 = 0x1B9A
};

/* Rising half of the 512-point Hamming analysis window. */
static const int16_t k_window[256] = {
    0x0A3D, 0x0A3E, 0x0A41, 0x0A47, 0x0A4F, 0x0A59, 0x0A66, 0x0A75, 0x0A86, 0x0A99, 0x0AAF, 0x0AC7,
    0x0AE1, 0x0AFD, 0x0B1C, 0x0B3D, 0x0B60, 0x0B85, 0x0BAD, 0x0BD6, 0x0C02, 0x0C31, 0x0C61, 0x0C94,
    0x0CC8, 0x0CFF, 0x0D39, 0x0D74, 0x0DB1, 0x0DF1, 0x0E33, 0x0E77, 0x0EBD, 0x0F05, 0x0F4F, 0x0F9B,
    0x0FEA, 0x103A, 0x108C, 0x10E1, 0x1137, 0x1190, 0x11EB, 0x1247, 0x12A5, 0x1306, 0x1368, 0x13CD,
    0x1433, 0x149B, 0x1505, 0x1571, 0x15DE, 0x164E, 0x16BF, 0x1732, 0x17A7, 0x181E, 0x1896, 0x1910,
    0x198C, 0x1A0A, 0x1A89, 0x1B0A, 0x1B8C, 0x1C10, 0x1C96, 0x1D1D, 0x1DA6, 0x1E30, 0x1EBC, 0x1F49,
    0x1FD8, 0x2068, 0x20FA, 0x218D, 0x2221, 0x22B7, 0x234E, 0x23E6, 0x2480, 0x251B, 0x25B7, 0x2654,
    0x26F3, 0x2793, 0x2833, 0x28D5, 0x2978, 0x2A1D, 0x2AC2, 0x2B68, 0x2C0F, 0x2CB8, 0x2D61, 0x2E0B,
    0x2EB6, 0x2F61, 0x300E, 0x30BC, 0x316A, 0x3219, 0x32C9, 0x3379, 0x342A, 0x34DC, 0x358F, 0x3642,
    0x36F5, 0x37A9, 0x385E, 0x3913, 0x39C9, 0x3A7F, 0x3B35, 0x3BEC, 0x3CA4, 0x3D5B, 0x3E13, 0x3ECB,
    0x3F84, 0x403C, 0x40F5, 0x41AE, 0x4267, 0x4320, 0x43D9, 0x4493, 0x454C, 0x4605, 0x46BF, 0x4778,
    0x4831, 0x48EA, 0x49A3, 0x4A5C, 0x4B14, 0x4BCC, 0x4C84, 0x4D3C, 0x4DF3, 0x4EAA, 0x4F61, 0x5017,
    0x50CD, 0x5183, 0x5238, 0x52EC, 0x53A0, 0x5453, 0x5506, 0x55B8, 0x566A, 0x571B, 0x57CB, 0x587A,
    0x5929, 0x59D7, 0x5A84, 0x5B30, 0x5BDB, 0x5C86, 0x5D2F, 0x5DD8, 0x5E80, 0x5F26, 0x5FCC, 0x6071,
    0x6115, 0x61B7, 0x6259, 0x62F9, 0x6398, 0x6436, 0x64D3, 0x656E, 0x6609, 0x66A2, 0x6739, 0x67D0,
    0x6865, 0x68F8, 0x698B, 0x6A1C, 0x6AAB, 0x6B39, 0x6BC6, 0x6C51, 0x6CDA, 0x6D62, 0x6DE9, 0x6E6E,
    0x6EF1, 0x6F72, 0x6FF2, 0x7071, 0x70ED, 0x7168, 0x71E2, 0x7259, 0x72CF, 0x7343, 0x73B5, 0x7426,
    0x7494, 0x7501, 0x756C, 0x75D5, 0x763C, 0x76A1, 0x7704, 0x7766, 0x77C5, 0x7823, 0x787E, 0x78D8,
    0x792F, 0x7985, 0x79D8, 0x7A2A, 0x7A79, 0x7AC7, 0x7B12, 0x7B5B, 0x7BA2, 0x7BE7, 0x7C2A, 0x7C6A,
    0x7CA9, 0x7CE5, 0x7D20, 0x7D58, 0x7D8E, 0x7DC1, 0x7DF3, 0x7E22, 0x7E4F, 0x7E7A, 0x7EA3, 0x7EC9,
    0x7EEE, 0x7F10, 0x7F2F, 0x7F4D, 0x7F68, 0x7F81, 0x7F98, 0x7FAC, 0x7FBE, 0x7FCE, 0x7FDC, 0x7FE7,
    0x7FF1, 0x7FF7, 0x7FFC, 0x7FFE,
};

/* Odd-exponent factor (sqrt(0.5)) and polynomial coefficients for fixed-point sqrt. */
static const int16_t k_root[7] = {
    0x5A82, 0x1A92, (int16_t)0xBA3B, (int16_t)0xD3DA, 0x0DAC, (int16_t)0xBB55, 0x0E5A,
};

static int32_t divide_steps(int32_t acc, int16_t divisor, unsigned steps) {
  for (unsigned i = 0u; i < steps; i++) {
    acc = h35k_div_step(acc, divisor);
  }
  return acc;
}

static int32_t shift_right_1(int32_t value) {
  const int16_t hi = h35k_q15_from_acc(value, 0u);
  const int16_t lo = h35k_low16(value);
  const uint16_t new_lo = (uint16_t)(((uint16_t)lo >> 1) | ((uint16_t)(hi & 1) << 15));
  const int16_t new_hi = (int16_t)(hi >> 1);
  return h35k_s32(((uint32_t)(uint16_t)new_hi << 16) | new_lo);
}

static int32_t shift_left_1(int32_t value) { return h35k_s32((uint32_t)value << 1); }

static int32_t fixed_sqrt(int32_t acc) {
  if (acc <= 0) {
    return 0;
  }
  int16_t odd = 0x7FFF;
  unsigned pairs = 0u;
  int32_t x = acc;

  for (;;) {
    if (h35k_sat_add_shift(x, (int16_t)0x8000, 15u) >= 0) {
      break;
    }
    odd = k_root[0];
    x = shift_left_1(x);
    if (h35k_sat_add_shift(x, (int16_t)0x8000, 15u) >= 0) {
      break;
    }
    odd = 0x7FFF;
    pairs++;
    x = shift_left_1(x);
  }

  const int16_t h = h35k_q15_from_acc(x, 0u);
  int16_t power[4];
  int16_t prev = h;
  for (unsigned i = 0u; i < 4u; i++) {
    power[i] = h35k_q15_from_acc(h35k_sat_add_shift(h35k_mul16(h, prev), 1, 14u), 1u);
    prev = power[i];
  }

  int32_t a = x;
  a = h35k_msub(a, h, h);
  a = h35k_mac(a, h, power[0]);
  a = h35k_mac(a, power[0], k_root[3]);
  a = h35k_mac(a, power[2], k_root[5]);
  a = h35k_mac(a, h, k_root[2]);
  a = h35k_mac(a, 0x7FFF, k_root[1]);
  a = h35k_mac(a, power[1], k_root[4]);
  a = h35k_mac(a, power[3], k_root[6]);
  a = h35k_sat_add_shift(a, 1, 14u);

  int16_t y = h35k_q15_from_acc(a, 1u);
  y = h35k_q15_from_acc(h35k_sat_add_shift(h35k_mul16(y, odd), 1, 14u), 1u);
  int32_t r = h35k_acc_from_high(y);
  for (unsigned i = 0u; i < pairs; i++) {
    r = shift_right_1(r);
  }
  return r;
}

static int16_t lag_block_dot(int16_t buffer[64]) {
  int32_t acc = 0;
  for (unsigned at = 63u; at >= 32u; at--) {
    acc = h35k_mac(acc, buffer[at], buffer[at - 32u]);
    if (at < 63u) {
      buffer[at + 1u] = buffer[at];
    }
  }
  return h35k_q15_from_acc(acc, 0u);
}

int h35k_vocoder_analyze(const int16_t samples[H35K_VOCODER_ANALYSIS_SAMPLES],
                         int16_t gate_threshold, int16_t max_resonance, int16_t min_error,
                         int16_t coeff[H35K_VOCODER_POLES], int16_t *gain_out) {
  int16_t peak = 0;
  for (unsigned i = 0u; i < H35K_VOCODER_ANALYSIS_SAMPLES; i++) {
    const int32_t mag = h35k_sat_abs32((int32_t)samples[i]);
    if (h35k_sat_sub_shift(mag, peak, 0u) > 0) {
      peak = h35k_low16(mag);
    }
  }

  int16_t scale = h35k_low16(divide_steps(0x7FFF, peak, 16u));
  if (scale == 0) {
    scale = 1;
  }

  int16_t win[H35K_VOCODER_ANALYSIS_SAMPLES + VOCODER_LAGS];
  memset(&win[H35K_VOCODER_ANALYSIS_SAMPLES], 0, VOCODER_LAGS * sizeof win[0]);
  for (unsigned i = 0u; i < H35K_VOCODER_ANALYSIS_SAMPLES; i++) {
    const int16_t w = k_window[i < 256u ? i : 511u - i];
    int16_t y = h35k_low16(h35k_mul16(samples[i], scale));
    y = h35k_q15_from_acc(h35k_acc_from_q15(y, 14u), 0u);
    win[i] = h35k_q15_from_acc(h35k_mul16(y, w), 1u);
  }

  int32_t lags[VOCODER_LAGS];
  memset(lags, 0, sizeof lags);
  int16_t buf[64];
  for (unsigned block = 0u; block < H35K_VOCODER_ANALYSIS_SAMPLES; block += 32u) {
    for (unsigned i = 0u; i < 32u; i++) {
      buf[31u - i] = win[block + i];
      buf[63u - i] = win[block + i];
    }
    for (unsigned lag = 0u; lag < VOCODER_LAGS; lag++) {
      if (lag != 0u) {
        buf[32u] = win[block + 31u + lag];
      }
      const int16_t dot = lag_block_dot(buf);
      lags[lag] = block == 0u ? (int32_t)dot : h35k_sat_add_shift(lags[lag], dot, 0u);
    }
  }

  unsigned shifts = 0u;
  while (h35k_q15_from_acc(lags[0], 0u) != 0 || h35k_low16(lags[0]) < 0) {
    lags[0] = shift_right_1(lags[0]);
    shifts++;
  }
  for (unsigned lag = 1u; lag < VOCODER_LAGS; lag++) {
    for (unsigned s = 0u; s < shifts; s++) {
      lags[lag] = shift_right_1(lags[lag]);
    }
  }

  const int16_t e0 = h35k_low16(lags[0]);
  int32_t level_acc = fixed_sqrt(h35k_acc_from_high(e0));
  int16_t level = h35k_q15_from_acc(level_acc, 0u);
  for (unsigned i = 0u; i < 3u; i++) {
    level_acc = h35k_sat_add_high(level_acc, level);
  }
  level = h35k_q15_from_acc(level_acc, 0u);
  const int16_t excitation = h35k_low16(divide_steps((int32_t)level, scale, 16u));

  if (h35k_sat_sub_high(h35k_acc_from_high(peak), gate_threshold) < 0) {
    /* Gating skips Schur, but DSP3 still sends $0E98..$0EAA from the window at $0DD7. */
    memcpy(coeff, win + (0x0E98 - 0x0DD7), H35K_VOCODER_POLES * sizeof *coeff);
    *gain_out = 0;
    return 0;
  }

  int32_t schur[2 * VOCODER_LAGS - 1];
  const unsigned mid = VOCODER_LAGS - 1u;
  memset(coeff, 0, H35K_VOCODER_POLES * sizeof coeff[0]);
  schur[mid] = 0x7FFFFFFF;
  for (unsigned n = 1u; n < VOCODER_LAGS; n++) {
    const int16_t rn = h35k_low16(lags[n]);
    const int16_t sign = h35k_q15_from_acc(h35k_mul16(rn, e0), 0u);
    const int16_t den = h35k_low16(h35k_sat_abs32((int32_t)e0));
    const int16_t num = h35k_low16(h35k_sat_abs32((int32_t)rn));
    int16_t q = h35k_low16(divide_steps(h35k_acc_from_high(num), den, 15u));
    if (sign < 0) {
      q = h35k_q15_from_acc(h35k_sat_sub_high(0, q), 0u);
    }
    schur[mid + n] = h35k_acc_from_high(q);
    schur[mid - n] = h35k_acc_from_high(q);
  }

  int16_t energy = 0x7FFF;
  for (unsigned m = 1u; m < VOCODER_LAGS; m++) {
    const int16_t gd = h35k_q15_from_acc(schur[mid], 0u);
    const int16_t gn = h35k_q15_from_acc(schur[mid + m], 0u);
    const int16_t an = h35k_low16(h35k_sat_abs32((int32_t)gn));
    const int16_t ad = h35k_low16(h35k_sat_abs32((int32_t)gd));
    int16_t k;

    if (h35k_sat_sub_high(h35k_acc_from_high(an), ad) >= 0) {
      k = h35k_mul16(gn, gd) > 0 ? h35k_q15_from_acc(h35k_sat_sub_high(0, max_resonance), 0u)
                                 : max_resonance;
    } else {
      const int16_t sign = h35k_q15_from_acc(h35k_mul16(gn, gd), 0u);
      k = h35k_low16(divide_steps(h35k_acc_from_high(an), ad, 15u));
      if (sign < 0) {
        k = h35k_q15_from_acc(h35k_sat_sub_high(0, k), 0u);
      }
      k = h35k_q15_from_acc(h35k_sat_sub_high(0, k), 0u);
      if (h35k_sat_sub_shift(h35k_sat_abs32((int32_t)k), max_resonance, 0u) >= 0) {
        k = h35k_q15_from_acc(h35k_mul16(k, max_resonance), 1u);
      }
    }
    coeff[m - 1u] = k;

    const int16_t one_minus_k2 =
        h35k_q15_from_acc(h35k_msub(h35k_acc_from_q15(0x7FFF, 15u), k, k), 1u);
    const int16_t next_energy = h35k_q15_from_acc(h35k_mul16(one_minus_k2, energy), 1u);
    if (h35k_sat_sub_shift((int32_t)next_energy, min_error, 0u) <= 0) {
      coeff[m - 1u] = 0;
      break;
    }
    energy = next_energy;

    for (unsigned j = (m + 1u) >> 1; j < VOCODER_LAGS; j++) {
      const unsigned ia = mid + m - j;
      const unsigned ib = mid + j;
      const int16_t a_hi = h35k_q15_from_acc(schur[ia], 0u);
      const int16_t b_hi = h35k_q15_from_acc(schur[ib], 0u);

      int32_t s = h35k_mul16(k, b_hi);
      s = h35k_sat_add32(s, s);
      s = h35k_sat_add_u16(h35k_sat_add_high(s, a_hi), (uint16_t)schur[ia]);
      schur[ia] = s;

      int32_t u = h35k_mul16(k, a_hi);
      u = h35k_sat_add32(u, u);
      u = h35k_sat_add_u16(h35k_sat_add_high(u, b_hi), (uint16_t)schur[ib]);
      schur[ib] = u;
    }
  }

  const int16_t root = h35k_q15_from_acc(fixed_sqrt(h35k_acc_from_high(energy)), 0u);
  *gain_out = h35k_q15_from_acc(h35k_mul16(root, excitation), 1u);
  return 1;
}

static void biquad_poles(int16_t x, int16_t z[2]) {
  int32_t acc = h35k_acc_from_q15(x, 15u);
  int32_t p = h35k_mul16(z[1], BIQUAD_A2);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  z[1] = z[0];
  p = h35k_mul16(z[0], BIQUAD_A1);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  z[0] = h35k_q15_from_acc(acc, 0u);
}

static int16_t biquad_full(int16_t x, int16_t z[2]) {
  int32_t acc = h35k_acc_from_q15(x, 15u);
  int32_t p = h35k_mul16(z[1], BIQUAD_A2);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  p = h35k_mul16(z[0], BIQUAD_A1);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  const int16_t w = h35k_q15_from_acc(acc, 0u);

  p = h35k_mul16(z[1], BIQUAD_B2);
  acc = h35k_sat_add32(p, p);
  z[1] = z[0];
  p = h35k_mul16(z[0], BIQUAD_B1);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  z[0] = w;
  p = h35k_mul16(w, BIQUAD_B0);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  return h35k_q15_from_acc(acc, 0u);
}

static int16_t biquad_full_z1(int16_t x, int16_t z[2]) {
  int32_t acc = h35k_acc_from_q15(x, 15u);
  int32_t p = h35k_mul16(z[1], BIQUAD_A2);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  z[1] = z[0];
  p = h35k_mul16(z[0], BIQUAD_A1);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  const int16_t w = h35k_q15_from_acc(acc, 0u);

  p = h35k_mul16(z[1], BIQUAD_B2);
  acc = h35k_sat_add32(p, p);
  p = h35k_mul16(z[0], BIQUAD_B1);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  z[0] = w;
  p = h35k_mul16(w, BIQUAD_B0);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  return h35k_q15_from_acc(acc, 0u);
}

static inline __attribute__((always_inline)) void pseudo_stereo_step(h35k_vocoder_state *state) {
  state->line_pos = (uint16_t)((state->line_pos + 1u) & 0x3FFu);
  state->line[state->line_pos] = state->interp_out;

  const uint16_t width = (uint16_t)state->active_width;
  const uint16_t i1 = (uint16_t)((state->line_pos - width) & 0x3FFu);
  const uint16_t i2 = (uint16_t)((state->line_pos - (uint16_t)(width * 2)) & 0x3FFu);
  const int16_t tap1 = state->line[i1];
  const int16_t tap2 = state->line[i2];

  const int16_t depth = state->active_depth;
  int32_t acc = h35k_msub(h35k_mul16(state->interp_out, depth), tap2, depth);
  const int16_t side = h35k_q15_from_acc(acc, 0u);
  state->wet_out[0] = h35k_q15_from_acc(h35k_sat_add_high(acc, tap1), 0u);
  state->wet_out[1] = h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(tap1), side), 0u);
}

static void lattice_step(h35k_vocoder_state *state, int16_t carrier) {
  int16_t e[H35K_VOCODER_POLES];
  int32_t acc = h35k_mul16(carrier, state->gain_cur);

  for (int m = H35K_VOCODER_POLES - 1; m >= 0; m--) {
    const int32_t p = h35k_mul16(state->lattice_b[m], state->k_cur[m]);
    acc = h35k_sat_sub32(acc, p);
    acc = h35k_sat_sub32(acc, p);
    e[m] = h35k_q15_from_acc(acc, 0u);
  }

  state->synth_out = h35k_q15_from_acc(
      h35k_sat_add_shift(h35k_acc_from_q15(e[0], 15u), state->lattice_b[0], 15u), 0u);

  /* Stage 18 uses e[14] (matching the firmware's backward pass); stages 17..1 use e[m-1]. */
  for (int m = H35K_VOCODER_POLES - 1; m >= 1; m--) {
    const int16_t src = m == H35K_VOCODER_POLES - 1 ? e[14] : e[m - 1];
    const int32_t p = h35k_mul16(src, state->k_cur[m - 1]);
    int32_t b_acc = h35k_acc_from_high(state->lattice_b[m - 1]);
    b_acc = h35k_sat_add32(b_acc, p);
    b_acc = h35k_sat_add32(b_acc, p);
    state->lattice_b[m] = h35k_q15_from_acc(b_acc, 0u);
  }
  state->lattice_b[0] = e[0];
}

static int16_t glide_word(int16_t target, int16_t current, int16_t speed, int16_t keep) {
  const int32_t acc = h35k_mac(h35k_mul16(target, speed), current, keep);
  const int16_t half = h35k_q15_from_acc(acc, 0u);
  return h35k_q15_from_acc(h35k_sat_add_high(acc, half), 0u);
}

static void glide_step(h35k_vocoder_state *state, const h35k_vocoder_config *config) {
  if (state->glide_half == 0u) {
    state->gain_cur = glide_word(state->gain_target, state->gain_cur, config->envelope_speed,
                                 config->envelope_keep);
    for (unsigned i = 0u; i < 9u; i++) {
      state->k_cur[i] = glide_word(state->k_target[i], state->k_cur[i], config->formant_speed,
                                   config->formant_keep);
    }
  } else {
    for (unsigned i = 9u; i < H35K_VOCODER_POLES; i++) {
      state->k_cur[i] = glide_word(state->k_target[i], state->k_cur[i], config->formant_speed,
                                   config->formant_keep);
    }
  }
  state->glide_half ^= 1u;
}

static inline __attribute__((always_inline)) void vocoder_run(h35k_vocoder_state *state,
                                                              const h35k_vocoder_config *config,
                                                              const int16_t in[H35K_CHANNELS],
                                                              int16_t out[H35K_CHANNELS]) {
  /* Fixed-hop LPC analysis matching DSP3's $08E5 window (wp - 560, 15 of every 16). */
  if (state->hop_count >= H35K_VOCODER_HOP_FRAMES) {
    state->hop_count = 0u;
    int16_t window[H35K_VOCODER_ANALYSIS_SAMPLES];
    for (unsigned i = 0u; i < H35K_VOCODER_ANALYSIS_SAMPLES; i++) {
      const unsigned offset = 560u - (16u * (i / 15u) + (i % 15u));
      window[i] =
          state->analysis_buf[(state->analysis_pos - offset) & (H35K_VOCODER_RING_WORDS - 1u)];
    }
    (void)h35k_vocoder_analyze(window, config->gate_threshold, config->max_resonance,
                               config->min_error, state->k_target, &state->gain_target);
  }

  const int16_t wet_l = state->wet_out[0];
  const int16_t wet_r = state->wet_out[1];

  if (state->sub_frame == 0u) {
    const int16_t carrier_in = state->carrier_dec;
    state->synth_in = state->synth_out;
    state->active_shift = config->formant_shift;
    state->active_width = config->width;
    state->active_depth = config->depth;
    state->analysis_buf[state->analysis_pos & (H35K_VOCODER_RING_WORDS - 1u)] = state->shift_sample;

    pseudo_stereo_step(state);
    biquad_poles(in[1], state->mod_z);
    state->interp_out = biquad_full_z1(state->synth_in, state->syn_z);
    state->in_l_prev = in[0];

    if (state->shift_skip == 0) {
      int32_t acc = h35k_msub(h35k_mul16(state->shift_frac, state->mod_pre_prev), state->shift_frac,
                              state->mod_pre);
      acc = h35k_sat_add_shift(acc, state->mod_pre, 15u);
      state->shift_sample = h35k_q15_from_acc(acc, 1u);

      const int32_t phase =
          h35k_sat_add_shift((int32_t)(uint16_t)state->shift_frac, state->active_shift, 1u);
      state->shift_skip = h35k_q15_from_acc(phase, 1u);
      state->shift_frac = (int16_t)((uint16_t)phase & 0x7FFFu);
      state->shift_advance = 1u;
    } else {
      state->shift_skip =
          h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(state->shift_skip), 1), 0u);
      state->shift_advance = 0u;
    }

    lattice_step(state, carrier_in);
  } else if (state->sub_frame == 1u) {
    if (state->shift_advance != 0u) {
      state->analysis_pos = (uint16_t)(state->analysis_pos + 1u);
    }
    pseudo_stereo_step(state);
    state->carrier_dec = biquad_full(state->in_l_prev, state->car_z);
    biquad_poles(in[1], state->mod_z);
    state->interp_out = biquad_full_z1(state->synth_in, state->syn_z);
    state->in_l_prev = in[0];
    state->mod_pre_prev = state->mod_pre;
    biquad_poles(in[0], state->car_z);
  } else {
    pseudo_stereo_step(state);
    const int16_t mod_dec = biquad_full_z1(in[1], state->mod_z);
    state->interp_out = biquad_full_z1(state->synth_in, state->syn_z);
    state->in_l_prev = in[0];
    state->mod_pre =
        h35k_q15_from_acc(h35k_sat_sub_high(h35k_acc_from_high(state->mod_dec_prev), mod_dec), 0u);
    state->mod_dec_prev = mod_dec;
    biquad_poles(in[0], state->car_z);

    glide_step(state, config);
  }

  state->sub_frame = (uint8_t)((state->sub_frame + 1u) % 3u);
  state->hop_count++;

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

static void vocoder_frame(h35k_vocoder_state *state, const h35k_vocoder_config *config,
                          const int16_t in[H35K_CHANNELS], int16_t out[H35K_CHANNELS]) {
  vocoder_run(state, config, in, out);
}

void h35k_vocoder_state_init(h35k_vocoder_state *state, const h35k_vocoder_config *config) {
  (void)config;
  memset(state, 0, sizeof *state);
}

H35K_PROCESS_DEFINE(vocoder, vocoder_frame)
