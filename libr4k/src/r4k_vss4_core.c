/* The VSS-4 family runtime behind both algorithms: the wet interrupt, the
 * shared lattice sections, the half-rate filter pair and the coefficient
 * staging. r4k_vss4_core.h names the firmware region of each stage.
 */
#include "r4k_vss4_core_internal.h"

#include <stdbool.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_input_dc.h"

_Static_assert((int)R4K_VSS4_FRAMES == (int)R4K_CHUNK_FRAMES, "the host block is one kernel block");

_Static_assert(sizeof(r4k_vss4_line) == 17 * sizeof(int32_t), "the line record is 17 words");
_Static_assert(sizeof(r4k_vss4_x_low) == R4K_VSS4_X_WORDS * sizeof(int32_t),
               "the X regions cover the low bank");
_Static_assert(sizeof(r4k_vss4_y_low) == R4K_VSS4_Y_WORDS * sizeof(int32_t),
               "the Y regions cover the low bank");

#define LOW_OFFSET(bank, field, word)                                                              \
  _Static_assert(offsetof(r4k_vss4_##bank##_low, field) == (word) * sizeof(int32_t), #field)
LOW_OFFSET(x, reserved, 0x000);
LOW_OFFSET(x, input_cursor, 0x002);
LOW_OFFSET(x, output_cursor, 0x003);
LOW_OFFSET(x, stage_destination, 0x004);
LOW_OFFSET(x, stage_handshake, 0x005);
LOW_OFFSET(x, frame, 0x006);
LOW_OFFSET(x, control, 0x008);
LOW_OFFSET(x, descriptors, 0x040);
LOW_OFFSET(x, modulation, 0x0a0);
LOW_OFFSET(x, reflection, 0x0e0);
LOW_OFFSET(x, staging, 0x11e);
LOW_OFFSET(x, program, 0x180);
LOW_OFFSET(x, resampler, 0x3c8);
LOW_OFFSET(x, ring, 0x400);
LOW_OFFSET(x, tap_gain, 0x43b);
LOW_OFFSET(x, filter, 0x4b3);
LOW_OFFSET(x, ring_high, 0x4fb);
LOW_OFFSET(x, tap_gain_high, 0x53b);
LOW_OFFSET(x, filter_high, 0x577);
LOW_OFFSET(x, tables, 0x5c8);
LOW_OFFSET(x, reserved_high, 0x637);
LOW_OFFSET(x, ts_ramp, 0x690);
LOW_OFFSET(x, reserved_top, 0x692);
LOW_OFFSET(x, output_belt, 0x700);
LOW_OFFSET(x, input_ring, 0x740);
LOW_OFFSET(x, dc, 0x780);
LOW_OFFSET(y, control, 0x000);
LOW_OFFSET(y, input_filter, 0x041);
LOW_OFFSET(y, line, 0x065);
LOW_OFFSET(y, levels, 0x153);
LOW_OFFSET(y, modulation_lines, 0x167);
LOW_OFFSET(y, output_filter, 0x1ad);
LOW_OFFSET(y, taps, 0x233);
LOW_OFFSET(y, wet, 0x2c0);
LOW_OFFSET(y, tables, 0x370);
LOW_OFFSET(y, mirror, 0x400);
LOW_OFFSET(y, tap_gain, 0x43b);
LOW_OFFSET(y, filter, 0x4b3);
LOW_OFFSET(y, mirror_high, 0x4fb);
LOW_OFFSET(y, tap_gain_high, 0x53b);
LOW_OFFSET(y, wet_high, 0x577);
LOW_OFFSET(y, tables_high, 0x5d0);
LOW_OFFSET(y, window, 0x600);
LOW_OFFSET(y, dc, 0x700);
#undef LOW_OFFSET

_Static_assert(offsetof(r4k_vss4_line, slot) == 0 &&
                   offsetof(r4k_vss4_line, filter) == 6 * sizeof(int32_t) &&
                   offsetof(r4k_vss4_line, polarity) == 16 * sizeof(int32_t),
               "the tank line has no gaps");

static inline int64_t vss4_wet_acc(int32_t word) {
  return (int64_t)((uint64_t)(int64_t)word << 24);
}

static inline int32_t vss4_wet_hi(int64_t value) { return (int32_t)(value >> 24); }

static inline int64_t vss4_wet_mac(int64_t value, int32_t x, int32_t y) {
  return value + 2 * (int64_t)x * y;
}

static inline int64_t vss4_wet_macr(int64_t value, int32_t x, int32_t y) {
  return vss4_wet_acc(r4k_round_store24(vss4_wet_mac(value, x, y)));
}

static inline int64_t vss4_wet_mpyr(int32_t x, int32_t y) {
  return vss4_wet_acc(r4k_round_store24(r4k_mpy(x, y)));
}

/* ASR/ADDR/SUBR shift the 56-bit accumulator right arithmetically. */
static inline int64_t vss4_wet_asr(int64_t value) {
  return value < 0 ? ~(~value >> 1) : value >> 1;
}

/* P:0x0AFB and P:0x0B89: eight |A| against |B| over one channel, held in B. */
static int64_t vss4_wet_peak(const int32_t *samples, unsigned stride, int32_t held) {
  int64_t peak = vss4_wet_acc(held);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const int64_t value = vss4_wet_acc(samples[frame * stride]);
    const int64_t magnitude = value < 0 ? -value : value;
    const int64_t limit = peak < 0 ? -peak : peak;
    if (magnitude >= limit) {
      peak = value;
    }
  }
  return peak;
}

typedef struct {
  unsigned input;
  unsigned bank;
  unsigned dry_base;
  unsigned ramp;
  unsigned irq;
} wet_layout;

static const wet_layout *vss4_wet_image(r4k_vss4_image image) {
  static const wet_layout layouts[] = {
      [R4K_VSS4_SINGLE] = {0x18, 0x2c0, 0x161, 0x15d, 0x0a},
      [R4K_VSS4_DOUBLE] = {0x1f, 0x480, 0x494, 0x490, 0x0a},
      [R4K_VSS4_TS] = {0x1b, 0x580, 0x694, 0x690, 0x08},
  };
  return &layouts[image == R4K_VSS4_TS || image == R4K_VSS4_DOUBLE ? image : R4K_VSS4_SINGLE];
}

/* P:0x0A7A: each frame's pair through the two-tap section, then the gain word
 * P:0x0B17 reuses X:0x02C0/0x02C1.
 *
 * The second accumulator pair feeds only the limit flag the block tests at
 * P:0x0AE9, so its results are not stored. */
static void vss4_wet_taps(r4k_vss4_core_state *state, const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const unsigned base = (unsigned)r4k_vss4_load(x, slots->input);
  const int32_t c0 = r4k_vss4_load(y, bank + 0x8);
  const int32_t c1 = r4k_vss4_load(y, bank + 0x9);
  const int32_t gain = r4k_vss4_load(y, bank + 0x48);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const unsigned at = base + 8 * frame;
    const int32_t left = r4k_vss4_load(x, at);
    const int32_t right = r4k_vss4_load(x, at + 1);
    const int64_t left_out = vss4_wet_macr(vss4_wet_acc(left), left, c0);
    const int64_t right_out = vss4_wet_macr(vss4_wet_acc(right), right, c1);
    r4k_vss4_store(x, at, vss4_wet_hi(left_out));
    r4k_vss4_store(x, at + 1, vss4_wet_hi(right_out));
    const int64_t scaled_left = vss4_wet_macr(vss4_wet_acc(left), left, gain);
    const int64_t scaled_right =
        vss4_wet_macr(vss4_wet_acc(vss4_wet_hi(right_out)), vss4_wet_hi(right_out), gain);
    (void)scaled_left;
    (void)scaled_right;
  }
}

