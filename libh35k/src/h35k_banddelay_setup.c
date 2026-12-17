#include "h35k_banddelay_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_BANDDELAY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static const int16_t k_freq_table[102] = {
    0x0026, 0x0029, 0x002C, 0x0030, 0x0033, 0x0037, 0x003B, 0x0040, 0x0045, 0x004A, 0x0050, 0x0056,
    0x005D, 0x0064, 0x006B, 0x0074, 0x007D, 0x0086, 0x0090, 0x009C, 0x00A7, 0x00B4, 0x00C2, 0x00D1,
    0x00E1, 0x00F2, 0x0105, 0x0119, 0x012F, 0x0146, 0x015F, 0x017A, 0x0197, 0x01B6, 0x01D7, 0x01FC,
    0x0223, 0x024D, 0x027A, 0x02AA, 0x02DF, 0x0317, 0x0354, 0x0395, 0x03DC, 0x0427, 0x0479, 0x04D1,
    0x052F, 0x0595, 0x0603, 0x0679, 0x06F8, 0x0781, 0x0814, 0x08B3, 0x095E, 0x0A16, 0x0ADC, 0x0BB1,
    0x0C96, 0x0D8D, 0x0E97, 0x0FB5, 0x10EA, 0x1235, 0x139A, 0x151B, 0x16B8, 0x1875, 0x1A54, 0x1C57,
    0x1E81, 0x20D5, 0x2356, 0x2608, 0x28EC, 0x2C09, 0x2F60, 0x32F7, 0x36D1, 0x3AF3, 0x3F61, 0x4421,
    0x4938, 0x4EA9, 0x5479, 0x5AAE, 0x614C, 0x6856, 0x6FD0, 0x77BB, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
    0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x7FFF,
};

static uint16_t delay_samples(int16_t tenths) {
  const int16_t four = (int16_t)((uint16_t)tenths << 2);
  return (uint16_t)h35k_add_i16(h35k_add_i16(h35k_q15_mul(tenths, 13439), four), 1);
}

/* Every band shares the first band's window. */
static void setup_band(h35k_banddelay_band *out, const h35k_banddelay_setup_band *raw,
                       int global_cents, int16_t delay_scale, int16_t q_scale, int16_t pan_gain) {
  const int freq = h35k_clamp(raw->frequency, band_0_frequency_MIN, band_0_frequency_MAX);
  const int note = h35k_clamp(raw->note, band_0_note_MIN, band_0_note_MAX);
  const int q = h35k_clamp(raw->q, band_0_q_MIN, band_0_q_MAX);
  const int delay = h35k_clamp(raw->delay, band_0_delay_MIN, band_0_delay_MAX);
  const int output = h35k_clamp(raw->output, band_0_output_MIN, band_0_output_MAX);
  const int pan = h35k_clamp(raw->pan, band_0_pan_MIN, band_0_pan_MAX);

  int total_cents = h35k_clamp(freq + 100 * note, 0, 12800);
  total_cents = h35k_clamp(total_cents + global_cents, 0, 12800);
  out->freq = h35k_table_interp(k_freq_table, 8u, (int16_t)total_cents);

  const int16_t scaled_q = h35k_q15_mul((int16_t)q, q_scale);
  const int16_t q_hi = h35k_q15_mul(scaled_q, 25132);
  const int16_t q_lo = h35k_mul_u16_lo(scaled_q, 32);
  out->q = h35k_add_i16(h35k_add_i16(q_hi, q_lo), -32767);

  out->delay = delay_samples(h35k_q15_mul((int16_t)delay, delay_scale));

  if (output == 0) {
    out->gain_l = 0;
    out->gain_r = 0;
  } else {
    const int16_t level = h35k_q15_mul_frac((int16_t)output, 14);
    const int16_t centre = h35k_q15_mul_frac(level, 11);
    const int16_t offset = h35k_q15_mul_frac(level, (int16_t)(pan - 11));
    const int16_t side = h35k_q15_mul(offset, pan_gain);
    out->gain_r = h35k_add_i16(centre, side);
    out->gain_l = h35k_add_i16(centre, (int16_t)(0u - (uint16_t)side));
  }
}

int h35k_banddelay_setup_config(const h35k_banddelay_setup_raw *raw,
                                h35k_banddelay_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int16_t delay_scale = h35k_rate_q15((int16_t)h35k_clamp(raw->delay, delay_MIN, delay_MAX));
  const int global_cents = h35k_clamp(raw->frequency, frequency_MIN, frequency_MAX);
  const int16_t q_scale =
      h35k_rate_q15((int16_t)h35k_clamp(raw->q_factor, q_factor_MIN, q_factor_MAX));
  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  const int16_t pan_gain =
      h35k_q15_mul_frac((int16_t)h35k_clamp(raw->global_pan, global_pan_MIN, global_pan_MAX), 327);
  const int fb_delay = h35k_clamp(raw->feedback_delay, feedback_delay_MIN, feedback_delay_MAX);
  const int feedback = h35k_clamp(raw->feedback, feedback_MIN, feedback_MAX);

  memset(config, 0, sizeof *config);

  for (unsigned i = 0u; i < H35K_BANDDELAY_BANDS; i++) {
    setup_band(&config->band[i], &raw->band[i], global_cents, delay_scale, q_scale, pan_gain);
  }

  config->feedback_delay = delay_samples((int16_t)fb_delay);
  config->feedback = h35k_rate_q15((int16_t)feedback);

  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
