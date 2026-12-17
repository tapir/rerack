#include "h35k_patchfactory.h"

#include "h35k_align.h"
#include "h35k_dsp_math.h"
#include "h35k_fixed_math.h"
#include "h35k_process.h"

#include <string.h>

enum {
  BUS_INPUT = 0,
  BUS_SUM1 = 1,
  BUS_SUM2 = 2,
  BUS_DELAY1 = 3,
  BUS_DELAY2 = 4,
  BUS_SCALE1 = 5,
  BUS_SCALE2 = 6,
  BUS_F1_LP = 7,
  BUS_F2_LP = 8,
  BUS_F1_BP = 9,
  BUS_F2_BP = 10,
  BUS_F1_HP = 11,
  BUS_F2_HP = 12,
  BUS_NOISE = 13,
  BUS_PITCH = 14,
  NOISE_A_REST = 0x000D,
  NOISE_B_REST = 0x0011
};

static void svf_step(int16_t *lp, int16_t *bp, int16_t *hp, int16_t input, int16_t cutoff,
                     int16_t q) {
  int32_t acc = h35k_acc_from_high(*lp);
  int32_t p = h35k_mul16(cutoff, *bp);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  *lp = h35k_q15_from_acc(acc, 0u);

  acc = h35k_acc_from_high(input);
  p = h35k_mul16(*bp, q);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_add32(acc, p);
  acc = h35k_sat_sub_high(acc, *lp);
  *hp = h35k_q15_from_acc(acc, 0u);

  p = h35k_mul16(cutoff, *hp);
  acc = h35k_sat_add32(p, p);
  acc = h35k_sat_add_high(acc, *bp);
  *bp = h35k_q15_from_acc(acc, 0u);
}

static int16_t interp_pair(int16_t a, int16_t b, uint8_t idx) {
  int16_t w0;
  int16_t w1;
  if (idx == 128u) {
    w0 = 0x4000;
    w1 = 0x4000;
  } else if (idx < 128u) {
    w0 = (int16_t)(0x7FFF - (int)idx * 0x80);
    w1 = (int16_t)((int)idx * 0x80);
  } else {
    w0 = (int16_t)(0x8000 - (int)idx * 0x80);
    w1 = (int16_t)((int)idx * 0x80 - 1);
  }
  const int32_t acc = h35k_mac(h35k_mul16(b, w1), a, w0);
  return h35k_q15_from_acc(acc, 1u);
}

static void step_phase(h35k_patchfactory_state *state, int16_t pitch_step) {
  int32_t acc = h35k_sat_add_shift((int32_t)state->phase, pitch_step, 1u);
  state->phase = (uint16_t)h35k_low16(acc);
  acc = h35k_sat_add_high_ov(acc, state->delay_accum, &state->ov);
  state->delay_accum = h35k_q15_from_acc(acc, 0u);
}

static void step_noise(h35k_patchfactory_state *state) {
  const int16_t next_b = (int16_t)((uint16_t)state->noise_a + (uint16_t)state->noise_b);
  state->noise_b = next_b;
  state->noise_a = (int16_t)((uint16_t)next_b + (uint16_t)state->noise_a);
}