/* P:0x0B17: the pair scaled by the ramped P:0x02C0 words. */
static void vss4_wet_gain(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator,
                          const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const unsigned base = (unsigned)r4k_vss4_load(x, slots->input);
  const int32_t c0 = r4k_vss4_load(y, bank + 0x0);
  const int32_t c1 = r4k_vss4_load(y, bank + 0x1);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const unsigned at = base + 8 * frame;
    accumulator->a = vss4_wet_mpyr(-c0, r4k_vss4_load(x, at));
    accumulator->b = vss4_wet_mpyr(-c1, r4k_vss4_load(x, at + 1));
    r4k_vss4_store(x, at, vss4_wet_hi(accumulator->a));
    r4k_vss4_store(x, at + 1, vss4_wet_hi(accumulator->b));
  }
}

/* P:0x0B51: the tank's output and the filtered input blended by the ramped
 * P:0x02C2..P:0x02C5 words. */
static void vss4_wet_mix(r4k_vss4_core_state *state, const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const unsigned wet = (unsigned)r4k_vss4_load(x, slots->input + 1);
  const unsigned dry = (unsigned)r4k_vss4_load(x, slots->input + 2);
  const int32_t c0 = r4k_vss4_load(y, bank + 0x2);
  const int32_t c1 = r4k_vss4_load(y, bank + 0x3);
  const int32_t c2 = r4k_vss4_load(y, bank + 0x4);
  const int32_t c3 = r4k_vss4_load(y, bank + 0x5);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const unsigned at = wet + 8 * frame;
    const unsigned other = dry + 2 * frame;
    int64_t a = r4k_mpy(-c0, r4k_vss4_load(x, at));
    a = vss4_wet_macr(a, -c1, r4k_vss4_load(x, other));
    int64_t b = r4k_mpy(-c2, r4k_vss4_load(x, at + 1));
    b = vss4_wet_macr(b, -c3, r4k_vss4_load(x, other + 1));
    r4k_vss4_store(x, at, vss4_wet_hi(a));
    r4k_vss4_store(x, at + 1, vss4_wet_hi(b));
  }
}

/* P:0x0BA5: the mixed pair through the one-pole P:0x02CA/P:0x02CB and into the
 * eight-frame belt at Y:0x02F8. */
static void vss4_wet_belt(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator,
                          const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const unsigned wet = (unsigned)r4k_vss4_load(x, slots->input + 1);
  const int32_t c0 = r4k_vss4_load(y, bank + 0xa);
  const int32_t c1 = r4k_vss4_load(y, bank + 0xb);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const unsigned at = wet + 8 * frame;
    const int32_t left = r4k_vss4_load(x, at);
    const int32_t right = r4k_vss4_load(x, at + 1);
    r4k_vss4_store(y, bank + 0x38 + 2 * frame, left);
    r4k_vss4_store(y, bank + 0x39 + 2 * frame, right);
    accumulator->a = vss4_wet_macr(vss4_wet_acc(left), left, c0);
    accumulator->b = vss4_wet_macr(vss4_wet_acc(right), right, c1);
    r4k_vss4_store(x, at, vss4_wet_hi(accumulator->a));
    r4k_vss4_store(x, at + 1, vss4_wet_hi(accumulator->b));
  }
}

/* P:0x0C0B..0x0C0E: one channel's carry.  The word stored is B1 before SUBR
 * runs; the register keeps the subtracted result for the taps below. */
static void vss4_wet_carry(int64_t product, int32_t fraction, int32_t previous, int32_t *stored,
                           int32_t *advanced) {
  const int64_t sum = vss4_wet_asr(product) + fraction;
  const int64_t carried = (sum & ~(int64_t)0xFFFFFF000000) | ((sum & 0xFFFFFF) << 24);
  *stored = vss4_wet_hi(carried);
  *advanced = vss4_wet_hi(vss4_wet_asr(carried) - vss4_wet_asr(vss4_wet_acc(previous)));
}

