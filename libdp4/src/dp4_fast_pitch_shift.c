#include "dp4_fast_pitch_shift.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_fast_pitch_shift_pass.h"
#include "dp4_process.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x00u, 0x7fffff}, {0x02u, 0x000100}, {0x03u, 0x7fffff}, {0x04u, 0x0188ee}, {0x07u, 0x0188ee},
    {0x08u, 0x7fffff}, {0x09u, 0x7fffff}, {0x0au, 0x008b0e}, {0x0cu, 0x7fffff}, {0x0du, 0x800001},
    {0x0eu, 0x000100}, {0x0fu, 0xfffffe}, {0x10u, 0xffff00}, {0x11u, 0x000600}, {0x12u, 0x018900},
    {0x13u, 0x018800}, {0x14u, 0x5a8240}, {0x15u, 0x018900}, {0x16u, 0x018800}, {0x27u, 0x3ffc00},
    {0x34u, 0x018900}, {0x35u, 0x018800}, {0x37u, 0x018900}, {0x38u, 0x018800}, {0x61u, 0x017227},
    {0x64u, 0x017227}, {0xa0u, 0x7fff69}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_fast_pitch_shift_run(dp4_fast_pitch_shift_state *state,
                                     const dp4_fast_pitch_shift_config *config) {
  dp4_fast_pitch_shift_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x60] = config->pitch_shifter_vc1_fine;
  esp->gpr[0x73] = config->pan;
  esp->gpr[0x71] = config->pan_71;
  esp->gpr[0x63] = config->pitch_shifter_vc2_fine;
  esp->gpr[0x72] = config->pan_2;
  esp->gpr[0x74] = config->pan_2_74;
  esp->gpr[0x90] = config->pitch_shifter_lforate;
  esp->gpr[0x8d] = config->width;

  dp4_fast_pitch_shift_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_fast_pitch_shift_frame(dp4_fast_pitch_shift_state *state,
                                       const dp4_fast_pitch_shift_config *config,
                                       const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_fast_pitch_shift_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_fast_pitch_shift_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_fast_pitch_shift_state_init(dp4_fast_pitch_shift_state *state,
                                     const dp4_fast_pitch_shift_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x60] = config->pitch_shifter_vc1_fine;
  state->esp.gpr[0x73] = config->pan;
  state->esp.gpr[0x71] = config->pan_71;
  state->esp.gpr[0x63] = config->pitch_shifter_vc2_fine;
  state->esp.gpr[0x72] = config->pan_2;
  state->esp.gpr[0x74] = config->pan_2_74;
  state->esp.gpr[0x90] = config->pitch_shifter_lforate;
  state->esp.gpr[0x8d] = config->width;

  state->esp.dlength = 0x0005ffu;
  state->esp.abase = 0x00060fu;
  state->esp.bbase = 0x40020fu;
  state->esp.sigreg = 0xffffffu;
  state->esp.cmr = 0x18u;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(fast_pitch_shift, dp4_fast_pitch_shift_frame)
