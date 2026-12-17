#include "r4k_swf.h"

#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == sizeof(uint32_t) && FLT_RADIX == 2 && FLT_MANT_DIG == 24 &&
                   FLT_MAX_EXP == 128,
               "H8 parameter math requires binary32 float");

float r4k_swf_exp(float exponent) {
  if (isnan(exponent)) {
    return signbit(exponent) ? 0.0f : FLT_MAX;
  }
  if (fabsf(exponent) < FLT_MIN) {
    return exponent == 0.0f && !signbit(exponent) ? 1.0f : 0x1.fffffep-1f;
  }
  if (exponent < -88.0f) {
    return 0.0f;
  }
  if (exponent > 88.0f) {
    return FLT_MAX;
  }
  const float scale = r4k_swf_mul(exponent, 0x1.715476p+0f);
  /* A negative exponent keeps its fraction in (0, 1], so a scale that lands on a
   * negative integer still takes the polynomial at 1.0 instead of the half step. */
  int power;
  if (scale >= 0.0f) {
    power = (int)scale;
  } else {
    power = -((int)-scale + 1);
  }
  float fraction = scale - (float)power;
  const int half = fraction < 0.5f;
  if (half) {
    fraction += 0.5f;
  }
  float gain = 0x1.c72118p-13f;
  gain = r4k_swf_mul(gain, fraction) + 0x1.461954p-10f;
  gain = r4k_swf_mul(gain, fraction) + 0x1.3d28p-7f;
  gain = r4k_swf_mul(gain, fraction) + 0x1.c685p-5f;
  gain = r4k_swf_mul(gain, fraction) + 0x1.ebfd9ep-3f;
  gain = r4k_swf_mul(gain, fraction) + 0x1.62e42ap-1f;
  gain = r4k_swf_mul(gain, fraction) + 1.0f;
  if (half) {
    gain = r4k_swf_mul(gain, 0x1.6a09e6p-1f);
  }
  /* The host adjusts the encoded exponent directly, including at the subnormal boundary. */
  uint32_t bits;
  memcpy(&bits, &gain, sizeof(bits));
  bits += (uint32_t)power << 23;
  memcpy(&gain, &bits, sizeof(gain));
  return gain;
}

/* The exp at H8 0x12882 uses a different polynomial than the one at 0x4fcc8. */
float r4k_swf_exp_12882(float value) {
  if (isnan(value) || value > 709.78271484375f || value < -708.39642333984375f) {
    return 0.0f;
  }
  const float magnitude = value < 0.0f ? -value : value;
  if (magnitude < 0x1.79ca10p-67f) {
    return 1.0f;
  }
  const float half = value >= 0.0f ? 0.5f : -0.5f;
  const int exponent = (int)(r4k_swf_mul(value, 0x1.715476p+0f) + half);
  const float scaled = (float)exponent;
  float remainder = value - r4k_swf_mul(scaled, 0x1.630000p-1f);
  remainder -= r4k_swf_mul(scaled, -0x1.bd0106p-13f);
  const float square = r4k_swf_mul(remainder, remainder);
  float numerator = r4k_swf_mul(square, 0x1.152a46p-16f) + 0x1.c70e46p-8f;
  numerator = r4k_swf_mul(numerator, square) + 0.25f;
  numerator = r4k_swf_mul(numerator, remainder);
  float denominator = r4k_swf_mul(square, 0x1.03f996p-11f) + 0x1.c718e8p-5f;
  denominator = r4k_swf_mul(denominator, square) + 0.5f;
  float result = numerator / (denominator - numerator) + 0.5f;
  uint32_t bits;
  memcpy(&bits, &result, sizeof(bits));
  /* The H8 scaler flushes underflow instead of wrapping the exponent field. */
  const int power = exponent + 1;
  const int biased = (int)((bits >> 23) & 0xffu) + power;
  if (power < -250 || biased < 1) {
    return 0.0f;
  }
  if (power > 256 || biased > 254) {
    return FLT_MAX;
  }
  bits += (uint32_t)power << 23;
  memcpy(&result, &bits, sizeof(result));
  return result;
}

float r4k_swf_log(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  if (bits == 0) {
    return -FLT_MAX;
  }
  if ((bits & 0x80000000u) != 0) {
    return FLT_MAX;
  }
  unsigned power = ((bits >> 23) + 130) & 0xffu;
  bits = (bits & 0x7fffffu) | 0x3f000000u;
  float fraction;
  memcpy(&fraction, &bits, sizeof(fraction));
  if (fraction < 0x1.6a09e6p-1f) {
    fraction *= 2.0f;
    power = (power - 1) & 0xffu;
  }
  const int scale = (int)power - (power >= 128 ? 256 : 0);
  const float ratio = (fraction - 1.0f) / (fraction + 1.0f);
  const float square = r4k_swf_mul(ratio, ratio);
  float result = r4k_swf_mul(square, 0x1.a92444p-2f) + 0x1.5537bap-1f;
  result = r4k_swf_mul(result, square) + 0x1.000008p+1f;
  result = r4k_swf_mul(result, ratio);
  return r4k_swf_mul((float)scale, 0x1.62e43p-1f) + result;
}

