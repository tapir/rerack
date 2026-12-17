#include "h35k_stringmodeller_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_STRINGMODELLER_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static const int16_t k_decay_curve[101] = {
    1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     1,     3576,  6761,
    9598,  12126, 14378, 16384, 18172, 19765, 21183, 22447, 23573, 24576, 25470, 26267, 26976,
    27608, 28171, 28672, 29119, 29518, 29872, 30188, 30470, 30720, 30944, 31143, 31320, 31478,
    31619, 31744, 31856, 31956, 32044, 32123, 32194, 32256, 32312, 32362, 32406, 32446, 32481,
    32512, 32540, 32565, 32587, 32607, 32625, 32640, 32654, 32667, 32678, 32688, 32697, 32704,
    32711, 32718, 32723, 32728, 32733, 32736, 32740, 32743, 32746, 32748, 32751, 32752, 32754,
    32756, 32757, 32758, 32760, 32760, 32761, 32762, 32763, 32763, 32764, 32764, 32765, 32765,
    32766, 32766, 32766, 32766, 32767, 32767, 32767, 32767, 32767, 32767,
};

static const int16_t k_bright_side[101] = {
    0,     324,   643,   954,   1260,  1560,  1855,  2144,  2427,  2706,  2979,  3247,  3511,
    3770,  4024,  4274,  4520,  4761,  4999,  5232,  5461,  5687,  5909,  6127,  6342,  6554,
    6762,  6966,  7168,  7366,  7562,  7754,  7944,  8130,  8314,  8495,  8674,  8850,  9023,
    9194,  9362,  9528,  9692,  9853,  10012, 10169, 10324, 10477, 10627, 10776, 10923, 11067,
    11210, 11351, 11490, 11627, 11763, 11897, 12029, 12159, 12288, 12415, 12541, 12665, 12788,
    12909, 13028, 13146, 13263, 13379, 13493, 13605, 13717, 13827, 13936, 14043, 14150, 14255,
    14359, 14462, 14564, 14664, 14764, 14862, 14959, 15056, 15151, 15245, 15338, 15430, 15522,
    15612, 15701, 15790, 15877, 15964, 16050, 16134, 16219, 16302, 16384,
};

static const int16_t k_bright_center[101] = {
    32767, 32444, 32125, 31814, 31508, 31208, 30913, 30624, 30341, 30062, 29789, 29521, 29257,
    28998, 28744, 28494, 28248, 28007, 27769, 27536, 27307, 27081, 26859, 26641, 26426, 26214,
    26006, 25802, 25600, 25402, 25206, 25014, 24824, 24638, 24454, 24273, 24094, 23918, 23745,
    23574, 23406, 23240, 23076, 22915, 22756, 22599, 22444, 22291, 22141, 21992, 21845, 21701,
    21558, 21417, 21278, 21141, 21005, 20871, 20739, 20609, 20480, 20353, 20227, 20103, 19980,
    19859, 19740, 19622, 19505, 19389, 19275, 19163, 19051, 18941, 18832, 18725, 18618, 18513,
    18409, 18306, 18204, 18104, 18004, 17906, 17809, 17712, 17617, 17523, 17430, 17338, 17246,
    17156, 17067, 16978, 16891, 16804, 16718, 16634, 16549, 16466, 16384,
};

static const int16_t k_gate_curve[101] = {
    1,     1,     1,     1,     1,     1,     2,     2,     2,     2,     3,     3,     4,
    4,     5,     5,     6,     7,     8,     8,     10,    11,    12,    14,    16,    17,
    20,    22,    25,    28,    32,    35,    40,    45,    50,    57,    64,    71,    80,
    90,    101,   114,   128,   143,   161,   181,   203,   228,   256,   287,   322,   362,
    406,   456,   512,   574,   645,   724,   812,   912,   1024,  1149,  1290,  1448,  1625,
    1824,  2048,  2298,  2580,  2896,  3250,  3649,  4096,  4597,  5160,  5792,  6501,  7298,
    8192,  9195,  10321, 11585, 13003, 14596, 16384, 18390, 20642, 23170, 26007, 29192, 32767,
    32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767, 32767,
};

