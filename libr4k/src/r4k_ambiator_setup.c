/* The Ambiator loader: the write list that stages the delay geometry and the
 * ramp, the three material filter designs and the reflection words that turn
 * Size, Shade, Diffusion, Location and Material into a config.
 */
#include "r4k_ambiator_setup.h"
#include "r4k_tables.h"

#include "r4k_ambiator_internal.h"
#include "r4k_dsp_math.h"
#include "r4k_swf.h"

#include <float.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

/* DSP words the setup keeps up to date. */
enum {
  COEF_BANK = 0x0200, /* X: the ramp's 401-word coefficient bank */
  ADDRESS_LOAD_GATE = 0x0004, /* held at 1 while the loader rewrites 0x218 */
  ADDRESS_HALF_RATE = 0x0009, /* 1 when the DSP decimates by two */
  ADDRESS_RAMP_SPEED = 0x000a, /* step of the coefficient ramp */
  ADDRESS_RAMP_THRESHOLD = 0x000b, /* ramp threshold */
  ADDRESS_INPUT_FILTER = COEF_BANK + R4K_AMBIATOR_COEF_WET_INPUT, /* four sections, stride 5 */
  ADDRESS_LINE_LAG = 0x010d, /* per line, stride 15 */
  ADDRESS_LINE_ALLPASS = 0x010f, /* per line and stage, stride 15 */
  ADDRESS_LINE_BLOCK = 0x0214, /* per line coefficient block, stride 24 */
  ADDRESS_LINE_LENGTH = 0x0229, /* per line block length, stride 24 */
  ADDRESS_TAP_MIX = COEF_BANK + R4K_AMBIATOR_COEF_TAPS, /* three mixes of thirteen taps */
  ADDRESS_TAP_GAIN = 0x0383, /* per tap */
  ADDRESS_DECIMATOR = 0x0394, /* half-rate FIR: the tap count, then the taps */
  ADDRESS_INTERPOLATOR = 0x04c8, /* the same taps, after their half count */
  TAP_MIX_GROUPS = 3, /* left, right, and the silent third the level code clears */
  LINE_STRIDE = 15,
  BLOCK_STRIDE = 24,
  RAMP_SLOW = 0x066666,
  RAMP_SLOW_THRESHOLD = 0x000015,
  RAMP_FAST = 0x1e8480,
  RAMP_FAST_THRESHOLD = 0x00000a,
};

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  R4K_AMBIATOR_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

static const struct {
  float low_hz;
  float low_db;
  unsigned low_order;
  float mid_hz;
  float mid_db;
  float quality;
  float high_hz;
  float high_db;
  unsigned high_order;
} materials[] = {
    {100.0f, 0.0f, 0, 1000.0f, 0.0f, 2.0f, 800.0f, -30.0f, 2},
    {100.0f, 0.0f, 0, 223.0f, -13.5f, 3.2f, 800.0f, -30.0f, 1},
    {100.0f, 0.0f, 0, 223.0f, -13.5f, 3.2f, 1550.0f, -30.0f, 0},
    {100.0f, 0.0f, 0, 689.0f, -6.0f, 3.2f, 1210.0f, -30.0f, 0},
    {100.0f, 0.0f, 0, 460.0f, -30.0f, 2.5f, 800.0f, -30.0f, 2},
    {97.4f, -30.0f, 2, 460.0f, 0.0f, 3.2f, 1000.0f, -23.5f, 2},
};

/* The reflections of the nine locations: each distance's level in dB, its
 * angle, and a bit a set of which reflections are inverted. */
static const struct {
  int16_t level[R4K_AMBIATOR_TAPS - 1];
  int8_t angle[R4K_AMBIATOR_TAPS - 1];
  uint16_t inverted;
} patterns[R4K_AMBIATOR_LOCATIONS] = {
    {{-3, -11, -11, -19, -22, -30, -30, -35, -34, -34, -42, -42},
     {0, 30, -30, 30, -30, 30, -30, 0, 30, -30, 30, -30},
     0x1},
    {{-4, -12, -23, -22, -22, -36, -36, -40, -40, -40, -40, -42},
     {1, -1, 0, -30, 30, -30, 30, 1, -30, 30, -30, 30},
     0x1},
    {{-5, -5, -7, -17, -17, -20, -21, -22, -27, -27, -34, -34},
     {30, -30, 0, 30, -30, -30, 30, 0, 30, -30, 30, -30},
     0x4},
    {{-12, -12, -13, -19, -24, -34, -19, -37, -44, -49, -48, -52},
     {0, 30, -30, 30, -30, -30, 30, 30, -30, 20, -18, 3},
     0x801},
    {{-10, -6, -7, -20, -20, -30, -28, -28, -28, -24, -29, -36},
     {0, -30, 30, 30, 0, 0, -30, 30, 2, 0, -3, 3},
     0x221},
    {{-7, -9, -11, -12, -14, -26, -24, -24, -26, -32, -34, -34},
     {0, -30, 30, -30, 30, 0, 30, -30, -30, 30, -3, 4},
     0x21},
    {{-20, -26, -28, -33, -35, -35, -37, -40, -38, -200, -200, -200},
     {30, 30, -30, 30, -30, 30, -30, -30, 30, 0, 0, 0},
     0x0},
    {{-8, -9, -11, -16, -16, -16, -22, -200, -200, -200, -200, -200},
     {0, 30, -10, 30, -9, 22, 20, 0, 0, 0, 0, 0},
     0x0},
    {{-3, -10, -13, -14, -17, -200, -200, -200, -200, -200, -200, -200},
     {0, -22, -23, 20, 18, 0, 0, 0, 0, 0, 0, 0},
     0x1},
};