/* P:0x0BF5: the belt through the fractional blend and the two carries at
 * X:0x015F/0x0160, giving the streams 2 and 3 pair in Y:0x02E4 and Y:0x02EC. */
static void vss4_wet_output(r4k_vss4_core_state *state, r4k_vss4_accumulator *accumulator,
                            const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const int32_t coefficient = r4k_vss4_load(y, bank + 0xc);
  const int32_t carry_scale = r4k_vss4_load(y, bank + 0x34);
  const int32_t left_scale = r4k_vss4_load(y, bank + 0x36);
  const int32_t right_scale = r4k_vss4_load(y, bank + 0x37);
  const int32_t fraction = r4k_vss4_load(y, bank + 0x35);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const int64_t a = vss4_wet_mpyr(-r4k_vss4_load(y, bank + 0x38 + 2 * frame), coefficient);
    const int64_t b = vss4_wet_mpyr(-coefficient, r4k_vss4_load(y, bank + 0x39 + 2 * frame));
    const int32_t left_in = vss4_wet_hi(a);
    const int32_t right_in = vss4_wet_hi(b);
    const int32_t left_previous = r4k_vss4_load(x, slots->ramp + 2);
    int32_t left_advanced;
    vss4_wet_carry(r4k_mpy(carry_scale, left_previous), fraction, left_previous,
                   r4k_vss4_slot(x, slots->ramp + 2), &left_advanced);
    const int32_t right_previous = r4k_vss4_load(x, slots->ramp + 3);
    int32_t right_advanced;
    vss4_wet_carry(r4k_mpy(carry_scale, right_previous), fraction, right_previous,
                   r4k_vss4_slot(x, slots->ramp + 3), &right_advanced);
    const int64_t scaled_left = vss4_wet_mac(vss4_wet_acc(right_in), left_scale, left_advanced);
    const int64_t scaled_right = vss4_wet_mac(vss4_wet_acc(left_in), right_scale, right_advanced);
    r4k_vss4_store(y, bank + 0x24 + frame, vss4_wet_hi(scaled_right));
    r4k_vss4_store(y, bank + 0x2c + frame, vss4_wet_hi(scaled_left));
    accumulator->a = scaled_left;
    accumulator->b = scaled_right;
  }
}

/* P:0x0C1B: four staged words P:0x02D0.. toward P:0x02C0.., each limited by
 * the rate pair X:0x015D/0x015E. */
static void vss4_wet_ramp(r4k_vss4_core_state *state, const wet_layout *slots) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const unsigned bank = slots->bank;
  const unsigned at = (unsigned)r4k_vss4_load(x, slots->input + 3);
  const int32_t step = r4k_vss4_load(x, slots->ramp);
  const int32_t rate = r4k_vss4_load(x, slots->ramp + 1);
  for (unsigned i = 0; i < 4; ++i) {
    const unsigned word = at + i;
    int64_t a = vss4_wet_asr(vss4_wet_acc(r4k_vss4_load(y, word + 0x10)) -
                             vss4_wet_acc(r4k_vss4_load(y, word)));
    const int32_t shifted = vss4_wet_hi(a);
    const int32_t magnitude = shifted < 0 ? -shifted : shifted;
    const int32_t limit = rate < 0 ? -rate : rate;
    if (magnitude > limit) {
      a = r4k_mpy(shifted, step);
    }
    a += a;
    r4k_vss4_store(y, word, vss4_wet_hi(vss4_wet_acc(r4k_vss4_load(y, word)) + a));
  }
  r4k_vss4_store(x, slots->input + 3, (int32_t)((at + 4 - bank) & 0x0f) + (int32_t)bank);
}

void r4k_vss4_core_commit(r4k_vss4_core_state *state) {
  if ((state->x.stage_handshake & 0x100) != 0) {
    const r4k_vss4_bank y = r4k_vss4_core_y_bank(state);
    const uint32_t first = (uint32_t)state->x.stage_destination;
    const uint32_t count = (uint32_t)state->x.staging[1];
    for (uint32_t i = 0; i < count && i < R4K_VSS4_X_WORDS - 0x120; ++i) {
      if (first < R4K_VSS4_Y_WORDS - i) {
        r4k_vss4_store(y, first + i, i == 0 ? state->x.staging[0] : state->x.staging[1 + i]);
      }
    }
    state->x.stage_handshake = 0;
  }
}

static void vss4_wet_finish_group(r4k_vss4_core_state *state, r4k_vss4_image image) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r4k_vss4_core_commit(state);
  const bool dual = image == R4K_VSS4_DOUBLE;
  const unsigned flag = dual ? 0x18 : 0x10;
  if ((r4k_vss4_load(x, flag) & 0x100) != 0) {
    const unsigned filter = dual ? 0x577 : 0x4b3;
    r4k_vss4_store(x, filter, 0);
    r4k_vss4_store(x, filter + 1, 0);
    r4k_vss4_store(y, filter, 0);
    r4k_vss4_store(y, filter + 1, 0);
    r4k_vss4_store(x, flag + 1, r4k_s24((uint32_t)r4k_vss4_load(x, flag + 1) - 1));
    r4k_vss4_store(x, flag, r4k_vss4_load(x, flag + 1) != 0 ? 0x100 : 0);
  }
}

static void vss4_wet_tank_calls(r4k_vss4_core_state *state, r4k_vss4_image image,
                                r4k_vss4_tank tank, const void *tank_context,
                                r4k_vss4_accumulator *accumulator) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    if (tank != NULL) {
      tank(tank_context, state, accumulator, frame);
    }
    const unsigned at = (unsigned)r4k_vss4_load(x, 3);
    r4k_vss4_store(x, at, vss4_wet_hi(r4k_limit48(accumulator->a)));
    r4k_vss4_store(x, at + 1, vss4_wet_hi(r4k_limit48(accumulator->b)));
    unsigned next = at + 8;
    if (next > (at & ~0x3fu) + 0x3f) {
      next -= 0x40;
    }
    r4k_vss4_store(x, 3, (int32_t)next);
    if ((frame & 3) == 3 && image != R4K_VSS4_TS) {
      vss4_wet_finish_group(state, image);
    }
  }
}