static const int16_t k_filtq_curve[101] = {
    -32767, -32439, -32111, -31783, -31456, -31128, -30800, -30473, -30145, -29817, -29490, -29162,
    -28834, -28507, -28179, -27851, -27524, -27196, -26868, -26541, -26213, -25885, -25558, -25230,
    -24902, -24575, -24247, -23919, -23592, -23264, -22936, -22609, -22281, -21953, -21626, -21298,
    -20970, -20643, -20315, -19987, -19660, -19332, -19004, -18677, -18349, -18021, -17694, -17366,
    -17038, -16711, -16383, -16055, -15728, -15400, -15072, -14745, -14417, -14089, -13762, -13434,
    -13106, -12779, -12451, -12123, -11796, -11468, -11140, -10813, -10485, -10157, -9830,  -9502,
    -9174,  -8847,  -8519,  -8191,  -7864,  -7536,  -7208,  -6881,  -6553,  -6225,  -5898,  -5570,
    -5242,  -4915,  -4587,  -4259,  -3932,  -3604,  -3276,  -2949,  -2621,  -2293,  -1966,  -1638,
    -1310,  -983,   -655,   -327,   0,
};

static const int16_t k_pitch_table[17] = {
    21573, 20362, 19219, 18141, 17122, 16161, 15254, 14398, 13589,
    12827, 12107, 11427, 10785, 10180, 9608,  9069,  8560,
};

static const int16_t k_freq_table[129] = {
    128,   133,   139,   145,   152,   159,   166,   173,   181,   189,   197,   206,   215,
    224,   234,   244,   255,   267,   278,   291,   304,   317,   331,   346,   361,   377,
    394,   411,   429,   448,   468,   489,   511,   533,   557,   581,   607,   634,   662,
    692,   722,   754,   787,   822,   859,   897,   936,   978,   1021,  1066,  1114,  1163,
    1214,  1268,  1324,  1383,  1444,  1508,  1575,  1645,  1717,  1793,  1873,  1956,  2042,
    2133,  2227,  2326,  2428,  2536,  2648,  2765,  2888,  3015,  3149,  3288,  3434,  3585,
    3744,  3910,  4082,  4263,  4451,  4648,  4854,  5068,  5292,  5526,  5770,  6024,  6290,
    6568,  6858,  7160,  7476,  7805,  8149,  8508,  8882,  9273,  9680,  10106, 10549, 11012,
    11495, 11998, 12523, 13070, 13640, 14234, 14854, 15499, 16171, 16872, 17600, 18359, 19148,
    19970, 20823, 21711, 22633, 23590, 24584, 25614, 26683, 27789, 28935, 30119, 31343,
};

static uint8_t scale_byte(int16_t raw_value) {
  const int16_t prod = h35k_q15_mul_frac(raw_value, 100);
  return (uint8_t)((uint16_t)h35k_rate_q15(prod) >> 8);
}

static int scale_term(uint8_t scale, uint8_t ctrl) {
  const uint8_t centered = (uint8_t)(((unsigned)ctrl << 1) - 127u);
  const int sa = (scale & 0x80u) != 0u ? -(int)(256u - scale) : (int)scale;
  const int sb = (centered & 0x80u) != 0u ? -(int)(256u - centered) : (int)centered;
  const int prod = sa * sb;
  int hi = prod / 256;

  if (prod < 0 && prod % 256 != 0) {
    hi--;
  }
  hi &= 0xFF;
  return (hi & 0x80 ? hi - 256 : hi) * 4;
}

static int scale_blend(int base, uint8_t k_scale, uint8_t v_scale, uint8_t note_hi,
                       uint8_t velocity) {
  return h35k_clamp(base + scale_term(v_scale, velocity) + scale_term(k_scale, note_hi), 0, 100);
}

