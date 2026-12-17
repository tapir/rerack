#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_stutter.h"
#include "h35k_stutter_setup.h"

/* 4 DSP words + 2 synth words + initial splice + 9 deglitch words + 4 Mix codes + 1 Feedback code.
 */
#define STUTTER_SETUP_WORDS 21u

/* A Delay at its maximum reads 44,000 frames back. */
#define STUTTER_DELAY_HOLD H35K_EFFECT_HOLD

/* Speed 100 arms the sequencer's one-shot with a count of zero, which the
 * firmware fires on every main-loop pass rather than every tick; the script
 * stops at 99. */
#define STUTTER_SPEED_REACH 99

/* At 99 the sequencer fires every 2,200 frames, at the default every 33,000. */
#define STUTTER_SPEED_HOLD 32768u

/* The triggers, switches and action choices act at once, so shorter ordinary
 * segments keep the conversion record near 6 MB. */
#define STUTTER_SHORT 2048u

static const h35k_knob k_knobs[H35K_STUTTER_KNOBS] = {
    {"trigger1", 0, 1, 0, 0, STUTTER_SHORT, 0, 0},
    {"trigger2", 0, 1, 0, 0, STUTTER_SHORT, 0, 0},
    {"trigger3", 0, 1, 0, 0, STUTTER_SHORT, 0, 0},
    {"trigger4", 0, 1, 0, 0, STUTTER_SHORT, 0, 0},
    {"auto", 0, 1, 0, 0, STUTTER_SHORT, 0, 0},
    {"speed", 0, 100, 85, STUTTER_SPEED_HOLD, 0, STUTTER_SPEED_REACH, 0},
    {"program", 0, 3, 0, 0, STUTTER_SHORT, 0, 0},
    {"left mix", 0, 100, 100, 0, 0, 0, 0},
    {"rightmix", 0, 100, 100, 0, 0, 0, 0},
    {"length 1", 0, 500, 81, 0, 0, 0, 0},
    {"length 2", 0, 500, 178, 0, 0, 0, 0},
    {"count 1", 0, 16, 8, 0, STUTTER_SHORT, 0, 0},
    {"count 2", 0, 16, 4, 0, STUTTER_SHORT, 0, 0},
    {"trig 1a", 0, 34, 3, 0, STUTTER_SHORT, 0, 0},
    {"trig 1b", 0, 34, 12, 0, STUTTER_SHORT, 0, 0},
    {"trig 2a", 0, 34, 32, 0, STUTTER_SHORT, 0, 0},
    {"trig 2b", 0, 34, 34, 0, STUTTER_SHORT, 0, 0},
    {"trig 3a", 0, 34, 9, 0, STUTTER_SHORT, 0, 0},
    {"trig 3b", 0, 34, 22, 0, STUTTER_SHORT, 0, 0},
    {"trig 4a", 0, 34, 1, 0, STUTTER_SHORT, 0, 0},
    {"trig 4b", 0, 34, 5, 0, STUTTER_SHORT, 0, 0},
    {"l pitch", -2400, 1200, -7, 0, 0, 0, 0},
    {"l delay", 0, 1000, 25, STUTTER_DELAY_HOLD, 0, 0, 0},
    {"r pitch", -2400, 1200, 7, 0, 0, 0, 0},
    {"r delay", 0, 1000, 25, STUTTER_DELAY_HOLD, 0, 0, 0},
    {"l fdback", 0, 100, 0, 0, 0, 0, 0},
    {"r fdback", 0, 100, 0, 0, 0, 0, 0},
    {"up1 rate", 0, 100, 20, 0, 0, 0, 0},
    {"up1 max", -1200, 1200, 700, 0, 0, 0, 0},
    {"dn1 rate", 0, 100, 20, 0, 0, 0, 0},
    {"dn1 min", -1200, 1200, 700, 0, 0, 0, 0},
    {"up2 rate", 0, 100, 40, 0, 0, 0, 0},
    {"up2 max", -1200, 1200, 900, 0, 0, 0, 0},
    {"dn2 rate", 0, 100, 40, 0, 0, 0, 0},
    {"dn2 min", -1200, 1200, 900, 0, 0, 0, 0},
    {"rand1max", -1200, 1200, 700, 0, 0, 0, 0},
    {"rand2max", -1200, 1200, 700, 0, 0, 0, 0},
    {"low note", 0, 46, 12, 0, 0, 0, 0},
    {"highnote", 0, 4, 2, 0, 0, 0, 0},
    {"source", 5, 95, 90, 0, 0, 0, 0},
};

