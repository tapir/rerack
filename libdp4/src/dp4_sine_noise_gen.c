#include "dp4_sine_noise_gen.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_sine_noise_gen_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x7ffffe}, {0x03u, 0x0023f1}, {0x04u, 0x110011}, {0x05u, 0x71eb85},
    {0x06u, 0x000001}, {0x08u, 0x080000}, {0x09u, 0x400000}, {0x0au, 0xff8000},
    {0x0bu, 0x008000}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_sine_noise_gen_run(dp4_sine_noise_gen_state *state,
                                   const dp4_sine_noise_gen_config *config) {
  dp4_sine_noise_gen_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x07] = config->sine_noise_gen_sine_freq_hz;
  esp->gpr[0x72] = config->sine_noise_gen_balance;
  esp->gpr[0x71] = config->sine_noise_gen_balance_71;
  esp->gpr[0xa0] = config->noise_filter_low_pass_fc;
  esp->gpr[0x57] = config->bass_fc;
  esp->gpr[0x58] = config->bass_fc_58;
  esp->gpr[0x56] = config->hz_eq_gain_db;
  esp->gpr[0x67] = config->treble_fc;
  esp->gpr[0x68] = config->treble_fc_68;
  esp->gpr[0x65] = config->khz_eq_gain_db;
  esp->gpr[0x66] = config->khz_eq_gain_db_66;
  esp->gpr[0x69] = config->eq_input_level_trim_db;

  dp4_sine_noise_gen_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_sine_noise_gen_frame(dp4_sine_noise_gen_state *state,
                                     const dp4_sine_noise_gen_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_sine_noise_gen_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_sine_noise_gen_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_sine_noise_gen_state_init(dp4_sine_noise_gen_state *state,
                                   const dp4_sine_noise_gen_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x07] = config->sine_noise_gen_sine_freq_hz;
  state->esp.gpr[0x72] = config->sine_noise_gen_balance;
  state->esp.gpr[0x71] = config->sine_noise_gen_balance_71;
  state->esp.gpr[0xa0] = config->noise_filter_low_pass_fc;
  state->esp.gpr[0x57] = config->bass_fc;
  state->esp.gpr[0x58] = config->bass_fc_58;
  state->esp.gpr[0x56] = config->hz_eq_gain_db;
  state->esp.gpr[0x67] = config->treble_fc;
  state->esp.gpr[0x68] = config->treble_fc_68;
  state->esp.gpr[0x65] = config->khz_eq_gain_db;
  state->esp.gpr[0x66] = config->khz_eq_gain_db_66;
  state->esp.gpr[0x69] = config->eq_input_level_trim_db;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(sine_noise_gen, dp4_sine_noise_gen_frame)
