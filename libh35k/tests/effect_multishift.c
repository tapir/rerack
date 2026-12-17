#include "h35k.h"
#include "h35k_effect.h"
#include "h35k_multishift.h"
#include "h35k_multishift_setup.h"

#define MULTISHIFT_SETUP_WORDS 30u

static const h35k_knob k_knobs[H35K_MULTISHIFT_KNOBS] = {
    {"l pitch", -3600, 3600, 12, 0, 0, 0, 0},
    {"l pitch delay", 0, 675, 25, 0, 0, 0, 0},
    {"l delay", 0, 700, 175, 0, 0, 0, 0},
    {"r pitch", -3600, 3600, -12, 0, 0, 0, 0},
    {"r pitch delay", 0, 675, 25, 0, 0, 0, 0},
    {"r delay", 0, 700, 350, 0, 0, 0, 0},
    {"mix", 0, 100, 100, 0, 0, 0, 0},
    {"feedback", -1000, 1000, 0, 0, 0, 0, 0},
    {"image", -100, 100, 100, 0, 0, 0, 0},
    {"l pitch level", -100, 100, 50, 0, 0, 0, 0},
    {"r pitch level", -100, 100, 50, 0, 0, 0, 0},
    {"l delay level", -100, 100, 50, 0, 0, 0, 0},
    {"r delay level", -100, 100, 50, 0, 0, 0, 0},
    {"l pitch pan", 0, 20, 0, 0, 0, 0, 0},
    {"r pitch pan", 0, 20, 20, 0, 0, 0, 0},
    {"l delay pan", 0, 20, 7, 0, 0, 0, 0},
    {"r delay pan", 0, 20, 14, 0, 0, 0, 0},
    {"l feedback1", -100, 100, 70, 0, 0, 0, 0},
    {"l feedback2", -100, 100, 70, 0, 0, 0, 0},
    {"l fb1 source", 0, 3, 0, 0, 0, 0, 0},
    {"l fb2 source", 0, 3, 2, 0, 0, 0, 0},
    {"r feedback1", -100, 100, -70, 0, 0, 0, 0},
    {"r feedback2", -100, 100, 70, 0, 0, 0, 0},
    {"r fb1 source", 0, 3, 0, 0, 0, 0, 0},
    {"r fb2 source", 0, 3, 2, 0, 0, 0, 0},
    {"l direction", 0, 1, 0, 0, 0, 0, 0},
    {"l xfade", 0, 1, 1, 0, 0, 0, 0},
    {"l deglitch", 0, 1, 1, 0, 0, 0, 0},
    {"l splice", 1, 675, 16, 0, 0, 0, 0},
    {"r direction", 0, 1, 0, 0, 0, 0, 0},
    {"r xfade", 0, 1, 1, 0, 0, 0, 0},
    {"r deglitch", 0, 1, 1, 0, 0, 0, 0},
    {"r splice", 1, 675, 16, 0, 0, 0, 0},
};

