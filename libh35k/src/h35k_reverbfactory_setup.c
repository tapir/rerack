#include "h35k_reverbfactory_setup.h"

#include "h35k_fixed_math.h"

#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_REVERBFACTORY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static const int16_t k_low_table[4][7][2] = {
    {{0, 0x7F17},
     {-4, 0x7F17},
     {-17, 0x7F17},
     {-36, 0x7F17},
     {-60, 0x7F17},
     {-86, 0x7F17},
     {-113, 0x7F17}},
    {{0, 0x7E33},
     {-9, 0x7E33},
     {-33, 0x7E33},
     {-71, 0x7E33},
     {-119, 0x7E33},
     {-172, 0x7E33},
     {-226, 0x7E33}},
    {{0, 0x7C73},
     {-17, 0x7C73},
     {-66, 0x7C73},
     {-143, 0x7C73},
     {-238, 0x7C73},
     {-345, 0x7C73},
     {-453, 0x7C73}},
    {{0, 0x7918},
     {-34, 0x7918},
     {-133, 0x7918},
     {-285, 0x7918},
     {-477, 0x7918},
     {-689, 0x7918},
     {-905, 0x7918}},
};

static const int16_t k_high_table[4][7][3] = {
    {{0x0000, 0x639D, 0x7FFF},
     {0x0098, 0x639D, 0x7D54},
     {0x024E, 0x639D, 0x759C},
     {0x04F4, 0x639D, 0x69A8},
     {0x0847, 0x639D, 0x5AAB},
     {0x0BF8, 0x639D, 0x4A08},
     {0x0FB8, 0x639D, 0x391B}},
    {{0x0000, 0x5188, 0x7FFF},
     {0x0117, 0x5188, 0x7CFF},
     {0x043E, 0x5188, 0x7450},
     {0x091F, 0x5188, 0x66DF},
     {0x0F3E, 0x5188, 0x5603},
     {0x1609, 0x5188, 0x434D},
     {0x1CF1, 0x5188, 0x3044}},
    {{0x0000, 0x3BD1, 0x7FFF},
     {0x01F4, 0x3BD1, 0x7C54},
     {0x079A, 0x3BD1, 0x71B9},
     {0x105A, 0x3BD1, 0x614C},
     {0x1B53, 0x3BD1, 0x4CB4},
     {0x2780, 0x3BD1, 0x35D7},
     {0x33E3, 0x3BD1, 0x1E96}},
    {{0x0000, 0x2F3C, 0x7FFF},
     {0x02BC, 0x2F3C, 0x7BAA},
     {0x0AA4, 0x2F3C, 0x6F22},
     {0x16E3, 0x2F3C, 0x5BBA},
     {0x263D, 0x2F3C, 0x4364},
     {0x3748, 0x2F3C, 0x2861},
     {0x489E, 0x2F3C, 0x0CE8}},
};

static void eq_coeffs(int16_t out[5], int low_freq, int low_db, int high_freq, int high_db,
                      int16_t gain) {
  const int16_t *low = k_low_table[low_freq][-low_db];
  const int16_t *high = k_high_table[high_freq][-high_db];

  out[0] = (int16_t)((uint16_t)low[0] << 1);
  out[1] = low[1];
  out[2] = h35k_add_i16(h35k_q15_mul(high[0], gain), (int16_t)-0x7FFF);
  out[3] = high[1];
  out[4] = h35k_q15_mul(high[2], gain);
}

int h35k_reverbfactory_setup_config(const h35k_reverbfactory_setup_raw *raw,
                                    h35k_reverbfactory_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }

  const int predelay = h35k_clamp(raw->predelay, predelay_MIN, predelay_MAX);
  const int on_decay = h35k_clamp(raw->on_decay, on_decay_MIN, on_decay_MAX);
  const int off_decay = h35k_clamp(raw->off_decay, off_decay_MIN, off_decay_MAX);
  const int gate_time = h35k_clamp(raw->gate_time, gate_time_MIN, gate_time_MAX);
  const int mix = h35k_clamp(raw->mix, mix_MIN, mix_MAX);
  const int on_low_freq = h35k_clamp(raw->on_low_freq, on_low_freq_MIN, on_low_freq_MAX);
  const int on_low_db = h35k_clamp(raw->on_low_db, on_low_db_MIN, on_low_db_MAX);
  const int on_high_freq = h35k_clamp(raw->on_high_freq, on_high_freq_MIN, on_high_freq_MAX);
  const int on_high_db = h35k_clamp(raw->on_high_db, on_high_db_MIN, on_high_db_MAX);
  const int off_low_freq = h35k_clamp(raw->off_low_freq, off_low_freq_MIN, off_low_freq_MAX);
  const int off_low_db = h35k_clamp(raw->off_low_db, off_low_db_MIN, off_low_db_MAX);
  const int off_high_freq = h35k_clamp(raw->off_high_freq, off_high_freq_MIN, off_high_freq_MAX);
  const int off_high_db = h35k_clamp(raw->off_high_db, off_high_db_MIN, off_high_db_MAX);
  const int speed = h35k_clamp(raw->speed, speed_MIN, speed_MAX);
  const int threshold = h35k_clamp(raw->threshold, threshold_MIN, threshold_MAX);
  const int enable = h35k_clamp(raw->enable, enable_MIN, enable_MAX);

  memset(config, 0, sizeof *config);

  eq_coeffs(config->on_eq, on_low_freq, on_low_db, on_high_freq, on_high_db,
            h35k_decay_table[on_decay]);
  eq_coeffs(config->off_eq, off_low_freq, off_low_db, off_high_freq, off_high_db,
            h35k_decay_table[off_decay]);

  const int16_t th_shaped = h35k_q15_mul((int16_t)threshold, 26541);
  const int16_t th_sum = h35k_add_i16((int16_t)threshold, th_shaped);
  config->threshold = h35k_mul_u16_lo(th_sum, th_sum);
  config->speed_decay = (int16_t)(0x7FFF - speed);
  config->gate_ticks = h35k_mul_u16_lo((int16_t)gate_time, 68);
  config->gate_enable = (uint8_t)enable;

  /* The six delay knobs map to the tank's scrambled order: 1, 4, 5, 6, 2, 3. */
  static const unsigned k_tank_order[H35K_REVERBFACTORY_LINES] = {0u, 3u, 4u, 5u, 1u, 2u};
  for (unsigned i = 0u; i < H35K_REVERBFACTORY_LINES; i++) {
    config->line_delay[i] =
        (uint16_t)h35k_clamp(raw->delay[k_tank_order[i]], delay_0_MIN, delay_0_MAX);
  }
  config->predelay = (uint16_t)(44 * predelay + 1);

  h35k_mix_codes(mix, &config->mix_dry[0], &config->mix_wet[0]);
  h35k_mix_codes(mix, &config->mix_dry[1], &config->mix_wet[1]);
  return 0;
}
