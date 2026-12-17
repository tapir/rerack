#include "dp4_small_plate.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_small_plate_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x002600}, {0x01u, 0x52c000}, {0x02u, 0x009300}, {0x03u, 0x000600}, {0x04u, 0x01b500},
    {0x05u, 0x002700}, {0x06u, 0x009400}, {0x07u, 0x4f6a00}, {0x08u, 0x04f800}, {0x09u, 0x4f6b00},
    {0x0au, 0x124700}, {0x0bu, 0x02f700}, {0x0cu, 0x04f900}, {0x0du, 0x167600}, {0x0eu, 0x5b9b00},
    {0x0fu, 0x124800}, {0x10u, 0x219400}, {0x11u, 0x289600}, {0x12u, 0x167700}, {0x13u, 0x219500},
    {0x14u, 0x01d000}, {0x15u, 0x289700}, {0x16u, 0x022200}, {0x17u, 0x01b600}, {0x18u, 0x02f600},
    {0x19u, 0x01d100}, {0x1au, 0x022300}, {0x1bu, 0x2eb500}, {0x1cu, 0x316c00}, {0x1du, 0x584600},
    {0x1eu, 0x403a00}, {0x1fu, 0x2eb600}, {0x20u, 0x316d00}, {0x21u, 0x482a00}, {0x23u, 0x05d300},
    {0x24u, 0x0ab500}, {0x25u, 0x0fa100}, {0x26u, 0x146000}, {0x27u, 0x19a100}, {0x28u, 0x1f3300},
    {0x29u, 0x23b700}, {0x2au, 0x294700}, {0x2bu, 0x2e7300}, {0x2cu, 0x33e000}, {0x2du, 0x384600},
    {0x2eu, 0x3d3f00}, {0x2fu, 0x432d00}, {0x30u, 0x47d400}, {0x31u, 0x4cd100}, {0x32u, 0x517c00},
    {0x33u, 0x5c9b00}, {0x34u, 0x584500}, {0x35u, 0x52c000}, {0x36u, 0x403b00}, {0x38u, 0x086e00},
    {0x39u, 0x0cc100}, {0x3au, 0x11f100}, {0x3bu, 0x170300}, {0x3cu, 0x1c7a00}, {0x3du, 0x216900},
    {0x3eu, 0x26e500}, {0x3fu, 0x2c0900}, {0x40u, 0x307d00}, {0x41u, 0x366b00}, {0x42u, 0x3b6d00},
    {0x43u, 0x400b00}, {0x44u, 0x453600}, {0x45u, 0x4a0f00}, {0x46u, 0x4f3f00}, {0x47u, 0x5abd00},
    {0x48u, 0x54d000}, {0x49u, 0x607600}, {0x4au, 0x5b9b00}, {0x4bu, 0x482b00}, {0x4cu, 0xd33333},
    {0x4du, 0xaf9200}, {0x4eu, 0x607700}, {0x56u, 0x300000}, {0x57u, 0xd81062}, {0x58u, 0x23f7ce},
    {0x59u, 0xd00000}, {0x5au, 0x27ef9d}, {0x5bu, 0xdc0831}, {0x5cu, 0x200000}, {0xb0u, 0x7c6df0},
    {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_small_plate_run(dp4_small_plate_state *state,
                                const dp4_small_plate_config *config) {
  dp4_small_plate_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x6e] = config->small_plate_decay_sec;
  esp->gpr[0x37] = config->plate_predelay_time;
  esp->gpr[0x22] = config->plate_predelay_time_22;
  esp->gpr[0x6d] = config->small_plate_hf_damping;
  esp->gpr[0x6c] = config->small_plate_hf_damping_6c;
  esp->gpr[0x73] = config->small_plate_hf_bandwidth;
  esp->gpr[0x74] = config->small_plate_hf_bandwidth_74;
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

  dp4_small_plate_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_small_plate_frame(dp4_small_plate_state *state,
                                  const dp4_small_plate_config *config,
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_small_plate_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_small_plate_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_small_plate_state_init(dp4_small_plate_state *state,
                                const dp4_small_plate_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x6e] = config->small_plate_decay_sec;
  state->esp.gpr[0x37] = config->plate_predelay_time;
  state->esp.gpr[0x22] = config->plate_predelay_time_22;
  state->esp.gpr[0x6d] = config->small_plate_hf_damping;
  state->esp.gpr[0x6c] = config->small_plate_hf_damping_6c;
  state->esp.gpr[0x73] = config->small_plate_hf_bandwidth;
  state->esp.gpr[0x74] = config->small_plate_hf_bandwidth_74;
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

DP4_PROCESS_DEFINE(small_plate, dp4_small_plate_frame)
