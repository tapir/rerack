#include "dp4_voice_chorus8.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_lfo.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"
#include "dp4_voice_chorus8_pass.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x7fffff}, {0x03u, 0x7fffff}, {0x05u, 0x7fffff}, {0x07u, 0x4ffffe}, {0x09u, 0x7fffff},
    {0x0bu, 0x7fffff}, {0x0du, 0x7fffff}, {0x0eu, 0xfffb00}, {0x0fu, 0xfffb00}, {0x10u, 0xfffb00},
    {0x11u, 0xfffb00}, {0x12u, 0xfffb00}, {0x13u, 0xfffb00}, {0x14u, 0xfffb00}, {0x15u, 0xfffb00},
    {0x17u, 0xfffd00}, {0x18u, 0xfffd00}, {0x19u, 0xfffd00}, {0x1au, 0xfffd00}, {0x1bu, 0xfffd00},
    {0x1cu, 0xfffd00}, {0x1du, 0xfffd00}, {0x1eu, 0xfffd00}, {0x1fu, 0xfff900}, {0x20u, 0xfff900},
    {0x21u, 0xfff900}, {0x22u, 0xfff900}, {0x23u, 0xfff900}, {0x24u, 0xfff900}, {0x25u, 0xfff900},
    {0x26u, 0xfff900}, {0x27u, 0x4ffffe}, {0x29u, 0x000600}, {0x2au, 0x000600}, {0x2bu, 0x000600},
    {0x2cu, 0x000600}, {0x2du, 0x000600}, {0x2eu, 0x000600}, {0x2fu, 0x000600}, {0x30u, 0x000600},
    {0x31u, 0x7fff00}, {0x32u, 0x7fff00}, {0x33u, 0x7fff00}, {0x34u, 0x7fff00}, {0x35u, 0x7fff00},
    {0x36u, 0x7fff00}, {0x37u, 0x7fff00}, {0x38u, 0x7fff00}, {0x39u, 0xfff800}, {0x3au, 0xfffa00},
    {0x3bu, 0xfffc00}, {0x3cu, 0x400000}, {0x3du, 0x400000}, {0x3eu, 0x000200}, {0x3fu, 0xffff00},
    {0x40u, 0xffffff}, {0x41u, 0xffffff}, {0x42u, 0xffffff}, {0x43u, 0xffffff}, {0x45u, 0xffffff},
    {0x47u, 0xffffff}, {0x48u, 0xffffff}, {0x49u, 0xffffff}, {0x4au, 0x000600}, {0x4bu, 0xffffff},
    {0x4cu, 0x7fff00}, {0x61u, 0x814600}, {0x62u, 0x818200}, {0x63u, 0x81db00}, {0x64u, 0x823400},
    {0x65u, 0x020000}, {0x66u, 0x029500}, {0x67u, 0x021e00}, {0x68u, 0x013500}, {0xb0u, 0x7c6df0},
    {0xbfu, 0x7fffff},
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
static void dp4_voice_chorus8_run(dp4_voice_chorus8_state *state,
                                  const dp4_voice_chorus8_config *config) {
  dp4_voice_chorus8_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x90] = config->k_8_v_chorus_lforate;
  esp->gpr[0x91] = config->k_8_v_chorus_lforate_91;
  esp->gpr[0x92] = config->k_8_v_chorus_lforate_92;
  esp->gpr[0x93] = config->k_8_v_chorus_lforate_93;
  esp->gpr[0x94] = config->k_8_v_chorus_lforate_94;
  esp->gpr[0x95] = config->k_8_v_chorus_lforate_95;
  esp->gpr[0x96] = config->k_8_v_chorus_lforate_96;
  esp->gpr[0x97] = config->k_8_v_chorus_lforate_97;
  esp->gpr[0x8d] = config->width;
  esp->gpr[0x71] = config->k_8_v_chorus_stereo_spread;
  esp->gpr[0x73] = config->k_8_v_chorus_stereo_spread_73;
  esp->gpr[0x8a] = config->k_8_v_chorus_regen;
  esp->gpr[0x46] = config->k_8_v_chorus_left_regen_time_ms;
  esp->gpr[0x44] = config->k_8_v_chorus_right_regen_time_ms;
  esp->gpr[0x89] = config->k_8_v_chorus_delay_regen;

  dp4_voice_chorus8_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_voice_chorus8_frame(dp4_voice_chorus8_state *state,
                                    const dp4_voice_chorus8_config *config,
                                    const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_voice_chorus8_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_voice_chorus8_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_voice_chorus8_state_init(dp4_voice_chorus8_state *state,
                                  const dp4_voice_chorus8_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x90] = config->k_8_v_chorus_lforate;
  state->esp.gpr[0x91] = config->k_8_v_chorus_lforate_91;
  state->esp.gpr[0x92] = config->k_8_v_chorus_lforate_92;
  state->esp.gpr[0x93] = config->k_8_v_chorus_lforate_93;
  state->esp.gpr[0x94] = config->k_8_v_chorus_lforate_94;
  state->esp.gpr[0x95] = config->k_8_v_chorus_lforate_95;
  state->esp.gpr[0x96] = config->k_8_v_chorus_lforate_96;
  state->esp.gpr[0x97] = config->k_8_v_chorus_lforate_97;
  state->esp.gpr[0x8d] = config->width;
  state->esp.gpr[0x71] = config->k_8_v_chorus_stereo_spread;
  state->esp.gpr[0x73] = config->k_8_v_chorus_stereo_spread_73;
  state->esp.gpr[0x8a] = config->k_8_v_chorus_regen;
  state->esp.gpr[0x46] = config->k_8_v_chorus_left_regen_time_ms;
  state->esp.gpr[0x44] = config->k_8_v_chorus_right_regen_time_ms;
  state->esp.gpr[0x89] = config->k_8_v_chorus_delay_regen;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

void dp4_voice_chorus8_align(dp4_voice_chorus8_state *state, const dp4_voice_chorus8_config *config,
                             double seconds) {
  dp4_voice_chorus8_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  dp4_lfo_circle leapfrog0[6] = {
      {rest_word(0x01u), rest_word(0x02u), config->k_8_v_chorus_lforate},
      {rest_word(0x03u), rest_word(0x04u), config->k_8_v_chorus_lforate_91},
      {rest_word(0x05u), rest_word(0x06u), config->k_8_v_chorus_lforate_92},
      {rest_word(0x09u), rest_word(0x0au), config->k_8_v_chorus_lforate_94},
      {rest_word(0x0bu), rest_word(0x0cu), config->k_8_v_chorus_lforate_95},
      {rest_word(0x0du), rest_word(0x16u), config->k_8_v_chorus_lforate_96},
  };
  dp4_lfo_leapfrog(leapfrog0, 6u, frames);
  esp->gpr[0x01] = leapfrog0[0].x;
  esp->gpr[0x02] = leapfrog0[0].y;
  esp->gpr[0x03] = leapfrog0[1].x;
  esp->gpr[0x04] = leapfrog0[1].y;
  esp->gpr[0x05] = leapfrog0[2].x;
  esp->gpr[0x06] = leapfrog0[2].y;
  esp->gpr[0x09] = leapfrog0[3].x;
  esp->gpr[0x0a] = leapfrog0[3].y;
  esp->gpr[0x0b] = leapfrog0[4].x;
  esp->gpr[0x0c] = leapfrog0[4].y;
  esp->gpr[0x0d] = leapfrog0[5].x;
  esp->gpr[0x16] = leapfrog0[5].y;
  dp4_lfo_circle euler1[2] = {
      {rest_word(0x07u), rest_word(0x08u), config->k_8_v_chorus_lforate_93},
      {rest_word(0x27u), rest_word(0x28u), config->k_8_v_chorus_lforate_97},
  };
  dp4_lfo_euler(euler1, 2u, frames);
  esp->gpr[0x07] = euler1[0].x;
  esp->gpr[0x08] = euler1[0].y;
  esp->gpr[0x27] = euler1[1].x;
  esp->gpr[0x28] = euler1[1].y;
}

DP4_PROCESS_DEFINE(voice_chorus8, dp4_voice_chorus8_frame)
