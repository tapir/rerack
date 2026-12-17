#include "dp4_eq_panner_ddl.h"

#include <string.h>

#include "dp4_eq_panner_ddl_pass.h"
#include "dp4_esp_math.h"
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
    {0x01u, 0x7ffffe}, {0x03u, 0x0002bf}, {0x04u, 0xff8000}, {0x05u, 0x008000}, {0x06u, 0x240000},
    {0x07u, 0xff5c28}, {0x08u, 0x7f5c29}, {0x09u, 0x5a8240}, {0x0au, 0x800001}, {0x0bu, 0x080000},
    {0x0cu, 0x400000}, {0x43u, 0x000600}, {0x6au, 0x200000}, {0x92u, 0x7ffd40}, {0x95u, 0x7fffff},
    {0x97u, 0x7fffff}, {0x98u, 0x7fffff}, {0x99u, 0x7fffff}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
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
static void dp4_eq_panner_ddl_run(dp4_eq_panner_ddl_state *state,
                                  const dp4_eq_panner_ddl_config *config) {
  dp4_eq_panner_ddl_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x90] = config->panner_rate;
  esp->gpr[0x8d] = config->width;
  esp->gpr[0x91] = config->left_right_lfo;
  esp->gpr[0x9a] = config->panner_sample_hold_rate;
  esp->gpr[0x3c] = config->panner_left_delay_time_ms;
  esp->gpr[0x3d] = config->panner_right_delay_time_ms;
  esp->gpr[0x89] = config->panner_delay_regen;
  esp->gpr[0x41] = config->panner_left_echo_time_ms;
  esp->gpr[0x42] = config->panner_right_echo_time_ms;
  esp->gpr[0x8a] = config->panner_echo_level;
  esp->gpr[0x57] = config->bass_fc;
  esp->gpr[0x58] = config->bass_fc_58;
  esp->gpr[0x56] = config->hz_eq_gain_db;
  esp->gpr[0x67] = config->treble_fc;
  esp->gpr[0x68] = config->treble_fc_68;
  esp->gpr[0x65] = config->khz_eq_gain_db;
  esp->gpr[0x66] = config->khz_eq_gain_db_66;
  esp->gpr[0x69] = config->eq_input_level_trim_db;

  dp4_eq_panner_ddl_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_eq_panner_ddl_frame(dp4_eq_panner_ddl_state *state,
                                    const dp4_eq_panner_ddl_config *config,
                                    const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_eq_panner_ddl_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_eq_panner_ddl_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_eq_panner_ddl_state_init(dp4_eq_panner_ddl_state *state,
                                  const dp4_eq_panner_ddl_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x90] = config->panner_rate;
  state->esp.gpr[0x8d] = config->width;
  state->esp.gpr[0x91] = config->left_right_lfo;
  state->esp.gpr[0x9a] = config->panner_sample_hold_rate;
  state->esp.gpr[0x3c] = config->panner_left_delay_time_ms;
  state->esp.gpr[0x3d] = config->panner_right_delay_time_ms;
  state->esp.gpr[0x89] = config->panner_delay_regen;
  state->esp.gpr[0x41] = config->panner_left_echo_time_ms;
  state->esp.gpr[0x42] = config->panner_right_echo_time_ms;
  state->esp.gpr[0x8a] = config->panner_echo_level;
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

void dp4_eq_panner_ddl_align(dp4_eq_panner_ddl_state *state, const dp4_eq_panner_ddl_config *config,
                             double seconds) {
  dp4_eq_panner_ddl_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  const uint8_t cmr = dp4_lfo_skip_mask(rest_word(0x06u));
  dp4_lfo_hold hold = {
      .circle = {rest_word(0x01u), rest_word(0x02u), config->panner_rate},
      .leapfrog = false,
      .both = false,
      .follow = false,
      .phase = rest_word(0x21u),
      .step = config->panner_sample_hold_rate,
      .held = rest_word(0x1fu),
      .smooth = rest_word(0x20u),
      .smooth_in = rest_word(0x07u),
      .smooth_fb = rest_word(0x08u),
      .cmr_first = cmr,
      .cmr = cmr,
  };
  dp4_lfo_hold_align(&hold, frames);
  esp->gpr[0x01] = hold.circle.x;
  esp->gpr[0x02] = hold.circle.y;
  esp->gpr[0x21] = hold.phase;
  esp->gpr[0x1f] = hold.held;
  esp->gpr[0x20] = hold.smooth;
}

DP4_PROCESS_DEFINE(eq_panner_ddl, dp4_eq_panner_ddl_frame)
