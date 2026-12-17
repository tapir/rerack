#include "h35k_denseroom_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_DENSEROOM_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static int16_t inverted(int16_t value) { return (int16_t)(0x7FFFu - (uint16_t)value); }

static int16_t squared_complement(int16_t value) { return inverted(h35k_q15_mul(value, value)); }

int h35k_denseroom_setup_config(const h35k_denseroom_setup_raw *raw,
                                h35k_denseroom_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int predelay = h35k_clamp(raw->predelay, predelay_MIN, predelay_MAX);
  const int rev_time = h35k_clamp(raw->rev_time, rev_time_MIN, rev_time_MAX);
  const int high_cut = h35k_clamp(raw->high_cut, high_cut_MIN, high_cut_MAX);
  const int size = h35k_clamp(raw->size, size_MIN, size_MAX);
  const int position = h35k_clamp(raw->position, position_MIN, position_MAX);
  const int pan = h35k_clamp(raw->pan, pan_MIN, pan_MAX);
  const int early_mix = h35k_clamp(raw->early_mix, early_mix_MIN, early_mix_MAX);
  const int diffusion = h35k_clamp(raw->diffusion, diffusion_MIN, diffusion_MAX);
  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);

  memset(config, 0, sizeof *config);

  const int16_t cut = (int16_t)(h35k_percent_q15((int16_t)high_cut) >> 1);
  config->high_cut = cut;
  config->decay = h35k_q15_mul(h35k_decay_table[rev_time], inverted(cut));

  const int16_t position_gain = h35k_percent_q15((int16_t)(4 * (position + 2)));
  const int16_t position_loss = inverted(position_gain);

  const int16_t pan_curve = h35k_percent_q15((int16_t)(5 * pan));
  const int16_t pan_r = squared_complement(inverted(pan_curve));
  const int16_t pan_l = squared_complement(pan_curve);

  const int16_t early_curve = h35k_percent_q15((int16_t)early_mix);
  const int16_t early_back = squared_complement(inverted(early_curve));
  const int16_t early_front = squared_complement(early_curve);

  const int16_t front = h35k_q15_mul(early_front, position_loss);
  const int16_t back = h35k_q15_mul(early_back, position_loss);
  config->front_gain[1] = h35k_q15_mul(front, pan_r);
  config->front_gain[0] = h35k_q15_mul(front, pan_l);
  config->back_gain[1] = h35k_q15_mul(back, pan_r);
  config->back_gain[0] = h35k_q15_mul(back, pan_l);

  const int16_t size_scale = h35k_scale_q15((int16_t)size);
  const int16_t diffusion_gain = h35k_percent_q15((int16_t)diffusion);

  /* Every line shares the first line's window. */
  for (unsigned i = 0u; i < H35K_DENSEROOM_LINES; i++) {
    const int line_delay = h35k_clamp(raw->delay[i], delay_0_MIN, delay_0_MAX);
    const int line_pan = h35k_clamp(raw->pan_line[i], pan_line_0_MIN, pan_line_0_MAX);
    const int line_level = h35k_clamp(raw->level[i], level_0_MIN, level_0_MAX);
    const int16_t lpan = h35k_percent_q15((int16_t)(5 * line_pan));
    const int16_t llevel = h35k_percent_q15((int16_t)line_level);
    const int16_t gain = h35k_q15_mul(position_gain, llevel);
    const int16_t gain_r = h35k_q15_mul(gain, lpan);

    config->line_delay[i] = (uint16_t)h35k_q15_mul((int16_t)line_delay, size_scale);
    config->tap_gain_r[i] = gain_r;
    config->tap_gain_l[i] = h35k_add_i16(gain, (int16_t)(0u - (uint16_t)gain_r));
  }

  config->predelay = (uint16_t)h35k_add_i16(h35k_mul_u16_lo((int16_t)predelay, 44), 1);

  for (unsigned i = 0u; i < H35K_DENSEROOM_ALLPASSES; i++) {
    const int ap_delay = h35k_clamp(raw->ap_delay[i], ap_delay_0_MIN, ap_delay_0_MAX);
    const int ap_gain = h35k_clamp(raw->ap_gain[i], ap_gain_0_MIN, ap_gain_0_MAX);

    config->ap_delay[i] = (uint16_t)h35k_q15_mul((int16_t)ap_delay, size_scale);
    config->ap_gain[i] = h35k_q15_mul(h35k_scale_q15((int16_t)ap_gain), diffusion_gain);
  }

  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
