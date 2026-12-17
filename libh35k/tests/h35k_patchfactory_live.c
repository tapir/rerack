#include "h35k_cosim.h"
#include "h35k_deglitch.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIVE_FRAMES 176400u
#define LIVE_BLOCK 512u

typedef struct {
  h35k_cosim *board;
  int16_t delay[65536];
  int16_t previous;
  h35k_deglitch_history history;
  unsigned words;
  unsigned windows;
  unsigned updates;
  unsigned changed;
  unsigned failures;
} patchfactory_live;

static int16_t dsp_word(const patchfactory_live *live, int address) {
  return (int16_t)h35k_cosim_dsp_data(live->board, 3, address);
}

static h35k_deglitch_history observe_history(const patchfactory_live *live) {
  return (h35k_deglitch_history){
      .input = {dsp_word(live, 0x3B), dsp_word(live, 0x3C)},
      .output = {dsp_word(live, 0x3D), dsp_word(live, 0x3E)},
  };
}

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  patchfactory_live *live = user;
  (void)tick;
  if (dsp != 3) {
    return;
  }
  if (pc == 0x083Cu) {
    live->words = 0u;
    live->previous = dsp_word(live, 0x1E);
  } else if (pc == 0x0A20u) {
    if (live->words == 0u && live->windows == 0u) {
      live->history = observe_history(live);
    }
    /* The DSP consumes this batch backwards from how the shared bus filled it. */
    for (unsigned i = 0u; i < 64u; ++i) {
      live->delay[(uint16_t)(63u - live->words - i)] = dsp_word(live, 0x40 + (int)i);
    }
    live->words += 64u;
  } else if (pc == 0x086Fu && live->words != 0u) {
    h35k_deglitch_params params = {
        .table_words = dsp_word(live, 0x21),
        .shortest = dsp_word(live, 0x22),
        .multiplier = dsp_word(live, 0x23),
        .scale = dsp_word(live, 0x24),
        .threshold = dsp_word(live, 0x26),
        .floor_level = dsp_word(live, 0x2D),
    };
    for (int i = 0; i < 5; ++i) {
      params.filter[i] = dsp_word(live, 0x28 + i);
    }
    int16_t splice = live->previous;
    live->updates +=
        (unsigned)h35k_deglitch_analyze(&params, live->delay, 0u, &live->history, &splice);
    live->windows++;
    const int16_t firmware = dsp_word(live, 0x1E);
    live->changed += firmware != live->previous;
    const h35k_deglitch_history firmware_history = observe_history(live);
    const int history_matches =
        memcmp(live->history.input, firmware_history.input, sizeof live->history.input) == 0 &&
        memcmp(live->history.output, firmware_history.output, sizeof live->history.output) == 0;
    if ((splice != firmware || !history_matches) && live->failures++ < 10u) {
      fprintf(stderr,
              "patchfactory: scan %u, %u words, decimation %d: native %d, ROM %d (prior %d)\n",
              live->windows, live->words, params.multiplier, splice, firmware, live->previous);
      if (!history_matches) {
        fprintf(stderr, "history %d/%d/%d/%d, expected %d/%d/%d/%d\n", live->history.input[0],
                live->history.input[1], live->history.output[0], live->history.output[1],
                firmware_history.input[0], firmware_history.input[1], firmware_history.output[0],
                firmware_history.output[1]);
      }
    }
  }
}

int main(void) {
  static patchfactory_live live;
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.bio_phase = 90;
  config.boot_program = 111;
  live.board = h35k_cosim_create(&config);
  if (live.board == NULL || h35k_cosim_boot(live.board, 5 * 44100) != 0 ||
      h35k_cosim_host_ram(live.board, 0x600Au) != 111u || h35k_cosim_nrpn(live.board, 29, 0) != 0 ||
      h35k_cosim_settle(live.board, 44100) < 0) {
    fprintf(stderr, "patchfactory: could not initialize program 111\n");
    h35k_cosim_destroy(live.board);
    return EXIT_FAILURE;
  }
  h35k_cosim_set_dsp_hook(live.board, observe, &live);
  for (unsigned at = 0u; at < LIVE_FRAMES; at += LIVE_BLOCK) {
    int16_t input[LIVE_BLOCK] = {0};
    const unsigned count = LIVE_FRAMES - at < LIVE_BLOCK ? LIVE_FRAMES - at : LIVE_BLOCK;
    for (unsigned i = 0u; i < count; ++i) {
      const unsigned period = 143u + ((at + i) / 8820u % 5u) * 11u;
      const unsigned phase = (at + i) % period;
      input[i] = (int16_t)(phase < period / 2u ? -12000 + (int)phase * 300
                                               : 12000 - (int)(phase - period / 2u) * 300);
    }
    if (h35k_cosim_run(live.board, input, NULL, NULL, NULL, count) != 0) {
      h35k_cosim_destroy(live.board);
      return EXIT_FAILURE;
    }
  }
  h35k_cosim_destroy(live.board);
  printf("Patch Factory: %u live analysis windows, %u native estimates, %u firmware changes, %u "
         "mismatches\n",
         live.windows, live.updates, live.changed, live.failures);
  return live.windows >= 8u && live.changed >= 4u && live.failures == 0u ? EXIT_SUCCESS
                                                                         : EXIT_FAILURE;
}
