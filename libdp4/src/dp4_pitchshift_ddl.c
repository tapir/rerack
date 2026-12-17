#include "dp4_pitchshift_ddl.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_lfo.h"
#include "dp4_pitchshift_ddl_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x02u, 0x800000}, {0x04u, 0x800000}, {0x06u, 0x7fffac}, {0x09u, 0xffff00}, {0x0au, 0x0e6c00},
    {0x0bu, 0xff7d37}, {0x0cu, 0x7f7d37}, {0x0du, 0x000100}, {0x13u, 0xfffe00}, {0x18u, 0xfffe00},
    {0x19u, 0xfffc00}, {0x1au, 0xfffc00}, {0x1bu, 0xfffe00}, {0x1cu, 0xfffe00}, {0x1du, 0xfffc00},
    {0x1eu, 0xfffc00}, {0x21u, 0xe32300}, {0x22u, 0xe32300}, {0x23u, 0xe32300}, {0x24u, 0xe32300},
    {0x25u, 0xe32300}, {0x26u, 0xe32300}, {0x27u, 0xe32300}, {0x28u, 0xe32300}, {0x2au, 0xfffd00},
    {0x33u, 0xfffe00}, {0x34u, 0xfffe00}, {0x35u, 0xfffc00}, {0x36u, 0xfffc00}, {0x37u, 0xfffe00},
    {0x38u, 0xfffe00}, {0x39u, 0xfffc00}, {0x3au, 0xfffc00}, {0x3bu, 0x000600}, {0x3cu, 0xe32300},
    {0x3du, 0xf18f00}, {0x3eu, 0xf18f00}, {0x3fu, 0xf18f00}, {0x40u, 0xf18f00}, {0x41u, 0xf18f00},
    {0x42u, 0xf18f00}, {0x43u, 0xf18f00}, {0x44u, 0xf18f00}, {0x45u, 0xf18f00}, {0x46u, 0xfffb00},
    {0x67u, 0xe32400}, {0x68u, 0xe32400}, {0x8du, 0x073500}, {0x8eu, 0x073500}, {0xb0u, 0x7c6df0},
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
static void dp4_pitchshift_ddl_run(dp4_pitchshift_ddl_state *state,
                                   const dp4_pitchshift_ddl_config *config) {
  dp4_pitchshift_ddl_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x90] = config->fine;
  esp->gpr[0x10] = config->pan;
  esp->gpr[0x0e] = config->pan_0e;
  esp->gpr[0x91] = config->fine_2;
  esp->gpr[0x11] = config->pan_2;
  esp->gpr[0x0f] = config->pan_2_0f;
  esp->gpr[0x99] = config->pitch_shift_dry_level_to_ddl;
  esp->gpr[0x49] = config->pitch_shift_left_delay_time_ms;
  esp->gpr[0x4b] = config->pitch_shift_right_delay_time_ms;
  esp->gpr[0x12] = config->pitch_shift_delay_mix;
  esp->gpr[0x01] = config->pitch_shift_delay_mix_01;
  esp->gpr[0x89] = config->regen;

  dp4_pitchshift_ddl_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_pitchshift_ddl_frame(dp4_pitchshift_ddl_state *state,
                                     const dp4_pitchshift_ddl_config *config,
                                     const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_pitchshift_ddl_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_pitchshift_ddl_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_pitchshift_ddl_state_init(dp4_pitchshift_ddl_state *state,
                                   const dp4_pitchshift_ddl_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x90] = config->fine;
  state->esp.gpr[0x10] = config->pan;
  state->esp.gpr[0x0e] = config->pan_0e;
  state->esp.gpr[0x91] = config->fine_2;
  state->esp.gpr[0x11] = config->pan_2;
  state->esp.gpr[0x0f] = config->pan_2_0f;
  state->esp.gpr[0x99] = config->pitch_shift_dry_level_to_ddl;
  state->esp.gpr[0x49] = config->pitch_shift_left_delay_time_ms;
  state->esp.gpr[0x4b] = config->pitch_shift_right_delay_time_ms;
  state->esp.gpr[0x12] = config->pitch_shift_delay_mix;
  state->esp.gpr[0x01] = config->pitch_shift_delay_mix_01;
  state->esp.gpr[0x89] = config->regen;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

void dp4_pitchshift_ddl_align(dp4_pitchshift_ddl_state *state,
                              const dp4_pitchshift_ddl_config *config, double seconds) {
  dp4_pitchshift_ddl_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  esp->gpr[0x02] = dp4_lfo_ramp(rest_word(0x02u), config->fine, frames);
  esp->gpr[0x04] = dp4_lfo_ramp(rest_word(0x04u), config->fine_2, frames);
}

DP4_PROCESS_DEFINE(pitchshift_ddl, dp4_pitchshift_ddl_frame)