static void voice_update_fir(h35k_stringmodeller_config *params, unsigned v) {
  h35k_stringmodeller_voice_params *vp = &params->voice[v];
  const uint8_t note_hi = (uint8_t)(vp->note_256 >> 8);
  const int use_release = params->raw[H35K_STRINGMODELLER_SUSTAIN] == 0;
  const int decay_base = use_release ? params->raw[H35K_STRINGMODELLER_RELEASE]
                                     : params->raw[H35K_STRINGMODELLER_DECAY];
  const uint8_t decay_ks = use_release ? params->k_release : params->k_decay;
  const uint8_t decay_vs = use_release ? 0u : params->v_decay;
  const int decay_idx = scale_blend(decay_base, decay_ks, decay_vs, note_hi, vp->velocity);
  const int16_t decay_gain = k_decay_curve[decay_idx];
  const int bright_idx =
      100 - scale_blend(params->raw[H35K_STRINGMODELLER_BRIGHT], params->k_bright, params->v_bright,
                        note_hi, vp->velocity);
  const int16_t side = h35k_q15_mul(k_bright_side[bright_idx], decay_gain);
  const int16_t center = h35k_q15_mul(k_bright_center[bright_idx], decay_gain);
  const int16_t taps[6] = {0, side, center, center, side, 0};

  for (unsigned i = 0u; i < 5u; i++) {
    vp->fir[i] =
        h35k_add_i16(taps[i + 1u], h35k_q15_mul((int16_t)(taps[i] - taps[i + 1u]), vp->pitch_frac));
  }
}

static void voice_update_pitch(h35k_stringmodeller_config *params, unsigned v) {
  h35k_stringmodeller_voice_params *vp = &params->voice[v];
  int note_256 = ((int)vp->note << 8) + (int)params->pitch_256;

  if (note_256 < 0) {
    note_256 = params->pitch_256 < 0 ? 0 : 0x7F00;
  }
  vp->note_256 = (uint16_t)note_256;

  const unsigned note_hi = (vp->note_256 >> 8) & 0xFFu;
  const unsigned note_lo = vp->note_256 & 0xFFu;
  const unsigned octave = note_hi / 12u;
  const unsigned semitone = note_hi % 12u;
  const int16_t phase = (int16_t)((uint16_t)(((semitone << 8) | note_lo) << 3));
  const int16_t period = h35k_table_interp(k_pitch_table, 4u, phase);
  const uint32_t shifted = ((uint32_t)(uint16_t)period << 16) >> (octave + 2u);
  const int high = (int)(shifted >> 16);
  const int half_low = (int)((shifted & 0xFFFFu) >> 1);
  int delay;

  if (half_low >= 0x3FFF) {
    vp->pitch_frac = (int16_t)(half_low - 0x3FFF);
    delay = high - 2;
  } else {
    vp->pitch_frac = (int16_t)(half_low + 0x3FFF);
    delay = high - 3;
  }
  vp->delay = (uint16_t)(delay <= 0 ? 1 : delay);
  voice_update_fir(params, v);
}

static void voice_update_gate_step(h35k_stringmodeller_config *params, unsigned v) {
  h35k_stringmodeller_voice_params *vp = &params->voice[v];

  if (params->raw[H35K_STRINGMODELLER_GATE_MODE] != 0) {
    vp->gate_step = 0;
  } else {
    const uint8_t note_hi = (uint8_t)(vp->note_256 >> 8);
    const int b = 101 - scale_blend(params->raw[H35K_STRINGMODELLER_GATE], params->k_gate,
                                    params->v_gate, note_hi, vp->velocity);
    int step = b >= 101 ? k_gate_curve[0] : k_gate_curve[b];
    vp->gate_attack = (uint8_t)b;
    if (step == 0) {
      step = 1;
    }
    vp->gate_step = (int16_t)step;
  }
}

static void update_pitch_256(h35k_stringmodeller_config *params) {
  const int total =
      h35k_clamp(params->raw[H35K_STRINGMODELLER_PITCH] + params->raw[H35K_STRINGMODELLER_OFFSET],
                 -10000, 10000);
  params->pitch_256 = h35k_add_i16((int16_t)(2 * total), h35k_q15_mul((int16_t)total, 18349));
}

static void update_chorus(h35k_stringmodeller_config *params) {
  params->chorus_mix = h35k_rate_q15((int16_t)(100 * params->raw[H35K_STRINGMODELLER_CHORUS]));
  params->chorus_speed = (int16_t)(10 * params->raw[H35K_STRINGMODELLER_SPEED]);
  params->chorus_max_delay =
      (int16_t)(uint16_t)(100u + (unsigned)(0x8C * params->raw[H35K_STRINGMODELLER_DEPTH]));
}

