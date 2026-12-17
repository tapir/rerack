#include "dp4_large_plate.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_large_plate_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x003000}, {0x01u, 0x704e00}, {0x02u, 0x00be00}, {0x03u, 0x000600}, {0x04u, 0x023900},
    {0x05u, 0x003100}, {0x06u, 0x00bf00}, {0x07u, 0x67ca00}, {0x08u, 0x067c00}, {0x09u, 0x67cb00},
    {0x0au, 0x17e100}, {0x0bu, 0x03dd00}, {0x0cu, 0x067d00}, {0x0du, 0x1d5900}, {0x0eu, 0x7ece00},
    {0x0fu, 0x17e200}, {0x10u, 0x2be100}, {0x11u, 0x350a00}, {0x12u, 0x1d5a00}, {0x13u, 0x2be200},
    {0x14u, 0x025c00}, {0x15u, 0x350b00}, {0x16u, 0x02c700}, {0x17u, 0x023a00}, {0x18u, 0x03dc00},
    {0x19u, 0x025d00}, {0x1au, 0x02c800}, {0x1bu, 0x3d0a00}, {0x1cu, 0x409600}, {0x1du, 0x764b00},
    {0x1eu, 0x53f000}, {0x1fu, 0x3d0b00}, {0x20u, 0x409700}, {0x21u, 0x5e5000}, {0x23u, 0x079a00},
    {0x24u, 0x0dfc00}, {0x25u, 0x146b00}, {0x26u, 0x1a9f00}, {0x27u, 0x217d00}, {0x28u, 0x28c500},
    {0x29u, 0x2eac00}, {0x2au, 0x35f100}, {0x2bu, 0x3cb400}, {0x2cu, 0x43cb00}, {0x2du, 0x498b00},
    {0x2eu, 0x500b00}, {0x2fu, 0x57cb00}, {0x30u, 0x5de000}, {0x31u, 0x646500}, {0x32u, 0x6bfc00},
    {0x33u, 0x833100}, {0x34u, 0x764a00}, {0x35u, 0x704e00}, {0x36u, 0x53f100}, {0x38u, 0x0b0200},
    {0x39u, 0x10a900}, {0x3au, 0x177100}, {0x3bu, 0x1e1100}, {0x3cu, 0x253600}, {0x3du, 0x2ba900},
    {0x3eu, 0x32d400}, {0x3fu, 0x398c00}, {0x40u, 0x3f5e00}, {0x41u, 0x471e00}, {0x42u, 0x4daa00},
    {0x43u, 0x53b300}, {0x44u, 0x5a7400}, {0x45u, 0x60ca00}, {0x46u, 0x679200}, {0x47u, 0x7a5a00},
    {0x48u, 0x73d400}, {0x49u, 0x862f00}, {0x4au, 0x7ece00}, {0x4bu, 0x5e5100}, {0x4cu, 0xd33333},
    {0x4du, 0xc2ef00}, {0x4eu, 0x863000}, {0x56u, 0x300000}, {0x57u, 0xd81062}, {0x58u, 0x23f7ce},
    {0x59u, 0xd00000}, {0x5au, 0x27ef9d}, {0x5bu, 0xdc0831}, {0x5cu, 0x200000}, {0xb0u, 0x7c6df0},
    {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_large_plate_run(dp4_large_plate_state *state,
                                const dp4_large_plate_config *config) {
  dp4_large_plate_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x6e] = config->large_plate_decay_sec;
  esp->gpr[0x37] = config->plate_predelay_time;
  esp->gpr[0x22] = config->plate_predelay_time_22;
  esp->gpr[0x6d] = config->large_plate_hf_damping;
  esp->gpr[0x6c] = config->large_plate_hf_damping_6c;
  esp->gpr[0x73] = config->large_plate_hf_bandwidth;
  esp->gpr[0x74] = config->large_plate_hf_bandwidth_74;
  esp->gpr[0x75] = config->plate_diffsn1;
  esp->gpr[0x76] = config->plate_diffsn1_76;
  esp->gpr[0x77] = config->diffusion2;
  esp->gpr[0x89] = config->diffusion2_89;
  esp->gpr[0x71] = config->plate_decay_definition;
  esp->gpr[0x72] = config->plate_decay_definition_72;
  esp->gpr[0xa0] = config->early_ref_levels;
  esp->gpr[0xa1] = config->early_ref_levels_2;
  esp->gpr[0xa2] = config->early_ref_levels_3;
  esp->gpr[0xa3] = config->early_ref_levels_4;
  esp->gpr[0xa5] = config->left_right_balance;
  esp->gpr[0xa4] = config->left_right_balance_a4;

  dp4_large_plate_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_large_plate_frame(dp4_large_plate_state *state,
                                  const dp4_large_plate_config *config,
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_large_plate_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_large_plate_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_large_plate_state_init(dp4_large_plate_state *state,
                                const dp4_large_plate_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x6e] = config->large_plate_decay_sec;
  state->esp.gpr[0x37] = config->plate_predelay_time;
  state->esp.gpr[0x22] = config->plate_predelay_time_22;
  state->esp.gpr[0x6d] = config->large_plate_hf_damping;
  state->esp.gpr[0x6c] = config->large_plate_hf_damping_6c;
  state->esp.gpr[0x73] = config->large_plate_hf_bandwidth;
  state->esp.gpr[0x74] = config->large_plate_hf_bandwidth_74;
  state->esp.gpr[0x75] = config->plate_diffsn1;
  state->esp.gpr[0x76] = config->plate_diffsn1_76;
  state->esp.gpr[0x77] = config->diffusion2;
  state->esp.gpr[0x89] = config->diffusion2_89;
  state->esp.gpr[0x71] = config->plate_decay_definition;
  state->esp.gpr[0x72] = config->plate_decay_definition_72;
  state->esp.gpr[0xa0] = config->early_ref_levels;
  state->esp.gpr[0xa1] = config->early_ref_levels_2;
  state->esp.gpr[0xa2] = config->early_ref_levels_3;
  state->esp.gpr[0xa3] = config->early_ref_levels_4;
  state->esp.gpr[0xa5] = config->left_right_balance;
  state->esp.gpr[0xa4] = config->left_right_balance_a4;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(large_plate, dp4_large_plate_frame)
