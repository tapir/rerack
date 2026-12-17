#include "h35k_cosim.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define LIVE_FRAMES 8000u
#define LIVE_MAX_RATE_NRPN (30000 / 2 - 16384)

typedef struct {
  int program;
  int input_nrpn;
  int wave_nrpn;
  int rate_nrpn;
  int threshold_nrpn;
  int slow_rate;
  uint16_t fall_check;
  uint16_t lookup;
  uint16_t phase_word;
} modfactory_live_spec;

typedef struct {
  h35k_cosim *board;
  const modfactory_live_spec *spec;
  unsigned falling_steps;
  unsigned negative_lookups;
  int near_zero;
} modfactory_live;

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  modfactory_live *live = user;
  (void)tick;
  if (dsp != 3 || (pc != live->spec->fall_check && pc != live->spec->lookup)) {
    return;
  }
  const int16_t phase = (int16_t)h35k_cosim_dsp_data(live->board, 3, live->spec->phase_word);
  if (pc == live->spec->fall_check) {
    ++live->falling_steps;
    if (phase == 1) {
      live->near_zero = 1;
    }
  } else if (phase < 0) {
    ++live->negative_lookups;
  }
}

static int turn(h35k_cosim *board, int nrpn, int value) {
  return h35k_cosim_nrpn(board, nrpn, value) == 0 && h35k_cosim_settle(board, 3000) >= 0 ? 0 : -1;
}

static int run(const modfactory_live_spec *spec, int corrected, unsigned *negative_lookups) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 101;
  cfg.boot_program = spec->program;
  cfg.instant_host = 1;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  if (board == NULL || h35k_cosim_boot(board, 5 * 44100) != 0 ||
      h35k_cosim_host_ram(board, 0x600Au) != (unsigned)spec->program ||
      turn(board, spec->input_nrpn, 1) != 0 || turn(board, spec->wave_nrpn, 12) != 0 ||
      turn(board, spec->rate_nrpn, spec->slow_rate) != 0 ||
      turn(board, spec->threshold_nrpn, -40) != 0 ||
      h35k_cosim_dsp_program(board, 3, spec->fall_check) != (0x6600u | spec->phase_word)) {
    h35k_cosim_destroy(board);
    return -1;
  }
  if (corrected != 0) {
    h35k_cosim_set_dsp_program(board, 3, spec->fall_check, (uint16_t)(0x6500u | spec->phase_word));
  }
  modfactory_live live = {.board = board, .spec = spec};
  h35k_cosim_set_dsp_hook(board, observe, &live);
  h35k_cosim_set_atomic_host(board, 1);
  int retuned = 0;
  for (unsigned frame = 0u; frame < LIVE_FRAMES; ++frame) {
    const int16_t input = frame % 2048u < 512u ? 16000 : 0;
    if (h35k_cosim_run(board, &input, &input, NULL, NULL, 1u) != 0) {
      h35k_cosim_destroy(board);
      return -1;
    }
    if (live.near_zero != 0 && retuned == 0) {
      if (h35k_cosim_nrpn(board, spec->rate_nrpn, LIVE_MAX_RATE_NRPN) != 0) {
        h35k_cosim_destroy(board);
        return -1;
      }
      retuned = 1;
    }
  }
  h35k_cosim_destroy(board);
  *negative_lookups = live.negative_lookups;
  return retuned != 0 && live.falling_steps >= 10u ? 0 : -1;
}

int main(void) {
  const modfactory_live_spec cases[] = {{122, 24, 56, 52, 58, 2890, 0x0A7Au, 0x0AF0u, 0x11u},
                                        {123, 25, 63, 61, 64, 2855, 0x09CBu, 0x0A41u, 0x78u}};
  for (size_t i = 0u; i < sizeof cases / sizeof cases[0]; ++i) {
    unsigned stock = 0u, corrected = 0u;
    if (run(&cases[i], 0, &stock) != 0 || run(&cases[i], 1, &corrected) != 0 || stock == 0u ||
        corrected != 0u) {
      fprintf(stderr, "modfactory %d: unexpected negative lookups (stock %u, corrected %u)\n",
              cases[i].program, stock, corrected);
      return EXIT_FAILURE;
    }
    printf("mod factory %d: %u negative lookups in stock, none with the signed bound check\n",
           cases[i].program, stock);
  }
  return EXIT_SUCCESS;
}
