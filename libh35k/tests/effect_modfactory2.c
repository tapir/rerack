#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_modfactory2.h"
#include "h35k_modfactory2_setup.h"

/* 28 patch words, 45 DSP parameter words and the two Mix code pairs. */
#define MODFACTORY2_SETUP_WORDS 77u

/* A delay at its maximum, 550 ms, reads 24,255 frames back. */
#define MODFACTORY2_DELAY_HOLD 40000u

/* Patch knobs act at once, so their ordinary segments are shorter; every
 * segment is short enough to keep the fixture near 6 MB. */
#define MODFACTORY2_SHORT 512u
#define MODFACTORY2_SEGMENT 768u

static const h35k_knob k_knobs[H35K_MODFACTORY2_KNOBS] = {
    {"l out", 0, 21, 3, 0, MODFACTORY2_SHORT, 0, 0},
    {"r out", 0, 21, 4, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix1a in", 0, 21, 11, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix1b in", 0, 21, 7, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix2a in", 0, 21, 12, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix2b in", 0, 21, 8, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix3a in", 0, 21, 0, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix3b in", 0, 21, 0, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix4a in", 0, 21, 0, 0, MODFACTORY2_SHORT, 0, 0},
    {"mix4b in", 0, 21, 0, 0, MODFACTORY2_SHORT, 0, 0},
    {"am1 in", 0, 21, 9, 0, MODFACTORY2_SHORT, 0, 0},
    {"am1 mod", 0, 21, 13, 0, MODFACTORY2_SHORT, 0, 0},
    {"am2 in", 0, 21, 10, 0, MODFACTORY2_SHORT, 0, 0},
    {"am2 mod", 0, 21, 13, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly1 in", 0, 21, 1, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly1 mod", 0, 21, 15, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly1 cut", 0, 21, 14, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly2 in", 0, 21, 2, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly2 mod", 0, 21, 15, 0, MODFACTORY2_SHORT, 0, 0},
    {"dly2 cut", 0, 21, 14, 0, MODFACTORY2_SHORT, 0, 0},
    {"dtn1 in", 0, 21, 1, 0, MODFACTORY2_SHORT, 0, 0},
    {"dtn1 mod", 0, 21, 15, 0, MODFACTORY2_SHORT, 0, 0},
    {"dtn2 in", 0, 21, 2, 0, MODFACTORY2_SHORT, 0, 0},
    {"dtn2 mod", 0, 21, 15, 0, MODFACTORY2_SHORT, 0, 0},
    {"env in", 0, 21, 1, 0, MODFACTORY2_SHORT, 0, 0},
    {"lfo in", 0, 21, 1, 0, MODFACTORY2_SHORT, 0, 0},
    {"msc1 in", 0, 21, 18, 0, MODFACTORY2_SHORT, 0, 0},
    {"msc2 in", 0, 21, 18, 0, MODFACTORY2_SHORT, 0, 0},
    {"mod knob", 0, 1000, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix", 0, 100, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"bpm", 30, 200, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"detune 1", -100, 100, -10, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"detune 2", -100, 100, 10, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dtn1 dly", 0, 175, 25, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dtn2 dly", 0, 175, 25, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dtn1 bpm", 0, 96, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dtn2 bpm", 0, 96, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"modamt 1", -1200, 1200, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"modamt 2", -1200, 1200, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"fade 1", 1, 1000, 1000, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"fade 2", 1, 1000, 1000, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"splice 1", 1, 700, 25, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"splice 2", 1, 700, 25, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"delay 1", 0, 32000, 0, MODFACTORY2_DELAY_HOLD, MODFACTORY2_SEGMENT, 0, 2},
    {"delay 2", 0, 32000, 0, MODFACTORY2_DELAY_HOLD, MODFACTORY2_SEGMENT, 0, 2},
    {"dly1 bpm", 0, 96, 8, MODFACTORY2_DELAY_HOLD, MODFACTORY2_SEGMENT, 0, 0},
    {"dly2 bpm", 0, 96, 24, MODFACTORY2_DELAY_HOLD, MODFACTORY2_SEGMENT, 0, 0},
    {"fdback 1", -100, 100, 75, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"fdback 2", -100, 100, 60, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"hicut 1", 0, 20000, 8000, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"hicut 2", 0, 20000, 8000, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"loop 1", 0, 1, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"loop 2", 0, 1, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dlymod 1", -5000, 5000, 20, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"dlymod 2", -5000, 5000, -20, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"cutmod 1", 0, 20000, 0, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"cutmod 2", 0, 20000, 0, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"lfo freq", 0, 30000, 6, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"lfo bpm", 0, 96, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"lfo wave", 0, 12, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"lfo thr", -40, 0, -30, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"lfo mod", 0, 30000, 0, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"attack", 0, 10000, 10, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"decay", 0, 10000, 1000, 0, MODFACTORY2_SEGMENT, 0, 2},
    {"env thr", -40, 0, -20, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"ratio", 10, 1000, 20, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"am1 amt", -200, 200, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"am2 amt", -200, 200, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"am1 off", -200, 200, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"am2 off", -200, 200, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 1a", -100, 100, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 1b", -100, 100, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 2a", -100, 100, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 2b", -100, 100, 100, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 3a", -100, 100, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 3b", -100, 100, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 4a", -100, 100, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"mix 4b", -100, 100, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"modscl 1", -1000, 1000, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
    {"modscl 2", -1000, 1000, 0, 0, MODFACTORY2_SEGMENT, 0, 0},
};

static void modfactory2_raw(const int32_t *values, h35k_modfactory2_setup_raw *raw) {
  *raw = (h35k_modfactory2_setup_raw){
      .left_out = (int)values[H35K_MODFACTORY2_LEFT_OUT],
      .right_out = (int)values[H35K_MODFACTORY2_RIGHT_OUT],
      .mix_1a_in = (int)values[H35K_MODFACTORY2_MIX_1A_IN],
      .mix_1b_in = (int)values[H35K_MODFACTORY2_MIX_1B_IN],
      .mix_2a_in = (int)values[H35K_MODFACTORY2_MIX_2A_IN],
      .mix_2b_in = (int)values[H35K_MODFACTORY2_MIX_2B_IN],
      .mix_3a_in = (int)values[H35K_MODFACTORY2_MIX_3A_IN],
      .mix_3b_in = (int)values[H35K_MODFACTORY2_MIX_3B_IN],
      .mix_4a_in = (int)values[H35K_MODFACTORY2_MIX_4A_IN],
      .mix_4b_in = (int)values[H35K_MODFACTORY2_MIX_4B_IN],
      .am_1_in = (int)values[H35K_MODFACTORY2_AM_1_IN],
      .am_1_mod = (int)values[H35K_MODFACTORY2_AM_1_MOD],
      .am_2_in = (int)values[H35K_MODFACTORY2_AM_2_IN],
      .am_2_mod = (int)values[H35K_MODFACTORY2_AM_2_MOD],
      .delay_1_in = (int)values[H35K_MODFACTORY2_DELAY_1_IN],
      .delay_1_mod_in = (int)values[H35K_MODFACTORY2_DELAY_1_MOD_IN],
      .delay_1_cut_in = (int)values[H35K_MODFACTORY2_DELAY_1_CUT_IN],
      .delay_2_in = (int)values[H35K_MODFACTORY2_DELAY_2_IN],
      .delay_2_mod_in = (int)values[H35K_MODFACTORY2_DELAY_2_MOD_IN],
      .delay_2_cut_in = (int)values[H35K_MODFACTORY2_DELAY_2_CUT_IN],
      .detune_1_in = (int)values[H35K_MODFACTORY2_DETUNE_1_IN],
      .detune_1_mod_in = (int)values[H35K_MODFACTORY2_DETUNE_1_MOD_IN],
      .detune_2_in = (int)values[H35K_MODFACTORY2_DETUNE_2_IN],
      .detune_2_mod_in = (int)values[H35K_MODFACTORY2_DETUNE_2_MOD_IN],
      .env_in = (int)values[H35K_MODFACTORY2_ENV_IN],
      .lfo_in = (int)values[H35K_MODFACTORY2_LFO_IN],
      .mod_scale_1_in = (int)values[H35K_MODFACTORY2_MOD_SCALE_1_IN],
      .mod_scale_2_in = (int)values[H35K_MODFACTORY2_MOD_SCALE_2_IN],
      .mod_knob = (int)values[H35K_MODFACTORY2_MOD_KNOB],
      .mix = (int)values[H35K_MODFACTORY2_MIX],
      .bpm = (int)values[H35K_MODFACTORY2_BPM],
      .detune_1 = (int)values[H35K_MODFACTORY2_DETUNE_1],
      .detune_2 = (int)values[H35K_MODFACTORY2_DETUNE_2],
      .detune_1_delay = (int)values[H35K_MODFACTORY2_DETUNE_1_DELAY],
      .detune_2_delay = (int)values[H35K_MODFACTORY2_DETUNE_2_DELAY],
      .detune_1_bpm = (int)values[H35K_MODFACTORY2_DETUNE_1_BPM],
      .detune_2_bpm = (int)values[H35K_MODFACTORY2_DETUNE_2_BPM],
      .mod_amount_1 = (int)values[H35K_MODFACTORY2_MOD_AMOUNT_1],
      .mod_amount_2 = (int)values[H35K_MODFACTORY2_MOD_AMOUNT_2],
      .fade_length_1 = (int)values[H35K_MODFACTORY2_FADE_LENGTH_1],
      .fade_length_2 = (int)values[H35K_MODFACTORY2_FADE_LENGTH_2],
      .splice_1 = (int)values[H35K_MODFACTORY2_SPLICE_1],
      .splice_2 = (int)values[H35K_MODFACTORY2_SPLICE_2],
      .delay_1 = (int)values[H35K_MODFACTORY2_DELAY_1],
      .delay_2 = (int)values[H35K_MODFACTORY2_DELAY_2],
      .delay_1_bpm = (int)values[H35K_MODFACTORY2_DELAY_1_BPM],
      .delay_2_bpm = (int)values[H35K_MODFACTORY2_DELAY_2_BPM],
      .feedback_1 = (int)values[H35K_MODFACTORY2_FEEDBACK_1],
      .feedback_2 = (int)values[H35K_MODFACTORY2_FEEDBACK_2],
      .highcut_1 = (int)values[H35K_MODFACTORY2_HIGHCUT_1],
      .highcut_2 = (int)values[H35K_MODFACTORY2_HIGHCUT_2],
      .loop_1 = (int)values[H35K_MODFACTORY2_LOOP_1],
      .loop_2 = (int)values[H35K_MODFACTORY2_LOOP_2],
      .delay_mod_1 = (int)values[H35K_MODFACTORY2_DELAY_MOD_1],
      .delay_mod_2 = (int)values[H35K_MODFACTORY2_DELAY_MOD_2],
      .cut_mod_1 = (int)values[H35K_MODFACTORY2_CUT_MOD_1],
      .cut_mod_2 = (int)values[H35K_MODFACTORY2_CUT_MOD_2],
      .lfo_freq = (int)values[H35K_MODFACTORY2_LFO_FREQ],
      .lfo_bpm = (int)values[H35K_MODFACTORY2_LFO_BPM],
      .lfo_wave = (int)values[H35K_MODFACTORY2_LFO_WAVE],
      .lfo_threshold = (int)values[H35K_MODFACTORY2_LFO_THRESHOLD],
      .lfo_mod = (int)values[H35K_MODFACTORY2_LFO_MOD],
      .env_attack = (int)values[H35K_MODFACTORY2_ENV_ATTACK],
      .env_decay = (int)values[H35K_MODFACTORY2_ENV_DECAY],
      .env_threshold = (int)values[H35K_MODFACTORY2_ENV_THRESHOLD],
      .env_ratio = (int)values[H35K_MODFACTORY2_ENV_RATIO],
      .am_1_amount = (int)values[H35K_MODFACTORY2_AM_1_AMOUNT],
      .am_2_amount = (int)values[H35K_MODFACTORY2_AM_2_AMOUNT],
      .am_1_offset = (int)values[H35K_MODFACTORY2_AM_1_OFFSET],
      .am_2_offset = (int)values[H35K_MODFACTORY2_AM_2_OFFSET],
      .mix_1a = (int)values[H35K_MODFACTORY2_MIX_1A],
      .mix_1b = (int)values[H35K_MODFACTORY2_MIX_1B],
      .mix_2a = (int)values[H35K_MODFACTORY2_MIX_2A],
      .mix_2b = (int)values[H35K_MODFACTORY2_MIX_2B],
      .mix_3a = (int)values[H35K_MODFACTORY2_MIX_3A],
      .mix_3b = (int)values[H35K_MODFACTORY2_MIX_3B],
      .mix_4a = (int)values[H35K_MODFACTORY2_MIX_4A],
      .mix_4b = (int)values[H35K_MODFACTORY2_MIX_4B],
      .mod_scale_1 = (int)values[H35K_MODFACTORY2_MOD_SCALE_1],
      .mod_scale_2 = (int)values[H35K_MODFACTORY2_MOD_SCALE_2],
  };
}

/* The words in DSP data order, $2C..$8B; the knob's glide target is left out
 * because the page drops the first turn after a power-up. */
static void modfactory2_words(const h35k_modfactory2_config *config, int16_t *words) {
  unsigned n = 0;
  for (unsigned d = 0; d < H35K_MODFACTORY2_DESTS; d++) {
    words[n++] = (int16_t)(config->core.dest[d] + 1u);
  }
  words[n++] = config->cutoff_mod[0];
  words[n++] = config->cutoff_mod[1];
  for (unsigned i = 0; i < 8u; i++) {
    words[n++] = config->core.mix_amount[i];
  }
  words[n++] = config->core.am_amount[0];
  words[n++] = config->core.am_amount[1];
  words[n++] = config->core.am_offset[0];
  words[n++] = config->core.am_offset[1];
  for (unsigned k = 0; k < 2u; k++) {
    words[n++] = config->delay[k];
    words[n++] = config->delay_depth[k];
    words[n++] = config->feedback[k];
    words[n++] = config->cutoff[k];
  }
  for (unsigned k = 0; k < 2u; k++) {
    words[n++] = config->detune_rate[k];
    words[n++] = config->detune_low[k];
    words[n++] = config->detune_high[k];
    words[n++] = config->detune_fade[k];
    words[n++] = config->detune_splice[k];
    words[n++] = config->detune_mod[k];
  }
  words[n++] = config->attack;
  words[n++] = config->release;
  words[n++] = config->env_threshold;
  words[n++] = config->env_ratio;
  words[n++] = config->lfo_rate;
  words[n++] = config->lfo_wave;
  words[n++] = config->lfo_mod;
  words[n++] = config->lfo_mode;
  words[n++] = config->lfo_rearm;
  words[n++] = config->core.mod_scale[0];
  words[n++] = config->core.mod_scale[1];
  words[n++] = config->mix_dry[0];
  words[n++] = config->mix_wet[0];
  words[n++] = config->mix_dry[1];
  words[n] = config->mix_wet[1];
}

/* The noise source is source 17 of the bus. */
static size_t modfactory2_phase_words(const h35k_modfactory2_state *state, uint32_t *words) {
  size_t count = 0;
  words[count++] = state->slot;
  words[count++] = (uint16_t)state->phase;
  words[count++] = state->phase_lo;
  words[count++] = (uint16_t)state->ramp;
  words[count++] = (uint16_t)state->core.bus[17];
  words[count++] = state->core.noise_carry;
  for (unsigned k = 0; k < 2u; k++) {
    words[count++] = (uint16_t)state->pos[k];
    words[count++] = state->frac[k];
    words[count++] = (uint16_t)state->xfade[k];
    words[count++] = (uint16_t)state->offset[k];
  }
  return count;
}

H35K_EFFECT_DEFINE_ALIGN(modfactory2, modfactory2, k_knobs, modfactory2_raw, modfactory2_words,
                         MODFACTORY2_SETUP_WORDS, modfactory2_phase_words)
