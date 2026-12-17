#include "h35k_ultratap_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_ULTRATAP_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static const int16_t k_delay_coeff[16] = {
    0x002F, 0x000D, 0x0005, 0x0001, 0x0017, 0x0011, 0x0025, 0x0029,
    0x000B, 0x0007, 0x001F, 0x0013, 0x001D, 0x0001, 0x0002, 0x0000,
};

static uint16_t tap_delay_samples(int16_t raw, unsigned index, int16_t length_coeff) {
  const int16_t sum = h35k_add_i16(h35k_tenth_ms_to_samples(raw), k_delay_coeff[index]);
  return (uint16_t)h35k_add_i16(h35k_q15_mul(sum, length_coeff), 1);
}

static uint16_t allpass_delay_samples(int16_t raw, unsigned index) {
  return (uint16_t)h35k_add_i16(h35k_tenth_ms_to_samples(raw), k_delay_coeff[index]);
}

static void update_tap_gains(h35k_ultratap_config *params, unsigned index) {
  const int16_t level = params->tap_level_raw[index];

  if (level == 0) {
    params->gain_a[index] = 0;
    params->gain_b[index] = 0;
    return;
  }
  const int16_t linear = h35k_q15_mul_frac(level, 11);
  const int16_t panned =
      h35k_q15_mul(h35k_q15_mul_frac(level, params->pan_raw[index]), params->width_coeff);
  params->gain_a[index] = h35k_add_i16(linear, panned);
  params->gain_b[index] = h35k_add_i16(linear, (int16_t)(0u - (uint16_t)panned));
}

static void update_all_gains(h35k_ultratap_config *params) {
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    update_tap_gains(params, i);
  }
}

static void update_all_tap_delays(h35k_ultratap_config *params) {
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    params->tap_delay[i] = tap_delay_samples(params->tap_delay_raw[i], i, params->length_coeff);
  }
}

static void apply_spacing_quickset(h35k_ultratap_config *params, int value) {
  int sum = 0;
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    sum += params->allpass_raw[i];
  }
  const int remaining = 14500 - sum;
  uint16_t rem = 0u;

  switch (value) {
  case 1: {
    const int16_t q = (int16_t)h35k_div_u16((uint16_t)remaining, 12u, &rem);
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_delay_raw[i] = q;
    }
    break;
  }
  case 2: {
    const unsigned q = h35k_div_u16((uint16_t)remaining, 78u, &rem);
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_delay_raw[i] = (int16_t)((i + 1u) * q);
    }
    break;
  }
  case 3: {
    const unsigned q = h35k_div_u16((uint16_t)remaining, 78u, &rem);
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_delay_raw[i] = (int16_t)((12u - i) * q);
    }
    break;
  }
  case 4:
  case 5: {
    const int factor = remaining > 13000 ? 3 : remaining > 8200 ? 2 : remaining > 4100 ? 1 : 0;
    if (factor == 0) {
      return;
    }
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      const unsigned bit = value == 4 ? i : 11u - i;
      params->tap_delay_raw[i] = (int16_t)(factor * (1 << bit));
    }
    break;
  }
  case 6: {
    const int q = (int)h35k_div_u16((uint16_t)remaining, 12u, &rem);
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_delay_raw[i] = h35k_prng_range(params->prng, q);
    }
    break;
  }
  default:
    break;
  }
  update_all_tap_delays(params);
}

static void apply_weights_quickset(h35k_ultratap_config *params, int value) {
  switch (value) {
  case 1:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_level_raw[i] = 400;
    }
    break;
  case 2:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_level_raw[i] = (int16_t)(80 * (i + 1u));
    }
    break;
  case 3:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_level_raw[i] = (int16_t)(80 * (12u - i));
    }
    break;
  case 4:
    for (unsigned i = 0u; i < 10u; i++) {
      params->tap_level_raw[i] = (int16_t)(1 << i);
    }
    params->tap_level_raw[10] = 1000;
    params->tap_level_raw[11] = 1000;
    break;
  case 5:
    params->tap_level_raw[0] = 512;
    params->tap_level_raw[1] = 512;
    params->tap_level_raw[2] = 512;
    for (unsigned i = 3u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_level_raw[i] = (int16_t)(1 << (11u - i));
    }
    break;
  case 6:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->tap_level_raw[i] = h35k_prng_range(params->prng, 1000);
    }
    break;
  default:
    break;
  }
  update_all_gains(params);
}

