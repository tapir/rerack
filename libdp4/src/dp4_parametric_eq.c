#include "dp4_parametric_eq.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_parametric_eq_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x002000}, {0x02u, 0x004000}, {0x03u, 0xffc000}, {0x04u, 0x001999},
    {0x05u, 0xffe666}, {0x06u, 0x004000}, {0x07u, 0xffc000}, {0x08u, 0xf80000},
    {0x09u, 0x080000}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_parametric_eq_run(dp4_parametric_eq_state *state,
                                  const dp4_parametric_eq_config *config) {
  dp4_parametric_eq_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x57] = config->bass_fc;
  esp->gpr[0x58] = config->bass_fc_58;
  esp->gpr[0x56] = config->hz_gain_db_lo_shv;
  esp->gpr[0x5b] = config->mid1_fc;
  esp->gpr[0x5c] = config->mid1_fc_5c;
  esp->gpr[0x59] = config->hz_gain;
  esp->gpr[0x5a] = config->hz_gain_5a;
  esp->gpr[0x5d] = config->d_b_q;
  esp->gpr[0x5e] = config->d_b_q_5e;
  esp->gpr[0x61] = config->mid2_fc;
  esp->gpr[0x62] = config->mid2_fc_62;
  esp->gpr[0x5f] = config->hz_gain_2;
  esp->gpr[0x60] = config->hz_gain_2_60;
  esp->gpr[0x63] = config->d_b_q_2;
  esp->gpr[0x64] = config->d_b_q_2_64;
  esp->gpr[0x67] = config->treble_fc;
  esp->gpr[0x68] = config->treble_fc_68;
  esp->gpr[0x65] = config->khz_gain_db_hi_shv;
  esp->gpr[0x66] = config->khz_gain_db_hi_shv_66;
  esp->gpr[0x69] = config->eq_input_level_attenuation;

  dp4_parametric_eq_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_parametric_eq_frame(dp4_parametric_eq_state *state,
                                    const dp4_parametric_eq_config *config,
                                    const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_parametric_eq_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_parametric_eq_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_parametric_eq_state_init(dp4_parametric_eq_state *state,
                                  const dp4_parametric_eq_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x57] = config->bass_fc;
  state->esp.gpr[0x58] = config->bass_fc_58;
  state->esp.gpr[0x56] = config->hz_gain_db_lo_shv;
  state->esp.gpr[0x5b] = config->mid1_fc;
  state->esp.gpr[0x5c] = config->mid1_fc_5c;
  state->esp.gpr[0x59] = config->hz_gain;
  state->esp.gpr[0x5a] = config->hz_gain_5a;
  state->esp.gpr[0x5d] = config->d_b_q;
  state->esp.gpr[0x5e] = config->d_b_q_5e;
  state->esp.gpr[0x61] = config->mid2_fc;
  state->esp.gpr[0x62] = config->mid2_fc_62;
  state->esp.gpr[0x5f] = config->hz_gain_2;
  state->esp.gpr[0x60] = config->hz_gain_2_60;
  state->esp.gpr[0x63] = config->d_b_q_2;
  state->esp.gpr[0x64] = config->d_b_q_2_64;
  state->esp.gpr[0x67] = config->treble_fc;
  state->esp.gpr[0x68] = config->treble_fc_68;
  state->esp.gpr[0x65] = config->khz_gain_db_hi_shv;
  state->esp.gpr[0x66] = config->khz_gain_db_hi_shv_66;
  state->esp.gpr[0x69] = config->eq_input_level_attenuation;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(parametric_eq, dp4_parametric_eq_frame)
