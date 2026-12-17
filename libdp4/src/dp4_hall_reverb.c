#include "dp4_hall_reverb.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_hall_reverb_pass.h"
#include "dp4_lfo.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x411500}, {0x01u, 0x4a5b00}, {0x02u, 0x4a6d00}, {0x03u, 0x447200}, {0x04u, 0x919f00},
    {0x05u, 0x4a5c00}, {0x06u, 0x447300}, {0x07u, 0x7fffff}, {0x08u, 0x351200}, {0x09u, 0x3f2000},
    {0x0au, 0x000600}, {0x0bu, 0x411600}, {0x0cu, 0x3d0300}, {0x0du, 0x3f2100}, {0x0eu, 0x351300},
    {0x0fu, 0x3d0400}, {0x13u, 0x0e5e00}, {0x14u, 0x04ea00}, {0x15u, 0x0fa800}, {0x16u, 0x0d9100},
    {0x18u, 0x0e5f00}, {0x19u, 0x2f5c00}, {0x1au, 0x2f5d00}, {0x1bu, 0xec5a00}, {0x1cu, 0x1fbd00},
    {0x1du, 0x293700}, {0x1eu, 0x05ec00}, {0x1fu, 0x700000}, {0x20u, 0x239a00}, {0x21u, 0x293800},
    {0x22u, 0x100000}, {0x23u, 0x239b00}, {0x24u, 0xffff00}, {0x25u, 0x062e00}, {0x26u, 0x1fbe00},
    {0x27u, 0x000100}, {0x29u, 0x2b5c00}, {0x2au, 0xed1a00}, {0x2bu, 0xef4000}, {0x2cu, 0x0fab00},
    {0x2du, 0x3fe100}, {0x2eu, 0x1e8d00}, {0x2fu, 0x1f9d00}, {0x30u, 0xd8f300}, {0x31u, 0xdae900},
    {0x32u, 0x4a6400}, {0x33u, 0x309700}, {0x34u, 0x40f500}, {0x35u, 0x000600}, {0x36u, 0x000600},
    {0x37u, 0x062e00}, {0x38u, 0x062e00}, {0x39u, 0x13be00}, {0x3au, 0x1e6400}, {0x3bu, 0xffffff},
    {0x3cu, 0x1b5700}, {0x3du, 0x1e6500}, {0x3eu, 0x13bf00}, {0x3fu, 0x1b5800}, {0x40u, 0xffffff},
    {0x43u, 0x0c0700}, {0x44u, 0xffffff}, {0x45u, 0x0d9000}, {0x46u, 0x0b1800}, {0x48u, 0x0c0800},
    {0x49u, 0x4a6c00}, {0x4au, 0x0fa900}, {0x4bu, 0xd8d100}, {0xa4u, 0x7fffff}, {0xa5u, 0x7fffff},
    {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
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
static void dp4_hall_reverb_run(dp4_hall_reverb_state *state,
                                const dp4_hall_reverb_config *config) {
  dp4_hall_reverb_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x6e] = config->hall_lf_decay_time;
  esp->gpr[0x5b] = config->hall_lf_decay_time_5b;
  esp->gpr[0x6f] = config->hall_decay_sec;
  esp->gpr[0x70] = config->hall_decay_sec_70;
  esp->gpr[0x47] = config->hall_predelay_time;
  esp->gpr[0x17] = config->hall_predelay_time_17;
  esp->gpr[0x6d] = config->hall_hf_damping;
  esp->gpr[0x6c] = config->hall_hf_damping_6c;
  esp->gpr[0x73] = config->hall_hf_bandwidth;
  esp->gpr[0x74] = config->hall_hf_bandwidth_74;
  esp->gpr[0x75] = config->hall_diffusn1;
  esp->gpr[0x76] = config->hall_diffusn1_76;
  esp->gpr[0x77] = config->diffusion2;
  esp->gpr[0x89] = config->diffusion2_89;
  esp->gpr[0x71] = config->hall_decay_definition;
  esp->gpr[0x72] = config->hall_decay_definition_72;
  esp->gpr[0x6a] = config->hall_detune_rate;
  esp->gpr[0x68] = config->depth;
  esp->gpr[0x8a] = config->hall_primary_send;
  esp->gpr[0x41] = config->ref1_time;
  esp->gpr[0x11] = config->ref1_time_11;
  esp->gpr[0x8d] = config->ms_level;
  esp->gpr[0x8b] = config->send;
  esp->gpr[0x42] = config->ref2_time;
  esp->gpr[0x12] = config->ref2_time_12;
  esp->gpr[0x8e] = config->ms_level_2;
  esp->gpr[0x8c] = config->send_2;
  esp->gpr[0xa0] = config->position_balance;
  esp->gpr[0xa1] = config->position_balance_2;
  esp->gpr[0xa2] = config->position_balance_2_a2;
  esp->gpr[0xa3] = config->position_balance_3;

  dp4_hall_reverb_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_hall_reverb_frame(dp4_hall_reverb_state *state,
                                  const dp4_hall_reverb_config *config,
                                  const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_hall_reverb_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_hall_reverb_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_hall_reverb_state_init(dp4_hall_reverb_state *state,
                                const dp4_hall_reverb_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x6e] = config->hall_lf_decay_time;
  state->esp.gpr[0x5b] = config->hall_lf_decay_time_5b;
  state->esp.gpr[0x6f] = config->hall_decay_sec;
  state->esp.gpr[0x70] = config->hall_decay_sec_70;
  state->esp.gpr[0x47] = config->hall_predelay_time;
  state->esp.gpr[0x17] = config->hall_predelay_time_17;
  state->esp.gpr[0x6d] = config->hall_hf_damping;
  state->esp.gpr[0x6c] = config->hall_hf_damping_6c;
  state->esp.gpr[0x73] = config->hall_hf_bandwidth;
  state->esp.gpr[0x74] = config->hall_hf_bandwidth_74;
  state->esp.gpr[0x75] = config->hall_diffusn1;
  state->esp.gpr[0x76] = config->hall_diffusn1_76;
  state->esp.gpr[0x77] = config->diffusion2;
  state->esp.gpr[0x89] = config->diffusion2_89;
  state->esp.gpr[0x71] = config->hall_decay_definition;
  state->esp.gpr[0x72] = config->hall_decay_definition_72;
  state->esp.gpr[0x6a] = config->hall_detune_rate;
  state->esp.gpr[0x68] = config->depth;
  state->esp.gpr[0x8a] = config->hall_primary_send;
  state->esp.gpr[0x41] = config->ref1_time;
  state->esp.gpr[0x11] = config->ref1_time_11;
  state->esp.gpr[0x8d] = config->ms_level;
  state->esp.gpr[0x8b] = config->send;
  state->esp.gpr[0x42] = config->ref2_time;
  state->esp.gpr[0x12] = config->ref2_time_12;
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

void dp4_hall_reverb_align(dp4_hall_reverb_state *state, const dp4_hall_reverb_config *config,
                           double seconds) {
  dp4_hall_reverb_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  dp4_lfo_circle leapfrog0[1] = {
      {rest_word(0x07u), rest_word(0x10u), config->hall_detune_rate},
  };
  dp4_lfo_leapfrog(leapfrog0, 1u, frames);
  esp->gpr[0x07] = leapfrog0[0].x;
  esp->gpr[0x10] = leapfrog0[0].y;
}

DP4_PROCESS_DEFINE(hall_reverb, dp4_hall_reverb_frame)
