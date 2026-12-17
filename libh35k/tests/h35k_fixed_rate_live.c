#include "h35k_firmware.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#define LIVE_BLOCK 512u
#define LIVE_BLOCKS 270u

static int16_t input_sample(uint32_t *seed) {
  *seed = 1664525u * *seed + 1013904223u;
  return (int16_t)((int32_t)(*seed >> 16) - 32768);
}

static int read_mix(const h35k_cosim *board, uint8_t codes[8]) {
  unsigned seen = 0;
  const unsigned wanted = (1u << H35K_MDAC_MIX_A) | (1u << H35K_MDAC_MIX_B) |
                          (1u << H35K_MDAC_L_OUTPUT) | (1u << H35K_MDAC_R_OUTPUT);
  for (size_t n = 0; n < h35k_cosim_mdac_count(board); ++n) {
    int64_t frame;
    int select;
    uint8_t value;
    if (h35k_cosim_mdac(board, n, &frame, &select, &value) != 0 || select < 0 || select >= 8) {
      return -1;
    }
    codes[select] = value;
    seen |= 1u << (unsigned)select;
  }
  return (seen & wanted) == wanted ? 0 : -1;
}

static int compare(h35k_cosim *board, const h35k_effect *effect, void *instance,
                   unsigned input_blocks) {
  uint8_t code[8] = {0};
  if (read_mix(board, code) != 0) {
    return -1;
  }
  const h35k_firmware_base mix = {
      .dry = {code[H35K_MDAC_MIX_A], code[H35K_MDAC_MIX_B]},
      .wet = {code[H35K_MDAC_L_OUTPUT], code[H35K_MDAC_R_OUTPUT]},
  };
  uint32_t seed = 4342u;
  unsigned wet_tail = 0;
  for (unsigned block = 0; block < LIVE_BLOCKS; ++block) {
    int16_t input[2][LIVE_BLOCK], rom[2][LIVE_BLOCK], native[2][LIVE_BLOCK];
    for (unsigned i = 0; i < LIVE_BLOCK; ++i) {
      for (unsigned ch = 0; ch < 2; ++ch) {
        input[ch][i] = block < input_blocks ? input_sample(&seed) : 0;
      }
    }
    if (h35k_cosim_run(board, input[0], input[1], rom[0], rom[1], LIVE_BLOCK) != 0) {
      return -1;
    }
    effect->split(instance, input[0], input[1], native[0], native[1], LIVE_BLOCK);
    for (unsigned i = 0; i < LIVE_BLOCK; ++i) {
      const unsigned frame = block * LIVE_BLOCK + i;
      for (unsigned ch = 0; ch < 2; ++ch) {
        const int16_t expected = h35k_firmware_mix(&mix, ch, rom[ch][i], input[ch][i]);
        if (native[ch][i] != expected) {
          fprintf(stderr, "%s: frame %u ch %u: native %d, live ROM %d\n", effect->name, frame, ch,
                  native[ch][i], expected);
          return -1;
        }
        if (frame > 2u * H35K_DEVICE_RATE && rom[ch][i] != 0 && mix.wet[ch] != 0) {
          wet_tail |= 1u << ch;
        }
      }
    }
  }
  return wet_tail == 3u ? 0 : -1;
}

static int run_case(const h35k_effect *effect, int program, int32_t *values, unsigned input_blocks,
                    bool edit_digiplex) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 90;
  cfg.nmi_period_samples = 64;
  cfg.boot_program = program == 107 ? program : 0;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  int result = EXIT_FAILURE;
  for (unsigned i = 0; i < effect->knobs; ++i) {
    values[i] = effect->knob[i].def;
  }
  if (board == NULL || h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) != 0 ||
      (cfg.boot_program != 0
           ? h35k_cosim_run(board, NULL, NULL, NULL, NULL, 3u * H35K_DEVICE_RATE) != 0
           : h35k_cosim_load_program(board, program) < 0) ||
      h35k_cosim_host_ram(board, 0x600Au) != (uint16_t)program) {
    goto done;
  }
  /* A fresh 110 load retunes all six lines; the native rest uses the reload. */
  if (program == 110 &&
      (h35k_cosim_program_change(board, 110) != 0 ||
       h35k_cosim_run(board, NULL, NULL, NULL, NULL, 3u * H35K_DEVICE_RATE) != 0)) {
    goto done;
  }
  if (edit_digiplex) {
    values[H35K_LONGDIGIPLEX_FEEDBACK] = -55;
    values[H35K_LONGDIGIPLEX_MIX] = 37;
    if (h35k_cosim_nrpn(board, 3, values[H35K_LONGDIGIPLEX_FEEDBACK]) != 0 ||
        h35k_cosim_run(board, NULL, NULL, NULL, NULL, 4000u) != 0 ||
        h35k_cosim_nrpn(board, 0, values[H35K_LONGDIGIPLEX_MIX]) != 0 ||
        h35k_cosim_run(board, NULL, NULL, NULL, NULL, 4000u) != 0) {
      goto done;
    }
  }
  void *instance = effect->open(values);
  if (instance != NULL) {
    result = compare(board, effect, instance, input_blocks) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
    effect->close(instance);
  }
done:
  if (result == EXIT_SUCCESS) {
    printf("%s%s: %u matched frames against live ROM\n", effect->name,
           edit_digiplex      ? " (negative feedback and dry mix)"
           : cfg.boot_program ? " (saved-program boot)"
                              : "",
           LIVE_BLOCK * LIVE_BLOCKS);
  } else {
    fprintf(stderr, "%s: could not validate the live ROM audio\n", effect->name);
  }
  h35k_cosim_destroy(board);
  return result;
}

int main(void) {
  int32_t digiplex[H35K_LONGDIGIPLEX_KNOBS];
  int32_t dual[H35K_DUALDIGIPLEX_KNOBS];
  int32_t room[H35K_DENSEROOM_KNOBS];
  int32_t taps[H35K_ULTRATAP_KNOBS];
  int32_t reverb[H35K_REVERBFACTORY_KNOBS];
  int32_t band[H35K_BANDDELAY_KNOBS];
  return run_case(&h35k_effect_longdigiplex, 109, digiplex, 16u, false) == EXIT_SUCCESS &&
                 run_case(&h35k_effect_longdigiplex, 109, digiplex, 16u, true) == EXIT_SUCCESS &&
                 run_case(&h35k_effect_dualdigiplex, 110, dual, LIVE_BLOCKS, false) ==
                     EXIT_SUCCESS &&
                 run_case(&h35k_effect_denseroom, 114, room, LIVE_BLOCKS, false) == EXIT_SUCCESS &&
                 run_case(&h35k_effect_ultratap, 108, taps, LIVE_BLOCKS, false) == EXIT_SUCCESS &&
                 run_case(&h35k_effect_reverbfactory, 107, reverb, 16u, false) == EXIT_SUCCESS &&
                 run_case(&h35k_effect_banddelay, 117, band, LIVE_BLOCKS, false) == EXIT_SUCCESS
             ? EXIT_SUCCESS
             : EXIT_FAILURE;
}