void r4k_vss4_wet_init(r4k_vss4_core_state *state, r4k_vss4_image image) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  state->image = image;
  const wet_layout *slots = vss4_wet_image(image);
  const unsigned bank = slots->bank;
  state->x.input_cursor = 0x740;
  state->x.output_cursor = 0x700;
  if (image != R4K_VSS4_TS) {
    r4k_vss4_store(x, slots->input - 4, 0x180000);
  }
  r4k_vss4_store(x, slots->input - 3, -1);
  r4k_vss4_store(x, slots->input - 2, 0x5101);
  r4k_vss4_store(x, slots->input, 0x740);
  r4k_vss4_store(x, slots->input + 1, 0x700);
  r4k_vss4_store(x, slots->input + 2, (int32_t)slots->dry_base);
  r4k_vss4_store(x, slots->input + 3, (int32_t)bank);
  r4k_vss4_store(x, slots->ramp, 0xbac7);
  r4k_vss4_store(x, slots->ramp + 1, -0x540000);
  r4k_vss4_store(x, slots->ramp + 3, 0x1234);
  state->y.control[5] = -0x894;
  r4k_vss4_store(y, bank + 0x34, 0x0b2d9d);
  r4k_vss4_store(y, bank + 0x35, 0x361963);
}

void r4k_vss4_wet_pending(r4k_vss4_core_state *state, r4k_vss4_image image,
                          int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES]) {
  const r4k_vss4_bank y = r4k_vss4_core_y_bank(state);
  const wet_layout *slots = vss4_wet_image(image);
  const unsigned bank = slots->bank;
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < 2; ++channel) {
      output[8 * channel + frame] = state->x.output_belt[8 * frame + channel];
      output[16 + 8 * channel + frame] = r4k_vss4_load(y, bank + 0x24 + 8 * channel + frame);
    }
  }
}

void r4k_vss4_wet_process(r4k_vss4_core_state *state, r4k_vss4_image image, r4k_vss4_tank tank,
                          const void *tank_context, const int32_t input[R4K_VSS4_FRAMES * 2],
                          int32_t output[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES],
                          r4k_vss4_accumulator *accumulator) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  const wet_layout *slots = vss4_wet_image(image);
  const unsigned bank = slots->bank;
  /* P:0x09AF: the interrupt's own state, then the input filter. */
  r4k_vss4_store(y, slots->irq, r4k_vss4_load(y, slots->irq) | 1);
  state->x.input_cursor = r4k_vss4_load(x, slots->input);
  r4k_input_dc_state dc = {
      .history = {vss4_wet_acc(state->x.dc[1]) | ((uint32_t)state->y.dc[0x81] & 0xffffffu),
                  vss4_wet_acc(state->x.dc[2]) | ((uint32_t)state->y.dc[0x82] & 0xffffffu)},
  };
  const unsigned base = (unsigned)r4k_vss4_load(x, slots->input);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    const int32_t pair[2] = {input[2 * frame], input[2 * frame + 1]};
    int32_t filtered[2];
    r4k_input_dc_process(&dc, state->y.control[5], pair, filtered);
    r4k_vss4_store(x, base + 8 * frame, filtered[0]);
    r4k_vss4_store(x, base + 8 * frame + 1, filtered[1]);
  }
  state->x.dc[1] = (int32_t)(dc.history[0] >> 24);
  state->y.dc[0x81] = (int32_t)(dc.history[0] & 0xffffff);
  state->x.dc[2] = (int32_t)(dc.history[1] >> 24);
  state->y.dc[0x82] = (int32_t)(dc.history[1] & 0xffffff);

  /* P:0x0A3F: the previous block's wet pairs leave through the aperture. */
  r4k_vss4_wet_pending(state, image, output);

  vss4_wet_taps(state, slots);
  const unsigned dry = (unsigned)r4k_vss4_load(x, slots->input + 2);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    r4k_vss4_store(x, dry + 2 * frame, r4k_vss4_load(x, base + 8 * frame));
    r4k_vss4_store(x, dry + 2 * frame + 1, r4k_vss4_load(x, base + 8 * frame + 1));
  }
  r4k_vss4_store(
      y, bank + 0x20,
      vss4_wet_hi(vss4_wet_peak(r4k_vss4_slot(x, base), 8, r4k_vss4_load(y, bank + 0x20))));
  r4k_vss4_store(
      y, bank + 0x21,
      vss4_wet_hi(vss4_wet_peak(r4k_vss4_slot(x, base + 1), 8, r4k_vss4_load(y, bank + 0x21))));
  vss4_wet_gain(state, accumulator, slots);
  vss4_wet_tank_calls(state, image, tank, tank_context, accumulator);
  vss4_wet_mix(state, slots);
  r4k_vss4_store(
      y, bank + 0x22,
      vss4_wet_hi(vss4_wet_peak(&state->x.output_belt[0], 8, r4k_vss4_load(y, bank + 0x22))));
  r4k_vss4_store(
      y, bank + 0x23,
      vss4_wet_hi(vss4_wet_peak(&state->x.output_belt[1], 8, r4k_vss4_load(y, bank + 0x23))));
  vss4_wet_belt(state, accumulator, slots);
  vss4_wet_output(state, accumulator, slots);
  vss4_wet_ramp(state, slots);
  r4k_vss4_store(y, slots->irq, r4k_vss4_load(y, slots->irq) & ~1);
}

static inline int64_t vss4_tank_acc(int32_t word) {
  return (int64_t)((uint64_t)(int64_t)word << 24);
}