/* Level 1 (normal) uses literal lengths; levels 2 (metal) and 3 (smooth) read
 * ROM 0xd7766 and 0xd76d6, which store the length where the host writes it
 * minus one. */
static const uint16_t allpass_normal[R4K_AMBIATOR_DIFFUSERS] = {0x5f, 0xbf, 0x17f};

_Static_assert(R4K_AMBIATOR_COEF_LINES + R4K_AMBIATOR_LINES * R4K_AMBIATOR_LINE_GAINS ==
                   R4K_AMBIATOR_COEF_TAPS,
               "The line blocks must end where the tap mixes start");
_Static_assert(R4K_AMBIATOR_COEF_TAPS + R4K_AMBIATOR_TAPS * R4K_AMBIATOR_TAP_MIXES <=
                   R4K_AMBIATOR_COEFS,
               "The tap mixes must fit the coefficient bank");
_Static_assert((uint32_t)R4K_AMBIATOR_INPUT_START < (uint32_t)R4K_AMBIATOR_ARENA_WORDS,
               "The input filter must start inside the arena");

/* The H8 sign flip skips values whose high word is clear so a zero keeps its sign. */
static float ambiator_negate(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  return (bits & 0xffff0000u) == 0 ? value : -value;
}

static float ambiator_limit(float value, float maximum) {
  if (value < 0.0f) {
    return 0.0f;
  }
  return value > maximum ? maximum : value;
}

static float ambiator_design_sinh(float value) {
  const float magnitude = fabsf(value);
  if (magnitude > 0x1.62e430p+7f) {
    return value < 0.0f ? -FLT_MAX : FLT_MAX;
  }
  if (magnitude < 0x1.0068d8p-24f || magnitude >= 0x1.feb852p+2f) {
    return value;
  }
  const float half_exp = 0.5f * r4k_swf_exp(magnitude);
  const float result = half_exp - 0.25f / half_exp;
  return value < 0.0f ? -result : result;
}

static float ambiator_design_atan(float value) {
  float angle = fabsf(value);
  float offset = 0.0f;
  if (angle >= 1.0f) {
    offset = 0x1.921fb6p-1f;
    angle = (angle - 1.0f) / (angle + 1.0f);
  }
  const float square = r4k_swf_mul(angle, angle);
  float numerator = r4k_swf_mul(square, -0x1.57fe48p-7f) + 0x1.4c8910p-2f;
  numerator = r4k_swf_mul(numerator, square) + 0x1.7f8030p+1f;
  numerator = r4k_swf_mul(numerator, square) + 0x1.d1fb6ap+1f;
  const float denominator = r4k_swf_mul(square + 0x1.0d69d4p+2f, square) + 0x1.d1fb6cp+1f;
  const float result = offset + r4k_swf_mul(angle, numerator / denominator);
  return value < 0.0f ? ambiator_negate(result) : result;
}

static float ambiator_design_edge(float omega, float bandwidth, float gain_square, float cross) {
  const float pi = 0x1.921fb6p+1f;
  const float delta = r4k_swf_mul(omega, omega) - 0x1.3bd3ccp+3f;
  const float delta_square = r4k_swf_mul(delta, delta);
  const float base = fabsf(cross - 1.0f);
  const float span = fabsf(gain_square - cross);
  const float upper = r4k_swf_mul(
      r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(gain_square, base), pi), pi), bandwidth),
      bandwidth);
  const float lower =
      r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(base, pi), pi), bandwidth), bandwidth);
  return r4k_swf_sqrt((upper / span + delta_square) / (lower / span + delta_square));
}

