/* Reverse Delay setup, Delay block subtype 3: the twenty coefficient words
 * X+0..19, the Mix pair X:0x098ED0/X:0x098ED1, the grain length in milliseconds
 * and the grain period in four-frame chunks, all published by P:0x09423F.
 */
#include "gm2_revdelay_setup.h"

#include "gm2_delay_core.h"
#include "gm2_delay_design.h"
#include "gm2_lfo.h"
#include "gm2_mix.h"
#include "gm2_tick.h"

/* The descriptor windows P:0x0832CB clamps the raw values into. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  GM2_REVDELAY_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

/* A tap's walk grows 4 words a frame. It starts at its splice, stays audible
 * through its grain and the crossfade out, and must not wrap onto the newest audio
 * while it has gain: a grain plus GM2_JOB_FADE_STEP's 501-chunk crossfade fits
 * under the buffer, one chunk short of the tap that wraps exactly at its reset. A
 * grain under the crossfade's own length would have its splice deferred, so it is
 * no shorter than that. */
enum {
  REVDELAY_FADE_CHUNKS = 501,
  REVDELAY_GRAIN_CHUNKS_MIN = REVDELAY_FADE_CHUNKS + 1,
  REVDELAY_GRAIN_CHUNKS_MAX = (int)(GM2_DELAY_CORE_BUFFER_WORDS / (GM2_CHUNK_FRAMES * 4u)) -
      REVDELAY_FADE_CHUNKS - 1,
};

/* The shortest and longest grain in ms at `rate` Hz: the whole ms whose chunk
 * period still fits those ends. */
static int32_t revdelay_grain_ms_min(unsigned rate) {
  const uint64_t frames = (uint64_t)REVDELAY_GRAIN_CHUNKS_MIN * 1000u * GM2_CHUNK_FRAMES;
  return (int32_t)((frames + rate - 1u) / rate);
}

static int32_t revdelay_grain_ms_max(unsigned rate) {
  return (int32_t)((uint64_t)REVDELAY_GRAIN_CHUNKS_MAX * 1000u * GM2_CHUNK_FRAMES / rate);
}

/* A grain's length: the delay time, held in the exact path inside the grain's own
 * limits. `limited` says whether it was. */
static int32_t revdelay_grain_ms(unsigned rate, const gm2_revdelay_setup_raw *raw, int *limited) {
  const int32_t ms =
      gm2_delay_design_ms(raw->delay, delay_MIN, delay_MAX, raw->tempo, raw->beat_ms);
  *limited = 0;
  if (raw->tempo <= 0 || !gm2_lfo_beat_exact(raw->beat_ms)) {
    return ms;
  }
  const int32_t shortest = revdelay_grain_ms_min(rate);
  const int32_t longest = revdelay_grain_ms_max(rate);
  if (ms < shortest) {
    *limited = 1;
    return shortest;
  }
  if (ms > longest) {
    *limited = 1;
    return longest;
  }
  return ms;
}

int gm2_revdelay_setup_config(const gm2_context *context, const gm2_revdelay_setup_raw *raw,
                              gm2_revdelay_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }

  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, rate);

  gm2_mix_words(raw->out_level, raw->mix, &config->wet, &config->dry);

  gm2_delay_design_matrix(GM2_DELAY_DESIGN_REVDELAY, raw->feedback, 0,
                          &config->coef[GM2_DELAY_CORE_INPUT]);
  gm2_delay_design_output(GM2_DELAY_DESIGN_REVDELAY, 0, 0, 0, config->wet,
                          &config->coef[GM2_DELAY_CORE_OUTPUT]);
  gm2_delay_design_filters(&rate_words, GM2_DELAY_DESIGN_REVDELAY, raw->fb_hi_cut, raw->fb_lo_cut,
                           &config->coef[GM2_DELAY_CORE_FILTER]);

  int limited;
  config->delay_ms = revdelay_grain_ms(rate, raw, &limited);
  config->grain_chunks = gm2_tick_period(rate, (unsigned)config->delay_ms);
  return 0;
}

unsigned gm2_revdelay_tempo(const gm2_context *context, const gm2_revdelay_setup_raw *raw,
                            gm2_tempo_result out[GM2_REVDELAY_TEMPO_ENTRIES]) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || out == NULL || rate == 0u) {
    return 0;
  }
  if (raw->tempo <= 0) {
    out[0] = (gm2_tempo_result){(double)NAN, 0};
    return GM2_REVDELAY_TEMPO_ENTRIES;
  }
  int limited;
  const int32_t ms = revdelay_grain_ms(rate, raw, &limited);
  out[0] = (gm2_tempo_result){(double)ms, limited};
  return GM2_REVDELAY_TEMPO_ENTRIES;
}
