#include "dp4_flanger.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_flanger_pass.h"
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
    {0x00u, 0x00bb01}, {0x01u, 0x014b00}, {0x02u, 0x7b3e00}, {0x03u, 0x7b0700}, {0x05u, 0x000c91},
    {0x06u, 0x000b11}, {0x0bu, 0x000600}, {0x0cu, 0x7ffffe}, {0x0du, 0x79e700}, {0x0fu, 0x7ffffe},
    {0x11u, 0x7ffffe}, {0x13u, 0x400000}, {0x14u, 0xc00000}, {0x15u, 0x000600}, {0x16u, 0x79e100},
    {0x17u, 0xf3cd00}, {0x18u, 0xf3cd00}, {0x19u, 0xf3cd00}, {0x1au, 0xf3cd00}, {0x1bu, 0xf3cb00},
    {0x1cu, 0xf3cb00}, {0x1du, 0xf3cb00}, {0x1eu, 0xf3cb00}, {0x1fu, 0x000100}, {0x20u, 0xf3cb00},
    {0x21u, 0xf3cb00}, {0x22u, 0xf3cb00}, {0x23u, 0xf3cb00}, {0x24u, 0xffff00}, {0x25u, 0xf3c900},
    {0x26u, 0xf3c900}, {0x27u, 0xf3c900}, {0x28u, 0xf3c900}, {0x29u, 0xf3c900}, {0x2au, 0xf3c900},
    {0x2bu, 0xf3c900}, {0x2cu, 0xf3c900}, {0x2du, 0x0ccccc}, {0x2fu, 0x000600}, {0x30u, 0x000600},
    {0x31u, 0x000600}, {0x32u, 0x000600}, {0x33u, 0x79e700}, {0x34u, 0x79e700}, {0x35u, 0x000600},
    {0x36u, 0x000600}, {0x37u, 0x000600}, {0x38u, 0x000600}, {0x39u, 0x79e700}, {0x3au, 0x79e700},
    {0x3bu, 0x000600}, {0x3cu, 0x000600}, {0x3du, 0x79e700}, {0x3eu, 0x79e700}, {0x3fu, 0xffffff},
    {0x40u, 0xffffff}, {0x41u, 0xf3c800}, {0x42u, 0xf3cc00}, {0x43u, 0xf3ca00}, {0xb0u, 0x7c6df0},
    {0xb5u, 0x5a8279}, {0xb6u, 0x000100}, {0xb7u, 0xffff00}, {0xbfu, 0x7fffff},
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
static void dp4_flanger_run(dp4_flanger_state *state, const dp4_flanger_config *config) {
  dp4_flanger_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x04] = config->flanger_lforate;
  esp->gpr[0x08] = config->width;
  esp->gpr[0x07] = config->flanger_center;
  esp->gpr[0x09] = config->flanger_regen;
  esp->gpr[0x0a] = config->flanger_regen_0a;

  dp4_flanger_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_flanger_frame(dp4_flanger_state *state, const dp4_flanger_config *config,
                              const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_flanger_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_flanger_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_flanger_state_init(dp4_flanger_state *state, const dp4_flanger_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x04] = config->flanger_lforate;
  state->esp.gpr[0x08] = config->width;
  state->esp.gpr[0x07] = config->flanger_center;
  state->esp.gpr[0x09] = config->flanger_regen;
  state->esp.gpr[0x0a] = config->flanger_regen_0a;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

void dp4_flanger_align(dp4_flanger_state *state, const dp4_flanger_config *config, double seconds) {
  dp4_flanger_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  dp4_lfo_circle leapfrog0[3] = {
      {rest_word(0x0cu), rest_word(0x0eu), config->flanger_lforate},
      {rest_word(0x0fu), rest_word(0x10u), rest_word(0x05u)},
      {rest_word(0x11u), rest_word(0x12u), rest_word(0x06u)},
  };
  dp4_lfo_leapfrog(leapfrog0, 3u, frames);
  esp->gpr[0x0c] = leapfrog0[0].x;
  esp->gpr[0x0e] = leapfrog0[0].y;
  esp->gpr[0x0f] = leapfrog0[1].x;
  esp->gpr[0x10] = leapfrog0[1].y;
  esp->gpr[0x11] = leapfrog0[2].x;
  esp->gpr[0x12] = leapfrog0[2].y;
}

DP4_PROCESS_DEFINE(flanger, dp4_flanger_frame)
