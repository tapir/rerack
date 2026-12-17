#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_modfactory1.h"
#include "h35k_modfactory1_setup.h"

/* 28 patch words, 48 DSP parameter words and the two Mix code pairs. */
#define MODFACTORY1_SETUP_WORDS 80u

/* A delay at its maximum reads 30,800 frames back; a BPM delay's index adds up
 * to 8,000 ms before the 700 ms hold. */
#define MODFACTORY1_DELAY_HOLD 40000u

/* Patch knobs act at once, so their ordinary segments are shorter; every
 * segment is short enough to keep the fixture near 6 MB. */
#define MODFACTORY1_SHORT 512u
#define MODFACTORY1_SEGMENT 768u

static const h35k_knob k_knobs[H35K_MODFACTORY1_KNOBS] = {
    {"l out", 0, 25, 11, 0, MODFACTORY1_SHORT, 0, 0},
    {"r out", 0, 25, 12, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix1a in", 0, 25, 1, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix1b in", 0, 25, 11, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix2a in", 0, 25, 2, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix2b in", 0, 25, 12, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix3a in", 0, 25, 7, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix3b in", 0, 25, 8, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix4a in", 0, 25, 7, 0, MODFACTORY1_SHORT, 0, 0},
    {"mix4b in", 0, 25, 8, 0, MODFACTORY1_SHORT, 0, 0},
    {"am1 in", 0, 25, 9, 0, MODFACTORY1_SHORT, 0, 0},
    {"am1 mod", 0, 25, 13, 0, MODFACTORY1_SHORT, 0, 0},
    {"am2 in", 0, 25, 10, 0, MODFACTORY1_SHORT, 0, 0},
    {"am2 mod", 0, 25, 14, 0, MODFACTORY1_SHORT, 0, 0},
    {"dly1 in", 0, 25, 1, 0, MODFACTORY1_SHORT, 0, 0},
    {"dly1 mod", 0, 25, 17, 0, MODFACTORY1_SHORT, 0, 0},
    {"dly2 in", 0, 25, 2, 0, MODFACTORY1_SHORT, 0, 0},
    {"dly2 mod", 0, 25, 18, 0, MODFACTORY1_SHORT, 0, 0},
    {"flt1 in", 0, 25, 7, 0, MODFACTORY1_SHORT, 0, 0},
    {"flt1 mod", 0, 25, 15, 0, MODFACTORY1_SHORT, 0, 0},
    {"flt2 in", 0, 25, 8, 0, MODFACTORY1_SHORT, 0, 0},
    {"flt2 mod", 0, 25, 16, 0, MODFACTORY1_SHORT, 0, 0},
    {"env1 in", 0, 25, 1, 0, MODFACTORY1_SHORT, 0, 0},
    {"env2 in", 0, 25, 2, 0, MODFACTORY1_SHORT, 0, 0},
    {"lfo1 in", 0, 25, 1, 0, MODFACTORY1_SHORT, 0, 0},
    {"lfo2 in", 0, 25, 2, 0, MODFACTORY1_SHORT, 0, 0},
    {"mscl1 in", 0, 25, 22, 0, MODFACTORY1_SHORT, 0, 0},
    {"mscl2 in", 0, 25, 22, 0, MODFACTORY1_SHORT, 0, 0},
    {"knob 1", 0, 1000, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"knob 2", 0, 1000, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix", 0, 100, 100, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"bpm", 30, 200, 100, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"cutoff 1", 0, 7000, 2000, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"cutoff 2", 0, 7000, 2000, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"q1", 1, 1000, 1, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"q2", 1, 1000, 1, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"type 1", 0, 2, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"type 2", 0, 2, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"modamt 1", -7000, 7000, 2000, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"modamt 2", -7000, 7000, 2000, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"delay 1", 0, 32000, 0, MODFACTORY1_DELAY_HOLD, MODFACTORY1_SEGMENT, 0, 2},
    {"delay 2", 0, 32000, 0, MODFACTORY1_DELAY_HOLD, MODFACTORY1_SEGMENT, 0, 2},
    {"dly1 bpm", 0, 96, 12, MODFACTORY1_DELAY_HOLD, MODFACTORY1_SEGMENT, 0, 0},
    {"dly2 bpm", 0, 96, 24, MODFACTORY1_DELAY_HOLD, MODFACTORY1_SEGMENT, 0, 0},
    {"delay1fb", -100, 100, 60, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"delay2fb", -100, 100, 60, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"loop 1", 0, 1, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"loop 2", 0, 1, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"delay1 m", -5000, 5000, 20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"delay2 m", -5000, 5000, -20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"lfo1 frq", 0, 30000, 6, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"lfo2 frq", 0, 30000, 8, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"lfo1 bpm", 0, 96, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"lfo2 bpm", 0, 96, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"lfo1wave", 0, 12, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"lfo2wave", 0, 12, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"thresh 1", -40, 0, -30, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"thresh 2", -40, 0, -30, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"lfo1 mod", 0, 30000, 0, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"lfo2 mod", 0, 30000, 0, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"env1 att", 0, 10000, 10, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"env2 att", 0, 10000, 10, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"env1 dec", 0, 10000, 1000, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"env2 dec", 0, 10000, 1000, 0, MODFACTORY1_SEGMENT, 0, 2},
    {"envthr 1", -40, 0, -20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"envthr 2", -40, 0, -20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"ratio 1", 10, 1000, 20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"ratio 2", 10, 1000, 20, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"am1 amt", -200, 200, 100, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"am2 amt", -200, 200, 100, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"am1 ofs", -200, 200, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"am2 ofs", -200, 200, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix1 a", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix1 b", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix2 a", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix2 b", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix3 a", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix3 b", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix4 a", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mix4 b", -100, 100, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mscale 1", -1000, 1000, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
    {"mscale 2", -1000, 1000, 0, 0, MODFACTORY1_SEGMENT, 0, 0},
};

static void modfactory1_raw(const int32_t *values, h35k_modfactory1_setup_raw *raw) {
  *raw = (h35k_modfactory1_setup_raw){
      .left_out = (int)values[H35K_MODFACTORY1_LEFT_OUT],
      .right_out = (int)values[H35K_MODFACTORY1_RIGHT_OUT],
      .mix_1a_in = (int)values[H35K_MODFACTORY1_MIX_1A_IN],
      .mix_1b_in = (int)values[H35K_MODFACTORY1_MIX_1B_IN],
      .mix_2a_in = (int)values[H35K_MODFACTORY1_MIX_2A_IN],
      .mix_2b_in = (int)values[H35K_MODFACTORY1_MIX_2B_IN],
      .mix_3a_in = (int)values[H35K_MODFACTORY1_MIX_3A_IN],
      .mix_3b_in = (int)values[H35K_MODFACTORY1_MIX_3B_IN],
      .mix_4a_in = (int)values[H35K_MODFACTORY1_MIX_4A_IN],
      .mix_4b_in = (int)values[H35K_MODFACTORY1_MIX_4B_IN],
      .am_1_in = (int)values[H35K_MODFACTORY1_AM_1_IN],
      .am_1_mod = (int)values[H35K_MODFACTORY1_AM_1_MOD],
      .am_2_in = (int)values[H35K_MODFACTORY1_AM_2_IN],
      .am_2_mod = (int)values[H35K_MODFACTORY1_AM_2_MOD],
      .delay_1_in = (int)values[H35K_MODFACTORY1_DELAY_1_IN],
      .delay_1_mod_in = (int)values[H35K_MODFACTORY1_DELAY_1_MOD_IN],
      .delay_2_in = (int)values[H35K_MODFACTORY1_DELAY_2_IN],
      .delay_2_mod_in = (int)values[H35K_MODFACTORY1_DELAY_2_MOD_IN],
      .filter_1_in = (int)values[H35K_MODFACTORY1_FILTER_1_IN],
      .filter_1_mod_in = (int)values[H35K_MODFACTORY1_FILTER_1_MOD_IN],
      .filter_2_in = (int)values[H35K_MODFACTORY1_FILTER_2_IN],
      .filter_2_mod_in = (int)values[H35K_MODFACTORY1_FILTER_2_MOD_IN],
      .env_1_in = (int)values[H35K_MODFACTORY1_ENV_1_IN],
      .env_2_in = (int)values[H35K_MODFACTORY1_ENV_2_IN],
      .lfo_1_in = (int)values[H35K_MODFACTORY1_LFO_1_IN],
      .lfo_2_in = (int)values[H35K_MODFACTORY1_LFO_2_IN],
      .mod_scale_1_in = (int)values[H35K_MODFACTORY1_MOD_SCALE_1_IN],
      .mod_scale_2_in = (int)values[H35K_MODFACTORY1_MOD_SCALE_2_IN],
      .knob_1 = (int)values[H35K_MODFACTORY1_KNOB_1],
      .knob_2 = (int)values[H35K_MODFACTORY1_KNOB_2],
      .mix = (int)values[H35K_MODFACTORY1_MIX],
      .bpm = (int)values[H35K_MODFACTORY1_BPM],
      .cutoff_1 = (int)values[H35K_MODFACTORY1_CUTOFF_1],
      .cutoff_2 = (int)values[H35K_MODFACTORY1_CUTOFF_2],
      .q_1 = (int)values[H35K_MODFACTORY1_Q_1],
      .q_2 = (int)values[H35K_MODFACTORY1_Q_2],
      .type_1 = (int)values[H35K_MODFACTORY1_TYPE_1],
      .type_2 = (int)values[H35K_MODFACTORY1_TYPE_2],
      .mod_amount_1 = (int)values[H35K_MODFACTORY1_MOD_AMOUNT_1],
      .mod_amount_2 = (int)values[H35K_MODFACTORY1_MOD_AMOUNT_2],
      .delay_1 = (int)values[H35K_MODFACTORY1_DELAY_1],
      .delay_2 = (int)values[H35K_MODFACTORY1_DELAY_2],
      .delay_1_bpm = (int)values[H35K_MODFACTORY1_DELAY_1_BPM],
      .delay_2_bpm = (int)values[H35K_MODFACTORY1_DELAY_2_BPM],
      .delay_1_feedback = (int)values[H35K_MODFACTORY1_DELAY_1_FEEDBACK],
      .delay_2_feedback = (int)values[H35K_MODFACTORY1_DELAY_2_FEEDBACK],
      .loop_1 = (int)values[H35K_MODFACTORY1_LOOP_1],
      .loop_2 = (int)values[H35K_MODFACTORY1_LOOP_2],
      .delay_1_mod = (int)values[H35K_MODFACTORY1_DELAY_1_MOD],
      .delay_2_mod = (int)values[H35K_MODFACTORY1_DELAY_2_MOD],
      .lfo_1_freq = (int)values[H35K_MODFACTORY1_LFO_1_FREQ],
      .lfo_2_freq = (int)values[H35K_MODFACTORY1_LFO_2_FREQ],
      .lfo_1_bpm = (int)values[H35K_MODFACTORY1_LFO_1_BPM],
      .lfo_2_bpm = (int)values[H35K_MODFACTORY1_LFO_2_BPM],
      .lfo_1_wave = (int)values[H35K_MODFACTORY1_LFO_1_WAVE],
      .lfo_2_wave = (int)values[H35K_MODFACTORY1_LFO_2_WAVE],
      .lfo_1_threshold = (int)values[H35K_MODFACTORY1_LFO_1_THRESHOLD],
      .lfo_2_threshold = (int)values[H35K_MODFACTORY1_LFO_2_THRESHOLD],
      .lfo_1_mod = (int)values[H35K_MODFACTORY1_LFO_1_MOD],
      .lfo_2_mod = (int)values[H35K_MODFACTORY1_LFO_2_MOD],
      .env_1_attack = (int)values[H35K_MODFACTORY1_ENV_1_ATTACK],
      .env_2_attack = (int)values[H35K_MODFACTORY1_ENV_2_ATTACK],
      .env_1_decay = (int)values[H35K_MODFACTORY1_ENV_1_DECAY],
      .env_2_decay = (int)values[H35K_MODFACTORY1_ENV_2_DECAY],
      .env_1_threshold = (int)values[H35K_MODFACTORY1_ENV_1_THRESHOLD],
      .env_2_threshold = (int)values[H35K_MODFACTORY1_ENV_2_THRESHOLD],
      .env_1_ratio = (int)values[H35K_MODFACTORY1_ENV_1_RATIO],
      .env_2_ratio = (int)values[H35K_MODFACTORY1_ENV_2_RATIO],
      .am_1_amount = (int)values[H35K_MODFACTORY1_AM_1_AMOUNT],
      .am_2_amount = (int)values[H35K_MODFACTORY1_AM_2_AMOUNT],
      .am_1_offset = (int)values[H35K_MODFACTORY1_AM_1_OFFSET],
      .am_2_offset = (int)values[H35K_MODFACTORY1_AM_2_OFFSET],
      .mix_1a = (int)values[H35K_MODFACTORY1_MIX_1A],
      .mix_1b = (int)values[H35K_MODFACTORY1_MIX_1B],
      .mix_2a = (int)values[H35K_MODFACTORY1_MIX_2A],
      .mix_2b = (int)values[H35K_MODFACTORY1_MIX_2B],
      .mix_3a = (int)values[H35K_MODFACTORY1_MIX_3A],
      .mix_3b = (int)values[H35K_MODFACTORY1_MIX_3B],
      .mix_4a = (int)values[H35K_MODFACTORY1_MIX_4A],
      .mix_4b = (int)values[H35K_MODFACTORY1_MIX_4B],
      .mod_scale_1 = (int)values[H35K_MODFACTORY1_MOD_SCALE_1],
      .mod_scale_2 = (int)values[H35K_MODFACTORY1_MOD_SCALE_2],
  };
}

static void modfactory1_words(const h35k_modfactory1_config *config, int16_t *words) {
  unsigned n = 0;
  for (unsigned d = 0; d < H35K_MODFACTORY1_DESTS; d++) {
    words[n++] = (int16_t)(config->core.dest[d] + 1u);
  }
  for (unsigned i = 0; i < 8u; i++) {
    words[n++] = config->core.mix_amount[i];
  }
  for (unsigned k = 0; k < 2u; k++) {
    words[n++] = config->core.am_amount[k];
    words[n++] = config->core.am_offset[k];
    words[n++] = config->core.mod_scale[k];
    words[n++] = config->feedback[k];
    words[n++] = config->delay[k];
    words[n++] = config->delay_depth[k];
    words[n++] = config->attack[k];
    words[n++] = config->release[k];
    words[n++] = config->env_threshold[k];
    words[n++] = config->env_ratio[k];
    words[n++] = config->cutoff[k];
    words[n++] = config->q[k];
    words[n++] = config->cutoff_mod[k];
    words[n++] = (int16_t)config->filter_type[k];
    words[n++] = config->lfo_rate[k];
    words[n++] = config->lfo_wave[k];
    words[n++] = config->lfo_mod[k];
    words[n++] = config->lfo_mode[k];
    words[n++] = config->lfo_rearm[k];
    words[n++] = config->knob[k];
  }
  words[n++] = config->mix_dry[0];
  words[n++] = config->mix_wet[0];
  words[n++] = config->mix_dry[1];
  words[n] = config->mix_wet[1];
}

/* The noise source is source 21 of the bus. */
static size_t modfactory1_phase_words(const h35k_modfactory1_state *state, uint32_t *words) {
  size_t count = 0;
  words[count++] = state->slot;
  for (unsigned k = 0; k < 2u; k++) {
    words[count++] = (uint16_t)state->phase[k];
    words[count++] = state->phase_lo[k];
    words[count++] = (uint16_t)state->ramp[k];
  }
  words[count++] = (uint16_t)state->core.bus[21];
  words[count++] = state->core.noise_carry;
  return count;
}

H35K_EFFECT_DEFINE_ALIGN(modfactory1, modfactory1, k_knobs, modfactory1_raw, modfactory1_words,
                         MODFACTORY1_SETUP_WORDS, modfactory1_phase_words)