void r4k_ambiator_design_a(float rate, float freq, float gain, unsigned order, float out[5]) {
  float sections;
  float damping_scale;
  switch (order) {
  case 1:
    sections = 6.0f;
    damping_scale = 1.0f;
    break;
  case 2:
    sections = 9.0f;
    damping_scale = 0x1.69fbe8p-1f;
    break;
  case 3:
    sections = 12.0f;
    damping_scale = 0.5f;
    break;
  default:
    sections = 3.0f;
    damping_scale = 0x1.547ae2p+0f;
    break;
  }

  const float pi = 0x1.921fb6p+1f;
  const float shape = fabsf(gain) / r4k_swf_mul(sections, 2.0f);
  const float normalized = freq / rate;
  const float warp = r4k_swf_pow(2.0f, shape);
  const float high = r4k_swf_mul(normalized, warp);
  float low = normalized / warp;
  /* Both folds test with blt and ble, which keeps a NaN on the folding side, so
   * the comparisons here carry the same negation. */
  if (!(low < 0.5f)) {
    low = 0x1.fef9dcp-2f;
  }

  float tone = normalized;
  float level = 1.0f;
  float decibels = gain;
  if (!(high <= 0.5f)) {
    /* The request passes the folded band edge: the tangent takes the geometric
     * mean of the band edge and the request, and the gain is rebalanced per
     * section against log2 of the ratio. */
    tone = r4k_swf_sqrt(r4k_swf_mul(0.5f, low));
    /* Unreachable: the fold above already pushed low below the edge, and the ROM
     * keeps the guard anyway. */
    if (low > 0.5f) {
      low = 0.5f;
    }
    const float octaves = r4k_swf_mul(r4k_swf_log(0.5f / low), sections) / r4k_swf_log(2.0f);
    const float balanced = gain > 0.0f ? octaves : -octaves;
    level = r4k_swf_pow(10.0f, (gain - balanced) / 20.0f);
    decibels = balanced;
  }

  const float boost = r4k_swf_pow(10.0f, decibels / 20.0f);
  const float amplitude = r4k_swf_sqrt(boost);
  const float quarter = r4k_swf_sqrt(1.0f / amplitude);
  const float mean = r4k_swf_mul(1.0f / quarter + quarter, 0.5f);
  const float damping = r4k_swf_mul(mean, damping_scale);

  /* shortcut: the H8 softfloat answers a zero divisor with 0x7fffffff where this
   * yields an infinity, so a zero rate, a zero frequency or the pole at
   * freq = rate / 2 come out finite there and not here. No material row reaches
   * them: the table holds 100 Hz and 97.4 Hz against 44100 and 48000. */
  const float bend = 1.0f / r4k_swf_mul(r4k_swf_tan(r4k_swf_mul(tone, pi)), quarter);
  const float square = r4k_swf_mul(bend, bend);
  const float coupling = r4k_swf_mul(r4k_swf_mul(bend, 2.0f), damping);
  const float normalizer = 1.0f / (square + 1.0f + coupling);
  const float cross = r4k_swf_mul(coupling, amplitude);

  out[0] = r4k_swf_mul(r4k_swf_mul(cross + square + boost, level), normalizer);
  out[1] = r4k_swf_mul(r4k_swf_mul(r4k_swf_mul(square - boost, -2.0f), level), normalizer);
  out[2] = r4k_swf_mul(r4k_swf_mul(ambiator_negate(cross) + square + boost, level), normalizer);
  out[3] = r4k_swf_mul(r4k_swf_mul(square - 1.0f, -2.0f), normalizer);
  out[4] = r4k_swf_mul(square + 1.0f - coupling, normalizer);
}

void r4k_ambiator_design_b(float rate, float freq, float gain, float quality, unsigned order,
                           float out[5]) {
  (void)order;
  const float tau = 0x1.921fb6p+2f;
  const float frequency = freq / rate;
  float omega = r4k_swf_mul(frequency, tau);
  const float octaves = r4k_swf_mul(r4k_swf_log(2.0f), quality) / 2.0f;
  const float bandwidth = r4k_swf_mul(r4k_swf_mul(omega, 2.0f), ambiator_design_sinh(octaves));
  float linear = r4k_swf_pow(10.0f, gain / 20.0f);
  float gain_square = r4k_swf_mul(linear, linear);
  float cross = r4k_swf_sqrt(linear);
  cross = r4k_swf_mul(cross, cross);
  float edge = ambiator_design_edge(omega, bandwidth, gain_square, cross);
  if (frequency >= 0.5f) {
    omega = r4k_swf_mul(0x1.fef9dcp-2f, tau);
    quality = r4k_swf_mul(r4k_swf_mul(quality, 20.0f), r4k_swf_log10(edge)) / gain;
    linear = edge;
    gain_square = r4k_swf_mul(linear, linear);
    cross = r4k_swf_sqrt(linear);
    cross = r4k_swf_mul(cross, cross);
    edge = ambiator_design_edge(omega, bandwidth, gain_square, cross);
  }

  const float edge_square = r4k_swf_mul(edge, edge);
  const float gain_edge = fabsf(gain_square - edge);
  const float gain_edge_square = fabsf(gain_square - edge_square);
  const float cross_edge = fabsf(cross - edge);
  const float cross_edge_square = fabsf(cross - edge_square);
  const float gain_unity = fabsf(gain_square - 1.0f);
  const float cross_unity = fabsf(cross - 1.0f);
  const float gain_cross = fabsf(gain_square - cross);
  const float warp = r4k_swf_tan(omega / 2.0f);
  const float lower = r4k_swf_mul(r4k_swf_pow(2.0f, ambiator_negate(quality) / 2.0f), omega);
  const float ratio =
      r4k_swf_mul(cross_unity, gain_edge_square) / r4k_swf_mul(cross_edge_square, gain_unity);
  const float upper =
      r4k_swf_mul(ambiator_design_atan(r4k_swf_mul(r4k_swf_mul(r4k_swf_sqrt(ratio), warp), warp) /
                                       r4k_swf_tan(lower / 2.0f)),
                  2.0f);
  const float pole =
      r4k_swf_mul(r4k_swf_mul(r4k_swf_sqrt(gain_edge_square / gain_unity), warp), warp);
  const float spread =
      r4k_swf_mul(r4k_swf_mul(r4k_swf_sqrt(cross_unity / cross_edge_square), pole) + 1.0f,
                  r4k_swf_tan((upper - lower) / 2.0f));
  const float radius = r4k_swf_mul(pole, 2.0f);
  const float a_square =
      ambiator_negate(r4k_swf_mul(
          radius, ambiator_negate(r4k_swf_sqrt(r4k_swf_mul(cross_unity, cross_edge_square))) +
                      cross_edge)) +
      r4k_swf_mul(r4k_swf_mul(cross_edge_square, spread), spread);
  const float b_square = r4k_swf_mul(
      radius, ambiator_negate(r4k_swf_sqrt(r4k_swf_mul(gain_unity, gain_edge_square))) + gain_edge);
  const float a = r4k_swf_sqrt((a_square + b_square) / gain_cross);
  const float b = r4k_swf_sqrt((r4k_swf_mul(cross, b_square) + r4k_swf_mul(gain_square, a_square)) /
                               gain_cross);
  const float scale = 1.0f / (pole + 1.0f + a);
  const float center = pole + edge;
  out[0] = r4k_swf_mul(center + b, scale);
  out[1] = r4k_swf_mul(r4k_swf_mul(ambiator_negate(pole) + edge, -2.0f), scale);
  out[2] = r4k_swf_mul(center - b, scale);
  out[3] = r4k_swf_mul(r4k_swf_mul(1.0f - pole, -2.0f), scale);
  out[4] = r4k_swf_mul(pole + 1.0f - a, scale);
}