static void load_defaults(h35k_stringmodeller_config *params) {
  static const int16_t k_default_raw[H35K_STRINGMODELLER_KNOBS] = {
      2400, 60, 60, 0, 40, 2, 0, 0, 9000, 0,  100, 0,  0,  0,  25, 100, 40, 8, 100, 0,
      0,    0,  0,  0, 0,  0, 0, 0, 26,   28, 30,  32, 34, 36, 0,  0,   0,  0, 0,   0,
  };
  static const uint16_t k_default_delay[H35K_STRINGMODELLER_VOICES] = {
      0x0129u, 0x0109u, 0x00EBu, 0x00D1u, 0x00BAu, 0x00A6u,
  };
  static const int16_t k_default_frac[H35K_STRINGMODELLER_VOICES] = {
      0x65FF, 0x0401, 0x6BFF, 0x69FF, 0x55FF, 0x0501,
  };
  static const int16_t k_default_fir[H35K_STRINGMODELLER_VOICES][5] = {
      {0x0000, 0x19EC, 0x7F9A, 0x65AE, 0x0000}, {0x0000, 0x7B9C, 0x7F9A, 0x03FE, 0x0000},
      {0x0000, 0x13F1, 0x7F9A, 0x6BA9, 0x0000}, {0x0000, 0x15EF, 0x7F9A, 0x69AB, 0x0000},
      {0x0000, 0x29E0, 0x7F9A, 0x55BA, 0x0000}, {0x0000, 0x7A9D, 0x7F9A, 0x04FD, 0x0000},
  };

  memset(params, 0, sizeof *params);
  memcpy(params->raw, k_default_raw, sizeof k_default_raw);
  params->noise_q = -32767;
  params->noise_freq = 0x4851;
  params->in_amt = 0x2000;
  params->chorus_speed = 0x0190;
  params->chorus_max_delay = 0x04C4;
  params->chorus_mix = 0x7FFF;
  params->pitch_256 = 6144;

  for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
    h35k_stringmodeller_voice_params *vp = &params->voice[v];
    vp->gate_level = 0x7FFF;
    vp->delay = k_default_delay[v];
    memcpy(vp->fir, k_default_fir[v], sizeof vp->fir);
    vp->gate_step = 0;
    vp->pitch_frac = k_default_frac[v];
    vp->note = (uint8_t)(26u + 2u * v);
    vp->note_256 = (uint16_t)(((unsigned)vp->note << 8) + 6144u);
    vp->velocity = 0u;
    vp->gate_attack = 61u;
  }

  h35k_mix_codes(100, &params->mix_dry[0], &params->mix_wet[0]);
  h35k_mix_codes(100, &params->mix_dry[1], &params->mix_wet[1]);
}

