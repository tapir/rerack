#include "dp4_lfo.h"

#include <math.h>

#include "dp4_base.h"
#include "dp4_esp_math.h"

#define PRODUCT_SHIFT 1u
#define WORD_MAX 8388607.0
#define WORD_MIN -8388608.0
#define TURN 18446744073709551616.0
#define QUARTER_TURN 4611686018427387904.0
#define CMR_V_NOT (DP4_ESP_CC_V | DP4_ESP_CC_NOT)

static const double k_pi = 3.14159265358979323846;
static const double k_two_pi = 6.28318530717958647692;

/* A register word as the kernel reads it into an ALU operand, and as it stores it. */
static int32_t operand(int32_t word) { return (int32_t)dp4_esp_word((uint32_t)word); }

static int32_t stored(int32_t word) { return dp4_esp_sext24((uint32_t)word); }

static int32_t product(int32_t c, int32_t d) {
  const int64_t full = (int64_t)c * d * 2;
  if (full >= DP4_ESP_MAC_LIMIT) {
    return (int32_t)DP4_ESP_WORD_MAX;
  }
  return dp4_esp_sext24((uint32_t)((uint64_t)full >> DP4_ESP_MAC_SHIFT));
}

/* One product, then a second that adds to it, read as MACH. */
static int32_t smooth_step(int32_t in, int32_t held, int32_t fb, int32_t smooth) {
  dp4_esp_mac mac = {0, 0};
  mac = dp4_esp_mac_step(mac, (uint32_t)in, (uint32_t)held, PRODUCT_SHIFT, false);
  mac = dp4_esp_mac_step(mac, (uint32_t)fb, (uint32_t)smooth, PRODUCT_SHIFT, true);
  return stored((int32_t)dp4_esp_mach(mac));
}

/* The accumulator's next word, and whether the clock fires under the flags of that add. */
static int32_t clock_step(int32_t phase, int32_t step, uint8_t cmr, bool *fires) {
  uint8_t flags = 0u;
  const int32_t next = stored(dp4_esp_add_raw(operand(step), operand(phase), &flags));
  *fires = !dp4_esp_skips(flags, cmr);
  return next;
}

static int64_t floor_div(int64_t numerator, int64_t denominator) {
  int64_t quotient = numerator / denominator;
  if (numerator % denominator != 0 && (numerator < 0) != (denominator < 0)) {
    quotient--;
  }
  return quotient;
}

static int32_t clamp_word(int64_t value) {
  if (value > (int64_t)DP4_ESP_WORD_MAX) {
    return (int32_t)DP4_ESP_WORD_MAX;
  }
  return value < -(int64_t)DP4_ESP_WORD_SIGN ? -(int32_t)DP4_ESP_WORD_SIGN : (int32_t)value;
}

/* The nearest word to a real, saturating, ties away from zero. */
static int32_t word_of(double value) {
  if (value >= WORD_MAX) {
    return (int32_t)DP4_ESP_WORD_MAX;
  }
  if (value <= WORD_MIN) {
    return -(int32_t)DP4_ESP_WORD_SIGN;
  }
  return (int32_t)(value < 0.0 ? value - 0.5 : value + 0.5);
}

/* The real functions the rule needs, on IEEE doubles with only + - * and /, so that a
 * result is the same wherever the compiler does not fuse multiply-adds, and no libm is
 * linked. Angles are kept as 64-bit fractions of a turn. */
static double sqrt_d(double x) {
  if (!(x > 0.0)) {
    return 0.0;
  }
  int scale = 0;
  while (x >= 1.0) {
    x *= 0.25;
    scale++;
  }
  while (x < 0.25) {
    x *= 4.0;
    scale--;
  }
  double y = 0.75;
  for (int iteration = 0; iteration < 7; iteration++) {
    y = 0.5 * (y + x / y);
  }
  for (; scale > 0; scale--) {
    y *= 2.0;
  }
  for (; scale < 0; scale++) {
    y *= 0.5;
  }
  return y;
}

/* atan of |t| <= 1: two halvings of the angle, then the series. */
static double atan_unit(double t) {
  t = t / (1.0 + sqrt_d(1.0 + t * t));
  t = t / (1.0 + sqrt_d(1.0 + t * t));
  const double z = t * t;
  double term = t;
  double sum = t;
  for (int i = 1; i < 12; i++) {
    term *= -z;
    sum += term / (2.0 * i + 1.0);
  }
  return 4.0 * sum;
}

