#include "h35k_digiplex_design.h"

#include "h35k_fixed_math.h"

#include <stddef.h>

const int16_t h35k_digiplex_design_delay_coeff[16] = {
    0x002F, 0x000D, 0x0005, 0x0001, 0x0017, 0x0011, 0x0025, 0x0029,
    0x000B, 0x0007, 0x001F, 0x0013, 0x001D, 0x0001, 0x0002, 0x0000,
};

int16_t h35k_digiplex_design_delay_word(uint16_t delay, int16_t coeff, int16_t factor) {
  const int16_t scaled = h35k_mul_u16_lo((int16_t)delay, 44);
  return h35k_add_i16(h35k_q15_mul(scaled, factor), coeff);
}

int16_t h35k_digiplex_design_glide_internal(int glide_speed) {
  const int16_t nrpn = (int16_t)(glide_speed * 50);
  const uint16_t value = (uint16_t)((unsigned)nrpn & 0x3FFFu);
  const int16_t raw = (value & 0x2000u) != 0u ? (int16_t)((int32_t)value - 0x4000) : (int16_t)value;
  uint16_t internal = (uint16_t)(((unsigned)(uint16_t)raw << 1) & 0x7FFFu);

  if (internal >= 10000u) {
    internal = 10000u;
  }
  return (int16_t)internal;
}

int16_t h35k_digiplex_design_glide_rate(int16_t internal) {
  return h35k_add_i16(h35k_mul_u16_lo(internal, 3), h35k_q15_mul(internal, 9067));
}

int16_t h35k_digiplex_design_glide_time(int16_t internal, int16_t limit) {
  const int16_t acc = internal < 100 ? 270 : 27000;
  const int16_t quotient = (int16_t)(internal == 0 ? -1 : acc / internal);

  return h35k_mul_u16_lo(quotient, limit);
}

int16_t h35k_digiplex_design_feedback_word(int16_t feedback, int16_t factor) {
  return h35k_q15_mul(h35k_percent_q15_low(feedback), factor);
}

int16_t h35k_digiplex_design_rate_scale(int16_t value) {
  return h35k_add_i16(h35k_mul_u16_lo(value, 327), h35k_q15_mul(value, 21954));
}

int16_t h35k_digiplex_design_reverb_feedback(int16_t value) {
  return h35k_add_i16(h35k_q15_mul_frac(value, 308), h35k_q15_mul(value, 30801));
}

static int16_t max_delay_of(const int16_t delay[6]) {
  int16_t max = delay[0];
  for (unsigned i = 1u; i < 6u; i++) {
    if (delay[i] > max) {
      max = delay[i];
    }
  }
  return max;
}

static int16_t line_delay_word(const h35k_digiplex_design_sweep *s, unsigned line) {
  return h35k_digiplex_design_delay_word((uint16_t)s->delay[line],
                                         h35k_digiplex_design_delay_coeff[line], s->delay_factor);
}

static int16_t line_rate_word(const h35k_digiplex_design_sweep *s, unsigned line) {
  return h35k_q15_mul(h35k_digiplex_design_rate_scale(s->rate[line]), s->rate_factor);
}

static int16_t line_depth_word(const h35k_digiplex_design_sweep *s, unsigned line) {
  return h35k_q15_mul(h35k_mul_u16_lo(s->depth[line], 44), s->depth_factor);
}

static void write_delay_line(h35k_digiplex_design_sweep *s, unsigned line, int16_t rate[6],
                             int16_t base[6], int16_t depth[6], int16_t target[6],
                             int16_t current[6]) {
  const int16_t word = line_delay_word(s, line);

  base[line] = word;
  if (s->glide_off != 0u) {
    current[line] = word;
    target[line] = word;
    return;
  }
  rate[line] = s->glide_rate;
  depth[line] = 0;
  s->countdown = s->glide_level;
  s->glide_idle = 0;
  target[line] = word;
}

static void write_all_delay_lines(h35k_digiplex_design_sweep *s, int16_t rate[6], int16_t base[6],
                                  int16_t depth[6], int16_t target[6], int16_t current[6]) {
  for (unsigned i = 0u; i < 6u; i++) {
    write_delay_line(s, i, rate, base, depth, target, current);
  }
  if (s->glide_off == 0u) {
    s->timer_count = s->glide_time;
    s->timer_pending = 1u;
  }
}

static void update_glide_params(h35k_digiplex_design_sweep *s, int16_t rate[6], int16_t base[6],
                                int16_t depth[6], int16_t target[6], int16_t current[6]) {
  s->glide_rate = h35k_digiplex_design_glide_rate(s->glide);
  s->glide_level = s->glide < 100 ? 100 : 0;
  s->glide_time = h35k_digiplex_design_glide_time(s->glide, s->max_delay);
  if (s->glide_idle == -1) {
    return;
  }
  s->countdown = s->glide_level;
  s->timer_count = s->glide_time;
  s->timer_pending = 1u;
  write_all_delay_lines(s, rate, base, depth, target, current);
}

