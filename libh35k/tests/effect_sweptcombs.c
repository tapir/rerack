#include "h35k.h"
#include "h35k_digiplex_words.h"
#include "h35k_effect.h"
#include "h35k_sweptcombs.h"
#include "h35k_sweptcombs_setup.h"

#define SWEPTCOMBS_SETUP_WORDS (H35K_DIGIPLEX_SETUP_WORDS + 4u)

static const h35k_knob k_knobs[H35K_SWEPTCOMBS_KNOBS] = {
    {"m delay", 0, 100, 0, H35K_EFFECT_HOLD, 0, 0, 0},
    {"m rate", 0, 100, 10, 0, 0, 0, 0},
    {"m depth", 0, 100, 50, 0, 0, 0, 0},
    {"m fdback", -100, 100, 80, 0, 0, 0, 0},
    {"image", -100, 100, 100, 0, 0, 0, 0},
    {"repeat", 0, 1, 1, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"glide sp", 0, 100, 20, 0, 0, 0, 0},
    {"glide en", 0, 1, 0, 0, 0, 0, 0},
    {"stereo", 0, 1, 0, 0, 0, 0, 0},
    {"rate 1", 0, 100, 9, 0, 768, 0, 0},
    {"rate 2", 0, 100, 8, 0, 768, 0, 0},
    {"rate 3", 0, 100, 8, 0, 768, 0, 0},
    {"rate 4", 0, 100, 7, 0, 768, 0, 0},
    {"rate 5", 0, 100, 9, 0, 768, 0, 0},
    {"rate 6", 0, 100, 8, 0, 768, 0, 0},
    {"depth 1", 0, 40, 40, 0, 768, 0, 0},
    {"depth 2", 0, 40, 40, 0, 768, 0, 0},
    {"depth 3", 0, 40, 40, 0, 768, 0, 0},
    {"depth 4", 0, 40, 40, 0, 768, 0, 0},
    {"depth 5", 0, 40, 40, 0, 768, 0, 0},
    {"depth 6", 0, 40, 40, 0, 768, 0, 0},
    {"delay 1", 0, 200, 179, 0, 768, 0, 0},
    {"delay 2", 0, 200, 183, 0, 768, 0, 0},
    {"delay 3", 0, 200, 191, 0, 768, 0, 0},
    {"delay 4", 0, 200, 188, 0, 768, 0, 0},
    {"delay 5", 0, 200, 185, 0, 768, 0, 0},
    {"delay 6", 0, 200, 184, H35K_EFFECT_HOLD, 768, 0, 0},
    {"fdback 1", -100, 100, 100, 0, 768, 0, 0},
    {"fdback 2", -100, 100, 100, 0, 768, 0, 0},
    {"fdback 3", -100, 100, 100, 0, 768, 0, 0},
    {"fdback 4", -100, 100, 100, 0, 768, 0, 0},
    {"fdback 5", -100, 100, 100, 0, 768, 0, 0},
    {"fdback 6", -100, 100, 100, 0, 768, 0, 0},
    {"pan 1", -11, 11, -11, 0, 768, 0, 0},
    {"pan 2", -11, 11, 11, 0, 768, 0, 0},
    {"pan 3", -11, 11, -11, 0, 768, 0, 0},
    {"pan 4", -11, 11, 11, 0, 768, 0, 0},
    {"pan 5", -11, 11, -11, 0, 768, 0, 0},
    {"pan 6", -11, 11, 11, 0, 768, 0, 0},
    {"level 1", 0, 100, 40, 0, 768, 0, 0},
    {"level 2", 0, 100, 40, 0, 768, 0, 0},
    {"level 3", 0, 100, 40, 0, 768, 0, 0},
    {"level 4", 0, 100, 40, 0, 768, 0, 0},
    {"level 5", 0, 100, 40, 0, 768, 0, 0},
    {"level 6", 0, 100, 40, 0, 768, 0, 0},
};