static double atan2_d(double y, double x) {
  if (x == 0.0 && y == 0.0) {
    return 0.0;
  }
  const double ax = x < 0.0 ? -x : x;
  const double ay = y < 0.0 ? -y : y;
  if (ay <= ax) {
    const double angle = atan_unit(y / x);
    if (x < 0.0) {
      return y >= 0.0 ? angle + k_pi : angle - k_pi;
    }
    return angle;
  }
  return (y > 0.0 ? 0.5 * k_pi : -0.5 * k_pi) - atan_unit(x / y);
}

/* asin of |u| <= 0.5. */
static double asin_d(double u) {
  const double u2 = u * u;
  double coefficient = 1.0;
  double power = u;
  double sum = u;
  for (int n = 0; n < 40; n++) {
    coefficient *= (2.0 * n + 1.0) / (2.0 * n + 2.0);
    power *= u2;
    sum += coefficient * power / (2.0 * n + 3.0);
  }
  return sum;
}

/* exp of 0 <= x <= 8, by halving, the series and squaring. */
static double exp_d(double x) {
  x /= 64.0;
  double term = 1.0;
  double sum = 1.0;
  for (int i = 1; i < 14; i++) {
    term *= x / i;
    sum += term;
  }
  for (int i = 0; i < 6; i++) {
    sum *= sum;
  }
  return sum;
}

/* ln(1 + u) for 0 <= u <= 1. */
static double ln1p_d(double u) {
  const double v = u / (2.0 + u);
  const double v2 = v * v;
  double power = v;
  double sum = v;
  for (int i = 1; i < 24; i++) {
    power *= v2;
    sum += power / (2.0 * i + 1.0);
  }
  return 2.0 * sum;
}

static uint64_t turns_of(double radians) {
  const double turns = radians / k_two_pi;
  double whole = (double)(int64_t)turns;
  if (whole > turns) {
    whole -= 1.0;
  }
  const double fraction = turns - whole;
  return fraction >= 1.0 ? 0u : (uint64_t)(fraction * TURN);
}

/* sin and cos of x in [0, pi/4]. */
static void sincos_small(double x, double *s, double *c) {
  const double z = x * x;
  double sine_term = x;
  double cosine_term = 1.0;
  double sine = x;
  double cosine = 1.0;
  for (int i = 1; i <= 9; i++) {
    cosine_term *= -z / ((2.0 * i - 1.0) * (2.0 * i));
    sine_term *= -z / ((2.0 * i) * (2.0 * i + 1.0));
    cosine += cosine_term;
    sine += sine_term;
  }
  *s = sine;
  *c = cosine;
}

static void sincos_turns(uint64_t phase, double *s, double *c) {
  const uint64_t quadrant = phase >> 62u;
  const uint64_t rest = phase & ((UINT64_C(1) << 62u) - 1u);
  double sine;
  double cosine;
  if (rest > (UINT64_C(1) << 61u)) {
    sincos_small((double)((UINT64_C(1) << 62u) - rest) / QUARTER_TURN * (0.5 * k_pi), &cosine,
                 &sine);
  } else {
    sincos_small((double)rest / QUARTER_TURN * (0.5 * k_pi), &sine, &cosine);
  }
  switch (quadrant) {
  case 0u:
    *s = sine;
    *c = cosine;
    break;
  case 1u:
    *s = cosine;
    *c = -sine;
    break;
  case 2u:
    *s = -sine;
    *c = -cosine;
    break;
  default:
    *s = -cosine;
    *c = sine;
    break;
  }
}

/* A pair's orbit in the rule: x = cx + amp * cos(psi), y = cy + ysign * amp * sin(psi + half),
 * psi = phase + frames * step in turns, about the centre where the truncation of the program's
 * words holds the stepped pair. The euler pair's radius about it grows by sqrt(1 + a^2) a
 * frame, `growth` the log of that, until the rails hold it at `cap`. */
typedef struct {
  double cx, cy, amp, ysign, growth, cap;
  uint64_t phase, step, half;
} orbit;

