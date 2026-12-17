#include "dp4_rumble.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_process.h"
#include "dp4_rumble_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x733333}, {0x02u, 0x799999}, {0x03u, 0x866666}, {0x04u, 0x266666},
    {0x05u, 0x000001}, {0xb0u, 0x7c6df0}, {0xbfu, 0x7fffff},
};

/* One device frame: the words the config owns, the algorithm's own slots and, where the loader
 * installs one, the serial-I/O tail window that follows them. */
static void dp4_rumble_run(dp4_rumble_state *state, const dp4_rumble_config *config) {
  dp4_rumble_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x67] = config->highpass;
  esp->gpr[0x57] = config->lowpass;
  esp->gpr[0xa0] = config->gain;

  dp4_rumble_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_rumble_frame(dp4_rumble_state *state, const dp4_rumble_config *config,
                             const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_rumble_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_rumble_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_rumble_state_init(dp4_rumble_state *state, const dp4_rumble_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x67] = config->highpass;
  state->esp.gpr[0x57] = config->lowpass;
  state->esp.gpr[0xa0] = config->gain;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

DP4_PROCESS_DEFINE(rumble, dp4_rumble_frame)