void r4k_ambiator_design_c(float rate, float freq, float gain, float quality, unsigned order,
                           float out[5]) {
  (void)quality;

  float sections;
  float damping_scale;
  switch (order) {
  case 1:
    sections = 6.0f;
    damping_scale = 1.0f;
    break;
  case 2:
    sections = 9.0f;
    damping_scale = 0x1.69fbe8p-1f;
    break;
  case 3:
    sections = 12.0f;
    damping_scale = 0.5f;
    break;
  default:
    sections = 3.0f;
    damping_scale = 0x1.547ae2p+0f;
    break;
  }

  const float pi = 0x1.921fb6p+1f;
  float normalized = freq / rate;
  const float boost = r4k_swf_pow(2.0f, fabsf(gain) / r4k_swf_mul(2.0f, sections));
  const float high = r4k_swf_mul(boost, normalized);
  float low = normalized / boost;
  if (low >= 0.5f) {
    low = 0x1.fef9dcp-2f;
  }
  if (high > 0.5f) {
    /* Above the guard frequency the ROM folds the request back to the
     * geometric mean of the band edge and the frequency, then rebalances the
     * gain per section. */
    normalized = r4k_swf_sqrt(r4k_swf_mul(0.5f, low));
    const float balance = r4k_swf_mul(gain > 0.0f ? sections : -sections, r4k_swf_log(0.5f / low));
    gain = balance / r4k_swf_log(2.0f);
  }

  const float linear = r4k_swf_pow(10.0f, gain / 20.0f);
  const float amplitude = r4k_swf_sqrt(linear);
  const float quarter = r4k_swf_sqrt(amplitude);
  const float mean = r4k_swf_mul(1.0f / quarter + quarter, 0.5f);
  const float damping = r4k_swf_mul(damping_scale, mean);

  const float tangent = r4k_swf_tan(r4k_swf_mul(normalized, pi));
  const float warped = r4k_swf_mul(tangent, quarter);
  const float inverse = 1.0f / warped;
  const float coupling = r4k_swf_mul(r4k_swf_mul(inverse, 2.0f), damping);
  const float inverse_square = r4k_swf_mul(inverse, inverse);
  const float normalizer = 1.0f / ((inverse_square + 1.0f) + coupling);
  const float coupled = r4k_swf_mul(coupling, amplitude);
  const float linear_square = r4k_swf_mul(linear, inverse_square);

  out[0] = r4k_swf_mul(normalizer, (coupled + linear_square) + 1.0f);
  out[1] = r4k_swf_mul(normalizer, r4k_swf_mul(linear_square - 1.0f, -2.0f));
  out[2] = r4k_swf_mul(normalizer, (linear_square - coupled) + 1.0f);
  out[3] = r4k_swf_mul(normalizer, r4k_swf_mul(inverse_square - 1.0f, -2.0f));
  out[4] = r4k_swf_mul(normalizer, (inverse_square + 1.0f) - coupling);
}

/* The host staging layout stores a2 before a1. */
static void ambiator_stage_coefficients(float gain_db, const float design[5], float staged[5]) {
  const float a1 = design[3];
  memmove(staged, design, 5 * sizeof(*staged));
  staged[3] = staged[4];
  staged[4] = a1;
  if (gain_db >= 0.0f) {
    staged[0] = 1.0f;
    staged[1] = staged[4];
    staged[2] = staged[3];
  }
}