float r4k_swf_log10(float value) {
  if (signbit(value) || value == 0.0f) {
    return r4k_swf_log(value);
  }
  return r4k_swf_mul(r4k_swf_log(value), 0x1.bcb7b2p-2f);
}

/* ROM 0x50062, one Newton step from a linear estimate. It is not correctly
 * rounded: sqrt(2) comes back one step above the IEEE result. */
float r4k_swf_sqrt(float value) {
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  if (!(value > 0.0f)) {
    return bits == 0 ? 0.0f : FLT_MAX;
  }
  const int exponent = (int)((bits >> 23) & 0xffu) - 126;
  bits = (bits & 0x007fffffu) | 0x3f000000u;
  float mantissa;
  memcpy(&mantissa, &bits, sizeof(mantissa));
  float root = r4k_swf_mul(mantissa + 0x1.84078ap-1f, 0x1.24a234p-1f);
  root = root + mantissa / root;
  int scale;
  if ((exponent & 1) != 0) {
    root = r4k_swf_mul(root, 0x1.6a09e6p+0f);
    scale = (exponent - 1) / 2;
  } else {
    scale = exponent / 2;
  }
  uint32_t scaled;
  memcpy(&scaled, &root, sizeof(scaled));
  scaled += (uint32_t)(scale * 128) << 16;
  memcpy(&root, &scaled, sizeof(root));
  const float quotient = value / root;
  return quotient + r4k_swf_mul(root, 0.25f);
}

/* ROM 0x50188 reduces the angle to quarter turns with 4/pi and fits the tangent
 * on one quarter with a rational pair. libm disagrees in the last steps, and the
 * poles differ outright: the H8 divider answers x/0 with 0x7fffffff, so tan(pi/2)
 * is 0xffffffff rather than an infinity. */
float r4k_swf_tan(float radians) {
  int flip = radians < 0.0f;
  const float turns = fabsf(radians) * 0x1.45f306p+0f;
  int quadrant = 0;
  float argument = turns;
  /* shortcut: starts at 1e7 quarter turns the ROM's modf gives up and reports a
   * saturated quadrant; no design angle exceeds 1.6 radians. */
  if (fabsf(turns) < 10000000.0f) {
    quadrant = (int)turns;
    argument = turns - (float)quadrant;
  }
  int reciprocal = 0;
  switch ((unsigned)quadrant & 3u) {
  case 1:
    argument = 1.0f - argument;
    reciprocal = 1;
    break;
  case 2:
    flip = !flip;
    reciprocal = 1;
    break;
  case 3:
    argument = 1.0f - argument;
    flip = !flip;
    break;
  default:
    break;
  }
  const float square = r4k_swf_mul(argument, argument);
  const float numerator = r4k_swf_mul(square, -0x1.90eca8p+3f) + 0x1.a7b2e0p+7f;
  const float denominator = r4k_swf_mul(square + -0x1.1da87ap+6f, square) + 0x1.0dbc2ap+8f;
  float result = r4k_swf_mul(argument, numerator / denominator);
  if (reciprocal != 0) {
    result = 1.0f / result;
  }
  uint32_t bits;
  memcpy(&bits, &result, sizeof(bits));
  if (flip != 0 && (bits & 0xffff0000u) != 0) {
    result = -result;
  }
  return result;
}

/* ROM 0x8456 converts to an integer by shifting, answering 0 below one and
 * 0x7fffffff above 2^31, so no float reaches an out-of-range C conversion. */
static int32_t swf_to_integer(float value) {
  const float magnitude = fabsf(value);
  if (!(magnitude >= 1.0f)) {
    return 0;
  }
  if (!(magnitude < 2147483648.0f)) {
    return value < 0.0f ? -0x7fffffff : 0x7fffffff;
  }
  return (int32_t)value;
}

/* ROM 0x50f2a floors towards minus infinity, but hands back the argument once
 * its magnitude reaches 1e7. */
static float swf_round_down(float value) {
  if (!(fabsf(value) < 10000000.0f)) {
    return value;
  }
  if (value < 0.0f) {
    float whole = (float)swf_to_integer(-value);
    if (-value - whole != 0.0f) {
      whole += 1.0f;
    }
    return whole != 0.0f ? -whole : whole;
  }
  return (float)swf_to_integer(value);
}

