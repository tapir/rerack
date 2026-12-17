/* Tempo Delay's tempo rule, through the effect's public process path.
 *
 *   test_tempo
 *
 * A beat the host supplies either follows the firmware's own clock or the note's exact
 * length. A beat of NaN, zero, negative or infinite leaves the Internal Clock Tempo knob
 * the source, and the setup stages the word the firmware's own routine computes for that
 * knob. Any other beat runs the note at its true length: the beat times the note's ratio
 * times the device rate plus 35.5 samples per Fine Tune step, to the nearest sample the
 * delay word holds, and held at the ends of the memory instead of wrapping.
 *
 * Each case runs an impulse through `dp4_tempo_delay_process_frame` with the mix fully wet
 * and the regeneration at zero, and finds the echo. The echo must land on the sample the
 * rule names, the report must name the echo's own time, and the report's `limited` must
 * agree with the same rule computed here from the ratios and the rate. The ratios, the
 * rate and the Fine Tune step are hand-written here, never read back from the library.
 */
#include "dp4_esp_math.h"
#include "dp4_param_ops4.h"
#include "dp4_tempo_delay.h"
#include "dp4_tempo_delay_setup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define IMPULSE 4u
#define MARGIN 8u
#define SAMPLES_MIN 2
#define SAMPLES_MAX 65506
#define FINE_STEP 35.5
#define SHOWN 5u

/* The note lengths in beats, as TempoDelayTime selects them: 1/32 to 1/2, the triplets
 * and the dotted notes included. */
static const double k_note_beats[] = {
    0.125, 1.0 / 6.0, 0.25, 0.375, 1.0 / 3.0, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 4.0 / 3.0, 2.0,
};

static const double k_beats[] = {100.0, 333.3, 500.0, 923.0, 1200.0, 2500.0};
static const int k_fines[] = {-99, 0, 99};

static dp4_context k_context;
static unsigned k_failures;
static unsigned k_shown;
static double k_worst;

static void fail(double beat_ms, int note, int fine, const char *what) {
  k_failures++;
  if (k_shown++ < SHOWN) {
    printf("     beat %.4f ms note %d fine %d: %s\n", beat_ms, note, fine, what);
  }
}

static void raw_values(dp4_tempo_delay_setup_raw *raw, double beat_ms, int note, int fine) {
  *raw = (dp4_tempo_delay_setup_raw){
      .tempo_delay_time = note,
      .internal_clock_tempo_120_bpm = 120,
      .tempo_delay_fine_tune = fine,
      .tempo_delay_regen = 0,
      .pan = 0,
      .tempo_delay_regen_damping = 0,
      .volume = 127,
      .mix = 127,
      .beat_ms = beat_ms,
  };
}

/* The frame the echo lands on, counted from the impulse's own frame. */
static long echo_frames(const dp4_tempo_delay_setup_raw *raw, size_t frames) {
  dp4_tempo_delay_config config;
  if (dp4_tempo_delay_setup_config(&k_context, raw, &config) != 0) {
    return -1;
  }
  dp4_tempo_delay_state *state = malloc(sizeof *state);
  int32_t *out = calloc(frames, sizeof *out);
  if ((state == NULL) || (out == NULL)) {
    free(state);
    free(out);
    return -1;
  }
  dp4_tempo_delay_state_init(state, &config);
  for (size_t frame = 0u; frame < frames; frame++) {
    int32_t const in[DP4_CHANNELS] = {(frame == IMPULSE) ? 30000 : 0,
                                      (frame == IMPULSE) ? 30000 : 0};
    int32_t processed[DP4_CHANNELS];
    dp4_tempo_delay_process_frame(state, &config, in, processed);
    out[frame] = processed[0];
  }
  free(state);

  long found = -1;
  int32_t peak = 0;
  for (size_t frame = IMPULSE + 1u; frame < frames; frame++) {
    int32_t const level = (out[frame] < 0) ? -out[frame] : out[frame];
    if (level > peak) {
      peak = level;
      found = (long)(frame - IMPULSE);
    }
  }
  free(out);
  return (peak == 0) ? -1 : found;
}

/* One exact note: the echo sits on the sample the rule names, and the report names the
 * echo's own time and the same limit. */
