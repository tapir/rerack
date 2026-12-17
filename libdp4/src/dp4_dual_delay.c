#include "dp4_dual_delay.h"

#include <string.h>

#include "dp4_dual_delay_pass.h"
#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x7fffac}, {0x05u, 0x7fffac}, {0x06u, 0x7fffff}, {0x0fu, 0x000600}, {0x12u, 0x7fff00},
    {0xb0u, 0x7c6df0}, {0xb5u, 0x5a8279}, {0xb6u, 0x000100}, {0xb7u, 0xffff00}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_dual_delay_run(dp4_dual_delay_state *state, const dp4_dual_delay_config *config) {
  dp4_dual_delay_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x02] = config->knob_3;
  esp->gpr[0x07] = config->left_input_delay_regen;
  esp->gpr[0x0d] = config->pan;
  esp->gpr[0x00] = config->pan_00;
  esp->gpr[0x03] = config->knob_8;
  esp->gpr[0x09] = config->right_input_delay_regen;
  esp->gpr[0x04] = config->pan_2;
  esp->gpr[0x0e] = config->pan_2_0e;
  esp->gpr[0x08] = config->dual_delay_cross_regen;
  esp->gpr[0x0a] = config->dual_delay_cross_regen_0a;
  esp->gpr[0x0b] = config->dual_delay_regen_damping;
  esp->gpr[0x0c] = config->dual_delay_regen_damping_0c;

  dp4_dual_delay_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_dual_delay_frame(dp4_dual_delay_state *state, const dp4_dual_delay_config *config,
                                 const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_dual_delay_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_dual_delay_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_dual_delay_state_init(dp4_dual_delay_state *state, const dp4_dual_delay_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x02] = config->knob_3;
  state->esp.gpr[0x07] = config->left_input_delay_regen;
  state->esp.gpr[0x0d] = config->pan;
  state->esp.gpr[0x00] = config->pan_00;
  state->esp.gpr[0x03] = config->knob_8;
  state->esp.gpr[0x09] = config->right_input_delay_regen;
  state->esp.gpr[0x04] = config->pan_2;
  state->esp.gpr[0x0e] = config->pan_2_0e;
  state->esp.gpr[0x08] = config->dual_delay_cross_regen;
  state->esp.gpr[0x0a] = config->dual_delay_cross_regen_0a;
  state->esp.gpr[0x0b] = config->dual_delay_regen_damping;
  state->esp.gpr[0x0c] = config->dual_delay_regen_damping_0c;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(dual_delay, dp4_dual_delay_frame)
