#include "dp4_vcf_distortion.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"
#include "dp4_vcf_distortion_pass.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x7c6aaa}, {0x02u, 0x05a0f0}, {0x03u, 0x00a3d7}, {0x04u, 0x800001}, {0x05u, 0xc00000},
    {0x06u, 0x666666}, {0x07u, 0x333333}, {0x08u, 0x26e4de}, {0x09u, 0x591b21}, {0x0au, 0x388ba4},
    {0x0bu, 0x0c0000}, {0x0cu, 0x180000}, {0x0du, 0x06a300}, {0x0eu, 0x018e00}, {0x0fu, 0x000600},
    {0x10u, 0x000800}, {0x11u, 0x051d00}, {0x12u, 0x840000}, {0x13u, 0xffffff}, {0x14u, 0xffffff},
    {0x15u, 0x000600}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_vcf_distortion_run(dp4_vcf_distortion_state *state,
                                   const dp4_vcf_distortion_config *config) {
  dp4_vcf_distortion_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0xa2] = config->distortion_level_in;
  esp->gpr[0x91] = config->out;
  esp->gpr[0xa0] = config->pre_distortion_vcf_fc;
  esp->gpr[0xa1] = config->q;
  esp->gpr[0xa4] = config->envelope_follower_to_pre_vcf;
  esp->gpr[0xb0] = config->post_distortion_vcf_fc;
  esp->gpr[0xb1] = config->q_2;
  esp->gpr[0xb4] = config->envelope_follower_to_post_vcf;
  esp->gpr[0x8c] = config->envelope_follower_attack;
  esp->gpr[0x8d] = config->envelope_follower_release;
  esp->gpr[0xbe] = config->distortion_bypass;
  esp->gpr[0x9c] = config->pre_eq_high_pass_cutoff_hz;

  dp4_vcf_distortion_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_vcf_distortion_frame(dp4_vcf_distortion_state *state,
                                     const dp4_vcf_distortion_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_vcf_distortion_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_vcf_distortion_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_vcf_distortion_state_init(dp4_vcf_distortion_state *state,
                                   const dp4_vcf_distortion_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0xa2] = config->distortion_level_in;
  state->esp.gpr[0x91] = config->out;
  state->esp.gpr[0xa0] = config->pre_distortion_vcf_fc;
  state->esp.gpr[0xa1] = config->q;
  state->esp.gpr[0xa4] = config->envelope_follower_to_pre_vcf;
  state->esp.gpr[0xb0] = config->post_distortion_vcf_fc;
  state->esp.gpr[0xb1] = config->q_2;
  state->esp.gpr[0xb4] = config->envelope_follower_to_post_vcf;
  state->esp.gpr[0x8c] = config->envelope_follower_attack;
  state->esp.gpr[0x8d] = config->envelope_follower_release;
  state->esp.gpr[0xbe] = config->distortion_bypass;
  state->esp.gpr[0x9c] = config->pre_eq_high_pass_cutoff_hz;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(vcf_distortion, dp4_vcf_distortion_frame)
