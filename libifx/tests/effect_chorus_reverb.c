#include "ifx_chorus_reverb.h"
#include "ifx_chorus_reverb_setup.h"
#include "ifx_effect.h"

#define CHORUS_REVERB_KNOBS 41u

enum { SWEEP_M = 0x0FFF }; /* keep in sync with src/ifx_chorus_reverb.c's sweep_m */

static const ifx_effect_knob k_knobs[CHORUS_REVERB_KNOBS] = {
    {"EFFECTS LVL", 0, 58, 46, 0, 58, 0, 2},
    {"L DIR LVL", 0, 58, 46, 0, 30, 0, 3},
    {"R DIR LVL", 0, 58, 46, 0, 30, 0, 4},
    {"DIRECT HUSH", 0, 1, 0, 0, 1, 0, 5},
    {"CHORUS LVL", 0, 58, 58, 0, 58, 0, 6},
    {"DELAY LVL", 0, 58, 32, 0, 58, 0, 7},
    {"REVERB LVL", 0, 58, 58, 0, 58, 0, 8},
    {"REGEN L", 0, 58, 0, 0, 58, 0, 97},
    {"REGEN R", 0, 58, 41, 0, 58, 0, 98},
    {"HUSH I/O", 0, 1, 1, 0, 1, 0, 9},
    {"EXP THRESH", 0, 24, 8, 0, 20, 0, 10},
    {"REL RATE", 0, 9, 5, 0, 5, 0, 11},
    {"LEVEL 1", 0, 58, 58, 0, 58, 0, 63},
    {"PAN 1", 0, 100, 0, 0, 50, 0, 15},
    {"DELAY 1", 0, 209, 0, IFX_EFFECT_HOLD, 4, 0, 64},
    {"DEPTH 1", 0, 100, 36, 0, 60, 0, 17},
    {"RATE 1", 0, 254, 12, 0, 20, 0, 18},
    {"LEVEL 2", 0, 58, 58, 0, 58, 0, 65},
    {"PAN 2", 0, 100, 100, 0, 50, 0, 20},
    {"DELAY 2", 0, 209, 0, IFX_EFFECT_HOLD, 8, 0, 66},
    {"DEPTH 2", 0, 100, 40, 0, 65, 0, 22},
    {"RATE 2", 0, 254, 30, 0, 30, 0, 23},
    {"LEVEL 3", 0, 58, 58, 0, 58, 0, 67},
    {"PAN 3", 0, 100, 0, 0, 50, 0, 68},
    {"DELAY 3", 0, 209, 88, IFX_EFFECT_HOLD, 16, 0, 69},
    {"DEPTH 3", 0, 100, 0, 0, 70, 0, 70},
    {"RATE 3", 0, 254, 0, 0, 40, 0, 71},
    {"LEVEL 4", 0, 58, 58, 0, 58, 0, 72},
    {"PAN 4", 0, 100, 100, 0, 50, 0, 73},
    {"DELAY 4", 0, 209, 176, IFX_EFFECT_HOLD, 32, 0, 74},
    {"DEPTH 4", 0, 100, 0, 0, 75, 0, 75},
    {"RATE 4", 0, 254, 0, 0, 50, 0, 76},
    {"DUCKER", 0, 3, 0, 0, 3, 1, 16},
    {"SENSITIVITY", 0, 24, 0, 0, 16, 0, 36},
    {"ATTENUATION", 0, 58, 58, 0, 30, 0, 37},
    {"RELEASE RATE", 0, 19, 0, 0, 8, 0, 38},
    {"REV INPUT", 0, 1, 1, 0, 1, 0, 107},
    {"DIR IN PAN", 0, 100, 30, 0, 50, 0, 56},
    {"MIX DIR/DLY", 0, 100, 10, 0, 50, 0, 39},
    {"REV DECAY", 0, 99, 71, 0, 99, 0, 42},
    {"RV HF DAMP", 0, 99, 18, 0, 20, 0, 43},
};

static void chorus_reverb_raw(const int32_t *values, ifx_chorus_reverb_setup_raw *raw) {
  *raw = (ifx_chorus_reverb_setup_raw){
      .effects_level = (int)values[0],
      .direct_left = (int)values[1],
      .direct_right = (int)values[2],
      .direct_hush = (int)values[3],
      .chorus_level = (int)values[4],
      .delay_level = (int)values[5],
      .reverb_level = (int)values[6],
      .regen_left = (int)values[7],
      .regen_right = (int)values[8],
      .hush = (int)values[9],
      .hush_threshold = (int)values[10],
      .hush_release = (int)values[11],
      .level1 = (int)values[12],
      .pan1 = (int)values[13],
      .delay1 = (int)values[14],
      .depth1 = (int)values[15],
      .rate1 = (int)values[16],
      .level2 = (int)values[17],
      .pan2 = (int)values[18],
      .delay2 = (int)values[19],
      .depth2 = (int)values[20],
      .rate2 = (int)values[21],
      .level3 = (int)values[22],
      .pan3 = (int)values[23],
      .delay3 = (int)values[24],
      .depth3 = (int)values[25],
      .rate3 = (int)values[26],
      .level4 = (int)values[27],
      .pan4 = (int)values[28],
      .delay4 = (int)values[29],
      .depth4 = (int)values[30],
      .rate4 = (int)values[31],
      .ducker = (int)values[32],
      .ducker_sensitivity = (int)values[33],
      .ducker_attenuation = (int)values[34],
      .ducker_release = (int)values[35],
      .rev_input = (int)values[36],
      .dir_in_pan = (int)values[37],
      .mix_dir_dly = (int)values[38],
      .reverb_decay = (int)values[39],
      .hf_damp = (int)values[40],
  };
}

/* Sweep a voice into the filter pointer's window for the phase re-sync, then
 * switch the reverb input and Hush paths off and on. */
static const ifx_effect_extra k_extra[] = {
    {14, 1, 64},    {19, 1, 64},   {24, 1, 64},   {29, 1, 64},  {16, 0, 64},   {21, 0, 64},
    {26, 0, 64},    {31, 0, 64},   {15, 80, 64},  {20, 80, 64}, {25, 80, 64},  {30, 80, 64},
    {16, 0, 65536}, {36, 0, 2048}, {36, 1, 2048}, {9, 0, 2048}, {9, 1, 2048},  {18, 12, 64},
    {27, 52, 64},   {23, 80, 64},  {17, 43, 64},  {22, 27, 64}, {8, 37, 1024}, {7, 51, 4096},
};

static unsigned chorus_reverb_phase_words(const ifx_chorus_reverb_state *state, int32_t *words) {
  return ifx_effect_chorus_phases(&state->chorus, 4u, words);
}

static unsigned chorus_reverb_sweep_words(const ifx_chorus_reverb_state *state, int64_t *positions,
                                          int64_t *ring) {
  return ifx_effect_chorus_sweeps(&state->chorus, state->chorus.filter_write, 4u, SWEEP_M,
                                  positions, ring);
}

static void chorus_reverb_phase_scrub(ifx_chorus_reverb_state *state) {
  ifx_effect_chorus_scrub(&state->chorus, 4u);
}

IFX_EFFECT_DEFINE_ALIGN_SWEEPS(chorus_reverb, chorus_reverb, k_knobs, chorus_reverb_raw, k_extra,
                               sizeof k_extra / sizeof k_extra[0], chorus_reverb_phase_words,
                               chorus_reverb_sweep_words, chorus_reverb_phase_scrub)
