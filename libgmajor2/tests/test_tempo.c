/* The tempo path checked against what it plays: a delay's echo against the note's
 * true length, an LFO's phase advance against the rate its report gives.
 */
#include "gm2.h"
#include "gm2_delay_core.h"
#include "gm2_lfo.h"
#include "gm2_tables.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BEATS_MAX 2500.0
#define RUN_FRAMES 200000u
/* An LFO run: the frames it settles over, then the frames it measures. */
#define LFO_SETTLE 9600u
#define LFO_FRAMES 12000u

static int32_t k_in_l[RUN_FRAMES];
static int32_t k_in_r[RUN_FRAMES];
static int32_t k_out_l[RUN_FRAMES];
static int32_t k_out_r[RUN_FRAMES];

static unsigned failures;
/* The widest gap between what an effect plays and what it reports: in samples of
 * the rate, in milliseconds of a grain, and in phase-step words. */
static double worst_delay;
static double worst_grain;
static double worst_lfo;

static void failed(void) { failures++; }

static void __attribute__((format(printf, 1, 2))) complain(const char *format, ...) {
  va_list args;
  printf("     ");
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  putchar('\n');
  failed();
}

/* The note values' beats, 1..16, as the delay and the LFO read them. */
static double note_beats(int note) {
  return (double)gm2_note_beats[note] / (double)gm2_note_divisor[note];
}

/* --- the delays: the echo of an impulse against the note's length --------- */

/* The first frame the impulse's echo answers on, or -1. */
static int first_echo(const int32_t *out, size_t frames) {
  for (size_t i = 0; i < frames; i++) {
    if (out[i] != 0) {
      return (int)i;
    }
  }
  return -1;
}

/* A run of `frames` frames with an impulse at frame 0, through one effect. */
static void impulse(size_t frames, void *state, const void *config,
                    void (*process)(void *, const void *, const int32_t *, const int32_t *,
                                    int32_t *, int32_t *, size_t)) {
  memset(k_in_l, 0, frames * sizeof k_in_l[0]);
  memset(k_in_r, 0, frames * sizeof k_in_r[0]);
  k_in_l[0] = 0x7FFFFF;
  k_in_r[0] = 0x7FFFFF;
  process(state, config, k_in_l, k_in_r, k_out_l, k_out_r, frames);
}

static void pingpong_process(void *state, const void *config, const int32_t *in_l,
                             const int32_t *in_r, int32_t *out_l, int32_t *out_r, size_t frames) {
  gm2_pingpong_process_split(state, config, in_l, in_r, out_l, out_r, frames);
}

static void dualdelay_process(void *state, const void *config, const int32_t *in_l,
                              const int32_t *in_r, int32_t *out_l, int32_t *out_r, size_t frames) {
  gm2_dualdelay_process_split(state, config, in_l, in_r, out_l, out_r, frames);
}

static void dyndelay_process(void *state, const void *config, const int32_t *in_l,
                             const int32_t *in_r, int32_t *out_l, int32_t *out_r, size_t frames) {
  gm2_dyndelay_process_split(state, config, in_l, in_r, out_l, out_r, frames);
}

/* The delay of the Ping Pong's two lines, both on the one delay time. */
static double pingpong_measure(const gm2_context *context, unsigned entry, int note, double beat_ms,
                               double value) {
  (void)entry;
  const unsigned rate = gm2_context_rate(context);
  const gm2_pingpong_setup_raw raw = {.delay = 0,
                                      .tempo = note,
                                      .width = 75,
                                      .feedback = 0,
                                      .fb_hi_cut = 54,
                                      .fb_lo_cut = 10,
                                      .mix = 100,
                                      .out_level = 0,
                                      .beat_ms = beat_ms};
  gm2_pingpong_config config;
  gm2_pingpong_state *state = malloc(sizeof *state);
  if (state == NULL || gm2_pingpong_setup_config(context, &raw, &config) != 0) {
    free(state);
    return (double)NAN;
  }
  gm2_pingpong_state_init(state, &config);
  const size_t frames = (size_t)((value + 2.0) * (double)rate / 1000.0);
  impulse(frames, state, &config, pingpong_process);
  free(state);
  const int echo = first_echo(k_out_l, frames);
  return echo < 0 ? (double)NAN : (double)echo * 1000.0 / (double)rate;
}