static void apply_pans_quickset(h35k_ultratap_config *params, int value) {
  switch (value) {
  case 1:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = 0;
    }
    break;
  case 2:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = -11;
    }
    break;
  case 3:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = 11;
    }
    break;
  case 4:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (i & 1u) == 0u ? -11 : 11;
    }
    break;
  case 5:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (int16_t)(-11 + 2 * (int)i);
    }
    break;
  case 6:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (int16_t)(11 - 2 * (int)i);
    }
    break;
  case 7:
    params->pan_raw[0] = 0;
    for (unsigned i = 1u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (i & 1u) != 0u ? (int16_t)-(int)i : (int16_t)i;
    }
    break;
  case 8:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (int16_t)((i & 1u) == 0u ? 11 - (int)i : -(11 - (int)i));
    }
    break;
  case 9:
    for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
      params->pan_raw[i] = (int16_t)(h35k_prng_range(params->prng, 22) - 11);
    }
    break;
  default:
    break;
  }
  update_all_gains(params);
}

static void load_defaults(h35k_ultratap_config *params) {
  static const int16_t k_default_raw[H35K_ULTRATAP_KNOBS] = {
      100, 100, 100,  0,    100, 0,    0,   0,    0,   1,    2,   4,    8,    16,   32,   64,   128,
      256, 512, 1024, 2048, 80,  -160, 240, -320, 400, -480, 560, -640, 720,  -800, 880,  -960, -11,
      -9,  -7,  -5,   -3,   -1,  1,    3,   5,    7,   9,    11,  1287, 1413, 1667, 1891, 30,   12,
  };
  static const int16_t k_default_gain_b[H35K_ULTRATAP_TAPS] = {
      0x06E0, (int16_t)0xF380, 0x10E0, (int16_t)0xEC00, 0x15E0, (int16_t)0xE980,
      0x15E0, (int16_t)0xEC00, 0x10E0, (int16_t)0xF380, 0x06E0, 0x0000,
  };
  static const int16_t k_default_gain_a[H35K_ULTRATAP_TAPS] = {
      0x0000, (int16_t)0xFEC0, 0x03C0, (int16_t)0xF880, 0x0C80, (int16_t)0xED40,
      0x1A40, (int16_t)0xDD00, 0x2D00, (int16_t)0xC7C0, 0x44C0, (int16_t)0xAD80,
  };
  static const uint16_t k_default_tap_delay[H35K_ULTRATAP_TAPS] = {
      0x0034u, 0x0017u, 0x0018u, 0x0025u, 0x005Fu, 0x009Fu,
      0x0140u, 0x025Eu, 0x0475u, 0x08DAu, 0x11C4u, 0x235Cu,
  };
  static const uint16_t k_default_ap_delay[H35K_ULTRATAP_ALLPASSES] = {
      0x165Bu,
      0x1864u,
      0x1CBCu,
      0x2094u,
  };

  memset(params, 0, sizeof *params);
  memcpy(params->raw, k_default_raw, sizeof k_default_raw);
  memcpy(params->gain_b, k_default_gain_b, sizeof k_default_gain_b);
  memcpy(params->gain_a, k_default_gain_a, sizeof k_default_gain_a);
  memcpy(params->tap_delay, k_default_tap_delay, sizeof k_default_tap_delay);
  memcpy(params->ap_delay, k_default_ap_delay, sizeof k_default_ap_delay);
  memcpy(params->tap_delay_raw, &k_default_raw[H35K_ULTRATAP_TAP_DELAY1],
         sizeof params->tap_delay_raw);
  memcpy(params->tap_level_raw, &k_default_raw[H35K_ULTRATAP_TAP_LEVEL1],
         sizeof params->tap_level_raw);
  memcpy(params->pan_raw, &k_default_raw[H35K_ULTRATAP_PAN1], sizeof params->pan_raw);
  memcpy(params->allpass_raw, &k_default_raw[H35K_ULTRATAP_ALLPASS1], sizeof params->allpass_raw);
  params->ap_fwd = 0x7FFF;
  params->in_r_gain = 0x4000;
  params->in_l_gain = 0x4000;
  params->feedback = 0x2666;
  params->fb_tap = 11u;
  params->length_coeff = 0x7FFF;
  params->width_coeff = 0x7FFF;
  params->prng[0] = 0x6Bu;
  params->prng[1] = 0xF7u;
  params->prng[2] = 0xA3u;

  h35k_mix_codes(100, &params->mix_dry[0], &params->mix_wet[0]);
  h35k_mix_codes(100, &params->mix_dry[1], &params->mix_wet[1]);
}

