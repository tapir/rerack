#include "h35k_stutter_setup.h"

#include "h35k_fixed_math.h"

#include <stddef.h>
#include <string.h>

enum {
#define KNOB_WINDOW(key, member, name, minimum, maximum, def)                                      \
  key##_MIN = (minimum), key##_MAX = (maximum),
  H35K_STUTTER_SETUP_KNOBS(KNOB_WINDOW)
#undef KNOB_WINDOW
};

int h35k_stutter_setup_config(const h35k_stutter_setup_raw *raw, h35k_stutter_config *config) {
  if (raw == NULL || config == NULL) {
    return -1;
  }
  memset(config, 0, sizeof *config);

  config->trigger[0] = (uint8_t)h35k_clamp(raw->trigger_1, trigger_1_MIN, trigger_1_MAX);
  config->trigger[1] = (uint8_t)h35k_clamp(raw->trigger_2, trigger_2_MIN, trigger_2_MAX);
  config->trigger[2] = (uint8_t)h35k_clamp(raw->trigger_3, trigger_3_MIN, trigger_3_MAX);
  config->trigger[3] = (uint8_t)h35k_clamp(raw->trigger_4, trigger_4_MIN, trigger_4_MAX);
  config->auto_off = (uint8_t)h35k_clamp(raw->auto_off, auto_off_MIN, auto_off_MAX);
  config->seq_period = (int16_t)((100 - h35k_clamp(raw->speed, speed_MIN, speed_MAX)) * 50);
  config->program = (uint8_t)h35k_clamp(raw->program, program_MIN, program_MAX);

  h35k_mix_codes(h35k_clamp(raw->left_mix, left_mix_MIN, left_mix_MAX), &config->mix_dry[0],
                 &config->mix_wet[0]);
  h35k_mix_codes(h35k_clamp(raw->right_mix, right_mix_MIN, right_mix_MAX), &config->mix_dry[1],
                 &config->mix_wet[1]);

  config->stutter_len[0] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->length_1, length_1_MIN, length_1_MAX), 44);
  config->stutter_len[1] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->length_2, length_2_MIN, length_2_MAX), 44);
  config->stutter_cnt[0] = (int16_t)h35k_clamp(raw->count_1, count_1_MIN, count_1_MAX);
  config->stutter_cnt[1] = (int16_t)h35k_clamp(raw->count_2, count_2_MIN, count_2_MAX);

  config->trigger_action[0][0] =
      (uint8_t)h35k_clamp(raw->trigger_1a, trigger_1a_MIN, trigger_1a_MAX);
  config->trigger_action[0][1] =
      (uint8_t)h35k_clamp(raw->trigger_1b, trigger_1b_MIN, trigger_1b_MAX);
  config->trigger_action[1][0] =
      (uint8_t)h35k_clamp(raw->trigger_2a, trigger_2a_MIN, trigger_2a_MAX);
  config->trigger_action[1][1] =
      (uint8_t)h35k_clamp(raw->trigger_2b, trigger_2b_MIN, trigger_2b_MAX);
  config->trigger_action[2][0] =
      (uint8_t)h35k_clamp(raw->trigger_3a, trigger_3a_MIN, trigger_3a_MAX);
  config->trigger_action[2][1] =
      (uint8_t)h35k_clamp(raw->trigger_3b, trigger_3b_MIN, trigger_3b_MAX);
  config->trigger_action[3][0] =
      (uint8_t)h35k_clamp(raw->trigger_4a, trigger_4a_MIN, trigger_4a_MAX);
  config->trigger_action[3][1] =
      (uint8_t)h35k_clamp(raw->trigger_4b, trigger_4b_MIN, trigger_4b_MAX);

  config->pitch_cents[0] = (int16_t)h35k_clamp(raw->left_pitch, left_pitch_MIN, left_pitch_MAX);
  config->pitch_cents[1] = (int16_t)h35k_clamp(raw->right_pitch, right_pitch_MIN, right_pitch_MAX);
  config->synth_word[0] = h35k_synth_divide(config->pitch_cents[0]);
  config->synth_word[1] = h35k_synth_divide(config->pitch_cents[1]);

  const int low_note = h35k_clamp(raw->low_note, low_note_MIN, low_note_MAX);
  const int high_note = h35k_clamp(raw->high_note, high_note_MIN, high_note_MAX);
  const int source = h35k_clamp(raw->source, source_MIN, source_MAX);
  config->low_note = (uint8_t)low_note;
  config->high_note = (uint8_t)high_note;
  config->initial_splice = h35k_deglitch_setup(low_note, high_note, source, &config->deglitch);

  const int left_delay = h35k_clamp(raw->left_delay, left_delay_MIN, left_delay_MAX);
  const int right_delay = h35k_clamp(raw->right_delay, right_delay_MIN, right_delay_MAX);
  config->deglitch_offset[0] = h35k_deglitch_offset(low_note, high_note, left_delay);
  config->deglitch_offset[1] = h35k_deglitch_offset(low_note, high_note, right_delay);
  config->delay_target[0] =
      h35k_add_i16(config->initial_splice, h35k_mul_u16_lo((int16_t)left_delay, 44));
  config->delay_target[1] =
      h35k_add_i16(config->initial_splice, h35k_mul_u16_lo((int16_t)right_delay, 44));
  config->splice_step =
      (int16_t)(h35k_div_u16(0x7FFFu, (uint16_t)config->initial_splice, NULL) + 5u);
  config->glide_step = 1;

  config->feedback_code = h35k_feedback_code(raw->left_feedback);

  config->sweep_up_rate[0] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->up_1_rate, up_1_rate_MIN, up_1_rate_MAX), 20);
  config->sweep_up_max[0] = (int16_t)h35k_clamp(raw->up_1_max, up_1_max_MIN, up_1_max_MAX);
  config->sweep_dn_rate[0] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->down_1_rate, down_1_rate_MIN, down_1_rate_MAX), 20);
  config->sweep_dn_min[0] = (int16_t)h35k_clamp(raw->down_1_min, down_1_min_MIN, down_1_min_MAX);
  config->sweep_up_rate[1] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->up_2_rate, up_2_rate_MIN, up_2_rate_MAX), 20);
  config->sweep_up_max[1] = (int16_t)h35k_clamp(raw->up_2_max, up_2_max_MIN, up_2_max_MAX);
  config->sweep_dn_rate[1] =
      h35k_mul_u16_lo((int16_t)h35k_clamp(raw->down_2_rate, down_2_rate_MIN, down_2_rate_MAX), 20);
  config->sweep_dn_min[1] = (int16_t)h35k_clamp(raw->down_2_min, down_2_min_MIN, down_2_min_MAX);

  config->random_pitch[0] =
      (int16_t)h35k_clamp(raw->random_pitch_1, random_pitch_1_MIN, random_pitch_1_MAX);
  config->random_pitch[1] =
      (int16_t)h35k_clamp(raw->random_pitch_2, random_pitch_2_MIN, random_pitch_2_MAX);
  return 0;
}