bool r4k_ambiator_line_coefficients(unsigned location, unsigned line, int shade, bool diffuse,
                                    const float gain_db[3], const float staged[15],
                                    int32_t output[18]) {
  if (location >= sizeof(r4k_tables_ambiator_reflection_loss) /
                      sizeof(*r4k_tables_ambiator_reflection_loss) ||
      line >= sizeof(*r4k_tables_ambiator_reflection_loss) /
                  sizeof(**r4k_tables_ambiator_reflection_loss)) {
    return false;
  }
  const unsigned steps = r4k_tables_ambiator_reflection_loss[location][line];
  const unsigned offset = (steps >= 27) + (unsigned)(steps >= 57) + (unsigned)(steps >= 87);
  const float fraction = (float)(steps / 3 - offset) / 30.0f;
  const float scaled = r4k_swf_mul(((float)shade + 30.0f) / 60.0f, 2.0f) - 1.0f;
  const float shade_factor = ambiator_limit(fraction + scaled, 1.0f);
  for (size_t band = 0; band < 3; ++band) {
    const float material = r4k_swf_pow_db(gain_db[band]);
    const float mix = material < 1.0f
                          ? (r4k_swf_pow_db(r4k_swf_mul(gain_db[band], shade_factor)) - material) /
                                (1.0f - material)
                          : 0.0f;
    const float *c = staged + 5 * band;
    const float dry = 1.0f - mix;
    const float b0 = r4k_swf_mul(dry, c[0]) + mix;
    const float b1 = r4k_swf_mul(dry, c[1]) + r4k_swf_mul(mix, c[4]);
    const float b2 = r4k_swf_mul(dry, c[2]) + r4k_swf_mul(mix, c[3]);
    int32_t *words = output + 5 * band;
    words[0] = r4k_swf_q23(0.5f * b1);
    words[1] = r4k_swf_q23(0.5f * b2);
    words[2] = r4k_swf_q23(0.5f * b0);
    words[3] = r4k_swf_q23(0.5f * c[4]);
    words[4] = r4k_swf_q23(0.5f * c[3]);
  }
  output[15] = diffuse ? r4k_swf_q23(ambiator_limit(0.375f * shade_factor, 0.75f)) : 0;
  output[16] = diffuse ? r4k_swf_q23(ambiator_limit(
                             r4k_swf_mul(shade_factor, 0x1.b6db6cp-2f) - 0x1.074fb6p-3f, 0.75f))
                       : 0;
  output[17] =
      diffuse ? r4k_swf_q23(ambiator_limit(r4k_swf_mul(shade_factor, 0.5f) - 0.3f, 0.75f)) : 0;
  return true;
}

/* 0x46c6e: a distance in feet becomes a delay in words at the rate the loader
 * seeded in 0x21ee72, which the host derives from the sample rate word. Below
 * 40 ft the distance is quantised to 0.02 ft and scaled linearly, above it a
 * log mapping keeps long rooms usable. */
static uint32_t ambiator_lag_words(float feet, int16_t size, float rate) {
  const float scale = (float)size * 0.00999999978f;
  const float scaled = feet * scale;
  int32_t steps;
  if (scaled < 40.0f) {
    steps = (int32_t)(r4k_swf_mul(scaled, 50.0f) + 0.5f);
  } else {
    const float offset = (scaled - 34.3087959f) / 0.00504444074f;
    steps = (int32_t)(r4k_swf_log(offset) / 0.00351419509f + 0.5f);
  }
  if (steps < 0) {
    steps = 0;
  } else if (steps > 0xfff) {
    steps = 0xfff;
  }
  const float span =
      steps < 0x7d0
          ? (float)steps * 0.0199999996f
          : r4k_swf_mul(r4k_swf_exp((float)steps * 0.00351419509f), 0.00504444074f) + 34.3087959f;
  const float seconds = r4k_swf_mul(span * 0.00100000005f, rate);
  return (uint32_t)(int32_t)(seconds + 0.5f) + 1;
}

/* 0x475b8. A diffusion level outside 0..3 writes no lengths at all. */
static uint16_t ambiator_allpass_length(int16_t diffusion, unsigned line, unsigned stage) {
  if (diffusion == 0) {
    return 0;
  }
  if (diffusion == 1) {
    return allpass_normal[stage];
  }
  return r4k_tables_ambiator_allpass_words[diffusion == 3][stage][line];
}

static void ambiator_put(r4k_ambiator_write *writes, size_t *count, uint8_t space, uint16_t address,
                         uint32_t word) {
  writes[*count].space = space;
  writes[*count].address = address;
  writes[*count].word = word & 0xffffffu;
  ++*count;
}

static float ambiator_stereo_pan(int angle) {
  static const int8_t level[] = {-128, -31, -26, -22, -19, -15, -14, -13, -12, -11, -9,
                                 -9,   -8,  -7,  -6,  -5,  -4,  -3,  -1,  0,   0,   -128};
  if (angle < -30 || angle > 33) {
    return 0.0f;
  }
  const unsigned step = (unsigned)(angle + 30);
  const unsigned i = step / 3;
  const unsigned offset = step % 3;
  if (offset == 0) {
    return r4k_swf_pow_db(0.5f * (float)level[i]);
  }
  const float weight = (float)offset * 0x1.555556p-2f;
  volatile float a = (float)level[i] * (1.0f - weight);
  volatile float b = (float)level[i + 1] * weight;
  return r4k_swf_pow_db(0.5f * (a + b));
}

/* The level code's tap mixes: group zero pans the input mid sample and the
 * reflections left, group one right, and group two stays silent. */