void h35k_stringmodeller_apply_knob(h35k_stringmodeller_config *params, unsigned knob,
                                    int16_t value, int16_t *live_gates) {
  params->raw[knob] = value;

  switch (knob) {
  case H35K_STRINGMODELLER_PITCH:
    update_pitch_256(params);
    for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
      voice_update_pitch(params, v);
    }
    break;
  case H35K_STRINGMODELLER_OFFSET:
    update_pitch_256(params);
    break;
  case H35K_STRINGMODELLER_DECAY:
  case H35K_STRINGMODELLER_RELEASE:
    for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
      voice_update_fir(params, v);
    }
    break;
  case H35K_STRINGMODELLER_SUSTAIN:
    if (value == 0) {
      for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
        voice_update_fir(params, v);
        if (params->raw[H35K_STRINGMODELLER_GATE_MODE] != 2) {
          params->voice[v].gate_level = 0;
          if (live_gates != NULL) {
            live_gates[v] = 0;
          }
        }
      }
    }
    break;
  case H35K_STRINGMODELLER_GATE_MODE: {
    const int factor = value == 2 ? 10 : 100;
    params->high_amt =
        h35k_rate_q15((int16_t)(params->raw[H35K_STRINGMODELLER_HIGH_AMOUNT] * factor));
    params->band_amt =
        h35k_rate_q15((int16_t)(params->raw[H35K_STRINGMODELLER_BAND_AMOUNT] * factor));
    params->low_amt =
        h35k_rate_q15((int16_t)(params->raw[H35K_STRINGMODELLER_LOW_AMOUNT] * factor));
    params->in_amt = h35k_rate_q15((int16_t)(params->raw[H35K_STRINGMODELLER_IN_AMOUNT] * 100));
    for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
      voice_update_gate_step(params, v);
      if (value == 1) {
        params->voice[v].gate_level = 0;
        if (live_gates != NULL) {
          live_gates[v] = 0;
        }
      } else if (value == 2) {
        const h35k_stringmodeller_voice_params *vp = &params->voice[v];
        const int base = (int)vp->gate_attack + (int)vp->gate_attack / 2 + 25;
        const int b = scale_blend(base, params->k_level, params->v_level,
                                  (uint8_t)(vp->note_256 >> 8), vp->velocity);
        const int16_t level = (int16_t)(-(int)k_filtq_curve[100 - b]);
        params->voice[v].gate_level = level;
        if (live_gates != NULL) {
          live_gates[v] = level;
        }
      }
    }
    break;
  }
  case H35K_STRINGMODELLER_NOISE_FREQUENCY:
    params->noise_freq = h35k_table_interp(k_freq_table, 7u, h35k_rate_q15(value));
    break;
  case H35K_STRINGMODELLER_NOISE_Q:
    params->noise_q = k_filtq_curve[value];
    break;
  case H35K_STRINGMODELLER_HIGH_AMOUNT:
    params->high_amt = h35k_rate_q15(
        (int16_t)(value * (params->raw[H35K_STRINGMODELLER_GATE_MODE] == 2 ? 10 : 100)));
    break;
  case H35K_STRINGMODELLER_BAND_AMOUNT:
    params->band_amt = h35k_rate_q15(
        (int16_t)(value * (params->raw[H35K_STRINGMODELLER_GATE_MODE] == 2 ? 10 : 100)));
    break;
  case H35K_STRINGMODELLER_LOW_AMOUNT:
    params->low_amt = h35k_rate_q15(
        (int16_t)(value * (params->raw[H35K_STRINGMODELLER_GATE_MODE] == 2 ? 10 : 100)));
    break;
  case H35K_STRINGMODELLER_IN_AMOUNT:
    params->in_amt = h35k_rate_q15((int16_t)(value * 100));
    break;
  case H35K_STRINGMODELLER_CHORUS:
  case H35K_STRINGMODELLER_SPEED:
  case H35K_STRINGMODELLER_DEPTH:
    update_chorus(params);
    break;
  case H35K_STRINGMODELLER_MIX:
    h35k_mix_codes(value, &params->mix_dry[0], &params->mix_wet[0]);
    h35k_mix_codes(value, &params->mix_dry[1], &params->mix_wet[1]);
    break;
  case H35K_STRINGMODELLER_K_DECAY:
    params->k_decay = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_K_GATE:
    params->k_gate = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_K_LEVEL:
    params->k_level = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_K_BRIGHT:
    params->k_bright = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_V_DECAY:
    params->v_decay = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_V_GATE:
    params->v_gate = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_V_LEVEL:
    params->v_level = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_V_BRIGHT:
    params->v_bright = scale_byte(value);
    break;
  case H35K_STRINGMODELLER_K_RELEASE:
    params->k_release = scale_byte(value);
    break;
  default:
    if (knob >= H35K_STRINGMODELLER_NOTE1 && knob < H35K_STRINGMODELLER_START1) {
      const unsigned v = knob - H35K_STRINGMODELLER_NOTE1;
      params->voice[v].note = (uint8_t)value;
      params->voice[v].velocity = (uint8_t)params->raw[H35K_STRINGMODELLER_START1 + v];
      voice_update_pitch(params, v);
      voice_update_gate_step(params, v);
    } else if (knob >= H35K_STRINGMODELLER_START1 && knob < H35K_STRINGMODELLER_KNOBS) {
      const unsigned v = knob - H35K_STRINGMODELLER_START1;
      params->voice[v].note = (uint8_t)params->raw[H35K_STRINGMODELLER_NOTE1 + v];
      params->voice[v].velocity = (uint8_t)value;
      voice_update_pitch(params, v);
      voice_update_gate_step(params, v);
    }
    break;
  }
}