static void sweptcombs_raw(const int32_t *values, h35k_sweptcombs_setup_raw *raw) {
  *raw = (h35k_sweptcombs_setup_raw){
      .m_delay = (int)values[H35K_SWEPTCOMBS_M_DELAY],
      .m_rate = (int)values[H35K_SWEPTCOMBS_M_RATE],
      .m_depth = (int)values[H35K_SWEPTCOMBS_M_DEPTH],
      .m_fdback = (int)values[H35K_SWEPTCOMBS_M_FDBACK],
      .image = (int)values[H35K_SWEPTCOMBS_IMAGE],
      .repeat = (int)values[H35K_SWEPTCOMBS_REPEAT],
      .mix = (int)values[H35K_SWEPTCOMBS_MIX],
      .glide_speed = (int)values[H35K_SWEPTCOMBS_GLIDE_SPEED],
      .glide_enable = (int)values[H35K_SWEPTCOMBS_GLIDE_ENABLE],
      .stereo = (int)values[H35K_SWEPTCOMBS_STEREO],
  };
  for (unsigned i = 0; i < 6u; i++) {
    raw->rate[i] = (int)values[H35K_SWEPTCOMBS_RATE1 + i];
    raw->depth[i] = (int)values[H35K_SWEPTCOMBS_DEPTH1 + i];
    raw->delay[i] = (int)values[H35K_SWEPTCOMBS_DELAY1 + i];
    raw->fdback[i] = (int)values[H35K_SWEPTCOMBS_FDBACK1 + i];
    raw->pan[i] = (int)values[H35K_SWEPTCOMBS_PAN1 + i];
    raw->level[i] = (int)values[H35K_SWEPTCOMBS_LEVEL1 + i];
  }
}

static void sweptcombs_words(const h35k_sweptcombs_config *config, int16_t *words) {
  h35k_digiplex_pack_words(&config->core, config->mix_dry, config->mix_wet, words);
}

static size_t sweptcombs_phase_words(const h35k_sweptcombs_state *state, uint32_t *words) {
  size_t count = 0;
  words[count++] = state->tick_phase;
  words[count++] = state->core.phase;
  words[count++] = (uint16_t)state->core.rng_a;
  words[count++] = (uint16_t)state->core.rng_b;
  for (unsigned i = 0; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    words[count++] = (uint16_t)state->core.line_cur[i];
    words[count++] = (uint16_t)state->core.line_frac[i];
    words[count++] = (uint16_t)state->core.line_target[i];
  }
  return count;
}

/* Every line is between the words it can have glided or retargeted to: its base delay,
 * the base plus its depth, and where it starts. */
static int sweptcombs_sweep_reachable(const h35k_sweptcombs_state *state,
                                      const h35k_sweptcombs_config *config) {
  for (unsigned i = 0; i < H35K_DIGIPLEX_CORE_LINES; i++) {
    int lo = config->core.base_delay[i];
    int hi = config->core.base_delay[i] + config->core.depth[i];
    lo = lo < config->core.init_current[i] ? lo : config->core.init_current[i];
    hi = hi > config->core.init_current[i] ? hi : config->core.init_current[i];
    lo = lo < config->core.target[i] ? lo : config->core.target[i];
    hi = hi > config->core.target[i] ? hi : config->core.target[i];
    if (state->core.line_cur[i] < lo || state->core.line_cur[i] > hi ||
        state->core.line_target[i] < lo || state->core.line_target[i] > hi ||
        state->core.line_frac[i] < 0) {
      return 0;
    }
  }
  return 1;
}

H35K_EFFECT_DEFINE_SWEEP(sweptcombs, sweptcombs, k_knobs, sweptcombs_raw, sweptcombs_words,
                         SWEPTCOMBS_SETUP_WORDS, sweptcombs_phase_words, sweptcombs_sweep_reachable)