void h35k_ultratap_apply_knob(h35k_ultratap_config *params, unsigned knob, int16_t value) {
  params->raw[knob] = value;

  switch (knob) {
  case H35K_ULTRATAP_LEFT_MIX:
    h35k_mix_codes(value, &params->mix_dry[0], &params->mix_wet[0]);
    break;
  case H35K_ULTRATAP_RIGHT_MIX:
    h35k_mix_codes(value, &params->mix_dry[1], &params->mix_wet[1]);
    break;
  case H35K_ULTRATAP_LENGTH:
    params->length_coeff = h35k_add_i16(h35k_mul_u16_lo(value, 327), h35k_q15_mul(value, 21953));
    update_all_tap_delays(params);
    break;
  case H35K_ULTRATAP_DIFFUSOR:
    params->ap_coef = h35k_mul_u16_lo(value, 320);
    params->ap_neg = (int16_t)(0u - (uint16_t)params->ap_coef);
    params->ap_fwd = (int16_t)(0x7FFF - h35k_q15_mul(params->ap_coef, params->ap_coef));
    break;
  case H35K_ULTRATAP_WIDTH:
    params->width_coeff = h35k_percent_q15_low(value);
    update_all_gains(params);
    break;
  case H35K_ULTRATAP_STEREO:
    if (value == 0) {
      params->in_l_gain = 0x4000;
      params->in_r_gain = 0x4000;
    } else {
      params->in_l_gain = 0x7FFF;
      params->in_r_gain = 0;
    }
    break;
  case H35K_ULTRATAP_SPACING:
    apply_spacing_quickset(params, value);
    break;
  case H35K_ULTRATAP_WEIGHTS:
    apply_weights_quickset(params, value);
    break;
  case H35K_ULTRATAP_PANS:
    apply_pans_quickset(params, value);
    break;
  case H35K_ULTRATAP_FEEDBACK:
    params->feedback = h35k_percent_q15_low(value);
    break;
  case H35K_ULTRATAP_FB_TAP:
    params->fb_tap = (uint8_t)(value - 1);
    break;
  default:
    if (knob >= H35K_ULTRATAP_TAP_DELAY1 && knob <= H35K_ULTRATAP_TAP_DELAY12) {
      const unsigned idx = knob - H35K_ULTRATAP_TAP_DELAY1;
      params->tap_delay_raw[idx] = value;
      params->tap_delay[idx] = tap_delay_samples(value, idx, params->length_coeff);
    } else if (knob >= H35K_ULTRATAP_TAP_LEVEL1 && knob <= H35K_ULTRATAP_TAP_LEVEL12) {
      const unsigned idx = knob - H35K_ULTRATAP_TAP_LEVEL1;
      params->tap_level_raw[idx] = value;
      update_tap_gains(params, idx);
    } else if (knob >= H35K_ULTRATAP_PAN1 && knob <= H35K_ULTRATAP_PAN12) {
      const unsigned idx = knob - H35K_ULTRATAP_PAN1;
      params->pan_raw[idx] = value;
      update_tap_gains(params, idx);
    } else if (knob >= H35K_ULTRATAP_ALLPASS1 && knob <= H35K_ULTRATAP_ALLPASS4) {
      const unsigned idx = knob - H35K_ULTRATAP_ALLPASS1;
      params->allpass_raw[idx] = value;
      params->ap_delay[idx] = allpass_delay_samples(value, idx);
    }
    break;
  }
}