static void ambiator_mix_words(unsigned location, int wet_level, int dry_level, int position,
                               int32_t taps[R4K_AMBIATOR_TAPS * TAP_MIX_GROUPS]) {
  const unsigned p = location % R4K_AMBIATOR_LOCATIONS;
  const float wet = r4k_swf_pow_db(r4k_swf_mixer_db(wet_level));
  const float dry = -r4k_swf_pow_db(r4k_swf_mixer_db(dry_level));
  const int dry_angle = position * 60 / 126;
  memset(taps, 0, R4K_AMBIATOR_TAPS * TAP_MIX_GROUPS * sizeof(*taps));
  /* Position pans tap zero (the input mid signal), not the reflections. */
  taps[0] = r4k_swf_q23(dry * ambiator_stereo_pan(-dry_angle));
  taps[R4K_AMBIATOR_TAPS] = r4k_swf_q23(dry * ambiator_stereo_pan(dry_angle));
  for (unsigned i = 0; i < R4K_AMBIATOR_TAPS - 1; ++i) {
    const int angle = patterns[p].angle[i];
    const float sign = ((patterns[p].inverted >> i) & 1u) != 0 ? 1.0f : -1.0f;
    const float reflection = (wet * sign) * r4k_swf_pow_db(0.5f * (float)patterns[p].level[i]);
    taps[i + 1] = r4k_swf_q23(reflection * ambiator_stereo_pan(-angle));
    taps[R4K_AMBIATOR_TAPS + i + 1] = r4k_swf_q23(reflection * ambiator_stereo_pan(angle));
  }
}

static float ambiator_design_gain(float db) { return db < 0.0f ? db : -0.1f; }

/* The three cascade designs of one material row, staged the way the host hands
 * them to the line writer. */
static void ambiator_stage_material(const r4k_ambiator_params *params, unsigned material,
                                    float gain_db[3], float staged[15]) {
  const float rate = (float)params->sample_rate;
  const float quality = materials[material].quality;
  float design[5];
  gain_db[0] = materials[material].low_db;
  gain_db[1] = materials[material].mid_db;
  gain_db[2] = materials[material].high_db;
  r4k_ambiator_design_a(rate, materials[material].low_hz, ambiator_design_gain(gain_db[0]),
                        materials[material].low_order, design);
  ambiator_stage_coefficients(gain_db[0], design, staged);
  r4k_ambiator_design_b(rate, materials[material].mid_hz, ambiator_design_gain(gain_db[1]), quality,
                        materials[material].low_order, design);
  ambiator_stage_coefficients(gain_db[1], design, staged + 5);
  r4k_ambiator_design_c(rate, materials[material].high_hz, ambiator_design_gain(gain_db[2]),
                        quality, materials[material].high_order, design);
  ambiator_stage_coefficients(gain_db[2], design, staged + 10);
}