/* Pan 1 hard left and Pan 2 hard right, so each channel answers for one line. */
static double dualdelay_measure(const gm2_context *context, unsigned entry, int note,
                                double beat_ms, double value) {
  const unsigned rate = gm2_context_rate(context);
  const gm2_dualdelay_setup_raw raw = {.delay_1 = 0,
                                       .delay_2 = 0,
                                       .tempo_1 = note,
                                       .tempo_2 = note,
                                       .feedback_1 = 0,
                                       .feedback_2 = 0,
                                       .fb_hi_cut = 54,
                                       .fb_lo_cut = 10,
                                       .pan_1 = -50,
                                       .pan_2 = 50,
                                       .mix = 100,
                                       .out_level = 0,
                                       .beat_ms = beat_ms};
  gm2_dualdelay_config config;
  gm2_dualdelay_state *state = malloc(sizeof *state);
  if (state == NULL || gm2_dualdelay_setup_config(context, &raw, &config) != 0) {
    free(state);
    return (double)NAN;
  }
  gm2_dualdelay_state_init(state, &config);
  const size_t frames = (size_t)((value + 2.0) * (double)rate / 1000.0);
  impulse(frames, state, &config, dualdelay_process);
  free(state);
  const int echo = first_echo(entry == 0u ? k_out_l : k_out_r, frames);
  return echo < 0 ? (double)NAN : (double)echo * 1000.0 / (double)rate;
}

/* The Dynamic Delay's tempo line, which reads the left input and answers left. */
static double dyndelay_measure(const gm2_context *context, unsigned entry, int note, double beat_ms,
                               double value) {
  (void)entry;
  const unsigned rate = gm2_context_rate(context);
  const gm2_dyndelay_setup_raw raw = {.delay = 0,
                                      .tempo = note,
                                      .offset = 0,
                                      .feedback = 0,
                                      .fb_hi_cut = 54,
                                      .fb_lo_cut = 10,
                                      .sense = -50,
                                      .damp = 0,
                                      .release = 21,
                                      .mix = 100,
                                      .out_level = 0,
                                      .beat_ms = beat_ms};
  gm2_dyndelay_config config;
  gm2_dyndelay_state *state = malloc(sizeof *state);
  if (state == NULL || gm2_dyndelay_setup_config(context, &raw, &config) != 0) {
    free(state);
    return (double)NAN;
  }
  gm2_dyndelay_state_init(state, &config);
  const size_t frames = (size_t)((value + 2.0) * (double)rate / 1000.0);
  impulse(frames, state, &config, dyndelay_process);
  free(state);
  const int echo = first_echo(k_out_l, frames);
  return echo < 0 ? (double)NAN : (double)echo * 1000.0 / (double)rate;
}

/* The Reverse Delay's grain: the frames between two splices of its 1 kHz timer. */
static double revdelay_measure(const gm2_context *context, unsigned entry, int note, double beat_ms,
                               double value) {
  (void)entry;
  const unsigned rate = gm2_context_rate(context);
  const gm2_revdelay_setup_raw raw = {.delay = 50,
                                      .tempo = note,
                                      .feedback = 0,
                                      .fb_hi_cut = 54,
                                      .fb_lo_cut = 10,
                                      .mix = 100,
                                      .out_level = 0,
                                      .beat_ms = beat_ms};
  gm2_revdelay_config config;
  gm2_revdelay_state *state = malloc(sizeof *state);
  if (state == NULL || gm2_revdelay_setup_config(context, &raw, &config) != 0) {
    free(state);
    return (double)NAN;
  }
  gm2_revdelay_state_init(state, &config);
  const size_t frames = 3u * (size_t)(value * (double)rate / 1000.0) + 8u;
  unsigned previous = 0;
  size_t last = 0;
  size_t interval = 0;
  int clicked = 0;
  for (size_t i = 0; i < frames && i < RUN_FRAMES; i++) {
    const int32_t in[GM2_CHANNELS] = {0x400000, 0x400000};
    int32_t out[GM2_CHANNELS];
    gm2_revdelay_process_frame(state, &config, in, out);
    const unsigned tick = state->tick;
    if (tick < previous) {
      interval = last != 0 ? i - last : 0;
      last = i;
    }
    previous = tick;
    /* Only a splice takes a tap back to the buffer's newest audio, and only from
     * the silent one: one that moves while it has gain wrapped, a click. */
    for (unsigned n = 0; n < GM2_DELAY_CORE_LINES; n++) {
      for (unsigned t = 0; t < GM2_DELAY_CORE_TAPS; t++) {
        clicked |= state->core.line[n].rev_offset[t] == 0 && state->core.line[n].tap_gain[t] != 0;
      }
    }
  }
  free(state);
  if (clicked != 0) {
    complain("revdelay: %d at %g ms: a grain of %.0f ms wraps and clicks", note, beat_ms, value);
  }
  return last == 0 ? (double)NAN : (double)interval * 1000.0 / (double)rate;
}

