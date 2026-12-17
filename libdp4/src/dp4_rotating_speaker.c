#include "dp4_rotating_speaker.h"

#include <string.h>

#include "dp4_esp_math.h"
#include "dp4_lfo.h"
#include "dp4_process.h"
#include "dp4_rotating_speaker_pass.h"
#include "dp4_tail_slots.h"

/* The rest state the OS leaves on the unit, from reverse_engineering/harness/rest_dump.cpp: the
 * words the loader left outside the config's own GPRs. No pass has run, so the pipeline, the
 * accumulator and its overflow flag are at their reset values. */

static const struct {
  uint8_t gpr;
  int32_t word;
} k_rest_gpr[] = {
    {0x01u, 0x002500}, {0x02u, 0x573333}, {0x03u, 0x28cccd}, {0x04u, 0x7ffffe}, {0x06u, 0x000001},
    {0x07u, 0x00014f}, {0x08u, 0x1e0000}, {0x09u, 0x040000}, {0x0au, 0x400000}, {0x0bu, 0x399998},
    {0x0cu, 0x666666}, {0x0du, 0x00ad00}, {0x0eu, 0x00ad00}, {0x0fu, 0x00ab00}, {0x10u, 0x00ab00},
    {0x11u, 0x199998}, {0x12u, 0x20fd4c}, {0x13u, 0xbe0606}, {0x14u, 0x000600}, {0x15u, 0x000600},
    {0x16u, 0x000600}, {0x17u, 0x000600}, {0x18u, 0x20fd4c}, {0x19u, 0x00aa00}, {0x1au, 0x75f96e},
    {0x1bu, 0x91dc81}, {0x1cu, 0x20fd4c}, {0x1du, 0x3da34d}, {0x1eu, 0x20fd4c}, {0x1fu, 0x4b8ec5},
    {0x20u, 0xc0dec1}, {0x21u, 0x008000}, {0x22u, 0x000700}, {0x23u, 0x000100}, {0x24u, 0x00ae00},
    {0x25u, 0xc00000}, {0x26u, 0xd91b21}, {0x27u, 0x591b21}, {0x28u, 0x388ba4}, {0x29u, 0x00ae00},
    {0x2au, 0x5a8273}, {0x2bu, 0xffff00}, {0x2cu, 0x004d00}, {0x2du, 0x005600}, {0x2eu, 0xffffff},
    {0x2fu, 0xffffff}, {0x30u, 0xffffff}, {0x31u, 0x00ac00}, {0x4eu, 0x000600}, {0xb0u, 0x7c6df0},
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
static void dp4_rotating_speaker_run(dp4_rotating_speaker_state *state,
                                     const dp4_rotating_speaker_config *config) {
  dp4_rotating_speaker_pass_state *esp = &state->esp;

  /* The program never writes these GPRs, so the config owns them. */
  esp->gpr[0x7c] = config->wet;
  esp->gpr[0x7d] = config->dry;
  esp->gpr[0x6c] = config->rotating_speaker_speed;
  esp->gpr[0x60] = config->motor_word_60;
  esp->gpr[0x62] = config->motor_word_62;
  esp->gpr[0x61] = config->motor_word_61;
  esp->gpr[0x6a] = config->motor_word_6a;
  esp->gpr[0x69] = config->motor_word_69;
  esp->gpr[0xb1] = config->rotating_speaker_inertia;
  esp->gpr[0x90] = config->distortion_level_in;
  esp->gpr[0x91] = config->d_b_out;
  esp->gpr[0xa0] = config->rotating_speaker_distort_tone;
  esp->gpr[0x6f] = config->rotating_speaker_stereo_spread;

  dp4_rotating_speaker_pass(esp, state->delay);
  dp4_tail_slots_0(esp, state->delay);
}

static void dp4_rotating_speaker_frame(dp4_rotating_speaker_state *state,
                                       const dp4_rotating_speaker_config *config,
                                       const int32_t in[DP4_CHANNELS], int32_t out[DP4_CHANNELS]) {
  dp4_rotating_speaker_pass_state *esp = &state->esp;

  esp->ser0l = dp4_esp_sext16((uint32_t)in[0]);
  esp->ser0r = dp4_esp_sext16((uint32_t)in[1]);
  dp4_rotating_speaker_run(state, config);
  out[0] = esp->ser3l;
  out[1] = esp->ser3r;
}

void dp4_rotating_speaker_state_init(dp4_rotating_speaker_state *state,
                                     const dp4_rotating_speaker_config *config) {
  memset(state, 0, sizeof *state);
  for (unsigned index = 0; index < sizeof k_rest_gpr / sizeof k_rest_gpr[0]; index++) {
    state->esp.gpr[k_rest_gpr[index].gpr] = k_rest_gpr[index].word;
  }
  state->esp.gpr[0x7c] = config->wet;
  state->esp.gpr[0x7d] = config->dry;
  state->esp.gpr[0x6c] = config->rotating_speaker_speed;
  state->esp.gpr[0x60] = config->motor_word_60;
  state->esp.gpr[0x62] = config->motor_word_62;
  state->esp.gpr[0x61] = config->motor_word_61;
  state->esp.gpr[0x6a] = config->motor_word_6a;
  state->esp.gpr[0x69] = config->motor_word_69;
  state->esp.gpr[0xb1] = config->rotating_speaker_inertia;
  state->esp.gpr[0x90] = config->distortion_level_in;
  state->esp.gpr[0x91] = config->d_b_out;
  state->esp.gpr[0xa0] = config->rotating_speaker_distort_tone;
  state->esp.gpr[0x6f] = config->rotating_speaker_stereo_spread;

  state->esp.dlength = 0xffffffu;
  state->esp.abase = 0x3f000fu;
  state->esp.bbase = 0x3cfe0fu;
  state->esp.dbase = 0xffff00u;
  state->esp.sigreg = 0xffffffu;
  state->esp.memsiz = 0x0000ffu;
}

void dp4_rotating_speaker_align(dp4_rotating_speaker_state *state,
                                const dp4_rotating_speaker_config *config, double seconds) {
  dp4_rotating_speaker_pass_state *esp = &state->esp;
  const uint64_t frames = dp4_lfo_frames(seconds);

  dp4_lfo_rotor rotor = {
      .circle = {rest_word(0x04u), rest_word(0x05u), rest_word(0x42u)},
      .speed = rest_word(0x09u),
      .target_in = dp4_lfo_diff(config->rotating_speaker_inertia),
      .target = dp4_lfo_asl8(config->rotating_speaker_speed),
      .inertia = config->rotating_speaker_inertia,
      .scale = rest_word(0x21u),
  };
  dp4_lfo_rotor_align(&rotor, frames);
  esp->gpr[0x04] = rotor.circle.x;
  esp->gpr[0x05] = rotor.circle.y;
  esp->gpr[0x09] = rotor.speed;
  esp->gpr[0x42] = rotor.circle.k;
  esp->gpr[0x07] = frames > 0u ? rotor.target_in : rest_word(0x07u);
}

DP4_PROCESS_DEFINE(rotating_speaker, dp4_rotating_speaker_frame)