size_t r4k_ambiator_setup_emit(const r4k_ambiator_params *params, r4k_ambiator_write *writes) {
  size_t count = 0;
  const int16_t diffusion = params->value[R4K_AMBIATOR_PARAM_DIFFUSION];
  const unsigned hz = params->sample_rate == 0 ? 48000u : params->sample_rate;
  const float rate = (float)hz;
  /* Every factory preset keeps location in 0..8 and material in 0..5. The wrap
   * keeps the table reads in bounds; the firmware would read past the tables and
   * compute something else. */
  const unsigned location =
      (unsigned)params->value[R4K_AMBIATOR_PARAM_LOCATION] % R4K_AMBIATOR_LOCATIONS;
  const unsigned material = (unsigned)params->value[R4K_AMBIATOR_PARAM_MATERIAL] %
                            (sizeof(materials) / sizeof(*materials));
  float gain_db[3];
  float staged[15];
  int32_t taps[R4K_AMBIATOR_TAPS * TAP_MIX_GROUPS];
  const int32_t *fir = NULL;
  size_t fir_count = 0;
  ambiator_stage_material(params, material, gain_db, staged);
  ambiator_mix_words(location, params->value[R4K_AMBIATOR_PARAM_WET_LEVEL],
                     params->value[R4K_AMBIATOR_PARAM_DRY_LEVEL],
                     params->value[R4K_AMBIATOR_PARAM_POSITION], taps);
  if (!r4k_ambiator_fir_for_rate(params->half_rate ? 2u * hz : hz, &fir, &fir_count)) {
    fir_count = 0;
  }

  /* init, 0x45d18 */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_SPEED, RAMP_SLOW);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_THRESHOLD, RAMP_SLOW_THRESHOLD);
  /* The half-rate FIR, H8:0x48626..0x486cc. The init and the load stage the same
   * words, so one pass lands their state. The 44.1 family stops one interpolator
   * tap short of the decimator bank; that tap is zero, so both banks agree. */
  if (fir_count != 0) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, ADDRESS_DECIMATOR, (uint32_t)fir_count);
    for (size_t i = 0; i < fir_count; ++i) {
      ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, (uint16_t)(ADDRESS_DECIMATOR + 1 + i),
                   (uint32_t)fir[i]);
    }
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_INTERPOLATOR,
                 (uint32_t)(fir_count / 2));
    const size_t interpolated = hz == 44100 ? fir_count - 1 : fir_count;
    for (size_t i = 0; i < interpolated; ++i) {
      ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(ADDRESS_INTERPOLATOR + 1 + i),
                   (uint32_t)fir[i]);
    }
  }
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_HALF_RATE, params->half_rate);
  /* The gain slots the init parks at -1 (off); the mixer trims land at 0x598. */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, 0x0590, 0x800000);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, 0x0591, 0x800000);
  for (uint16_t i = 0; i < 2; ++i) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, (uint16_t)(0x0592 + 2 * i), 0x800000);
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, (uint16_t)(0x0593 + 2 * i), 0);
  }
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, 0x0007, 0);

  /* load, 0x45fcc -> 0x461d0 */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_HALF_RATE, params->half_rate);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_SPEED, RAMP_FAST);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_THRESHOLD, RAMP_FAST_THRESHOLD);
  for (uint16_t i = 0; i < 4; ++i) {
    /* 0x400000 is the pass-through b0 each section needs for unity gain. */
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(ADDRESS_INPUT_FILTER + 5 * i),
                 0x400000);
  }

  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    const uint16_t block = (uint16_t)(ADDRESS_LINE_BLOCK + BLOCK_STRIDE * line);
    const uint16_t length = (uint16_t)(ADDRESS_LINE_LENGTH + BLOCK_STRIDE * line);
    int32_t coefficients[18];
    if (!r4k_ambiator_line_coefficients(location, line, params->value[R4K_AMBIATOR_PARAM_SHADE],
                                        diffusion != 0, gain_db, staged, coefficients)) {
      /* Unreachable: location is wrapped and line is below the table. */
      return count;
    }
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, block, (uint32_t)r4k_swf_q23(-0.25f));
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, length, 0x400000);
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X,
                 (uint16_t)(ADDRESS_LINE_LAG + LINE_STRIDE * line),
                 ambiator_lag_words(r4k_tables_ambiator_location_feet[location][line],
                                    params->value[R4K_AMBIATOR_PARAM_SIZE], rate));
    /* The host holds this gate while uploading the material coefficients. */
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_LOAD_GATE, 1);
    for (unsigned word = 0; word < 15; ++word) {
      ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(block + 4 + word),
                   (uint32_t)coefficients[word]);
    }
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_LOAD_GATE, 0);
    for (unsigned word = 0; word < 3; ++word) {
      ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(block + 1 + word),
                   (uint32_t)coefficients[15 + word]);
    }
    /* 0x46ad0 scales the per-tap gain at ROM 0xd6dd8, which is zero everywhere. */
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(ADDRESS_TAP_GAIN + line), 0);
  }

  /* diffusion pass, 0x475b8 */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_SPEED, RAMP_FAST);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_THRESHOLD, RAMP_FAST_THRESHOLD);
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X,
                 (uint16_t)(ADDRESS_LINE_LENGTH + BLOCK_STRIDE * line), 0);
  }
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_SPEED, RAMP_SLOW);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_THRESHOLD, RAMP_SLOW_THRESHOLD);
  if (diffusion >= 0 && diffusion < 4) {
    for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
      for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
        ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y,
                     (uint16_t)(ADDRESS_LINE_ALLPASS + LINE_STRIDE * line + stage),
                     ambiator_allpass_length(diffusion, line, stage));
      }
    }
  }
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X,
                 (uint16_t)(ADDRESS_LINE_LENGTH + BLOCK_STRIDE * line), 0x0ccccc);
  }
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X,
                 (uint16_t)(ADDRESS_LINE_LENGTH + BLOCK_STRIDE * line), 0x400000);
  }

  /* tail of the loader, 0x461d0 */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_SPEED, RAMP_SLOW);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_RAMP_THRESHOLD, RAMP_SLOW_THRESHOLD);
  /* 0x46804 stages the wet input word once more, then 0x469f2 clears the dry
   * mix pair the init parked. */
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, ADDRESS_INPUT_FILTER, 0x400000);
  for (unsigned word = 0; word < R4K_AMBIATOR_TAPS * TAP_MIX_GROUPS; ++word) {
    ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_X, (uint16_t)(ADDRESS_TAP_MIX + word),
                 (uint32_t)taps[word]);
  }
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, 0x0593, 0);
  ambiator_put(writes, &count, R4K_AMBIATOR_SPACE_Y, 0x0595, 0);
  return count;
}

/* Reads the words r4k_ambiator_setup_emit stages back into the config, so the
 * map and the config cannot drift: the last word written to an address wins. */
