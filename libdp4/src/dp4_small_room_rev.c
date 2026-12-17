#include "dp4_small_room_rev.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_lfo.h"
#include "dp4_process.h"
#include "dp4_small_room_rev_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x0ee700}, {0x01u, 0x13a500}, {0x02u, 0x488d00}, {0x03u, 0x10d600}, {0x04u, 0xa3f600},
    {0x05u, 0x13a600}, {0x06u, 0x10d700}, {0x08u, 0x000600}, {0x09u, 0x16ba00}, {0x0au, 0x0ee800},
    {0x0bu, 0x217b00}, {0x0cu, 0x7fffff}, {0x0du, 0x0c6e00}, {0x0fu, 0x021400}, {0x10u, 0x0c6f00},
    {0x11u, 0x03a000}, {0x12u, 0x095c00}, {0x13u, 0x0ae800}, {0x14u, 0x0ae700}, {0x15u, 0x086d00},
    {0x16u, 0x095d00}, {0x19u, 0x046d00}, {0x1au, 0x215f00}, {0x1bu, 0x1cbb00}, {0x1cu, 0x1e6a00},
    {0x1du, 0x216000}, {0x1eu, 0x06e100}, {0x1fu, 0x1e6b00}, {0x20u, 0x014a00}, {0x22u, 0x1cbc00},
    {0x23u, 0x217a00}, {0x24u, 0x018c00}, {0x25u, 0x350400}, {0x26u, 0x1acc00}, {0x27u, 0x700000},
    {0x28u, 0x100000}, {0x29u, 0xffff00}, {0x2au, 0x000100}, {0x2bu, 0x14bc00}, {0x2cu, 0x35f200},
    {0x2du, 0x37a400}, {0x2eu, 0x0c7600}, {0x2fu, 0x1be000}, {0x31u, 0x225800}, {0x32u, 0x24b200},
    {0x33u, 0x217400}, {0x34u, 0x1c3400}, {0x35u, 0x0ed600}, {0x36u, 0x18d400}, {0x37u, 0x000600},
    {0x38u, 0x000600}, {0x39u, 0x018c00}, {0x3au, 0x018c00}, {0x3bu, 0x03a000}, {0x3cu, 0x03a000},
    {0x3du, 0x05f900}, {0x3eu, 0x05f900}, {0x3fu, 0x1bdb00}, {0x40u, 0xffffff}, {0x41u, 0xffffff},
    {0x42u, 0x1bdc00}, {0x43u, 0x05f900}, {0x44u, 0x178800}, {0x45u, 0x1acd00}, {0x46u, 0x18d200},
    {0x47u, 0x16bb00}, {0x48u, 0x178900}, {0x4bu, 0xffffff}, {0x4cu, 0xffffff}, {0x4du, 0xffffff},
    {0x4eu, 0x18d300}, {0xa4u, 0x7fffff}, {0xa5u, 0x7fffff}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

