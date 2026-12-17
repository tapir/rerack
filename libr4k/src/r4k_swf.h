/* The H8's software-float routines and its truncating coefficient conversion.
 * These are not the round-to-nearest audio conversions in r4k_convert.h. */
#ifndef R4K_SWF_H
#define R4K_SWF_H

#include <stdint.h>

/* The four operations as the H8 leaves them: each result is rounded to a
 * float before the next operation reads it, which keeps the compiler from
 * contracting or widening a chain of them. */
static inline float r4k_swf_add(float a, float b) {
  volatile float sum = a + b;
  return sum;
}

static inline float r4k_swf_sub(float a, float b) {
  volatile float difference = a - b;
  return difference;
}

static inline float r4k_swf_mul(float a, float b) {
  volatile float product = a * b;
  return product;
}

static inline float r4k_swf_div(float a, float b) {
  volatile float quotient = a / b;
  return quotient;
}

float r4k_swf_exp(float exponent);
float r4k_swf_exp_12882(float value);
float r4k_swf_log(float value);
float r4k_swf_log10(float value);
float r4k_swf_sqrt(float value);
float r4k_swf_tan(float radians);
float r4k_swf_pow(float base, float exponent);
float r4k_swf_db_to_gain(float db);
float r4k_swf_pow_db(float db);
float r4k_swf_level_db(int level);
float r4k_swf_mixer_db(int level);
int32_t r4k_swf_q23(float value);
int32_t r4k_swf_trim(float db);

#endif /* R4K_SWF_H */
