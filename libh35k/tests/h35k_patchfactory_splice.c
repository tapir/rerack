/* Patch Factory's DSP2 starts a splice on any accumulator overflow since its last
 * BV ($08A0), not only its crossfade ramp's: a +1 octave shift of 12,000-level
 * sines on these routes overflows the tap crossfades. The recorder's adapter and
 * the library must then still agree sample for sample. */
#include "h35k_cosim.h"
#include "h35k_effect.h"
#include "h35k_firmware.h"
#include "h35k_patchfactory.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define SPLICE_FRAMES 14000u
#define SPLICE_AMPLITUDE 12000.0
#define SPLICE_FADE 2000.0
#define SPLICE_ENTRY_PC 0x08A4u
#define SPLICE_RAMP 0x27
#define PI 3.14159265358979323846

typedef struct {
  unsigned knob;
  int value;
} splice_turn;

/* Delay 1, Coarse, Low Note, High Note, Source and the Filter 1, Filter 2 and
 * Delay 2 inputs: the smallest set that still overflows. */
static const splice_turn k_turns[] = {{4u, 0},   {8u, 1200}, {12u, 1}, {13u, 0},
                                      {14u, 10}, {15u, 14},  {16u, 0}, {18u, 10}};

typedef struct {
  const h35k_cosim *board;
  unsigned entries;
  unsigned early;
} splice_trace;

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  splice_trace *trace = user;
  if (dsp != 2 || pc != SPLICE_ENTRY_PC) {
    return;
  }
  const uint16_t ramp = h35k_cosim_dsp_data(trace->board, 2, SPLICE_RAMP);
  trace->entries++;
  trace->early += ramp != 0x7FFFu && ramp != 0x8000u;
}

int main(void) {
  const h35k_firmware_ops *ops = &h35k_firmware_patchfactory;
  const h35k_effect *effect = ops->effect;
  int32_t values[H35K_PATCHFACTORY_KNOBS];
  for (unsigned k = 0u; k < effect->knobs; k++) {
    values[k] = effect->knob[k].def;
  }

  void *firmware = ops->open();
  void *native = effect->open(values);
  if (firmware == NULL || native == NULL) {
    fprintf(stderr, "patchfactory: could not open both sides\n");
    return EXIT_FAILURE;
  }
  /* Every adapter's instance starts with its board. */
  splice_trace trace = {((const h35k_firmware_base *)firmware)->cosim, 0u, 0u};
  h35k_cosim_set_dsp_hook(((h35k_firmware_base *)firmware)->cosim, observe, &trace);

  int failed = 0;
  for (size_t i = 0u; i < sizeof k_turns / sizeof k_turns[0]; i++) {
    failed |= ops->set_knob(firmware, k_turns[i].knob, k_turns[i].value) != 0;
    effect->set_knob(native, k_turns[i].knob, k_turns[i].value);
  }

  unsigned mismatches = 0u;
  long first = -1;
  for (unsigned n = 0u; n < SPLICE_FRAMES && !failed; n++) {
    const double env = n < SPLICE_FADE ? n / SPLICE_FADE : 1.0;
    const int16_t in[2] = {
        (int16_t)lrint(SPLICE_AMPLITUDE * env * sin(2.0 * PI * n / 169.0)),
        (int16_t)lrint(SPLICE_AMPLITUDE * env * sin(2.0 * PI * n / 120.0 + 0.3)),
    };
    int16_t want[2];
    int16_t got[2];
    failed |= ops->frame(firmware, in[0], in[1], &want[0], &want[1]) != 0;
    effect->frame(native, in, got);
    if (want[0] != got[0] || want[1] != got[1]) {
      first = first < 0 ? (long)n : first;
      mismatches++;
    }
  }
  ops->close(firmware);
  effect->close(native);

  printf("Patch Factory: %u splice entries, %u from other overflows, %u mismatched frames",
         trace.entries, trace.early, mismatches);
  if (first >= 0) {
    printf(", first at %ld", first);
  }
  printf("\n");
  return !failed && trace.early > 0u && mismatches == 0u ? EXIT_SUCCESS : EXIT_FAILURE;
}