typedef struct {
  const char *name;
  unsigned entries;
  unsigned (*report)(const gm2_context *, int note, double beat_ms, gm2_tempo_result *out);
  double (*measure)(const gm2_context *, unsigned entry, int note, double beat_ms, double value);
  /* The whole-ms timer a grain's splice follows, where a millisecond is the unit. */
  int grain;
} delay_case;

static unsigned pingpong_report(const gm2_context *context, int note, double beat_ms,
                                gm2_tempo_result out[GM2_PINGPONG_TEMPO_ENTRIES]) {
  const gm2_pingpong_setup_raw raw = {.delay = 0, .tempo = note, .beat_ms = beat_ms};
  return gm2_pingpong_tempo(context, &raw, out);
}

static unsigned dualdelay_report(const gm2_context *context, int note, double beat_ms,
                                 gm2_tempo_result out[GM2_DUALDELAY_TEMPO_ENTRIES]) {
  const gm2_dualdelay_setup_raw raw = {
      .delay_1 = 0, .delay_2 = 0, .tempo_1 = note, .tempo_2 = note, .beat_ms = beat_ms};
  return gm2_dualdelay_tempo(context, &raw, out);
}

static unsigned dyndelay_report(const gm2_context *context, int note, double beat_ms,
                                gm2_tempo_result out[GM2_DYNDELAY_TEMPO_ENTRIES]) {
  const gm2_dyndelay_setup_raw raw = {.delay = 0, .tempo = note, .beat_ms = beat_ms};
  return gm2_dyndelay_tempo(context, &raw, out);
}

static unsigned revdelay_report(const gm2_context *context, int note, double beat_ms,
                                gm2_tempo_result out[GM2_REVDELAY_TEMPO_ENTRIES]) {
  const gm2_revdelay_setup_raw raw = {.delay = 50, .tempo = note, .beat_ms = beat_ms};
  return gm2_revdelay_tempo(context, &raw, out);
}

static const delay_case k_delays[] = {
    {"pingpong", GM2_PINGPONG_TEMPO_ENTRIES, pingpong_report, pingpong_measure, 0},
    {"dualdelay", GM2_DUALDELAY_TEMPO_ENTRIES, dualdelay_report, dualdelay_measure, 0},
    {"dyndelay", GM2_DYNDELAY_TEMPO_ENTRIES, dyndelay_report, dyndelay_measure, 0},
    {"revdelay", GM2_REVDELAY_TEMPO_ENTRIES, revdelay_report, revdelay_measure, 1},
};

static void delay_check(const delay_case *effect, const gm2_context *context) {
  static const double k_beats[] = {100.0, 333.3, 500.0, 1000.0, BEATS_MAX};
  const unsigned rate = gm2_context_rate(context);
  const double sample_ms = 1000.0 / (double)rate;
  for (int note = 1; note <= (int)GM2_LFO_NOTE_MAX; note++) {
    for (unsigned b = 0; b < sizeof k_beats / sizeof k_beats[0]; b++) {
      gm2_tempo_result out[GM2_DUALDELAY_TEMPO_ENTRIES] = {{(double)NAN, 0}, {(double)NAN, 0}};
      const unsigned count = effect->report(context, note, k_beats[b], out);
      if (count != effect->entries) {
        complain("%s: %d at %g ms gives %u entries, not %u", effect->name, note, k_beats[b], count,
                 effect->entries);
        continue;
      }
      const double length = k_beats[b] * note_beats(note);
      const double tolerance = effect->grain != 0 ? 1.0 : sample_ms;
      for (unsigned entry = 0; entry < count; entry++) {
        const double measured = effect->measure(context, entry, note, k_beats[b], out[entry].value);
        if (!(measured == measured)) {
          complain("%s: %d at %g ms, entry %u: no answer", effect->name, note, k_beats[b], entry);
          continue;
        }
        if (fabs(measured - out[entry].value) > tolerance) {
          complain("%s: %d at %g ms, entry %u: plays %.4f ms, reports %.4f ms", effect->name, note,
                   k_beats[b], entry, measured, out[entry].value);
        }
        const double gap = fabs(measured - out[entry].value);
        if (effect->grain != 0 ? gap > worst_grain : gap * (double)rate / 1000.0 > worst_delay) {
          if (effect->grain != 0) {
            worst_grain = gap;
          } else {
            worst_delay = gap * (double)rate / 1000.0;
          }
        }
        if (out[entry].limited != 0) {
          if (fabs(measured - length) <= tolerance) {
            complain("%s: %d at %g ms, entry %u: reports a limit it does not hold", effect->name,
                     note, k_beats[b], entry);
          }
        } else if (fabs(measured - length) > tolerance) {
          complain("%s: %d at %g ms, entry %u: plays %.4f ms, the note is %.4f ms", effect->name,
                   note, k_beats[b], entry, measured, length);
        }
      }
    }
  }
  /* Tempo at Ignore follows no beat. */
  gm2_tempo_result out[GM2_DUALDELAY_TEMPO_ENTRIES] = {{0.0, 0}, {0.0, 0}};
  const unsigned count = effect->report(context, 0, BEATS_MAX, out);
  if (count != effect->entries || !isnan(out[0].value)) {
    complain("%s: Tempo at Ignore is not NaN", effect->name);
  }
  /* A report without a context or a raw struct writes nothing. */
  if (effect->report(context, 6, BEATS_MAX, NULL) != 0) {
    complain("%s: reports through a NULL result", effect->name);
  }
}

