#include "dp4_nonlin_reverb3.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_nonlin_reverb3_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0xc6ac00}, {0x02u, 0xc79900}, {0x03u, 0xc61400}, {0x04u, 0xc6ad00}, {0x05u, 0x000600},
    {0x08u, 0xcaad00}, {0x09u, 0xffffff}, {0x0au, 0xc8fa00}, {0x0bu, 0xd1af00}, {0x0cu, 0xcaae00},
    {0x0du, 0xd4b900}, {0x0eu, 0xda7700}, {0x0fu, 0xd1b000}, {0x10u, 0xde3f00}, {0x11u, 0xd4ba00},
    {0x12u, 0xda7800}, {0x13u, 0xc82a00}, {0x14u, 0xde4000}, {0x15u, 0xc8f600}, {0x16u, 0xc7a700},
    {0x17u, 0xc82b00}, {0x18u, 0x630d00}, {0x1bu, 0xe46200}, {0x1cu, 0xffffff}, {0x1du, 0xed2f00},
    {0x1eu, 0xe2d700}, {0x1fu, 0xe46300}, {0x20u, 0xf03500}, {0x21u, 0xf5f500}, {0x22u, 0xed3000},
    {0x23u, 0xfba100}, {0x24u, 0xf03600}, {0x25u, 0xf5f600}, {0x26u, 0xfba200}, {0x27u, 0xffffff},
    {0x28u, 0xc9ae00}, {0x29u, 0xcc4b00}, {0x2au, 0xd06d00}, {0x2bu, 0xd4b500}, {0x2cu, 0xd80100},
    {0x2du, 0xdc1a00}, {0x2eu, 0xdfb900}, {0x2fu, 0xe2d600}, {0x30u, 0xe5e500}, {0x31u, 0xe9b300},
    {0x32u, 0xec8400}, {0x33u, 0xefe300}, {0x34u, 0xf3da00}, {0x35u, 0xf7fc00}, {0x36u, 0xfcbc00},
    {0x37u, 0xffab00}, {0x38u, 0xffffff}, {0x39u, 0xffffff}, {0x3au, 0xe36c00}, {0x3bu, 0xe5ca00},
    {0x3cu, 0xe94b00}, {0x3du, 0xeca600}, {0x3eu, 0xf06700}, {0x3fu, 0xf41d00}, {0x40u, 0xf78d00},
    {0x41u, 0xfbaa00}, {0x42u, 0xffdd00}, {0x43u, 0xca5d00}, {0x44u, 0xcd5400}, {0x45u, 0xd0ff00},
    {0x46u, 0xd48600}, {0x47u, 0xd85500}, {0x48u, 0xdbdc00}, {0x49u, 0xe11400}, {0x4au, 0xe20e00},
    {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_nonlin_reverb3_run(dp4_nonlin_reverb3_state *state,
                                   const dp4_nonlin_reverb3_config *config) {
  dp4_nonlin_reverb3_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x61] = config->env_levels_1_5;
  esp->gpr[0x62] = config->env_levels_1_5_2;
  esp->gpr[0x63] = config->env_levels_1_5_3;
  esp->gpr[0x64] = config->env_levels_1_5_4;
  esp->gpr[0x65] = config->env_levels_1_5_5;
  esp->gpr[0x66] = config->env_levels_6_9;
  esp->gpr[0x67] = config->env_levels_6_9_2;
  esp->gpr[0x68] = config->env_levels_6_9_3;
  esp->gpr[0x69] = config->env_levels_6_9_4;
  esp->gpr[0x6d] = config->non_lin_hf_damping;
  esp->gpr[0x6c] = config->non_lin_hf_damping_6c;
  esp->gpr[0x73] = config->non_lin_hf_bandwidth;
  esp->gpr[0x74] = config->non_lin_hf_bandwidth_74;
  esp->gpr[0x75] = config->nlin_diffusn1;
  esp->gpr[0x76] = config->nlin_diffusn1_76;
  esp->gpr[0x77] = config->diffusion2;
  esp->gpr[0x89] = config->diffusion2_89;
  esp->gpr[0x90] = config->nlin_density1;
  esp->gpr[0x91] = config->nlin_density1_91;
  esp->gpr[0x92] = config->density2;
  esp->gpr[0x93] = config->density2_93;
  esp->gpr[0x8a] = config->non_lin_primary_send;
  esp->gpr[0x06] = config->ref1_time;
  esp->gpr[0x19] = config->ref1_time_19;
  esp->gpr[0x8b] = config->ms_send;
  esp->gpr[0x07] = config->ref2_time;
  esp->gpr[0x1a] = config->ref2_time_1a;
  esp->gpr[0x8c] = config->ms_send_2;
  esp->gpr[0xa5] = config->left_right_balance;
  esp->gpr[0xa4] = config->left_right_balance_a4;

  dp4_nonlin_reverb3_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_nonlin_reverb3_frame(dp4_nonlin_reverb3_state *state,
                                     const dp4_nonlin_reverb3_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_nonlin_reverb3_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_nonlin_reverb3_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_nonlin_reverb3_state_init(dp4_nonlin_reverb3_state *state,
                                   const dp4_nonlin_reverb3_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x61] = config->env_levels_1_5;
  state->esp.gpr[0x62] = config->env_levels_1_5_2;
  state->esp.gpr[0x63] = config->env_levels_1_5_3;
  state->esp.gpr[0x64] = config->env_levels_1_5_4;
  state->esp.gpr[0x65] = config->env_levels_1_5_5;
  state->esp.gpr[0x66] = config->env_levels_6_9;
  state->esp.gpr[0x67] = config->env_levels_6_9_2;
  state->esp.gpr[0x68] = config->env_levels_6_9_3;
  state->esp.gpr[0x69] = config->env_levels_6_9_4;
  state->esp.gpr[0x6d] = config->non_lin_hf_damping;
  state->esp.gpr[0x6c] = config->non_lin_hf_damping_6c;
  state->esp.gpr[0x73] = config->non_lin_hf_bandwidth;
  state->esp.gpr[0x74] = config->non_lin_hf_bandwidth_74;
  state->esp.gpr[0x75] = config->nlin_diffusn1;
  state->esp.gpr[0x76] = config->nlin_diffusn1_76;
  state->esp.gpr[0x77] = config->diffusion2;
  state->esp.gpr[0x89] = config->diffusion2_89;
  state->esp.gpr[0x90] = config->nlin_density1;
  state->esp.gpr[0x91] = config->nlin_density1_91;
  state->esp.gpr[0x92] = config->density2;
  state->esp.gpr[0x93] = config->density2_93;
  state->esp.gpr[0x8a] = config->non_lin_primary_send;
  state->esp.gpr[0x06] = config->ref1_time;
  state->esp.gpr[0x19] = config->ref1_time_19;
  state->esp.gpr[0x8b] = config->ms_send;
  state->esp.gpr[0x07] = config->ref2_time;
  state->esp.gpr[0x1a] = config->ref2_time_1a;
  state->esp.gpr[0x8c] = config->ms_send_2;
  state->esp.gpr[0xa5] = config->left_right_balance;
  state->esp.gpr[0xa4] = config->left_right_balance_a4;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(nonlin_reverb3, dp4_nonlin_reverb3_frame)
