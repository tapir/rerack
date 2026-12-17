#include "dp4_multitap_delay.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_multitap_delay_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x03u, 0x03ee00}, {0x04u, 0x03ee00}, {0x08u, 0x138e00}, {0x09u, 0x177600}, {0x0au, 0x100000},
    {0x0cu, 0x5a7efa}, {0x0du, 0x5a7efa}, {0x10u, 0x7fdf3b}, {0x11u, 0x0ccccc}, {0x12u, 0x7fdf3b},
    {0x13u, 0x0ccccc}, {0x14u, 0x7fdf3b}, {0x15u, 0x0ccccc}, {0x17u, 0x000001}, {0x18u, 0x0ccccc},
    {0x19u, 0x733333}, {0x1au, 0xffff00}, {0x1bu, 0x000100}, {0x1cu, 0x039555}, {0x1du, 0x400000},
    {0x34u, 0x000600}, {0xb0u, 0x7c6df0}, {0xb5u, 0x5a8279}, {0xb6u, 0x000100}, {0xb7u, 0xffff00},
    {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_multitap_delay_run(dp4_multitap_delay_state *state,
                                   const dp4_multitap_delay_config *config) {
  dp4_multitap_delay_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x1f] = config->multi_tap1_time;
  esp->gpr[0x02] = config->ms_level;
  esp->gpr[0x1e] = config->multi_tap1_regen;
  esp->gpr[0x01] = config->pan;
  esp->gpr[0x00] = config->pan_00;
  esp->gpr[0x05] = config->multi_tap2_time;
  esp->gpr[0x21] = config->ms_level_2;
  esp->gpr[0x22] = config->multi_tap2_regen;
  esp->gpr[0x0b] = config->pan_2;
  esp->gpr[0x20] = config->pan_2_20;
  esp->gpr[0x06] = config->multi_tap3_time;
  esp->gpr[0x25] = config->ms_level_3;
  esp->gpr[0x26] = config->multi_tap3_regen;
  esp->gpr[0x24] = config->pan_3;
  esp->gpr[0x23] = config->pan_3_23;
  esp->gpr[0x07] = config->multi_tap4_time;
  esp->gpr[0x29] = config->ms_level_4;
  esp->gpr[0x2a] = config->multi_tap4_regen;
  esp->gpr[0x28] = config->pan_4;
  esp->gpr[0x27] = config->pan_4_27;
  esp->gpr[0x0e] = config->multi_tap_regen_damping;
  esp->gpr[0x0f] = config->multi_tap_regen_damping_0f;

  dp4_multitap_delay_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_multitap_delay_frame(dp4_multitap_delay_state *state,
                                     const dp4_multitap_delay_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_multitap_delay_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_multitap_delay_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_multitap_delay_state_init(dp4_multitap_delay_state *state,
                                   const dp4_multitap_delay_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x1f] = config->multi_tap1_time;
  state->esp.gpr[0x02] = config->ms_level;
  state->esp.gpr[0x1e] = config->multi_tap1_regen;
  state->esp.gpr[0x01] = config->pan;
  state->esp.gpr[0x00] = config->pan_00;
  state->esp.gpr[0x05] = config->multi_tap2_time;
  state->esp.gpr[0x21] = config->ms_level_2;
  state->esp.gpr[0x22] = config->multi_tap2_regen;
  state->esp.gpr[0x0b] = config->pan_2;
  state->esp.gpr[0x20] = config->pan_2_20;
  state->esp.gpr[0x06] = config->multi_tap3_time;
  state->esp.gpr[0x25] = config->ms_level_3;
  state->esp.gpr[0x26] = config->multi_tap3_regen;
  state->esp.gpr[0x24] = config->pan_3;
  state->esp.gpr[0x23] = config->pan_3_23;
  state->esp.gpr[0x07] = config->multi_tap4_time;
  state->esp.gpr[0x29] = config->ms_level_4;
  state->esp.gpr[0x2a] = config->multi_tap4_regen;
  state->esp.gpr[0x28] = config->pan_4;
  state->esp.gpr[0x27] = config->pan_4_27;
  state->esp.gpr[0x0e] = config->multi_tap_regen_damping;
  state->esp.gpr[0x0f] = config->multi_tap_regen_damping_0f;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(multitap_delay, dp4_multitap_delay_frame)