static void multishift_raw(const int32_t *values, h35k_multishift_setup_raw *raw) {
  *raw = (h35k_multishift_setup_raw){
      .left_pitch = (int)values[H35K_MULTISHIFT_LEFT_PITCH],
      .left_pitch_delay = (int)values[H35K_MULTISHIFT_LEFT_PITCH_DELAY],
      .left_delay = (int)values[H35K_MULTISHIFT_LEFT_DELAY],
      .right_pitch = (int)values[H35K_MULTISHIFT_RIGHT_PITCH],
      .right_pitch_delay = (int)values[H35K_MULTISHIFT_RIGHT_PITCH_DELAY],
      .right_delay = (int)values[H35K_MULTISHIFT_RIGHT_DELAY],
      .mix = (int)values[H35K_MULTISHIFT_MIX],
      .feedback = (int)values[H35K_MULTISHIFT_FEEDBACK],
      .image = (int)values[H35K_MULTISHIFT_IMAGE],
      .left_pitch_level = (int)values[H35K_MULTISHIFT_LEFT_PITCH_LEVEL],
      .right_pitch_level = (int)values[H35K_MULTISHIFT_RIGHT_PITCH_LEVEL],
      .left_delay_level = (int)values[H35K_MULTISHIFT_LEFT_DELAY_LEVEL],
      .right_delay_level = (int)values[H35K_MULTISHIFT_RIGHT_DELAY_LEVEL],
      .left_pitch_pan = (int)values[H35K_MULTISHIFT_LEFT_PITCH_PAN],
      .right_pitch_pan = (int)values[H35K_MULTISHIFT_RIGHT_PITCH_PAN],
      .left_delay_pan = (int)values[H35K_MULTISHIFT_LEFT_DELAY_PAN],
      .right_delay_pan = (int)values[H35K_MULTISHIFT_RIGHT_DELAY_PAN],
      .left_feedback_1 = (int)values[H35K_MULTISHIFT_LEFT_FEEDBACK_1],
      .left_feedback_2 = (int)values[H35K_MULTISHIFT_LEFT_FEEDBACK_2],
      .left_feedback_1_source = (int)values[H35K_MULTISHIFT_LEFT_FEEDBACK_1_SOURCE],
      .left_feedback_2_source = (int)values[H35K_MULTISHIFT_LEFT_FEEDBACK_2_SOURCE],
      .right_feedback_1 = (int)values[H35K_MULTISHIFT_RIGHT_FEEDBACK_1],
      .right_feedback_2 = (int)values[H35K_MULTISHIFT_RIGHT_FEEDBACK_2],
      .right_feedback_1_source = (int)values[H35K_MULTISHIFT_RIGHT_FEEDBACK_1_SOURCE],
      .right_feedback_2_source = (int)values[H35K_MULTISHIFT_RIGHT_FEEDBACK_2_SOURCE],
      .left_direction = (int)values[H35K_MULTISHIFT_LEFT_DIRECTION],
      .left_xfade = (int)values[H35K_MULTISHIFT_LEFT_XFADE],
      .left_deglitch = (int)values[H35K_MULTISHIFT_LEFT_DEGLITCH],
      .left_splice = (int)values[H35K_MULTISHIFT_LEFT_SPLICE],
      .right_direction = (int)values[H35K_MULTISHIFT_RIGHT_DIRECTION],
      .right_xfade = (int)values[H35K_MULTISHIFT_RIGHT_XFADE],
      .right_deglitch = (int)values[H35K_MULTISHIFT_RIGHT_DEGLITCH],
      .right_splice = (int)values[H35K_MULTISHIFT_RIGHT_SPLICE],
  };
}

static void multishift_words(const h35k_multishift_config *config, int16_t *words) {
  const h35k_multishift_side_params *l = &config->side[0];
  const h35k_multishift_side_params *r = &config->side[1];
  words[0] = l->rate;
  words[1] = r->rate;
  words[2] = l->window_low;
  words[3] = r->window_low;
  words[4] = l->window_high;
  words[5] = r->window_high;
  words[6] = l->xfade_step;
  words[7] = r->xfade_step;
  words[8] = (int16_t)l->fixed_delay;
  words[9] = (int16_t)r->fixed_delay;
  words[10] = (int16_t)(l->fb_src[0] + 1u);
  words[11] = (int16_t)(r->fb_src[0] + 1u);
  words[12] = (int16_t)(l->fb_src[1] + 1u);
  words[13] = (int16_t)(r->fb_src[1] + 1u);
  words[14] = l->fb_gain[0];
  words[15] = r->fb_gain[0];
  words[16] = l->fb_gain[1];
  words[17] = r->fb_gain[1];
  words[18] = l->mix_gain[0];
  words[19] = r->mix_gain[0];
  words[20] = l->mix_gain[1];
  words[21] = r->mix_gain[1];
  words[22] = l->mix_gain[2];
  words[23] = r->mix_gain[2];
  words[24] = l->mix_gain[3];
  words[25] = r->mix_gain[3];
  words[26] = config->mix_dry[0];
  words[27] = config->mix_wet[0];
  words[28] = config->mix_dry[1];
  words[29] = config->mix_wet[1];
}

H35K_EFFECT_DEFINE(multishift, multishift, k_knobs, multishift_raw, multishift_words,
                   MULTISHIFT_SETUP_WORDS)