static void ambiator_apply_map(const r4k_ambiator_params *params, r4k_ambiator_config *config) {
  r4k_ambiator_write writes[R4K_AMBIATOR_SETUP_WORDS];
  const size_t count = r4k_ambiator_setup_emit(params, writes);
  for (size_t i = 0; i < count; ++i) {
    const r4k_ambiator_write write = writes[i];
    const uint32_t address = write.address;
    /* The per-line slots share one 15-word stride: the lag word first, the
     * diffusers at 2..4, and the filter history around them. */
    const uint32_t line = address - ADDRESS_LINE_LAG;
    const bool line_word = address >= ADDRESS_LINE_LAG && line < LINE_STRIDE * R4K_AMBIATOR_LINES;
    if (write.space == R4K_AMBIATOR_SPACE_X) {
      if (line_word && line % LINE_STRIDE == 0) {
        config->lag[line / LINE_STRIDE] = write.word;
      } else if (address >= COEF_BANK && address < COEF_BANK + R4K_AMBIATOR_COEFS) {
        config->coef[address - COEF_BANK] = r4k_s24(write.word);
      } else if (address == ADDRESS_RAMP_SPEED) {
        config->ramp_speed = r4k_s24(write.word);
      } else if (address == ADDRESS_RAMP_THRESHOLD) {
        config->ramp_threshold = r4k_s24(write.word);
      }
    } else if (write.space == R4K_AMBIATOR_SPACE_Y) {
      if (line_word && line % LINE_STRIDE >= 2 && line % LINE_STRIDE < 2 + R4K_AMBIATOR_DIFFUSERS) {
        config->allpass[line / LINE_STRIDE][line % LINE_STRIDE - 2] = write.word + 1;
      } else if (address == ADDRESS_DECIMATOR) {
        config->fir_count = write.word;
      } else if (address > ADDRESS_DECIMATOR &&
                 address - ADDRESS_DECIMATOR - 1 < R4K_AMBIATOR_DECIMATOR_WORDS) {
        config->fir[address - ADDRESS_DECIMATOR - 1] = r4k_s24(write.word);
      }
    }
  }
}

static bool ambiator_resolve(const r4k_ambiator_params *params, r4k_ambiator_config *config) {
  const unsigned material = (unsigned)params->value[R4K_AMBIATOR_PARAM_MATERIAL];
  const unsigned location = (unsigned)params->value[R4K_AMBIATOR_PARAM_LOCATION];
  const unsigned rate = params->sample_rate == 0 ? 48000 : params->sample_rate;
  const int diffusion = params->value[R4K_AMBIATOR_PARAM_DIFFUSION];
  const int size = params->value[R4K_AMBIATOR_PARAM_SIZE];
  if (size < size_MIN || size > size_MAX || diffusion < diffusion_MIN ||
      diffusion > diffusion_MAX || material >= sizeof(materials) / sizeof(*materials) ||
      location > (unsigned)location_MAX) {
    return false;
  }
  config->dc_coefficient = -0x894;
  config->gain_speed = 0x00bac7;
  config->gain_threshold = -0x540000;
  config->half_rate = params->half_rate;

  r4k_ambiator_params normalized = *params;
  normalized.sample_rate = rate;
  ambiator_apply_map(&normalized, config);
  if (config->fir_count > R4K_AMBIATOR_DECIMATOR_WORDS ||
      (config->half_rate && config->fir_count == 0)) {
    return false;
  }

  enum { NEG_ONE = -0x800000 };
  const int32_t in = r4k_swf_trim(0.6f);
  const int32_t out = r4k_swf_trim(-1.2f);
  const int32_t gains[] = {NEG_ONE, NEG_ONE, NEG_ONE, 0,   NEG_ONE, 0, NEG_ONE, NEG_ONE,
                           in,      in,      out,     out, NEG_ONE, 0, NEG_ONE, 0};
  memcpy(config->gain, gains, sizeof(gains));

  const uint32_t span = R4K_AMBIATOR_ARENA_WORDS - R4K_AMBIATOR_INPUT_START;
  for (unsigned line = 0; line < R4K_AMBIATOR_LINES; ++line) {
    if (config->lag[line] > span) {
      return false;
    }
    for (unsigned stage = 0; stage < R4K_AMBIATOR_DIFFUSERS; ++stage) {
      const uint32_t words = config->allpass[line][stage];
      if (words == 0 || words > R4K_AMBIATOR_ALLPASS_SLOT_WORDS) {
        return false;
      }
    }
  }
  return true;
}

int r4k_ambiator_setup_config(const r4k_context *context, const r4k_ambiator_setup_raw *raw,
                              r4k_ambiator_config *config) {
  const unsigned rate = r4k_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  const bool half_rate = r4k_rate_is_double(rate);
  const int dry_level = r4k_clamp_raw(raw->dry_level, dry_level_MIN, dry_level_MAX);
  const r4k_ambiator_params params = {
      .value = {(int16_t)r4k_clamp_raw(raw->size, size_MIN, size_MAX),
                (int16_t)r4k_clamp_raw(raw->shade, shade_MIN, shade_MAX),
                (int16_t)(raw->dry_enabled ? dry_level : dry_level_MIN),
                (int16_t)r4k_clamp_raw(raw->wet_level, wet_level_MIN, wet_level_MAX),
                (int16_t)r4k_clamp_raw(raw->diffusion, diffusion_MIN, diffusion_MAX),
                (int16_t)r4k_clamp_raw(raw->location, location_MIN, location_MAX),
                (int16_t)r4k_clamp_raw(raw->material, material_MIN, material_MAX),
                (int16_t)r4k_clamp_raw(raw->position, position_MIN, position_MAX), 0},
      .sample_rate = half_rate ? rate / 2 : rate,
      .half_rate = half_rate,
  };
  r4k_ambiator_config resolved = {0};
  if (!ambiator_resolve(&params, &resolved)) {
    return -1;
  }
  resolved.sample_rate = rate;
  *config = resolved;
  return 0;
}