int h35k_stringmodeller_setup_config(const h35k_stringmodeller_setup_raw *raw,
                                     h35k_stringmodeller_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  int16_t clamped[H35K_STRINGMODELLER_KNOBS] = {
      (int16_t)h35k_clamp(raw->pitch, pitch_MIN, pitch_MAX),
      (int16_t)h35k_clamp(raw->decay, decay_MIN, decay_MAX),
      (int16_t)h35k_clamp(raw->release, release_MIN, release_MAX),
      (int16_t)h35k_clamp(raw->sustain, sustain_MIN, sustain_MAX),
      (int16_t)h35k_clamp(raw->gate, gate_MIN, gate_MAX),
      (int16_t)h35k_clamp(raw->gate_mode, gate_mode_MIN, gate_mode_MAX),
      (int16_t)h35k_clamp(raw->hold, hold_MIN, hold_MAX),
      (int16_t)h35k_clamp(raw->offset, offset_MIN, offset_MAX),
      (int16_t)h35k_clamp(raw->noise_frequency, noise_frequency_MIN, noise_frequency_MAX),
      (int16_t)h35k_clamp(raw->noise_q, noise_q_MIN, noise_q_MAX),
      (int16_t)h35k_clamp(raw->bright, bright_MIN, bright_MAX),
      (int16_t)h35k_clamp(raw->high_amount, high_amount_MIN, high_amount_MAX),
      (int16_t)h35k_clamp(raw->band_amount, band_amount_MIN, band_amount_MAX),
      (int16_t)h35k_clamp(raw->low_amount, low_amount_MIN, low_amount_MAX),
      (int16_t)h35k_clamp(raw->in_amount, in_amount_MIN, in_amount_MAX),
      (int16_t)h35k_clamp(raw->chorus, chorus_MIN, chorus_MAX),
      (int16_t)h35k_clamp(raw->speed, speed_MIN, speed_MAX),
      (int16_t)h35k_clamp(raw->depth, depth_MIN, depth_MAX),
      (int16_t)h35k_clamp(raw->mix, mix_MIN, mix_MAX),
      (int16_t)h35k_clamp(raw->k_decay, k_decay_MIN, k_decay_MAX),
      (int16_t)h35k_clamp(raw->k_gate, k_gate_MIN, k_gate_MAX),
      (int16_t)h35k_clamp(raw->k_level, k_level_MIN, k_level_MAX),
      (int16_t)h35k_clamp(raw->k_bright, k_bright_MIN, k_bright_MAX),
      (int16_t)h35k_clamp(raw->v_decay, v_decay_MIN, v_decay_MAX),
      (int16_t)h35k_clamp(raw->v_gate, v_gate_MIN, v_gate_MAX),
      (int16_t)h35k_clamp(raw->v_level, v_level_MIN, v_level_MAX),
      (int16_t)h35k_clamp(raw->v_bright, v_bright_MIN, v_bright_MAX),
      (int16_t)h35k_clamp(raw->k_release, k_release_MIN, k_release_MAX),
  };
  for (unsigned v = 0u; v < H35K_STRINGMODELLER_VOICES; v++) {
    clamped[H35K_STRINGMODELLER_NOTE1 + v] =
        (int16_t)h35k_clamp(raw->note[v], note_0_MIN, note_0_MAX);
    clamped[H35K_STRINGMODELLER_START1 + v] =
        (int16_t)h35k_clamp(raw->start[v], start_0_MIN, start_0_MAX);
  }

  load_defaults(config);
  for (unsigned k = 0u; k < H35K_STRINGMODELLER_KNOBS; k++) {
    if (clamped[k] != config->raw[k]) {
      h35k_stringmodeller_apply_knob(config, k, clamped[k], NULL);
    }
  }
  return 0;
}