void h35k_digiplex_design_sweep_init(h35k_digiplex_design_sweep *s, int16_t m_delay, int16_t m_rate,
                                     int16_t m_depth, const int16_t delay[6],
                                     const int16_t depth[6], const int16_t rate[6]) {
  *s = (h35k_digiplex_design_sweep){0};
  s->glide = 2000;
  for (unsigned i = 0u; i < 6u; i++) {
    s->delay[i] = delay[i];
    s->depth[i] = depth[i];
    s->rate[i] = rate[i];
  }
  s->glide_rate = h35k_digiplex_design_glide_rate(s->glide);
  s->glide_level = s->glide < 100 ? 100 : 0;
  s->depth_factor = h35k_mul_u16_lo(m_depth, 327);
  s->rate_factor = h35k_digiplex_design_rate_scale(m_rate);
  s->delay_factor = h35k_mul_u16_lo(m_delay, 327);
  s->max_delay = max_delay_of(delay);
  s->glide_time = h35k_digiplex_design_glide_time(s->glide, s->max_delay);
  s->glide_idle = -1;
}

void h35k_digiplex_design_sweep_tick(h35k_digiplex_design_sweep *s, int16_t ticks, int16_t rate[6],
                                     int16_t base[6], int16_t depth[6], int16_t target[6],
                                     int16_t current[6]) {
  if (s->timer_pending == 0u) {
    return;
  }
  if (s->timer_count > ticks) {
    s->timer_count = (int16_t)(s->timer_count - ticks);
    return;
  }
  s->timer_pending = 0u;
  if (s->countdown > 0) {
    s->countdown = (int16_t)(s->countdown - 1);
    return;
  }
  s->glide_idle = -1;
  for (unsigned i = 0u; i < 6u; i++) {
    rate[i] = line_rate_word(s, i);
    depth[i] = line_depth_word(s, i);
  }
  s->max_delay = max_delay_of(s->delay);
  update_glide_params(s, rate, base, depth, target, current);
}

void h35k_digiplex_design_sweep_apply_delay(h35k_digiplex_design_sweep *s, unsigned line,
                                            int16_t value, int16_t rate[6], int16_t base[6],
                                            int16_t depth[6], int16_t target[6],
                                            int16_t current[6]) {
  s->delay[line] = value;
  write_delay_line(s, line, rate, base, depth, target, current);
  if (s->glide_off == 0u) {
    s->timer_count = s->glide_time;
    s->timer_pending = 1u;
  }
  h35k_digiplex_design_sweep_tick(s, 0, rate, base, depth, target, current);
}

void h35k_digiplex_design_sweep_apply_m_delay(h35k_digiplex_design_sweep *s, int16_t value,
                                              int16_t rate[6], int16_t base[6], int16_t depth[6],
                                              int16_t target[6], int16_t current[6]) {
  s->delay_factor = h35k_mul_u16_lo(value, 327);
  write_all_delay_lines(s, rate, base, depth, target, current);
  h35k_digiplex_design_sweep_tick(s, 0, rate, base, depth, target, current);
}

void h35k_digiplex_design_sweep_apply_m_rate(h35k_digiplex_design_sweep *s, int16_t value,
                                             int16_t rate[6]) {
  s->rate_factor = h35k_digiplex_design_rate_scale(value);
  if (s->glide_idle != 0) {
    for (unsigned i = 0u; i < 6u; i++) {
      rate[i] = line_rate_word(s, i);
    }
  }
}

void h35k_digiplex_design_sweep_apply_rate(h35k_digiplex_design_sweep *s, unsigned line,
                                           int16_t value, int16_t rate[6]) {
  s->rate[line] = value;
  if (s->glide_idle != 0) {
    rate[line] = line_rate_word(s, line);
  }
}

void h35k_digiplex_design_sweep_apply_m_depth(h35k_digiplex_design_sweep *s, int16_t value,
                                              int16_t depth[6]) {
  s->depth_factor = h35k_mul_u16_lo(value, 327);
  if (s->glide_idle != 0) {
    for (unsigned i = 0u; i < 6u; i++) {
      depth[i] = line_depth_word(s, i);
    }
  }
}

void h35k_digiplex_design_sweep_apply_depth(h35k_digiplex_design_sweep *s, unsigned line,
                                            int16_t value, int16_t depth[6]) {
  s->depth[line] = value;
  if (s->glide_idle != 0) {
    depth[line] = line_depth_word(s, line);
  }
}

void h35k_digiplex_design_sweep_apply_glide_enable(h35k_digiplex_design_sweep *s, int value) {
  s->glide_off = value != 0 ? 1u : 0u;
}

void h35k_digiplex_design_sweep_apply_glide_speed(h35k_digiplex_design_sweep *s, int glide_speed,
                                                  int16_t rate[6], int16_t base[6],
                                                  int16_t depth[6], int16_t target[6],
                                                  int16_t current[6]) {
  s->glide = h35k_digiplex_design_glide_internal(glide_speed);
  update_glide_params(s, rate, base, depth, target, current);
  h35k_digiplex_design_sweep_tick(s, 0, rate, base, depth, target, current);
}

void h35k_digiplex_design_sweep_settle(h35k_digiplex_design_sweep *s, int16_t rate[6],
                                       int16_t base[6], int16_t depth[6], int16_t target[6],
                                       int16_t current[6]) {
  for (unsigned tick = 0u; tick < H35K_DIGIPLEX_DESIGN_SETTLE_TICKS && s->timer_pending != 0u;
       tick++) {
    h35k_digiplex_design_sweep_tick(s, 1, rate, base, depth, target, current);
  }
}