static int32_t rest_word(unsigned gpr) {
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    if (k_rest_gpr[index].gpr == gpr) {
      return k_rest_gpr[index].word;
    }
  }
  return 0;
}

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_small_room_rev_run(dp4_small_room_rev_state *state,
                                   const dp4_small_room_rev_config *config) {
  dp4_small_room_rev_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x6e] = config->room_lf_decay_time;
  esp->gpr[0x5b] = config->room_lf_decay_time_5b;
  esp->gpr[0x6f] = config->room_decay_sec;
  esp->gpr[0x70] = config->room_decay_sec_70;
  esp->gpr[0x07] = config->room_predelay_time;
  esp->gpr[0x21] = config->room_predelay_time_21;
  esp->gpr[0x6d] = config->room_hf_damping;
  esp->gpr[0x6c] = config->room_hf_damping_6c;
  esp->gpr[0x73] = config->room_hf_bandwidth;
  esp->gpr[0x74] = config->room_hf_bandwidth_74;
  esp->gpr[0x75] = config->room_diffusn1;
  esp->gpr[0x76] = config->room_diffusn1_76;
  esp->gpr[0x77] = config->diffusion2;
  esp->gpr[0x89] = config->diffusion2_89;
  esp->gpr[0x71] = config->room_decay_definition;
  esp->gpr[0x72] = config->room_decay_definition_72;
  esp->gpr[0x6a] = config->room_detune_rate;
  esp->gpr[0x68] = config->depth;
  esp->gpr[0x8a] = config->room_primary_send;
  esp->gpr[0x17] = config->ref1_time;
  esp->gpr[0x49] = config->ref1_time_49;
  esp->gpr[0x8d] = config->ms_level;
  esp->gpr[0x8b] = config->send;
  esp->gpr[0x18] = config->ref2_time;
  esp->gpr[0x4a] = config->ref2_time_4a;
  esp->gpr[0x8e] = config->ms_level_2;
  esp->gpr[0x8c] = config->send_2;
  esp->gpr[0xa0] = config->position_balance;
  esp->gpr[0xa1] = config->position_balance_2;
  esp->gpr[0xa2] = config->position_balance_2_a2;
  esp->gpr[0xa3] = config->position_balance_3;

  dp4_small_room_rev_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_small_room_rev_frame(dp4_small_room_rev_state *state,
                                     const dp4_small_room_rev_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_small_room_rev_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_small_room_rev_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_small_room_rev_state_init(dp4_small_room_rev_state *state,
                                   const dp4_small_room_rev_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x6e] = config->room_lf_decay_time;
  state->esp.gpr[0x5b] = config->room_lf_decay_time_5b;
  state->esp.gpr[0x6f] = config->room_decay_sec;
  state->esp.gpr[0x70] = config->room_decay_sec_70;
  state->esp.gpr[0x07] = config->room_predelay_time;
  state->esp.gpr[0x21] = config->room_predelay_time_21;
  state->esp.gpr[0x6d] = config->room_hf_damping;
  state->esp.gpr[0x6c] = config->room_hf_damping_6c;
  state->esp.gpr[0x73] = config->room_hf_bandwidth;
  state->esp.gpr[0x74] = config->room_hf_bandwidth_74;
  state->esp.gpr[0x75] = config->room_diffusn1;
  state->esp.gpr[0x76] = config->room_diffusn1_76;
  state->esp.gpr[0x77] = config->diffusion2;
  state->esp.gpr[0x89] = config->diffusion2_89;
  state->esp.gpr[0x71] = config->room_decay_definition;
  state->esp.gpr[0x72] = config->room_decay_definition_72;
  state->esp.gpr[0x6a] = config->room_detune_rate;
  state->esp.gpr[0x68] = config->depth;
  state->esp.gpr[0x8a] = config->room_primary_send;
  state->esp.gpr[0x17] = config->ref1_time;
  state->esp.gpr[0x49] = config->ref1_time_49;
  state->esp.gpr[0x8d] = config->ms_level;
  state->esp.gpr[0x8b] = config->send;
  state->esp.gpr[0x18] = config->ref2_time;
  state->esp.gpr[0x4a] = config->ref2_time_4a;
  state->esp.gpr[0x8e] = config->ms_level_2;
  state->esp.gpr[0x8c] = config->send_2;
  state->esp.gpr[0xa0] = config->position_balance;
  state->esp.gpr[0xa1] = config->position_balance_2;
  state->esp.gpr[0xa2] = config->position_balance_2_a2;
  state->esp.gpr[0xa3] = config->position_balance_3;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

void dp4_small_room_rev_align(dp4_small_room_rev_state *state,
                              const dp4_small_room_rev_config *config, double seconds) {
  dp4_small_room_rev_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  dp4_lfo_circle leapfrog0[1] = {
      {rest_word(0x0cu), rest_word(0x0eu), config->room_detune_rate},
  };
  dp4_lfo_leapfrog(leapfrog0, 1u, frames);
  esp->gpr[0x0c] = leapfrog0[0].x;
  esp->gpr[0x0e] = leapfrog0[0].y;
}

DP4_PROCESS_DEFINE(small_room_rev, dp4_small_room_rev_frame)