static orbit orbit_make(const dp4_lfo_circle *circle, bool leapfrog) {
  const double x0 = (double)stored(circle->x);
  const double y0 = (double)stored(circle->y);
  orbit o = {x0, y0, 0.0, 1.0, 0.0, 0.0, 0u, 0u, 0u};
  const int32_t k = stored(circle->k);
  if (k == 0) {
    return o;
  }
  const double a = (double)k / 8388608.0;
  o.cx = 0.5 / a;
  o.cy = 0.5 / a;
  const double x = x0 - o.cx;
  const double y = y0 - o.cy;
  if (leapfrog) {
    const double u = 0.5 * a;
    const double w = -(y + x * u) / sqrt_d(1.0 - u * u);
    o.amp = sqrt_d(x * x + w * w);
    o.ysign = -1.0;
    o.phase = turns_of(atan2_d(w, x));
    o.half = turns_of(asin_d(u));
    o.step = 2u * o.half;
  } else {
    o.amp = sqrt_d(x * x + y * y);
    o.growth = 0.5 * ln1p_d(a * a);
    o.phase = turns_of(atan2_d(y, x));
    o.step = turns_of(-atan_unit(a));
  }
  o.cap = o.amp > WORD_MAX ? o.amp : WORD_MAX;
  return o;
}

static double orbit_amp(const orbit *o, uint64_t frame) {
  const double exponent = (double)frame * o->growth;
  if (exponent > 8.0) {
    return o->cap;
  }
  const double amp = o->amp * exp_d(exponent);
  return amp > o->cap ? o->cap : amp;
}

static void orbit_at(const orbit *o, uint64_t frame, double *x, double *y) {
  const uint64_t phase = o->phase + frame * o->step;
  double s;
  double c;
  double s_half;
  double c_half;
  sincos_turns(phase, &s, &c);
  sincos_turns(phase + o->half, &s_half, &c_half);
  const double amp = orbit_amp(o, frame);
  *x = o->cx + amp * c;
  *y = o->cy + o->ysign * amp * s_half;
}

/* The same orbit walked a frame at a time by rotating a phasor, at a fixed radius, for the
 * smoothing window. */
typedef struct {
  const orbit *o;
  double amp, c, s, c_step, s_step, c_half, s_half;
} walk;

