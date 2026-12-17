#include "dp4_speaker_cabinet.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_speaker_cabinet_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0xe523cf}, {0x02u, 0x3e939a}, {0x03u, 0xf7060b}, {0x04u, 0xc16cf1}, {0x05u, 0x23d6b1},
    {0x06u, 0xe29c84}, {0x07u, 0x5dfeda}, {0x08u, 0x981b69}, {0x09u, 0x603d9b}, {0x0au, 0xc00000},
    {0x0bu, 0x26e4de}, {0x0cu, 0x591b21}, {0x0du, 0x388ba4}, {0x0eu, 0x810775}, {0x0fu, 0x000600},
    {0x10u, 0x7ef88b}, {0x11u, 0x7df114}, {0x12u, 0x7ef66d}, {0x13u, 0x810993}, {0x14u, 0x820ee2},
    {0x15u, 0x000600}, {0x16u, 0x7ef449}, {0x17u, 0x235e7c}, {0x18u, 0x394307}, {0x19u, 0x0a94d9},
    {0x1au, 0x1529b2}, {0x1bu, 0xd9ae05}, {0x1cu, 0x7bfe95}, {0x1du, 0x0d8163}, {0x1eu, 0x1b02c6},
    {0x1fu, 0xabb862}, {0x20u, 0x4f2107}, {0x21u, 0xfef239}, {0x22u, 0x010dc6}, {0x23u, 0x85f0aa},
    {0x24u, 0x7cbf7b}, {0x25u, 0xfe5c3a}, {0x26u, 0x01a3c5}, {0x27u, 0x8ba2cf}, {0x28u, 0x791451},
    {0x29u, 0xfe04a9}, {0x2au, 0x01fb56}, {0x2bu, 0x9649f4}, {0x2cu, 0x70a4a0}, {0x2du, 0xf89fc1},
    {0x2eu, 0x07603e}, {0x2fu, 0x9f2d91}, {0x30u, 0x5e31a9}, {0x31u, 0xfe855a}, {0x32u, 0x017aa5},
    {0x33u, 0x81dcb9}, {0x34u, 0x7ef7fd}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_speaker_cabinet_run(dp4_speaker_cabinet_state *state,
                                    const dp4_speaker_cabinet_config *config) {
  dp4_speaker_cabinet_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x90] = config->speaker_output_gain;

  dp4_speaker_cabinet_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_speaker_cabinet_frame(dp4_speaker_cabinet_state *state,
                                      const dp4_speaker_cabinet_config *config,
                                      const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_speaker_cabinet_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_speaker_cabinet_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_speaker_cabinet_state_init(dp4_speaker_cabinet_state *state,
                                    const dp4_speaker_cabinet_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x90] = config->speaker_output_gain;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(speaker_cabinet, dp4_speaker_cabinet_frame)
