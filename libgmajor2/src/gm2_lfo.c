#include "gm2_lfo.h"

#include "gm2_dsp_math.h"
#include "gm2_tables.h"

/* Past 2^52 a double has no fraction left, and a NaN or an infinity has none
 * either: those positions sit on a cycle boundary. */
#define LFO_CYCLES_LIMIT 4503599627370496.0

/* 2^22, the low end of a normalized mantissa. */
#define LFO_MANTISSA_MIN 4194304.0

static const gm2_swf k_beat_min = GM2_SWF_CONST(0x666666u, 0x7Du);    /* 0.2 s */
static const gm2_swf k_log10 = GM2_SWF_CONST(0x6F2DECu, 0x7Eu);       /* 1 / ln 10 */
static const gm2_swf k_decade = GM2_SWF_CONST(0x500000u, 0x86u);      /* 80 steps */
static const gm2_swf k_speed_base = GM2_SWF_CONST(0x600000u, 0x84u);  /* 24 */
static const gm2_swf k_round = GM2_SWF_CONST(0x400008u, 0x7Fu);       /* just above 0.5 */

/* The nearest value on the 24-bit mantissa grid, for a positive one. */
static gm2_swf lfo_swf(double value) {
  gm2_swf out = {0, 150};
  while (value < LFO_MANTISSA_MIN) {
    value *= 2.0;
    out.e -= 1;
  }
  out.m = (int32_t)(value + 0.5);
  if (out.m > GM2_W24_MAX) { /* the rounding carried into the next power of two */
    out.m = (int32_t)LFO_MANTISSA_MIN;
    out.e += 1;
  }
  return out;
}

gm2_swf gm2_lfo_beat(double beat_ms) {
  return gm2_lfo_beat_exact(beat_ms) ? lfo_swf(beat_ms)
                                     : gm2_swf_from_int((int32_t)GM2_LFO_BEAT_MS_DEFAULT);
}

/* The rate of a Speed step: the fastest one sits at the routine's zero. */
static gm2_swf lfo_speed_rate(int speed) { return gm2_swf_hz80(speed - GM2_LFO_SPEED_MAX); }

/* P:0x08F30E: one cycle per note value, on a beat of at least 0.2 s, capped at
 * the fastest Speed. */
static gm2_lfo_tempo_rate lfo_tempo_rate(unsigned note, double beat_ms) {
  gm2_swf beat = gm2_swf_mul(gm2_lfo_beat(beat_ms), gm2_swf_thousandth);
  if (gm2_swf_cmp(beat, k_beat_min) < 0) {
    beat = k_beat_min;
  }
  const gm2_swf cycle = gm2_swf_div(gm2_swf_mul(gm2_swf_from_int(gm2_note_beats[note]), beat),
                                    gm2_swf_from_int(gm2_note_divisor[note]));
  const gm2_swf rate = gm2_swf_div(gm2_swf_one, cycle);
  const gm2_swf fastest = lfo_speed_rate(GM2_LFO_SPEED_MAX);
  if (gm2_swf_cmp(rate, fastest) > 0) {
    return (gm2_lfo_tempo_rate){fastest, 1};
  }
  return (gm2_lfo_tempo_rate){rate, 0};
}

/* The exact path: one cycle per note value at the host's beat, held at the Speed
 * range's ends. */
static gm2_lfo_tempo_rate lfo_tempo_rate_exact(unsigned note, double beat_ms) {
  const double cycle =
      (double)gm2_note_beats[note] * beat_ms / ((double)gm2_note_divisor[note] * 1000.0);
  const double hz = 1.0 / cycle;
  const gm2_swf fastest = lfo_speed_rate(GM2_LFO_SPEED_MAX);
  const gm2_swf slowest = lfo_speed_rate(0);
  if (!(hz <= gm2_swf_to_double(fastest))) { /* also catches a cycle that underflowed */
    return (gm2_lfo_tempo_rate){fastest, 1};
  }
  if (hz < gm2_swf_to_double(slowest)) {
    return (gm2_lfo_tempo_rate){slowest, 1};
  }
  return (gm2_lfo_tempo_rate){lfo_swf(hz), 0};
}

gm2_lfo_tempo_rate gm2_lfo_rate_tempo(int speed, unsigned note, double beat_ms) {
  if (note == 0u) {
    return (gm2_lfo_tempo_rate){lfo_speed_rate(speed), 0};
  }
  return gm2_lfo_beat_exact(beat_ms) ? lfo_tempo_rate_exact(note, beat_ms)
                                     : lfo_tempo_rate(note, beat_ms);
}

gm2_swf gm2_lfo_rate(int speed, unsigned note, double beat_ms) {
  return gm2_lfo_rate_tempo(speed, note, beat_ms).hz;
}

gm2_tempo_result gm2_lfo_tempo(const gm2_context *context, int32_t step, unsigned frames, int speed,
                               int note, double beat_ms) {
  const unsigned rate = gm2_context_rate(context);
  const int tempo = gm2_clamp_raw(note, 0, GM2_LFO_NOTE_MAX);
  if (tempo == 0 || rate == 0u) {
    return (gm2_tempo_result){(double)NAN, 0};
  }
  const gm2_lfo_tempo_rate hz = gm2_lfo_rate_tempo(speed, (unsigned)tempo, beat_ms);
  return (gm2_tempo_result){(double)step * (double)rate / (8388608.0 * (double)frames), hz.limited};
}

int32_t gm2_lfo_step(const gm2_rate_words *rate, gm2_swf hz) {
  return gm2_swf_to_q23(gm2_swf_mul(hz, rate->period));
}

int32_t gm2_lfo_rate_to_speed(gm2_swf hz) {
  gm2_swf steps = gm2_swf_sub(gm2_swf_mul(gm2_swf_ln(hz), k_log10), gm2_swf_one);
  steps = gm2_swf_sub(gm2_swf_mul(steps, k_decade), k_speed_base);
  return gm2_swf_to_int(gm2_swf_add(steps, k_round)) + GM2_LFO_SPEED_MAX;
}

int32_t gm2_lfo_phase_at(double beats, unsigned note) {
  const double cycles = beats * (double)gm2_note_divisor[note] / (double)gm2_note_beats[note];
  if (!(cycles > -LFO_CYCLES_LIMIT && cycles < LFO_CYCLES_LIMIT)) {
    return 0;
  }
  double fraction = cycles - (double)(int64_t)cycles;
  if (fraction < 0.0) {
    fraction += 1.0;
  }
  /* A full cycle wraps to 0: rounding up to 0x800000 is the next cycle's start, not
   * the last unit of this one. */
  const int32_t phase = (int32_t)(fraction * 8388608.0 + 0.5);
  return phase & 0x7FFFFF;
}
