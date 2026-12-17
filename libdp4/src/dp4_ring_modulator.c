#include "dp4_ring_modulator.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_ring_modulator_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x733333}, {0x02u, 0x799999}, {0x03u, 0x866666}, {0x04u, 0x266666},
    {0x05u, 0x000001}, {0xa1u, 0xeb0000}, {0xa2u, 0x150000}, {0xa3u, 0x540000},
    {0xa4u, 0x7fffff}, {0xa5u, 0x7fffff}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_ring_modulator_run(dp4_ring_modulator_state *state,
                                   const dp4_ring_modulator_config *config) {
  dp4_ring_modulator_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x67] = config->high_pass_fc;
  esp->gpr[0x57] = config->low_pass_fc;
  esp->gpr[0xa0] = config->filter_gain_db;

  dp4_ring_modulator_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_ring_modulator_frame(dp4_ring_modulator_state *state,
                                     const dp4_ring_modulator_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_ring_modulator_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_ring_modulator_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_ring_modulator_state_init(dp4_ring_modulator_state *state,
                                   const dp4_ring_modulator_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x67] = config->high_pass_fc;
  state->esp.gpr[0x57] = config->low_pass_fc;
  state->esp.gpr[0xa0] = config->filter_gain_db;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(ring_modulator, dp4_ring_modulator_frame)