int h35k_ultratap_setup_config(const h35k_ultratap_setup_raw *raw, h35k_ultratap_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  int16_t clamped[H35K_ULTRATAP_KNOBS];
  clamped[H35K_ULTRATAP_LEFT_MIX] = (int16_t)h35k_clamp(raw->left_mix, left_mix_MIN, left_mix_MAX);
  clamped[H35K_ULTRATAP_RIGHT_MIX] =
      (int16_t)h35k_clamp(raw->right_mix, right_mix_MIN, right_mix_MAX);
  clamped[H35K_ULTRATAP_LENGTH] = (int16_t)h35k_clamp(raw->length, length_MIN, length_MAX);
  clamped[H35K_ULTRATAP_DIFFUSOR] = (int16_t)h35k_clamp(raw->diffusor, diffusor_MIN, diffusor_MAX);
  clamped[H35K_ULTRATAP_WIDTH] = (int16_t)h35k_clamp(raw->width, width_MIN, width_MAX);
  clamped[H35K_ULTRATAP_STEREO] = (int16_t)h35k_clamp(raw->stereo, stereo_MIN, stereo_MAX);
  clamped[H35K_ULTRATAP_SPACING] = (int16_t)h35k_clamp(raw->spacing, spacing_MIN, spacing_MAX);
  clamped[H35K_ULTRATAP_WEIGHTS] = (int16_t)h35k_clamp(raw->weights, weights_MIN, weights_MAX);
  clamped[H35K_ULTRATAP_PANS] = (int16_t)h35k_clamp(raw->pans, pans_MIN, pans_MAX);
  for (unsigned i = 0u; i < H35K_ULTRATAP_TAPS; i++) {
    clamped[H35K_ULTRATAP_TAP_DELAY1 + i] =
        (int16_t)h35k_clamp(raw->tap_delay[i], tap_delay_0_MIN, tap_delay_0_MAX);
    clamped[H35K_ULTRATAP_TAP_LEVEL1 + i] =
        (int16_t)h35k_clamp(raw->tap_level[i], tap_level_0_MIN, tap_level_0_MAX);
    clamped[H35K_ULTRATAP_PAN1 + i] = (int16_t)h35k_clamp(raw->pan[i], pan_0_MIN, pan_0_MAX);
  }
  for (unsigned i = 0u; i < H35K_ULTRATAP_ALLPASSES; i++) {
    clamped[H35K_ULTRATAP_ALLPASS1 + i] =
        (int16_t)h35k_clamp(raw->allpass[i], allpass_0_MIN, allpass_0_MAX);
  }
  clamped[H35K_ULTRATAP_FEEDBACK] = (int16_t)h35k_clamp(raw->feedback, feedback_MIN, feedback_MAX);
  clamped[H35K_ULTRATAP_FB_TAP] = (int16_t)h35k_clamp(raw->fb_tap, fb_tap_MIN, fb_tap_MAX);

  load_defaults(config);
  for (unsigned k = 0u; k < H35K_ULTRATAP_KNOBS; k++) {
    if (clamped[k] != config->raw[k]) {
      h35k_ultratap_apply_knob(config, k, clamped[k]);
    }
  }
  return 0;
}