static void stutter_raw(const int32_t *values, h35k_stutter_setup_raw *raw) {
  *raw = (h35k_stutter_setup_raw){
      .trigger_1 = (int)values[H35K_STUTTER_TRIGGER_1],
      .trigger_2 = (int)values[H35K_STUTTER_TRIGGER_2],
      .trigger_3 = (int)values[H35K_STUTTER_TRIGGER_3],
      .trigger_4 = (int)values[H35K_STUTTER_TRIGGER_4],
      .auto_off = (int)values[H35K_STUTTER_AUTO_OFF],
      .speed = (int)values[H35K_STUTTER_SPEED],
      .program = (int)values[H35K_STUTTER_PROGRAM],
      .left_mix = (int)values[H35K_STUTTER_LEFT_MIX],
      .right_mix = (int)values[H35K_STUTTER_RIGHT_MIX],
      .length_1 = (int)values[H35K_STUTTER_LENGTH_1],
      .length_2 = (int)values[H35K_STUTTER_LENGTH_2],
      .count_1 = (int)values[H35K_STUTTER_COUNT_1],
      .count_2 = (int)values[H35K_STUTTER_COUNT_2],
      .trigger_1a = (int)values[H35K_STUTTER_TRIGGER_1A],
      .trigger_1b = (int)values[H35K_STUTTER_TRIGGER_1B],
      .trigger_2a = (int)values[H35K_STUTTER_TRIGGER_2A],
      .trigger_2b = (int)values[H35K_STUTTER_TRIGGER_2B],
      .trigger_3a = (int)values[H35K_STUTTER_TRIGGER_3A],
      .trigger_3b = (int)values[H35K_STUTTER_TRIGGER_3B],
      .trigger_4a = (int)values[H35K_STUTTER_TRIGGER_4A],
      .trigger_4b = (int)values[H35K_STUTTER_TRIGGER_4B],
      .left_pitch = (int)values[H35K_STUTTER_LEFT_PITCH],
      .left_delay = (int)values[H35K_STUTTER_LEFT_DELAY],
      .right_pitch = (int)values[H35K_STUTTER_RIGHT_PITCH],
      .right_delay = (int)values[H35K_STUTTER_RIGHT_DELAY],
      .left_feedback = (int)values[H35K_STUTTER_LEFT_FEEDBACK],
      .right_feedback = (int)values[H35K_STUTTER_RIGHT_FEEDBACK],
      .up_1_rate = (int)values[H35K_STUTTER_UP_1_RATE],
      .up_1_max = (int)values[H35K_STUTTER_UP_1_MAX],
      .down_1_rate = (int)values[H35K_STUTTER_DOWN_1_RATE],
      .down_1_min = (int)values[H35K_STUTTER_DOWN_1_MIN],
      .up_2_rate = (int)values[H35K_STUTTER_UP_2_RATE],
      .up_2_max = (int)values[H35K_STUTTER_UP_2_MAX],
      .down_2_rate = (int)values[H35K_STUTTER_DOWN_2_RATE],
      .down_2_min = (int)values[H35K_STUTTER_DOWN_2_MIN],
      .random_pitch_1 = (int)values[H35K_STUTTER_RANDOM_PITCH_1],
      .random_pitch_2 = (int)values[H35K_STUTTER_RANDOM_PITCH_2],
      .low_note = (int)values[H35K_STUTTER_LOW_NOTE],
      .high_note = (int)values[H35K_STUTTER_HIGH_NOTE],
      .source = (int)values[H35K_STUTTER_SOURCE],
  };
}

static void stutter_words(const h35k_stutter_config *config, int16_t *words) {
  words[0] = config->delay_target[1];
  words[1] = config->delay_target[0];
  words[2] = config->splice_step;
  words[3] = config->glide_step;
  words[4] = config->synth_word[0];
  words[5] = config->synth_word[1];
  words[6] = config->initial_splice;
  for (unsigned i = 0u; i < 5u; i++) {
    words[7u + i] = config->deglitch.filter[i];
  }
  words[12] = config->deglitch.table_words;
  words[13] = config->deglitch.shortest;
  words[14] = config->deglitch.multiplier;
  words[15] = config->deglitch.threshold;
  words[16] = config->mix_dry[0];
  words[17] = config->mix_wet[0];
  words[18] = config->mix_dry[1];
  words[19] = config->mix_wet[1];
  words[20] = (int16_t)config->feedback_code;
}

H35K_EFFECT_DEFINE_DA(stutter, stutter, k_knobs, stutter_raw, stutter_words, STUTTER_SETUP_WORDS)