static walk walk_start(const orbit *o, uint64_t frame, double amp) {
  walk w = {o, amp, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
  sincos_turns(o->phase + frame * o->step, &w.s, &w.c);
  sincos_turns(o->step, &w.s_step, &w.c_step);
  sincos_turns(o->half, &w.s_half, &w.c_half);
  return w;
}

static void walk_xy(const walk *w, double *x, double *y) {
  *x = w->o->cx + w->amp * w->c;
  *y = w->o->cy + w->o->ysign * w->amp * (w->s * w->c_half + w->c * w->s_half);
}

static void walk_next(walk *w) {
  const double c = w->c * w->c_step - w->s * w->s_step;
  const double s = w->s * w->c_step + w->c * w->s_step;
  w->c = c;
  w->s = s;
}

uint64_t dp4_lfo_frames(double seconds) {
  if (!isfinite(seconds) || seconds <= 0.0) {
    return 0u;
  }
  if (seconds > DP4_LFO_SECONDS_MAX) {
    seconds = DP4_LFO_SECONDS_MAX;
  }
  return (uint64_t)(seconds * ((double)DP4_DEVICE_RATE_MHZ / 1000.0) + 0.5);
}

int32_t dp4_lfo_product(int32_t c, int32_t d) { return product(stored(c), stored(d)); }

int32_t dp4_lfo_asl8(int32_t word) {
  return stored((int32_t)dp4_esp_asl((uint32_t)word, 8u, 0u).value);
}

int32_t dp4_lfo_diff(int32_t word) {
  uint8_t flags = 0u;
  return stored(dp4_esp_sub_raw((int32_t)DP4_ESP_WORD_MAX, operand(word), &flags));
}

uint8_t dp4_lfo_skip_mask(int32_t word) {
  return (uint8_t)(((uint32_t)word >> 16u) & (DP4_ESP_CC_MASK | DP4_ESP_CC_NOT));
}

bool dp4_lfo_runs_after_cmp(int32_t minuend, int32_t subtrahend, int32_t cmr_word) {
  uint8_t flags = 0u;
  (void)dp4_esp_sub_raw(operand(minuend), operand(subtrahend), &flags);
  return !dp4_esp_skips(flags, dp4_lfo_skip_mask(cmr_word));
}

int32_t dp4_lfo_ramp(int32_t start, int32_t step, uint64_t frames) {
  if (frames == 0u) {
    return start;
  }
  const uint64_t sum = (uint64_t)(int64_t)start + (uint64_t)(int64_t)step * frames;
  return stored((int32_t)(sum & DP4_ESP_WORD_MASK));
}

/* shortcut: closed form only for CMR $24 (skip unless V), the one every program loads;
 * upgrade when a program loads another. */
uint64_t dp4_lfo_last_fire(int32_t phase, int32_t step, uint8_t cmr_first, uint8_t cmr,
                           uint64_t frames) {
  if (frames == 0u) {
    return 0u;
  }
  uint8_t flags = 0u;
  (void)dp4_esp_add_raw(operand(step), operand(phase), &flags);
  const bool first = !dp4_esp_skips(flags, cmr_first);
  uint64_t last = 0u;
  const int32_t signed_step = stored(step);
  if (cmr == CMR_V_NOT && signed_step != 0) {
    /* V is the carry (borrow for a negative step) out of the accumulator read in offset
     * binary, which counts in closed form. */
    const uint64_t period = UINT64_C(1) << 24u;
    const uint64_t offset = ((uint64_t)operand(phase) + (period >> 1u)) & (period - 1u);
    const uint64_t size = signed_step > 0 ? (uint64_t)signed_step : (uint64_t)-(int64_t)signed_step;
    const uint64_t start = signed_step > 0 ? offset : period - 1u - offset;
    const uint64_t wraps = (start + frames * size) / period;
    if (wraps > 0u) {
      last = (wraps * period - start + size - 1u) / size;
    }
  }
  if (last == 1u && !first) {
    last = 0u;
  } else if (last == 0u && first) {
    last = 1u;
  }
  return last;
}

static void circles(dp4_lfo_circle *circle, size_t count, uint64_t frames, bool leapfrog) {
  if (frames == 0u) {
    return;
  }
  for (size_t index = 0; index < count; index++) {
    const orbit o = orbit_make(&circle[index], leapfrog);
    double x;
    double y;
    orbit_at(&o, frames, &x, &y);
    circle[index].x = word_of(x);
    circle[index].y = word_of(y);
  }
}

void dp4_lfo_leapfrog(dp4_lfo_circle *circle, size_t count, uint64_t frames) {
  circles(circle, count, frames, true);
}

void dp4_lfo_euler(dp4_lfo_circle *circle, size_t count, uint64_t frames) {
  circles(circle, count, frames, false);
}

/* The smoother's fixed point for a constant held word: the top of the band the program's
 * truncation leaves it in. */
static int32_t settled(int32_t in, int32_t held, int32_t fb, int32_t rest) {
  const int64_t gap = INT64_C(8388608) - stored(fb);
  if (gap <= 0) {
    return rest;
  }
  return clamp_word(floor_div((int64_t)stored(in) * stored(held), gap));
}

void dp4_lfo_hold_align(dp4_lfo_hold *hold, uint64_t frames) {
  if (frames == 0u) {
    return;
  }
  const orbit o = orbit_make(&hold->circle, hold->leapfrog);
  const uint64_t start = frames > DP4_LFO_WINDOW ? frames - DP4_LFO_WINDOW : 0u;
  double x;
  double y;
  int32_t phase = dp4_lfo_ramp(hold->phase, hold->step, start);
  int32_t held = hold->held;
  int32_t held_y = hold->held_y;
  int32_t smooth = hold->smooth;
  int32_t smooth_y = hold->smooth_y;
  if (start > 0u) {
    const uint64_t fired =
        dp4_lfo_last_fire(hold->phase, hold->step, hold->cmr_first, hold->cmr, start);
    if (fired > 0u) {
      orbit_at(&o, fired, &x, &y);
      held = word_of(x);
      orbit_at(&o, fired - 1u, &x, &y);
      held_y = word_of(y);
    }
    smooth = settled(hold->smooth_in, held, hold->smooth_fb, smooth);
    smooth_y = settled(hold->smooth_in, held_y, hold->smooth_fb, smooth_y);
  }
  walk w = walk_start(&o, start, orbit_amp(&o, frames));
  for (uint64_t frame = start + 1u; frame <= frames; frame++) {
    double x_before;
    double y_before;
    walk_xy(&w, &x_before, &y_before);
    walk_next(&w);
    walk_xy(&w, &x, &y);
    bool fires;
    phase = clock_step(phase, hold->step, frame == 1u ? hold->cmr_first : hold->cmr, &fires);
    if (!hold->both) {
      smooth = smooth_step(hold->smooth_in, held, hold->smooth_fb, smooth);
    }
    if (fires) {
      held = word_of(x);
      held_y = word_of(y_before);
    }
    if (hold->both) {
      smooth = smooth_step(hold->smooth_in, held, hold->smooth_fb, smooth);
      smooth_y = smooth_step(hold->smooth_in, held_y, hold->smooth_fb, smooth_y);
    }
  }
  orbit_at(&o, frames, &x, &y);
  hold->circle.x = word_of(x);
  hold->circle.y = word_of(y);
  hold->phase = phase;
  hold->held = held;
  hold->smooth = hold->follow ? hold->circle.x : smooth;
  if (hold->both) {
    hold->held_y = held_y;
    hold->smooth_y = smooth_y;
  }
}

/* x to the power `exponent`, by squaring. */
static double power(double x, uint64_t exponent) {
  double result = 1.0;
  for (; exponent != 0u; exponent >>= 1u) {
    if ((exponent & 1u) != 0u) {
      result *= x;
    }
    x *= x;
  }
  return result;
}

/* The rotor's speed s' = floor((in * target + inertia * s) / 2^23) as the real glide to its
 * fixed point s* less the mean truncation loss delta each step, which stalls at floor(s*)
 * from above and 1/(1 - gamma) below s* from below. */
typedef struct {
  double s0, s_star, gamma, one_minus_gamma, delta, limit;
  bool glides, falling;
} glide;

static glide glide_make(const dp4_lfo_rotor *rotor) {
  const int32_t inertia = stored(rotor->inertia);
  const int64_t gap = INT64_C(8388608) - inertia;
  glide g = {(double)stored(rotor->speed), 0.0, 1.0, 0.0, 0.0, 0.0, false, false};
  g.s_star = g.s0;
  g.limit = g.s0;
  if (gap <= 0) {
    return g;
  }
  const int64_t numerator = (int64_t)stored(rotor->target_in) * stored(rotor->target);
  g.gamma = (double)inertia / 8388608.0;
  g.one_minus_gamma = (double)gap / 8388608.0;
  g.s_star = (double)numerator / (double)gap;
  g.delta = 0.5 / g.one_minus_gamma;
  if (g.s0 > g.s_star) {
    g.limit = (double)floor_div(numerator, gap);
    g.falling = g.glides = g.s0 > g.limit;
  } else if (g.s0 < g.s_star - 2.0 * g.delta) {
    g.limit = g.s_star - 2.0 * g.delta + 1.0;
    g.glides = g.s0 < g.limit;
  }
  return g;
}

static double glide_at(const glide *g, uint64_t frame) {
  if (!g->glides) {
    return g->s0;
  }
  const double decay = power(g->gamma, frame);
  const double speed = g->s_star + (g->s0 - g->s_star) * decay - g->delta * (1.0 - decay);
  if (g->falling) {
    return speed < g->limit ? g->limit : speed;
  }
  return speed > g->limit ? g->limit : speed;
}

void dp4_lfo_rotor_align(dp4_lfo_rotor *rotor, uint64_t frames) {
  if (frames == 0u) {
    return;
  }
  const glide g = glide_make(rotor);
  const int32_t scale = stored(rotor->scale);
  /* The first frame turns the pair by the rest rate, each later one by the product of the
   * speed the frame before left with the scale. Until the speed reaches its limit that is
   * the glide's sum less the half step the product truncates; after it a constant. */
  uint64_t reaches = 0u;
  if (g.glides) {
    uint64_t low = 1u;
    uint64_t high = frames;
    while (low < high) {
      const uint64_t middle = low + (high - low) / 2u;
      if (glide_at(&g, middle) == g.limit) {
        high = middle;
      } else {
        low = middle + 1u;
      }
    }
    reaches = low;
  }
  const uint64_t later = frames - 1u;
  const uint64_t moving = g.glides ? (reaches - 1u < later ? reaches - 1u : later) : 0u;
  double rate_sum = (double)stored(rotor->circle.k);
  if (moving > 0u) {
    const double decay = power(g.gamma, moving);
    const double speed_sum = (double)moving * (g.s_star - g.delta) + (g.s0 - g.s_star + g.delta) *
                                                                         g.gamma * (1.0 - decay) /
                                                                         g.one_minus_gamma;
    rate_sum += (double)scale / 8388608.0 * speed_sum - 0.5 * (double)moving;
  }
  rate_sum += (double)(later - moving) * (double)product(word_of(glide_at(&g, frames)), scale);
  const double x0 = (double)stored(rotor->circle.x);
  const double y0 = (double)stored(rotor->circle.y);
  double s;
  double c;
  sincos_turns(turns_of(atan2_d(y0, x0) - rate_sum / 8388608.0), &s, &c);
  const double amp = sqrt_d(x0 * x0 + y0 * y0);
  rotor->circle.x = word_of(amp * c);
  rotor->circle.y = word_of(amp * s);
  rotor->speed = word_of(glide_at(&g, frames));
  rotor->circle.k = product(rotor->speed, scale);
}