static __attribute__((flatten)) void patchfactory_frame(h35k_patchfactory_state *state,
                                                        const h35k_patchfactory_config *config,
                                                        const int16_t in[H35K_CHANNELS],
                                                        int16_t out[H35K_CHANNELS]) {
  if (config->low_note != state->last_low_note || config->high_note != state->last_high_note) {
    state->active_splice = config->initial_splice;
    state->last_low_note = config->low_note;
    state->last_high_note = config->high_note;
  }

  int16_t *const bus = state->bus;
  const int16_t wet_l = bus[state->prev_left_out];
  const int16_t shift_in = bus[config->shift_in];
  const int16_t wet_r = bus[config->right_out];

  const int16_t old_f2_bp = bus[BUS_F2_BP];
  const int16_t f2_in = bus[config->filt_in[1]];
  svf_step(&bus[BUS_F2_LP], &bus[BUS_F2_BP], &bus[BUS_F2_HP], f2_in, config->cutoff[1],
           config->q[1]);

  const int16_t s1_in = config->scale_in[0] == BUS_F2_BP ? old_f2_bp : bus[config->scale_in[0]];
  bus[BUS_SCALE1] = h35k_q15_from_acc(h35k_mul16(s1_in, config->scale[0]), 1u);
  const int16_t s2_in = bus[config->scale_in[1]];
  bus[BUS_SCALE2] = h35k_q15_from_acc(h35k_mul16(s2_in, config->scale[1]), 1u);

  const int16_t tap1 = state->delay[state->shift_read1];
  const int16_t tap2 = state->delay[(uint16_t)(state->shift_read1 + 1u)];
  const int16_t tap3 = state->splice_mode == 0u ? state->delay[state->shift_read2] : 0;
  const int16_t tap4 =
      state->splice_mode == 0u ? state->delay[(uint16_t)(state->shift_read2 + 1u)] : 0;

  step_phase(state, config->pitch_step);
  step_noise(state);

  bus[BUS_PITCH] = state->pitch_out;
  bus[BUS_NOISE] = state->noise_a;

  const uint16_t offsets[2] = {config->deglitch_offset, 0u};
  int16_t published;
  h35k_deglitch_read(&state->tracker_clock, state->delay);
  const int channel =
      h35k_deglitch_step(&state->tracker_clock, &state->tracker_history, &config->deglitch,
                         state->delay, (uint16_t)(state->shift_write - 1u), offsets,
                         H35K_DEGLITCH_MONO, &state->tracker_splice, &published);
  state->delay[state->shift_write] = shift_in;

  if (state->splice_mode == 0u) {
    const int16_t out1 = h35k_crossfade_ov(state->crossfade, tap1, tap3, &state->ov);
    const int16_t out2 = h35k_crossfade_ov(state->crossfade, tap2, tap4, &state->ov);
    state->pitch_out = interp_pair(out1, out2, state->window_idx);

    /* The overflow flag is sticky: any overflow since the last BV, here or in the
     * splice pass, starts a splice, not only the ramp's. */
    state->crossfade = h35k_q15_from_acc(h35k_sat_add_high_ov(h35k_acc_from_high(state->crossfade),
                                                              config->crossfade_step, &state->ov),
                                         0u);
    if (state->ov != 0u) {
      state->ov = 0u;
      state->splice_mode = 1u;
    }
  } else {
    state->pitch_out = interp_pair(tap1, tap2, state->window_idx);

    const int32_t diff = (int32_t)(uint16_t)state->delay_accum - (int32_t)(uint16_t)config->pdelay;
    const int ahead = diff > 0;
    if (!(ahead && diff - (int32_t)(uint16_t)state->active_splice < 0)) {
      if (state->active_splice == INT16_MIN) {
        state->ov = 1u;
      }
      int16_t s = h35k_q15_from_acc(h35k_sat_abs32(h35k_acc_from_high(state->active_splice)), 0u);
      if (!ahead) {
        s = h35k_q15_from_acc(h35k_sat_sub_high(0, s), 0u);
      }
      state->splice = s;
      state->crossfade = 0;
      state->delay_accum = (int16_t)((uint16_t)state->delay_accum - (uint16_t)s);
      state->splice_mode = 0u;
    }
  }

  const int16_t sum1a = bus[config->sum1_in[0]];
  const int16_t sum1b = bus[config->sum1_in[1]];
  bus[BUS_SUM1] = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(sum1a), sum1b), 0u);
  state->prev_left_out = config->left_out;
  bus[BUS_INPUT] = in[0];

  const uint16_t base = (uint16_t)(state->delay_ptr - 1u);
  const uint16_t d1_addr = (uint16_t)(base + (uint16_t)config->delay[0]);
  const uint16_t d2_addr = (uint16_t)(d1_addr + (uint16_t)config->delay[1]);
  state->delay_ptr = base;
  state->delay[base] = bus[config->delay_in[0]];
  bus[BUS_DELAY1] = state->delay[d1_addr];
  state->delay[(uint16_t)(d1_addr + 1u)] = bus[config->delay_in[1]];
  bus[BUS_DELAY2] = state->delay[d2_addr];

  const int16_t sum2a = bus[config->sum2_in[0]];
  const int16_t sum2b = bus[config->sum2_in[1]];
  bus[BUS_SUM2] = h35k_q15_from_acc(h35k_sat_add_high(h35k_acc_from_high(sum2a), sum2b), 0u);

  const int16_t f1_in = bus[config->filt_in[0]];
  svf_step(&bus[BUS_F1_LP], &bus[BUS_F1_BP], &bus[BUS_F1_HP], f1_in, config->cutoff[0],
           config->q[0]);

  state->shift_write = (uint16_t)(state->shift_write - 1u);
  state->shift_read1 = (uint16_t)(state->shift_write + (uint16_t)state->delay_accum);
  if (state->splice_mode == 0u) {
    state->shift_read2 = (uint16_t)(state->shift_read1 + (uint16_t)state->splice);
  }
  state->window_idx = (uint8_t)(state->phase >> 8);
  /* DSP2 reads the splice before DSP3's tick-92 mailbox write. */
  if (channel == 0) {
    state->active_splice = published;
  }

  out[0] = h35k_mix_sample(wet_l, in[0], config->mix_wet[0], config->mix_dry[0]);
  out[1] = h35k_mix_sample(wet_r, in[1], config->mix_wet[1], config->mix_dry[1]);
}

void h35k_patchfactory_state_init(h35k_patchfactory_state *state,
                                  const h35k_patchfactory_config *config) {
  memset(state, 0, sizeof *state);
  state->delay_ptr = 0x8000u;
  /* DSP3 $0814..$0816 seeds $1E independently of the host's initial mailbox. */
  state->tracker_splice = 320 * 16;
  state->tracker_clock.wait = H35K_DEGLITCH_BOOT - 8194u;
  state->active_splice = config->initial_splice;
  state->noise_a = NOISE_A_REST;
  state->noise_b = NOISE_B_REST;
  state->prev_left_out = config->left_out;
  state->last_low_note = config->low_note;
  state->last_high_note = config->high_note;
}

H35K_PROCESS_DEFINE(patchfactory, patchfactory_frame)

void h35k_patchfactory_align(h35k_patchfactory_state *state, const h35k_patchfactory_config *config,
                             double seconds) {
  (void)config;
  uint16_t first = NOISE_B_REST;
  uint16_t second = NOISE_A_REST;
  h35k_align_fibonacci(&first, &second, h35k_align_frames(seconds));
  state->noise_b = h35k_s16(first);
  state->noise_a = h35k_s16(second);
}