/* --- the LFOs: the phase advance against the rate the report gives -------- */

/* One LFO effect as the test drives it: the report of a Tempo value and beat, and
 * an instance whose phase the run reads. */
typedef struct {
  const char *name;
  unsigned entries;
  unsigned (*report)(const gm2_context *, int tempo, double beat_ms, gm2_tempo_result *out);
  void *(*open)(const gm2_context *, int tempo, double beat_ms);
  int32_t (*phase)(const void *instance);
  void (*run)(void *instance, const int32_t in[GM2_CHANNELS], int32_t out[GM2_CHANNELS]);
} lfo_case;

#define TEMPO_LFO(name, upper, phase_of, ...)                                                      \
  typedef struct {                                                                                 \
    gm2_##name##_config config;                                                                    \
    gm2_##name##_state state;                                                                      \
  } name##_instance;                                                                               \
  static unsigned name##_report(const gm2_context *context, int tempo, double beat_ms,             \
                                gm2_tempo_result out[GM2_##upper##_TEMPO_ENTRIES]) {               \
    const gm2_##name##_setup_raw raw = __VA_ARGS__;                                                \
    return gm2_##name##_tempo(context, &raw, out);                                                 \
  }                                                                                                \
  static void *name##_open(const gm2_context *context, int tempo, double beat_ms) {                \
    name##_instance *self = malloc(sizeof *self);                                                  \
    const gm2_##name##_setup_raw raw = __VA_ARGS__;                                                \
    if (self == NULL || gm2_##name##_setup_config(context, &raw, &self->config) != 0) {            \
      free(self);                                                                                  \
      return NULL;                                                                                 \
    }                                                                                              \
    gm2_##name##_state_init(&self->state, &self->config);                                          \
    return self;                                                                                   \
  }                                                                                                \
  static int32_t name##_phase(const void *instance) {                                              \
    const name##_instance *self = instance;                                                        \
    return (phase_of);                                                                             \
  }                                                                                                \
  static void name##_run(void *instance, const int32_t in[GM2_CHANNELS],                           \
                         int32_t out[GM2_CHANNELS]) {                                              \
    name##_instance *self = instance;                                                              \
    gm2_##name##_process_frame(&self->state, &self->config, in, out);                              \
  }

