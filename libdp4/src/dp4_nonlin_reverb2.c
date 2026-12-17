#include "dp4_nonlin_reverb2.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_nonlin_reverb2_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x036000}, {0x02u, 0x080b00}, {0x03u, 0x000600}, {0x04u, 0x036100}, {0x05u, 0xe44600},
    {0x08u, 0x164300}, {0x09u, 0xffffff}, {0x0au, 0x0f7a00}, {0x0bu, 0x323c00}, {0x0cu, 0x164400},
    {0x0du, 0x3e5b00}, {0x0eu, 0x554700}, {0x0fu, 0x323d00}, {0x10u, 0x645e00}, {0x11u, 0x3e5c00},
    {0x12u, 0x554800}, {0x13u, 0x0b4600}, {0x14u, 0x645f00}, {0x15u, 0x0f6d00}, {0x16u, 0x084000},
    {0x17u, 0x0b4700}, {0x18u, 0xf20c00}, {0x1bu, 0x79b800}, {0x1cu, 0xffffff}, {0x1du, 0x9cda00},
    {0x1eu, 0x738f00}, {0x1fu, 0x79b900}, {0x20u, 0xa8e900}, {0x21u, 0xbfdd00}, {0x22u, 0x9cdb00},
    {0x23u, 0xd68100}, {0x24u, 0xa8ea00}, {0x25u, 0xbfde00}, {0x26u, 0x15be00}, {0x27u, 0x221500},
    {0x28u, 0x2dd700}, {0x29u, 0x3b2200}, {0x2au, 0x4ba500}, {0x2bu, 0x57bc00}, {0x2cu, 0x681f00},
    {0x2du, 0x71d100}, {0x2eu, 0x77ab00}, {0x2fu, 0x85d600}, {0x30u, 0x946800}, {0x31u, 0x9ffb00},
    {0x32u, 0xae7a00}, {0x33u, 0xbd3800}, {0x34u, 0xc9c700}, {0x35u, 0xd8aa00}, {0x36u, 0xe23000},
    {0x37u, 0xd68200}, {0x38u, 0xffffff}, {0x39u, 0xffffff}, {0x3au, 0x7d5100}, {0x3bu, 0x8c4300},
    {0x3cu, 0x9bc100}, {0x3du, 0xa76c00}, {0x3eu, 0xb62b00}, {0x3fu, 0xc2fa00}, {0x40u, 0xd16000},
    {0x41u, 0xdeaf00}, {0x42u, 0xe44500}, {0x43u, 0x1d2c00}, {0x44u, 0x27fe00}, {0x45u, 0x34d500},
    {0x46u, 0x418400}, {0x47u, 0x548e00}, {0x48u, 0x605900}, {0x49u, 0x6f7000}, {0x4au, 0x738e00},
    {0x4bu, 0xffffff}, {0x4cu, 0xffffff}, {0x4du, 0xffffff}, {0x4eu, 0xffffff}, {0x56u, 0xffffff},
    {0x57u, 0xffffff}, {0x58u, 0xffffff}, {0x59u, 0xffffff}, {0x5au, 0xffffff}, {0x5bu, 0xffffff},
    {0x5cu, 0xffffff}, {0x5du, 0xffffff}, {0x5eu, 0xffffff}, {0x5fu, 0xffffff}, {0x60u, 0xffffff},
    {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_nonlin_reverb2_run(dp4_nonlin_reverb2_state *state,
                                   const dp4_nonlin_reverb2_config *config) {
  dp4_nonlin_reverb2_pass_state *esp = &state->esp;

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
  esp->gpr[0x19] = config->ref1_time;
  esp->gpr[0x06] = config->ref1_time_06;
  esp->gpr[0x8b] = config->ms_send;
  esp->gpr[0x1a] = config->ref2_time;
  esp->gpr[0x07] = config->ref2_time_07;
  esp->gpr[0x8c] = config->ms_send_2;
  esp->gpr[0xa5] = config->left_right_balance;
  esp->gpr[0xa4] = config->left_right_balance_a4;

  dp4_nonlin_reverb2_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_nonlin_reverb2_frame(dp4_nonlin_reverb2_state *state,
                                     const dp4_nonlin_reverb2_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_nonlin_reverb2_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_nonlin_reverb2_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_nonlin_reverb2_state_init(dp4_nonlin_reverb2_state *state,
                                   const dp4_nonlin_reverb2_config *config) {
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
  state->esp.gpr[0x19] = config->ref1_time;
  state->esp.gpr[0x06] = config->ref1_time_06;
  state->esp.gpr[0x8b] = config->ms_send;
  state->esp.gpr[0x1a] = config->ref2_time;
  state->esp.gpr[0x07] = config->ref2_time_07;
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

DP4_PROCESS_DEFINE(nonlin_reverb2, dp4_nonlin_reverb2_frame)