static inline int64_t vss4_tank_mac(int64_t value, int32_t x, int32_t y) {
  return value + 2 * (int64_t)x * y;
}

/* MACR rounds the 48-bit sum to a 24-bit register and leaves the integer in
 * the accumulator's high word; the shared r4k_round_store24 instead saturates
 * to the 24-bit sample range, which drops the tank's full-scale products. */
static inline int64_t vss4_tank_macr(int64_t value, int32_t x, int32_t y) {
  return r4k_round_acc(vss4_tank_mac(value, x, y));
}

/* The words one lattice section reads through R4 and R7. */
enum { TANK_COEFS = 34, TANK_OFFSETS = 10 };

/* A read or a write through a pointer, then its step. R0 and R2 walk the delay
 * memory and R1 the low words. */
static inline int32_t vss4_tank_pass(r4k_vss4_bank bank, uint32_t *pointer, int32_t step) {
  const uint32_t at = *pointer;
  *pointer = r4k_vss4_var_step(at, step);
  return r4k_vss4_load(bank, at);
}

static inline int32_t vss4_tank_pass_delay(r4k_vss4_bank bank, uint32_t *pointer, int32_t step) {
  const uint32_t at = *pointer;
  *pointer = r4k_vss4_var_step(at, step);
  return r4k_vss4_load_delay(bank, at);
}

static inline void vss4_tank_put(r4k_vss4_bank bank, uint32_t *pointer, int32_t step,
                                 int32_t word) {
  const uint32_t at = *pointer;
  *pointer = r4k_vss4_var_step(at, step);
  r4k_vss4_store(bank, at, word);
}

static inline void vss4_tank_put_delay(r4k_vss4_bank bank, uint32_t *pointer, int32_t step,
                                       int32_t word) {
  const uint32_t at = *pointer;
  *pointer = r4k_vss4_var_step(at, step);
  r4k_vss4_store_delay(bank, at, word);
}

/* `count` words read through (Rn)+, with the pointer left behind them: the
 * words in place when the run lies in the low words, which sit inside one
 * window, else a copy read one step at a time. */
static const int32_t *vss4_tank_run(r4k_vss4_bank bank, uint32_t *pointer, unsigned count,
                                    int32_t *copy) {
  uint32_t at = *pointer;
  if (R4K_LIKELY(at <= R4K_VSS4_LOW_WORDS - count)) {
    *pointer = at + count;
    return r4k_vss4_low(bank) + at;
  }
  for (unsigned i = 0; i < count; ++i) {
    copy[i] = r4k_vss4_load(bank, at);
    at = r4k_vss4_var_step(at, 1);
  }
  *pointer = at;
  return copy;
}

/* P:0x0331..P:0x036C.  Every parallel move reads its source before the
 * instruction's operation writes it; the stores below save that value first.
 * The section only writes X, so its Y coefficients and offsets are read as
 * two runs. */