TEMPO_LFO(tremolo, TREMOLO, self->state.phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(panner, PANNER, self->state.phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(autowah, AUTOWAH, self->state.lfo_phase, {.tempo = tempo, .mix = 100, .beat_ms = beat_ms})
TEMPO_LFO(cchorus, CCHORUS, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(achorus, ACHORUS, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(trichorus, TRICHORUS, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(trichorus_asym, TRICHORUS_ASYM, self->state.lfo_phase,
          {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(cflanger, CFLANGER, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(aflanger, AFLANGER, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(tzflanger_neg, TZFLANGER_NEG, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(tzflanger_pos, TZFLANGER_POS, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(vibrato, VIBRATO, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(vintphaser, VINTPHASER, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(smoothphaser, SMOOTHPHASER, self->state.lfo_phase, {.tempo = tempo, .beat_ms = beat_ms})
TEMPO_LFO(vintunivibe, VINTUNIVIBE, self->state.lfo_phase, {.tempo_1 = tempo, .beat_ms = beat_ms})
TEMPO_LFO(modunivibe, MODUNIVIBE, self->state.lfo_phase, {.tempo_1 = tempo, .beat_ms = beat_ms})

static const lfo_case k_lfos[] = {
    {"tremolo", GM2_TREMOLO_TEMPO_ENTRIES, tremolo_report, tremolo_open, tremolo_phase,
     tremolo_run},
    {"panner", GM2_PANNER_TEMPO_ENTRIES, panner_report, panner_open, panner_phase, panner_run},
    {"autowah", GM2_AUTOWAH_TEMPO_ENTRIES, autowah_report, autowah_open, autowah_phase,
     autowah_run},
    {"cchorus", GM2_CCHORUS_TEMPO_ENTRIES, cchorus_report, cchorus_open, cchorus_phase,
     cchorus_run},
    {"achorus", GM2_ACHORUS_TEMPO_ENTRIES, achorus_report, achorus_open, achorus_phase,
     achorus_run},
    {"trichorus", GM2_TRICHORUS_TEMPO_ENTRIES, trichorus_report, trichorus_open, trichorus_phase,
     trichorus_run},
    {"trichorus_asym", GM2_TRICHORUS_ASYM_TEMPO_ENTRIES, trichorus_asym_report, trichorus_asym_open,
     trichorus_asym_phase, trichorus_asym_run},
    {"cflanger", GM2_CFLANGER_TEMPO_ENTRIES, cflanger_report, cflanger_open, cflanger_phase,
     cflanger_run},
    {"aflanger", GM2_AFLANGER_TEMPO_ENTRIES, aflanger_report, aflanger_open, aflanger_phase,
     aflanger_run},
    {"tzflanger_neg", GM2_TZFLANGER_NEG_TEMPO_ENTRIES, tzflanger_neg_report, tzflanger_neg_open,
     tzflanger_neg_phase, tzflanger_neg_run},
    {"tzflanger_pos", GM2_TZFLANGER_POS_TEMPO_ENTRIES, tzflanger_pos_report, tzflanger_pos_open,
     tzflanger_pos_phase, tzflanger_pos_run},
    {"vibrato", GM2_VIBRATO_TEMPO_ENTRIES, vibrato_report, vibrato_open, vibrato_phase,
     vibrato_run},
    {"vintphaser", GM2_VINTPHASER_TEMPO_ENTRIES, vintphaser_report, vintphaser_open,
     vintphaser_phase, vintphaser_run},
    {"smoothphaser", GM2_SMOOTHPHASER_TEMPO_ENTRIES, smoothphaser_report, smoothphaser_open,
     smoothphaser_phase, smoothphaser_run},
    {"vintunivibe", GM2_VINTUNIVIBE_TEMPO_ENTRIES, vintunivibe_report, vintunivibe_open,
     vintunivibe_phase, vintunivibe_run},
    {"modunivibe", GM2_MODUNIVIBE_TEMPO_ENTRIES, modunivibe_report, modunivibe_open,
     modunivibe_phase, modunivibe_run},
};

/* The phase step an LFO really takes per frame: the largest advance its phase makes
 * and the frames between two of them, which the Auto Wah's and the Univibes' chunk
 * steps make more than one. A wrap hides a frame's advance and is left out. */
static double lfo_step(const lfo_case *effect, void *instance) {
  const int32_t in[GM2_CHANNELS] = {0x080000, -0x040000};
  int32_t out[GM2_CHANNELS];
  for (unsigned i = 0; i < LFO_SETTLE; i++) {
    effect->run(instance, in, out);
  }
  int32_t previous = effect->phase(instance);
  int32_t step = 0;
  unsigned last = 0;
  unsigned spacing = 0;
  for (unsigned i = 1; i <= LFO_FRAMES; i++) {
    effect->run(instance, in, out);
    const int32_t phase = effect->phase(instance);
    const int32_t delta = (int32_t)((uint32_t)phase - (uint32_t)previous);
    previous = phase;
    if (delta > 0 && delta < 0x400000) {
      if (delta > step) {
        step = delta;
      }
      if (last != 0) {
        spacing = i - last;
      }
      last = i;
    }
  }
  return step == 0 || spacing == 0 ? (double)NAN : (double)step / (double)spacing;
}

static void lfo_check(const lfo_case *effect, const gm2_context *context) {
  static const int k_notes[] = {1, 6, 16};
  static const double k_beats[] = {100.0, 1000.0, BEATS_MAX};
  const double rate = (double)gm2_context_rate(context);
  const double word_hz = rate / 8388608.0;
  for (unsigned n = 0; n < sizeof k_notes / sizeof k_notes[0]; n++) {
    for (unsigned b = 0; b < sizeof k_beats / sizeof k_beats[0]; b++) {
      gm2_tempo_result out[1] = {{(double)NAN, 0}};
      if (effect->report(context, k_notes[n], k_beats[b], out) != effect->entries) {
        complain("%s: %d at %g ms reports no entry", effect->name, k_notes[n], k_beats[b]);
        continue;
      }
      void *instance = effect->open(context, k_notes[n], k_beats[b]);
      if (instance == NULL) {
        complain("%s: %d at %g ms refuses to open", effect->name, k_notes[n], k_beats[b]);
        continue;
      }
      const double step = lfo_step(effect, instance);
      free(instance);
      if (!(step == step)) {
        /* A stopped LFO stands still, and its report says so. */
        if (out[0].value != 0.0 || out[0].limited != 0) {
          complain("%s: %d at %g ms: the phase does not move", effect->name, k_notes[n],
                   k_beats[b]);
        }
        continue;
      }
      const double hz = step * word_hz;
      /* Both Univibes' speed slewer stalls within a unit of its target. */
      const double tolerance = (strstr(effect->name, "univibe") != NULL ? 1.0 : 0.5) * word_hz;
      const double length = 1000.0 / (note_beats(k_notes[n]) * k_beats[b]);
      if (fabs(hz - out[0].value) > tolerance) {
        complain("%s: %d at %g ms: runs at %.6f Hz, reports %.6f Hz", effect->name, k_notes[n],
                 k_beats[b], hz, out[0].value);
      }
      const double gap = fabs(hz - out[0].value) / word_hz;
      if (gap > worst_lfo) {
        worst_lfo = gap;
      }
      if (out[0].limited != 0) {
        if (fabs(hz - length) <= tolerance) {
          complain("%s: %d at %g ms: reports a limit it does not hold", effect->name, k_notes[n],
                   k_beats[b]);
        }
      } else if (out[0].value == 0.0) {
        complain("%s: %d at %g ms: reports a stop it does not hold", effect->name, k_notes[n],
                 k_beats[b]);
      } else if (fabs(hz - length) > tolerance) {
        complain("%s: %d at %g ms: runs at %.6f Hz, the note is %.6f Hz", effect->name, k_notes[n],
                 k_beats[b], hz, length);
      }
    }
  }
  gm2_tempo_result out[1] = {{0.0, 0}};
  if (effect->report(context, 0, BEATS_MAX, out) != effect->entries || !isnan(out[0].value) ||
      out[0].limited != 0) {
    complain("%s: Tempo at Ignore is not NaN", effect->name);
  }
  if (effect->report(context, 6, BEATS_MAX, NULL) != 0) {
    complain("%s: reports through a NULL result", effect->name);
  }
}

/* --- the run ------------------------------------------------------------- */

int main(void) {
  static const unsigned k_rates[] = {44100u, GM2_SAMPLE_RATE_MAX};
  for (unsigned r = 0; r < sizeof k_rates / sizeof k_rates[0]; r++) {
    gm2_context context;
    if (gm2_context_init(&context, k_rates[r]) != 0) {
      complain("the context refuses %u Hz", k_rates[r]);
      continue;
    }
    for (unsigned i = 0; i < sizeof k_delays / sizeof k_delays[0]; i++) {
      delay_check(&k_delays[i], &context);
    }
    for (unsigned i = 0; i < sizeof k_lfos / sizeof k_lfos[0]; i++) {
      lfo_check(&k_lfos[i], &context);
    }
  }
  printf("%-17s %s  %u delays and %u LFOs at 44.1 and 48 kHz, within %.2f samples, %.2f ms of "
         "a grain and %.2f phase-step words\n",
         "tempo", failures == 0 ? "PASS" : "FAIL", (unsigned)(sizeof k_delays / sizeof k_delays[0]),
         (unsigned)(sizeof k_lfos / sizeof k_lfos[0]), worst_delay, worst_grain, worst_lfo);
  return failures == 0 ? 0 : 1;
}
