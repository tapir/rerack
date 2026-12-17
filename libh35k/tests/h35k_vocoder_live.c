#include "h35k_cosim.h"
#include "h35k_vocoder.h"

#include <stdio.h>
#include <stdlib.h>

typedef struct {
  h35k_cosim *board;
  int16_t coefficient[H35K_VOCODER_POLES];
  int16_t gain;
  int armed;
  int voiced;
  unsigned passed;
  unsigned muted;
  unsigned muted_nonzero;
  unsigned failed;
  int64_t last_publish;
  int64_t min_gap;
  int64_t max_gap;
} vocoder_live;

static void observe_analysis(void *user, int dsp, uint16_t pc, int64_t tick) {
  vocoder_live *run = user;
  if (dsp != 3) {
    return;
  }
  if (pc == 0x093Du) {
    int16_t window[H35K_VOCODER_ANALYSIS_SAMPLES];
    for (unsigned i = 0; i < H35K_VOCODER_ANALYSIS_SAMPLES; ++i) {
      window[i] = (int16_t)h35k_cosim_dsp_program(run->board, 3, 0x0DD7 + (int)i);
    }
    const int16_t gate = (int16_t)h35k_cosim_dsp_data(run->board, 3, 0x78);
    const int16_t resonance = (int16_t)h35k_cosim_dsp_data(run->board, 3, 0x7A);
    const int16_t bandwidth = (int16_t)h35k_cosim_dsp_data(run->board, 3, 0x7B);
    run->voiced =
        h35k_vocoder_analyze(window, gate, resonance, bandwidth, run->coefficient, &run->gain);
    run->armed = 1;
  }
  if (pc != 0x0B41u || run->armed == 0) {
    return;
  }
  run->armed = 0;
  const int16_t gain = (int16_t)h35k_cosim_dsp_data(run->board, 3, 0x4D);
  unsigned diff = gain != run->gain ? 1u : 0u;
  int nonzero = 0;
  for (unsigned i = 0; i < H35K_VOCODER_POLES; ++i) {
    const int16_t word = (int16_t)h35k_cosim_dsp_program(run->board, 3, 0x0E98 + (int)i);
    diff += word != run->coefficient[i] ? 1u : 0u;
    nonzero |= word != 0;
  }
  if (run->voiced == 0) {
    ++run->muted;
    run->muted_nonzero += nonzero ? 1u : 0u;
  }
  if (diff != 0u) {
    fprintf(stderr, "vocoder: %u mismatched analysis words at tick %lld\n", diff, (long long)tick);
    ++run->failed;
  } else {
    ++run->passed;
  }
  if (run->last_publish != 0) {
    const int64_t gap = tick - run->last_publish;
    if (gap < run->min_gap) {
      run->min_gap = gap;
    }
    if (gap > run->max_gap) {
      run->max_gap = gap;
    }
  }
  run->last_publish = tick;
}

int main(void) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.bio_phase = 90;
  config.nmi_period_samples = 64;
  h35k_cosim *board = h35k_cosim_create(&config);
  if (board == NULL || h35k_cosim_boot(board, 5 * 44100) != 0 ||
      h35k_cosim_load_program(board, 115) < 0 || h35k_cosim_host_ram(board, 0x600Au) != 115u) {
    fprintf(stderr, "vocoder: could not load unmodified program 115\n");
    h35k_cosim_destroy(board);
    return EXIT_FAILURE;
  }
  vocoder_live run = {.board = board, .min_gap = INT64_MAX};
  h35k_cosim_set_dsp_hook(board, observe_analysis, &run);
  uint32_t seed = 12;
  int16_t left[500];
  int16_t right[500];
  for (unsigned block = 0; block < 80u; ++block) {
    for (unsigned i = 0; i < 500u; ++i) {
      seed = 1664525u * seed + 1013904223u;
      right[i] = block < 24u   ? (int16_t)((int)(seed >> 27) - 16)
                 : block < 48u ? 0
                               : (int16_t)(seed >> 16);
      left[i] = block % 3u == 0u ? right[i] : 0;
    }
    if (h35k_cosim_run(board, left, right, NULL, NULL, 500u) != 0) {
      h35k_cosim_destroy(board);
      return EXIT_FAILURE;
    }
  }
  h35k_cosim_destroy(board);
  printf("Vocoder: %u matched windows, %u muted, %u mismatches\n", run.passed, run.muted,
         run.failed);
  if (run.passed < 10u || run.failed != 0u || run.muted_nonzero == 0u || run.muted == run.passed ||
      run.min_gap >= run.max_gap) {
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