void r4k_vss4_tank_block(r4k_vss4_core_state *state, r4k_vss4_tank_registers *registers) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int32_t coef_copy[TANK_COEFS], offset_copy[TANK_OFFSETS];
  const int32_t *coef = vss4_tank_run(y, &registers->r4, TANK_COEFS, coef_copy);
  const int32_t *offset = vss4_tank_run(y, &registers->r7, TANK_OFFSETS, offset_copy);
  int64_t a = registers->a;
  int64_t b = registers->b;
  int32_t x0, x1;
  int32_t y0 = registers->y0;
  int32_t y1 = registers->y1;
  uint32_t r0 = registers->r0;
  uint32_t r1 = registers->r1;
  uint32_t r2;
  uint32_t r3 = registers->r3;
  int32_t n0 = registers->n0;
  int32_t n1 = registers->n1;
  int32_t n2;

  a = vss4_tank_macr(a, -y1, y0);
  x1 = r4k_store24(b);
  y1 = *coef++;

  {
    const int32_t stored = r4k_store24(a);
    a = r4k_mpy(y1, x1);
    vss4_tank_put_delay(x, &r0, 1, stored);
    y0 = *coef++;
  }

  b = vss4_tank_mac(b, -x1, y0);
  y0 = vss4_tank_pass_delay(x, &r0, n0);
  n0 = *offset++;

  b = vss4_tank_macr(b, -y1, y0);
  x1 = vss4_tank_pass(x, &r1, 1);
  a += vss4_tank_acc(y0);
  x0 = r4k_vss4_load(x, r1);

  {
    const int32_t stored = r4k_store24(a);
    a = vss4_tank_acc(x0);
    x0 = stored;
    y0 = *coef++;
  }

  a = vss4_tank_mac(a, x1, y0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(b);
    b = r4k_mpy(x1, y0);
    vss4_tank_put_delay(x, &r0, n0, stored);
    y0 = *coef++;
  }

  r2 = r0;
  n0 = *offset++;
  n2 = *offset++;

  b = vss4_tank_macr(b, y0, x0);
  vss4_tank_put(x, &r1, n1, x0);
  y0 = *coef++;

  a = vss4_tank_mac(a, y0, x0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(b);
    b = r4k_mpy(x1, y0);
    vss4_tank_put(x, &r1, n1, stored);
    y0 = *coef++;
  }

  b = vss4_tank_macr(b, y0, x0);
  y0 = *coef++;

  a = vss4_tank_mac(a, x1, y0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(b);
    b = r4k_mpy(x1, y0);
    vss4_tank_put(x, &r1, 1, stored);
    y0 = *coef++;
  }

  b = vss4_tank_macr(b, y0, x0);
  x0 = r4k_vss4_load(x, r3);
  y0 = *coef++;
  r2 = r4k_vss4_var_step(r2, n2);

  a = vss4_tank_mac(a, x1, y0);
  x1 = vss4_tank_pass_delay(x, &r2, 1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(b);
    a = vss4_tank_macr(a, y0, x0);
    vss4_tank_put(x, &r1, 1, stored);
    y0 = *coef++;
  }

  b = r4k_mpy(x1, y0);
  x0 = r4k_vss4_load_delay(x, r2);
  y0 = *coef++;

  b = vss4_tank_mac(b, y0, x0);
  x0 = vss4_tank_pass_delay(x, &r0, n0);
  y0 = *coef;
  n0 = *offset++;

  {
    const int32_t stored = r4k_store24(a);
    a = vss4_tank_acc(x0);
    x1 = stored;
    y1 = *coef++;
  }

  {
    const int32_t stored = r4k_store24(b);
    b = vss4_tank_mac(b, -y0, x0);
    y0 = stored;
  }

  a = vss4_tank_macr(a, y1, y0);
  y1 = *coef++;
  vss4_tank_put_delay(x, &r0, n0, x1);
  n0 = *offset++;

  {
    const int32_t stored = r4k_store24(a);
    b = vss4_tank_macr(b, -y1, y0);
    x1 = stored;
    y1 = *coef++;
  }

  {
    const int32_t stored = r4k_store24(b);
    b = r4k_mpy(y1, x1);
    vss4_tank_put_delay(x, &r0, 1, stored);
    y0 = *coef++;
  }

  a = vss4_tank_mac(a, -x1, y0);
  y0 = vss4_tank_pass_delay(x, &r0, n0);
  n0 = *offset++;

  a = vss4_tank_macr(a, -y1, y0);
  x1 = vss4_tank_pass(x, &r1, 1);
  b += vss4_tank_acc(y0);
  x0 = r4k_vss4_load(x, r1);

  {
    const int32_t stored = r4k_store24(b);
    b = vss4_tank_acc(x0);
    x0 = stored;
    y0 = *coef++;
  }

  b = vss4_tank_mac(b, x1, y0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(a);
    a = r4k_mpy(x1, y0);
    vss4_tank_put_delay(x, &r0, n0, stored);
    y0 = *coef++;
  }

  r2 = r0;
  n0 = *offset++;
  n2 = *offset++;

  a = vss4_tank_macr(a, y0, x0);
  vss4_tank_put(x, &r1, n1, x0);
  y0 = *coef++;

  b = vss4_tank_mac(b, y0, x0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(a);
    a = r4k_mpy(x1, y0);
    vss4_tank_put(x, &r1, n1, stored);
    y0 = *coef++;
  }

  a = vss4_tank_macr(a, y0, x0);
  y0 = *coef++;

  b = vss4_tank_mac(b, x1, y0);
  x1 = vss4_tank_pass(x, &r1, -1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(a);
    a = r4k_mpy(x1, y0);
    vss4_tank_put(x, &r1, 1, stored);
    y0 = *coef++;
  }

  a = vss4_tank_macr(a, y0, x0);
  x0 = r4k_vss4_load(x, r3);
  y0 = *coef++;
  r2 = r4k_vss4_var_step(r2, n2);

  b = vss4_tank_mac(b, x1, y0);
  x1 = vss4_tank_pass_delay(x, &r2, 1);
  y0 = *coef++;

  {
    const int32_t stored = r4k_store24(a);
    b = vss4_tank_macr(b, y0, x0);
    vss4_tank_put(x, &r1, 1, stored);
    y1 = *coef++;
  }

  a = r4k_mpy(y1, x1);
  x0 = vss4_tank_pass_delay(x, &r2, 1);
  y0 = *coef++;

  a = vss4_tank_mac(a, y0, x0);
  x0 = vss4_tank_pass_delay(x, &r0, n0);
  y0 = *coef;
  n0 = *offset++;

  {
    const int32_t stored = r4k_store24(b);
    b = vss4_tank_acc(x0);
    x1 = stored;
    y1 = *coef++;
  }

  {
    const int32_t stored = r4k_store24(a);
    a = vss4_tank_mac(a, -y0, x0);
    y0 = stored;
  }

  b = vss4_tank_macr(b, y1, y0);
  y1 = *coef++;
  vss4_tank_put_delay(x, &r0, n0, x1);
  n0 = *offset++;

  registers->a = a;
  registers->b = b;
  registers->x0 = x0;
  registers->x1 = x1;
  registers->y0 = y0;
  registers->y1 = y1;
  registers->r0 = r0;
  registers->r1 = r1;
  registers->r2 = r2;
  registers->n0 = n0;
  registers->n1 = n1;
  registers->n2 = n2;
}

