#include "gm2_autowah_setup.h"

#include "gm2_dsp_math.h"
#include "gm2_lfo.h"
#include "gm2_mix.h"
#include "gm2_rate.h"
#include "gm2_swf.h"
#include "gm2_tick.h"
#include "gm2_wah_design.h"

/* The descriptor windows P:0x0832CB clamps the raw values into. */
enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  GM2_AUTOWAH_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int gm2_autowah_setup_config(const gm2_context *context, const gm2_autowah_setup_raw *raw,
                             gm2_autowah_config *config) {
  const unsigned rate = gm2_context_rate(context);
  if (raw == NULL || config == NULL || rate == 0u) {
    return -1;
  }
  const int speed = gm2_clamp_raw(raw->speed, speed_MIN, speed_MAX);
  const int tempo = gm2_clamp_raw(raw->tempo, tempo_MIN, tempo_MAX);
  const int shape = gm2_clamp_raw(raw->shape, shape_MIN, shape_MAX);

  gm2_rate_words rate_words;
  gm2_rate_words_init(&rate_words, rate);

  config->shift = gm2_wah_design_shift(raw->range);
  config->shape = shape;
  /* P:0x0924C1: the LFO advances once a chunk, so its step is four frames of
   * phase. */
  const gm2_swf hz = gm2_lfo_rate(speed, (unsigned)tempo, raw->beat_ms);
  config->lfo_step = gm2_swf_to_q23(gm2_swf_mul(gm2_swf_mul(hz, gm2_swf_four), rate_words.period));
  config->note = (unsigned)tempo;
  gm2_mix_words(raw->out_level, raw->mix, &config->wet, &config->dry);
  config->tick_chunks = gm2_tick_chunks(rate);
  return 0;
}

unsigned gm2_autowah_tempo(const gm2_context *context, const gm2_autowah_setup_raw *raw,
                           gm2_tempo_result out[GM2_AUTOWAH_TEMPO_ENTRIES]) {
  gm2_autowah_config config;
  if (raw == NULL || out == NULL || gm2_autowah_setup_config(context, raw, &config) != 0) {
    return 0;
  }
  out[0] = gm2_lfo_tempo(context, config.lfo_step, GM2_CHUNK_FRAMES, raw->speed, raw->tempo,
                         raw->beat_ms);
  return GM2_AUTOWAH_TEMPO_ENTRIES;
}