static void check_note(double beat_ms, int note, int fine) {
  dp4_tempo_delay_setup_raw raw;
  raw_values(&raw, beat_ms, note, fine);

  double const length = ((beat_ms * k_note_beats[note] * (double)DP4_DEVICE_RATE_MHZ) / 1e6) +
                        ((double)fine * FINE_STEP);
  long const nearest = lround(length);
  long const hold = (nearest < SAMPLES_MIN)   ? SAMPLES_MIN
                    : (nearest > SAMPLES_MAX) ? SAMPLES_MAX
                                              : nearest;
  int const limited = (hold != nearest) ? 1 : 0;

  dp4_tempo_result result[DP4_TEMPO_DELAY_TEMPO_COUNT];
  unsigned const written = dp4_tempo_delay_tempo(&k_context, &raw, result);
  if (written != DP4_TEMPO_DELAY_TEMPO_COUNT) {
    fail(beat_ms, note, fine, "the report wrote no entry");
    return;
  }
  long const echo = echo_frames(&raw, (size_t)hold + IMPULSE + MARGIN);
  if (echo < 0) {
    fail(beat_ms, note, fine, "the effect answered no echo");
    return;
  }
  if (echo != hold) {
    fail(beat_ms, note, fine, "the echo is not the nearest sample of the true length");
  }
  if ((result[0].limited != 0) != limited) {
    fail(beat_ms, note, fine, "the report does not say the note was held");
  }
  double const reported = (result[0].value * (double)DP4_DEVICE_RATE_MHZ) / 1e6;
  if (fabs(reported - (double)echo) > 1.0) {
    fail(beat_ms, note, fine, "the reported time is not the echo's");
  }
  if (!limited && (fabs((double)echo - length) > k_worst)) {
    k_worst = fabs((double)echo - length);
  }
}

/* A beat that is not a tempo: the setup keeps the Internal Clock Tempo knob's own word.
 * The one note per beat is played and reported, because the firmware's word is the one the
 * knob path always stages. */
static void check_clock(double beat_ms, int note, int fine, int play) {
  static const dp4_param_ops4_clock k_clock = {0x0000u, 0x0000u};
  dp4_tempo_delay_setup_raw raw;
  dp4_tempo_delay_config config;
  raw_values(&raw, beat_ms, note, fine);
  uint32_t const knob = dp4_param_ops4_tempo((uint8_t)note, 120u, 0u, (int8_t)fine, &k_clock);

  if (dp4_tempo_delay_setup_config(&k_context, &raw, &config) != 0) {
    fail(beat_ms, note, fine, "the setup refused the knob's own beat");
    return;
  }
  if (config.delay_time != dp4_esp_sext24(knob)) {
    fail(beat_ms, note, fine, "the setup left the knob's word");
    return;
  }
  if (!play) {
    return;
  }
  dp4_tempo_result result[DP4_TEMPO_DELAY_TEMPO_COUNT];
  if (dp4_tempo_delay_tempo(&k_context, &raw, result) != DP4_TEMPO_DELAY_TEMPO_COUNT) {
    fail(beat_ms, note, fine, "the report wrote no entry");
    return;
  }
  if (result[0].limited != 0) {
    fail(beat_ms, note, fine, "the report calls the knob's own beat limited");
  }
  long const echo = echo_frames(&raw, (size_t)(knob >> 8) + IMPULSE + MARGIN);
  double const reported = (result[0].value * (double)DP4_DEVICE_RATE_MHZ) / 1e6;
  if ((echo < 0) || (fabs(reported - (double)echo) > 1.0)) {
    fail(beat_ms, note, fine, "the report is not what the knob's own word plays");
  }
}

/* A report needs the rate and somewhere to write, like the setup it reports on. */
static void check_refusals(void) {
  dp4_context const empty = {0u};
  dp4_tempo_delay_setup_raw raw;
  dp4_tempo_result result[DP4_TEMPO_DELAY_TEMPO_COUNT];
  raw_values(&raw, 500.0, 8, 0);
  if (dp4_tempo_delay_tempo(&empty, &raw, result) != 0u) {
    fail(500.0, 8, 0, "the report takes a context that carries no rate");
  }
  if (dp4_tempo_delay_tempo(&k_context, &raw, NULL) != 0u) {
    fail(500.0, 8, 0, "the report takes no buffer");
  }
}

static void check_beats(void) {
  for (size_t beat = 0u; beat < sizeof k_beats / sizeof k_beats[0]; beat++) {
    for (int note = 0; note <= DP4_PARAM_OPS4_NOTE_MAX; note++) {
      check_note(k_beats[beat], note, 0);
    }
  }
  for (size_t fine = 0u; fine < sizeof k_fines / sizeof k_fines[0]; fine++) {
    check_note(500.0, 8, k_fines[fine]);
  }
}

static void check_non_beats(void) {
  static const double k_non_beats[] = {(double)NAN, 0.0, -480.0, (double)INFINITY};
  for (size_t beat = 0u; beat < sizeof k_non_beats / sizeof k_non_beats[0]; beat++) {
    for (int note = 0; note <= DP4_PARAM_OPS4_NOTE_MAX; note++) {
      for (size_t fine = 0u; fine < sizeof k_fines / sizeof k_fines[0]; fine++) {
        check_clock(k_non_beats[beat], note, k_fines[fine], (note == 8) && (k_fines[fine] == 0));
      }
    }
  }
}

int main(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  printf("Tempo Delay's tempo rule\n");
  if (dp4_context_init(&k_context) != 0) {
    printf("tempo           FAIL  the context does not init\n");
    return 1;
  }
  check_refusals();
  check_beats();
  check_non_beats();
  printf("tempo           %s  worst exact echo %.2f samples from the true length\n",
         (k_failures == 0u) ? "PASS" : "FAIL", k_worst);
  return (k_failures == 0u) ? 0 : 1;
}