void r4k_vss4_tank_head(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                        bool advance_taps) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  int64_t a = r4k_vss4_var_macr(r->a, -r->y1, r->y0);
  int64_t b = r->b;
  int32_t x1 = r4k_store24(b);
  int32_t y1 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
  r->r0 = r4k_vss4_var_step(r->r0, 1);
  a = r4k_mpy(y1, x1);
  int32_t y0 = r4k_vss4_load(y, r->r4++);
  b = r4k_mac(b, -x1, y0);
  y0 = r4k_vss4_load_delay(x, r->r0);
  r->r0 = r4k_vss4_var_step(r->r0, r->n0);
  r->n0 = r4k_vss4_load(y, r->r7++);
  b = r4k_vss4_var_macr(b, -y1, y0);
  x1 = r4k_vss4_load(x, r->r1);
  r->r1 = r4k_vss4_var_step(r->r1, 1);
  a = r4k_acc56(a + r4k_word_acc(y0));
  int32_t x0 = r4k_vss4_load(x, r->r1);
  ++r->r7;
  const int32_t last = r4k_store24(a);
  a = r4k_word_acc(x0);
  x0 = last;
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, x1, y0);
  x1 = r4k_vss4_load(x, r->r1);
  r->r1 = r4k_vss4_var_step(r->r1, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(b));
  r->r0 = r4k_vss4_var_step(r->r0, r->n0);
  b = r4k_mpy(x1, y0);
  y0 = r4k_vss4_load(y, r->r4++);
  if (advance_taps) {
    r->n2 = r4k_vss4_load(y, r->r7++);
    r->n0 = r4k_vss4_load(y, r->r7++);
  }
  b = r4k_vss4_var_macr(b, y0, x0);
  r4k_vss4_store(x, r->r1, x0);
  r->r1 = r4k_vss4_var_step(r->r1, r->n1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, y0, x0);
  x1 = r4k_vss4_load(x, r->r1);
  r->r1 = r4k_vss4_var_step(r->r1, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store(x, r->r1, r4k_store24(b));
  r->r1 = r4k_vss4_var_step(r->r1, r->n1);
  b = r4k_mpy(x1, y0);
  y0 = r4k_vss4_load(y, r->r4++);
  b = r4k_vss4_var_macr(b, y0, x0);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, x1, y0);
  x1 = r4k_vss4_load(x, r->r1);
  r->r1 = r4k_vss4_var_step(r->r1, -1);
  y0 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store(x, r->r1, r4k_store24(b));
  r->r1 = r4k_vss4_var_step(r->r1, 1);
  b = r4k_mpy(x1, y0);
  y0 = r4k_vss4_load(y, r->r4++);
  b = r4k_vss4_var_macr(b, y0, x0);
  x0 = r4k_vss4_load(x, r->r3);
  r->r3 = r4k_vss4_var_step(r->r3, r->n3);
  y0 = r4k_vss4_load(y, r->r4++);
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

int32_t r4k_vss4_tank_sum(r4k_vss4_core_state *state, r4k_vss4_tank_registers *r, bool dual) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state);
  int64_t sum = 0;
  for (unsigned tap = 0; tap < 7; ++tap) {
    sum = r4k_acc56(sum + r4k_word_acc(r4k_vss4_load(x, r->r5)));
    r->r5 = (r->r5 + (uint32_t)r->n5) & 0xffffff;
  }
  return r4k_store24(r4k_acc56((dual ? 2 : 4) * sum));
}

void r4k_vss4_tank_bridge(r4k_vss4_core_state *state, r4k_vss4_tank_registers *restrict r,
                          uint32_t output, bool dual) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  r4k_vss4_tank_head(state, r, true);
  int64_t a = r->a, b = r->b;
  int32_t x0 = r->x0, x1 = r->x1, y0 = r->y0, y1;
  r->r2 = r4k_vss4_var_step((uint32_t)r4k_vss4_load(x, r->r6) & 0xffffff, 1);
  r4k_vss4_store(x, r->r6, (int32_t)r->r2);
  r->r2 = r4k_vss4_var_step(r->r2, r->n2);
  a = r4k_mac(a, x1, y0);
  x1 = r4k_vss4_load_delay(x, r->r2);
  r->r2 = r4k_vss4_var_step(r->r2, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_vss4_var_macr(a, y0, x0);
  r4k_vss4_store(x, r->r1, r4k_store24(b));
  r->r1 = r4k_vss4_var_step(r->r1, 1);
  y1 = r4k_vss4_load(y, r->r4++);
  r4k_vss4_store_delay(x, r->r0, r4k_store24(a));
  r->r0 = (uint32_t)r4k_vss4_load(x, r->r6++) & 0xffffff;
  r4k_vss4_store(x, output, r4k_vss4_tank_sum(state, r, dual));
  a = r4k_mpy(y1, x1);
  x0 = r4k_vss4_load_delay(x, r->r2);
  r->r2 = r4k_vss4_var_step(r->r2, 1);
  y0 = r4k_vss4_load(y, r->r4++);
  a = r4k_mac(a, y0, x0);
  x0 = r4k_vss4_load_delay(x, r->r0);
  r->r0 = r4k_vss4_var_step(r->r0, r->n0);
  y0 = r4k_vss4_load(y, r->r4);
  r->n0 = r4k_vss4_load(y, r->r7++);
  b = r4k_word_acc(x0);
  y1 = r4k_vss4_load(y, r->r4++);
  const int32_t a1 = r4k_store24(a);
  a = r4k_mac(a, -y0, x0);
  y0 = a1;
  b = r4k_vss4_var_macr(b, y1, y0);
  y1 = r4k_vss4_load(y, r->r4++);
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static unsigned vss4_res_cursor(int32_t pointer, unsigned base, unsigned size) {
  const unsigned offset = (unsigned)pointer - base;
  return offset < size ? offset : 0;
}

/* Whether `words` words from `first` all lie in the low words. */
static bool vss4_res_low(unsigned first, unsigned words) {
  return first <= R4K_VSS4_LOW_WORDS && words <= R4K_VSS4_LOW_WORDS - first;
}

/* The doubled products of `count` samples and every `stride`th coefficient,
 * summed unsigned: the sum then equals the sequential one in any order. */
static uint64_t vss4_res_dot(const int32_t *samples, const int32_t *coef, unsigned stride,
                             unsigned count) {
  uint64_t sum = 0;
  for (unsigned i = 0; i < count; ++i) {
    sum += 2 * (uint64_t)((int64_t)samples[i] * coef[stride * i]);
  }
  return sum;
}

/* The same sum over a ring: from `index` to the ring's end, then from its
 * start. */
static int64_t vss4_res_ring_dot(const int32_t *ring, unsigned index, unsigned size,
                                 const int32_t *coef, unsigned stride, unsigned count) {
  const unsigned first = count < size - index ? count : size - index;
  return r4k_signed64(vss4_res_dot(ring + index, coef, stride, first) +
                      vss4_res_dot(ring, coef + stride * first, stride, count - first));
}

int64_t r4k_vss4_fir_down(r4k_vss4_core_state *state, unsigned channel, uint32_t pos, unsigned taps,
                          int32_t direct[2]) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  enum { WORDS = 200 };
  const unsigned base = (taps == 0x24a ? 0x200u : 0x400u) + 0x100 * channel;
  unsigned index = vss4_res_cursor(r4k_vss4_load(x, 0x14 + channel), base, WORDS);
  for (unsigned phase = 0; phase < 2; ++phase) {
    const uint32_t at = (pos & ~63u) | ((pos + 8 * phase) & 63);
    const int32_t value = r4k_vss4_load(x, at + channel);
    r4k_vss4_store(x, base + index, value);
    index = r4k_ring_previous(index, WORDS);
    direct[phase] = value;
  }
  r4k_vss4_store(x, 0x14 + channel, (int32_t)(base + index));
  unsigned count = (unsigned)r4k_vss4_load(y, taps);
  if (count > WORDS) {
    count = WORDS;
  }
  if (vss4_res_low(base, WORDS) && vss4_res_low(taps + 1, count)) {
    return vss4_res_ring_dot(r4k_vss4_low(x) + base, r4k_ring_next(index, WORDS), WORDS,
                             r4k_vss4_low(y) + (taps + 1), 1, count);
  }
  int64_t acc = 0;
  for (unsigned i = 0; i < count; ++i) {
    index = r4k_ring_next(index, WORDS);
    acc += 2 * (int64_t)r4k_vss4_load(x, base + index) * r4k_vss4_load(y, taps + 1 + i);
  }
  return acc;
}

