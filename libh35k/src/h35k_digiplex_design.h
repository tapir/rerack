/* Shared parameter conversions and timekeeper glide-pause timer for Long Digiplex
 * (109), Dual Digiplex (110), Swept Combs (105) and Swept Reverb (106).
 *
 * A delay send ($1B80) glides: base, glide rate, depth 0 and target, and arms the
 * timer. With Glide Enable off it jumps: base, current and target, nothing else.
 */
#ifndef H35K_DIGIPLEX_DESIGN_H
#define H35K_DIGIPLEX_DESIGN_H

#include <stdint.h>

enum { H35K_DIGIPLEX_DESIGN_LINES = 6, H35K_DIGIPLEX_DESIGN_SETTLE_TICKS = 30000 };

extern const int16_t h35k_digiplex_design_delay_coeff[16];

typedef struct {
  int16_t glide;
  int16_t delay[H35K_DIGIPLEX_DESIGN_LINES];
  int16_t depth[H35K_DIGIPLEX_DESIGN_LINES];
  int16_t rate[H35K_DIGIPLEX_DESIGN_LINES];
  int16_t delay_factor;
  int16_t rate_factor;
  int16_t depth_factor;
  int16_t glide_rate;
  int16_t glide_level;
  int16_t glide_time;
  int16_t max_delay;
  int16_t glide_idle; /* -1 = sweeping normally, 0 = gliding to new delay */
  int16_t countdown;
  int16_t timer_count;
  uint8_t timer_pending;
  uint8_t glide_off; /* Glide Enable off: a delay send jumps instead of gliding */
} h35k_digiplex_design_sweep;

int16_t h35k_digiplex_design_delay_word(uint16_t delay, int16_t coeff, int16_t factor);
int16_t h35k_digiplex_design_glide_internal(int glide_speed);
int16_t h35k_digiplex_design_glide_rate(int16_t internal);
int16_t h35k_digiplex_design_glide_time(int16_t internal, int16_t limit);
int16_t h35k_digiplex_design_feedback_word(int16_t feedback, int16_t factor);
int16_t h35k_digiplex_design_rate_scale(int16_t value);
int16_t h35k_digiplex_design_reverb_feedback(int16_t value);

void h35k_digiplex_design_sweep_init(h35k_digiplex_design_sweep *s, int16_t m_delay, int16_t m_rate,
                                     int16_t m_depth, const int16_t delay[6],
                                     const int16_t depth[6], const int16_t rate[6]);

void h35k_digiplex_design_sweep_apply_delay(h35k_digiplex_design_sweep *s, unsigned line,
                                            int16_t value, int16_t rate[6], int16_t base[6],
                                            int16_t depth[6], int16_t target[6],
                                            int16_t current[6]);

void h35k_digiplex_design_sweep_apply_m_delay(h35k_digiplex_design_sweep *s, int16_t value,
                                              int16_t rate[6], int16_t base[6], int16_t depth[6],
                                              int16_t target[6], int16_t current[6]);

void h35k_digiplex_design_sweep_apply_m_rate(h35k_digiplex_design_sweep *s, int16_t value,
                                             int16_t rate[6]);
void h35k_digiplex_design_sweep_apply_rate(h35k_digiplex_design_sweep *s, unsigned line,
                                           int16_t value, int16_t rate[6]);
void h35k_digiplex_design_sweep_apply_m_depth(h35k_digiplex_design_sweep *s, int16_t value,
                                              int16_t depth[6]);
void h35k_digiplex_design_sweep_apply_depth(h35k_digiplex_design_sweep *s, unsigned line,
                                            int16_t value, int16_t depth[6]);

/* Glide Enable (0 on, 1 off); it sends nothing, the next delay send reads it. */
void h35k_digiplex_design_sweep_apply_glide_enable(h35k_digiplex_design_sweep *s, int value);

void h35k_digiplex_design_sweep_apply_glide_speed(h35k_digiplex_design_sweep *s, int glide_speed,
                                                  int16_t rate[6], int16_t base[6],
                                                  int16_t depth[6], int16_t target[6],
                                                  int16_t current[6]);

void h35k_digiplex_design_sweep_tick(h35k_digiplex_design_sweep *s, int16_t ticks, int16_t rate[6],
                                     int16_t base[6], int16_t depth[6], int16_t target[6],
                                     int16_t current[6]);

void h35k_digiplex_design_sweep_settle(h35k_digiplex_design_sweep *s, int16_t rate[6],
                                       int16_t base[6], int16_t depth[6], int16_t target[6],
                                       int16_t current[6]);

#endif /* H35K_DIGIPLEX_DESIGN_H */
