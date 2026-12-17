#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_sweptreverb.h"
#include "h35k_sweptreverb_setup.h"

#define SWEPTREVERB_SETUP_WORDS 42u

static const h35k_knob k_knobs[H35K_SWEPTREVERB_KNOBS] = {
    {"m delay", 0, 100, 100, H35K_EFFECT_HOLD, 0, 0, 0},
    {"m rate", 0, 100, 10, 0, 0, 0, 0},
    {"m depth", 0, 100, 2, 0, 0, 0, 0},
    {"m fdback", -100, 100, 70, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"repeat", 0, 1, 1, 0, 0, 0, 0},
    {"glide sp", 0, 100, 20, 0, 0, 0, 0},
    {"glide en", 0, 1, 0, 0, 0, 0, 0},
    {"rate 1", 0, 100, 9, 0, 768, 0, 0},
    {"rate 2", 0, 100, 8, 0, 768, 0, 0},
    {"rate 3", 0, 100, 7, 0, 768, 0, 0},
    {"rate 4", 0, 100, 10, 0, 768, 0, 0},
    {"rate 5", 0, 100, 6, 0, 768, 0, 0},
    {"rate 6", 0, 100, 5, 0, 768, 0, 0},
    {"depth 1", 0, 100, 40, 0, 768, 0, 0},
    {"depth 2", 0, 100, 40, 0, 768, 0, 0},
    {"depth 3", 0, 100, 40, 0, 768, 0, 0},
    {"depth 4", 0, 100, 40, 0, 768, 0, 0},
    {"depth 5", 0, 100, 40, 0, 768, 0, 0},
    {"depth 6", 0, 100, 40, 0, 768, 0, 0},
    {"delay 1", 0, 225, 45, 0, 768, 0, 0},
    {"delay 2", 0, 225, 51, 0, 768, 0, 0},
    {"delay 3", 0, 225, 57, 0, 768, 0, 0},
    {"delay 4", 0, 225, 63, 0, 768, 0, 0},
    {"delay 5", 0, 225, 79, 0, 768, 0, 0},
    {"delay 6", 0, 225, 91, H35K_EFFECT_HOLD, 768, 0, 0},
};

static void sweptreverb_raw(const int32_t *values, h35k_sweptreverb_setup_raw *raw) {
  *raw = (h35k_sweptreverb_setup_raw){
      .m_delay = (int)values[H35K_SWEPTREVERB_M_DELAY],
      .m_rate = (int)values[H35K_SWEPTREVERB_M_RATE],
      .m_depth = (int)values[H35K_SWEPTREVERB_M_DEPTH],
      .m_fdback = (int)values[H35K_SWEPTREVERB_M_FDBACK],
      .mix = (int)values[H35K_SWEPTREVERB_MIX],
      .repeat = (int)values[H35K_SWEPTREVERB_REPEAT],
      .glide_speed = (int)values[H35K_SWEPTREVERB_GLIDE_SPEED],
      .glide_enable = (int)values[H35K_SWEPTREVERB_GLIDE_ENABLE],
  };
  for (unsigned i = 0; i < 6u; i++) {
    raw->rate[i] = (int)values[H35K_SWEPTREVERB_RATE1 + i];
    raw->depth[i] = (int)values[H35K_SWEPTREVERB_DEPTH1 + i];
    raw->delay[i] = (int)values[H35K_SWEPTREVERB_DELAY1 + i];
  }
}

static void sweptreverb_words(const h35k_sweptreverb_config *config, int16_t *words) {
  unsigned at = 0u;
  words[at++] = config->feedback_gain;
  words[at++] = config->input_gain;
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = config->rate[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = (int16_t)config->line_offset[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = config->base_delay[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = config->depth[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = config->init_current[i];
  }
  for (unsigned i = 0u; i < H35K_SWEPTREVERB_LINES; i++) {
    words[at++] = config->target[i];
  }
  words[at++] = config->mix_dry[0];
  words[at++] = config->mix_wet[0];
  words[at++] = config->mix_dry[1];
  words[at++] = config->mix_wet[1];
}

static size_t sweptreverb_phase_words(const h35k_sweptreverb_state *state, uint32_t *words) {
  size_t count = 0;
  words[count++] = state->tick_phase;
  words[count++] = state->phase;
  words[count++] = (uint16_t)state->rng_a;
  words[count++] = (uint16_t)state->rng_b;
  words[count++] = (uint16_t)state->rng_prev;
  for (unsigned i = 0; i < H35K_SWEPTREVERB_LINES; i++) {
    words[count++] = (uint16_t)state->line_cur[i];
    words[count++] = (uint16_t)state->line_frac[i];
    words[count++] = (uint16_t)state->line_target[i];
  }
  return count;
}

/* Every line is between the words it can have glided or retargeted to: its base delay,
 * the base plus its depth, and where it starts. */
static int sweptreverb_sweep_reachable(const h35k_sweptreverb_state *state,
                                       const h35k_sweptreverb_config *config) {
  for (unsigned i = 0; i < H35K_SWEPTREVERB_LINES; i++) {
    int lo = config->base_delay[i];
    int hi = config->base_delay[i] + config->depth[i];
    lo = lo < config->init_current[i] ? lo : config->init_current[i];
    hi = hi > config->init_current[i] ? hi : config->init_current[i];
    lo = lo < config->target[i] ? lo : config->target[i];
    hi = hi > config->target[i] ? hi : config->target[i];
    if (state->line_cur[i] < lo || state->line_cur[i] > hi || state->line_target[i] < lo ||
        state->line_target[i] > hi || state->line_frac[i] < 0) {
      return 0;
    }
  }
  return 1;
}

H35K_EFFECT_DEFINE_SWEEP(sweptreverb, sweptreverb, k_knobs, sweptreverb_raw, sweptreverb_words,
                         SWEPTREVERB_SETUP_WORDS, sweptreverb_phase_words,
                         sweptreverb_sweep_reachable)