void r4k_vss4_fir_up(r4k_vss4_core_state *state, unsigned channel, int64_t wet, unsigned taps,
                     int64_t phases[2]) {
  const r4k_vss4_bank x = r4k_vss4_core_x_bank(state), y = r4k_vss4_core_y_bank(state);
  enum { WORDS = 100 };
  const unsigned base = (taps == 0x3c8 ? 0x380u : 0x480u) + 0x80 * channel;
  unsigned index = vss4_res_cursor(r4k_vss4_load(x, 0x16 + channel), base, WORDS);
  r4k_vss4_store(y, base + index, r4k_store24(wet));
  r4k_vss4_store(x, 0x16 + channel, (int32_t)(base + r4k_ring_previous(index, WORDS)));
  int64_t even = 0, odd = 0;
  unsigned count = (unsigned)r4k_vss4_load(x, taps);
  if (count > WORDS) {
    count = WORDS;
  }
  if (vss4_res_low(base, WORDS) && vss4_res_low(taps + 1, 2 * count)) {
    const int32_t *ring = r4k_vss4_low(y) + base;
    const int32_t *coef = r4k_vss4_low(x) + (taps + 1);
    even = vss4_res_ring_dot(ring, index, WORDS, coef, 2, count);
    odd = vss4_res_ring_dot(ring, index, WORDS, coef + 1, 2, count);
  } else {
    for (unsigned i = 0; i < count; ++i) {
      const int32_t sample = r4k_vss4_load(y, base + index);
      even += 2 * (int64_t)sample * r4k_vss4_load(x, taps + 1 + 2 * i);
      odd += 2 * (int64_t)sample * r4k_vss4_load(x, taps + 2 + 2 * i);
      index = r4k_ring_next(index, WORDS);
    }
  }
  phases[0] = 2 * even;
  phases[1] = 2 * odd;
}

/* The interrupt and the belt the last block left, as the host's eight frames. */
void r4k_vss4_core_render(r4k_vss4_core_state *state, r4k_vss4_image image, r4k_vss4_tank tank,
                          const void *tank_context, const int32_t input[2 * R4K_VSS4_FRAMES],
                          int32_t output[R4K_CHANNELS * R4K_VSS4_FRAMES]) {
  int32_t aperture[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
  r4k_vss4_accumulator accumulator = {0};
  r4k_vss4_wet_process(state, image, tank, tank_context, input, aperture, &accumulator);
  int32_t pending[R4K_VSS4_STREAMS * R4K_VSS4_FRAMES];
  r4k_vss4_wet_pending(state, image, pending);
  for (unsigned frame = 0; frame < R4K_VSS4_FRAMES; ++frame) {
    output[R4K_CHANNELS * frame] = pending[frame];
    output[R4K_CHANNELS * frame + 1] = pending[R4K_VSS4_FRAMES + frame];
  }
}

/* Writes one emitted word into the image, which is how the boot words land. */
void r4k_vss4_core_stage_state(void *context, unsigned space, uint32_t address, uint32_t word) {
  r4k_vss4_core_state *state = context;
  if (state == NULL || (space != R4K_VSS4_X_SPACE && space != R4K_VSS4_Y_SPACE)) {
    return;
  }
  const r4k_vss4_bank bank =
      space == R4K_VSS4_X_SPACE ? r4k_vss4_core_x_bank(state) : r4k_vss4_core_y_bank(state);
  r4k_vss4_store(bank, address, r4k_s24(word));
}

void r4k_vss4_core_stage(r4k_vss4_core_state *state, const int32_t *coef, const int32_t *previous,
                         const r4k_vss4_coef_span *spans, unsigned count, r4k_vss4_image image) {
  for (unsigned i = 0; i < count; ++i) {
    const r4k_vss4_coef_span *span = &spans[i];
    const unsigned words = span->words[image];
    if (words == 0) {
      continue;
    }
    const r4k_vss4_bank bank =
        span->space == R4K_VSS4_X_SPACE ? r4k_vss4_core_x_bank(state) : r4k_vss4_core_y_bank(state);
    for (unsigned lane = 0; lane < span->lanes; ++lane) {
      for (unsigned word = 0; word < words; ++word) {
        const unsigned at = span->index + lane * words + word;
        if (previous == NULL || previous[at] != coef[at]) {
          r4k_vss4_store(bank, span->address + lane * span->stride + word, coef[at]);
        }
      }
    }
  }
}