/* ROM 0x51144 splits the base into a mantissa in [0.5, 1) and a binary exponent,
 * then raises the mantissa by squaring and takes the rest through exp. The
 * result is a couple of steps off the correctly rounded one, so libm powf is not
 * a substitute. */
float r4k_swf_pow(float base, float exponent) {
  uint32_t base_bits, exponent_bits;
  memcpy(&base_bits, &base, sizeof(base_bits));
  memcpy(&exponent_bits, &exponent, sizeof(exponent_bits));
  if (exponent_bits == 0) {
    return 1.0f;
  }
  if (base_bits == 0) {
    return 0.0f;
  }
  if ((base_bits & 0x7fffffffu) == 0x7f7fffffu) {
    return base;
  }
  if (exponent_bits == 0x7f7fffffu) {
    return FLT_MAX;
  }
  if (exponent_bits == 0xff7fffffu) {
    return 0.0f;
  }
  int parity = 0;
  if (base < 0.0f) {
    const int32_t whole = swf_to_integer(exponent);
    if (exponent - (float)whole > 0x1p-22f) {
      return 0.0f;
    }
    parity = whole & 1;
    base_bits &= 0x7fffffffu;
  }
  const int32_t binary = (int)(int8_t)(uint8_t)(((base_bits >> 23) & 0xffu) + 0x82u);
  float mantissa;
  const uint32_t mantissa_bits = (base_bits & 0x807fffffu) | 0x3f000000u;
  memcpy(&mantissa, &mantissa_bits, sizeof(mantissa));
  const float scaled = r4k_swf_mul(exponent, (float)binary);
  const float whole = swf_round_down(scaled);
  const int32_t count = swf_to_integer(whole);
  /* The H8 adder drops an operand more than 24 binary exponents away. */
  const float fraction = count == -1 && fabsf(exponent) < 0x1p-24f ? 1.0f : exponent - (float)count;
  const float carrier =
      r4k_swf_mul(fraction, r4k_swf_log(mantissa)) + r4k_swf_mul(scaled - whole, 0x1.62e430p-1f);
  float power = 1.0f;
  if (count != 0) {
    float square = mantissa;
    unsigned steps = count < 0 ? 0u - (unsigned)count : (unsigned)count;
    for (;;) {
      if ((steps & 1u) != 0) {
        power = r4k_swf_mul(power, square);
      }
      if (steps == 1) {
        break;
      }
      square = r4k_swf_mul(square, square);
      steps >>= 1;
    }
    if (count < 0) {
      power = 1.0f / power;
    }
  }
  uint32_t power_bits;
  memcpy(&power_bits, &power, sizeof(power_bits));
  power_bits += (uint32_t)((int8_t)(count & 0xff) * 128) << 16;
  memcpy(&power, &power_bits, sizeof(power));
  const float result = r4k_swf_mul(r4k_swf_exp(carrier), power);
  if (fabsf(result) < FLT_MIN) {
    return 0.0f;
  }
  uint32_t result_bits;
  memcpy(&result_bits, &result, sizeof(result_bits));
  return parity != 0 && (result_bits & 0xffff0000u) != 0 ? -result : result;
}

float r4k_swf_db_to_gain(float db) {
  const float exponent = r4k_swf_mul(db, 0x1.d79182p-4f);
  return fabsf(exponent) < FLT_MIN ? 1.0f : r4k_swf_exp(exponent);
}

float r4k_swf_pow_db(float db) {
  if (db == 0.0f) {
    return 1.0f;
  }
  if (!(db >= -200.0f && db <= 60.0f)) {
    return db > 60.0f ? FLT_MAX : 0.0f;
  }
  return r4k_swf_pow(10.0f, r4k_swf_mul(db, 0x1.99999ap-5f));
}

float r4k_swf_level_db(int level) {
  if (level <= -100) {
    return -200.0f;
  }
  if (level < -80) {
    return (float)((level + 80) * 3 - 40);
  }
  return level < 0 ? 0.5f * (float)level : 0.0f;
}

float r4k_swf_mixer_db(int level) { return r4k_swf_mul(r4k_swf_level_db(level), 0x1.00e102p0f); }

int32_t r4k_swf_q23(float value) {
  if (!isfinite(value)) {
    return 0;
  }
  if (value >= 1.0f) {
    return 0x7fffff;
  }
  if (value <= -1.0f) {
    return -0x800000;
  }
  return (int32_t)(value * 0x1p23f);
}

int32_t r4k_swf_trim(float db) { return r4k_swf_q23(r4k_swf_db_to_gain(db) - 1.0f); }
