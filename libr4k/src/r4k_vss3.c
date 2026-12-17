/* Reverb 4000 VSS3 (algorithm 4): the DSP's eight frame audio interrupt at
 * P:0x07BA..0x0A3E and the tank it calls.
 *
 * Per block the interrupt runs the input's DC filter into the 0x740 belt, copies
 * the previous block's 0x700 belt and the two status streams to the audio
 * aperture, then the input matrix, the dry copy and the wet gain. One or two
 * passes of the wet kernel at P:0x1BD pack the belt into (mid, right) pairs and
 * hand them to the tank, which the patched program selects per preset voice.
 * The wet/dry mixer at P:0x953 blends the belt with the copied dry signal, and
 * the output peak, the feedback filter and the noise status words close the
 * block. At 88.2 and 96 kHz the P:0x213 path decimates and interpolates through
 * the FIR instead.
 *
 * The tank below P:0x419 is the firmware's own: the lattice, the post lattice
 * with its three reflection sends, the modulation phase, the 49 scheduled
 * reflection taps, the tail's four filter stages and the staged coefficient
 * write the voice program ends with.
 */
#include "r4k_vss3.h"
#include "r4k_job.h"

#include <stdbool.h>
#include <string.h>

#include "r4k_dsp_math.h"
#include "r4k_input_dc.h"
#include "r4k_mix.h"
#include "r4k_process.h"
#include "r4k_swf.h"
#include "r4k_tables.h"
#include "r4k_vss3_internal.h"

enum {
  INPUT_BELT = 0x740,
  OUTPUT_BELT = 0x700,
  BELT_WORDS = 0x40,
  DC_STATE = 0x781,
  COPY_HISTORY = 0x394,
  INTERNAL_STATE = 0x200,
  INTERNAL_WORDS = 0xc8,
  RESAMPLE_A = 0x380,
  RESAMPLE_B = 0x400,
  RESAMPLE_WORDS = 0x64,
  CLEAR_WORDS = 0x100,
  CLEAR_DONE = 0x200,
  STARTUP_BLOCKS = 512,
};

#define LOW_OFFSET(base, field, word)                                                              \
  _Static_assert(offsetof(r4k_vss3_state, field) - offsetof(r4k_vss3_state, base) ==               \
                     (word) * sizeof(int32_t),                                                     \
                 #field)
LOW_OFFSET(aperture_control, delay_layout, 0x045);
LOW_OFFSET(aperture_control, reflection_curve, 0x174);
LOW_OFFSET(aperture_control, interpolator_input, 0x200);
LOW_OFFSET(aperture_control, interpolator_work, 0x2c8);
LOW_OFFSET(aperture_control, input_history, 0x380);
LOW_OFFSET(aperture_control, reflection_history, 0x500);
LOW_OFFSET(aperture_control, modulation_gain, 0x680);
LOW_OFFSET(aperture_control, aperture_audio, 0x700);
LOW_OFFSET(aperture_control, input_control, R4K_VSS3_WORDS);
LOW_OFFSET(input_control, tank_geometry, 0x041);
LOW_OFFSET(input_control, tank_filter, 0x130);
LOW_OFFSET(input_control, decimator_work, 0x277);
LOW_OFFSET(input_control, resampler_history, 0x380);
LOW_OFFSET(input_control, mixer_history, 0x470);
LOW_OFFSET(input_control, modulation_wave, 0x500);
LOW_OFFSET(input_control, reflection_schedule, 0x680);
LOW_OFFSET(input_control, dc_and_status, 0x780);
LOW_OFFSET(input_control, coef, R4K_VSS3_WORDS);
#undef LOW_OFFSET

#define VSS3_WORD(state, y, address)                                                               \
  (*_Generic((state), const r4k_vss3_state *: r4k_vss3_low, r4k_vss3_state *: r4k_vss3_low_mut)(   \
      (state), (y), (address)))

/* The register files the tank's sections hand to one another. */
typedef struct {
  int64_t a;
  int64_t b;
  int32_t x0, x1, y0, y1;
  uint32_t r0, r1, r2, r3, r4, r5, r6, r7;
  int32_t n0, n1, n2, n3, n4, n5, n6, n7;
  uint32_t m0, m1, m2, m3, m4, m5, m6, m7;
} r4k_vss3_postlattice_registers;

static void vss3_config_update(r4k_vss3_state *state, const r4k_vss3_config *config);
static void vss3_tank_process(r4k_vss3_state *state, int64_t *a, int64_t *b,
                              const r4k_vss3_reflection_plan *plan);
static void vss3_tank_before_output(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                                    r4k_vss3_postlattice_registers *r);
static void vss3_tail_reflections(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                                  r4k_vss3_tail_registers *tail);
static void vss3_tail_run(r4k_vss3_state *state, r4k_vss3_tail_registers *tail);

static int64_t vss3_front_scaled(int32_t word) {
  return (int64_t)r4k_s24((uint32_t)word) * R4K_ACC_STEP;
}

/* MAC: the multiplier feeds the accumulator shifted left one place. */
static int64_t vss3_front_mac(int64_t accumulator, int32_t x, int32_t y) {
  return r4k_limit48(accumulator + 2 * (int64_t)r4k_s24((uint32_t)x) * r4k_s24((uint32_t)y));
}

/* `mpy -y0,x0` negates the full product, not the 24-bit operand: at
 * y0 = 0x800000 it yields +2*|x0|, so a 24-bit operand negate would invert it. */
static int64_t vss3_front_mpy(int32_t x, int32_t y) {
  return 2 * (int64_t)r4k_s24((uint32_t)x) * r4k_s24((uint32_t)y);
}

/* A long operand is X:addr in the high word and Y:addr in the low word. */
static int64_t vss3_front_load_long(const r4k_vss3_state *state, unsigned address) {
  return vss3_front_scaled(VSS3_WORD(state, false, address)) |
         ((uint32_t)VSS3_WORD(state, true, address) & 0xffffffu);
}

static void vss3_front_store_long(r4k_vss3_state *state, unsigned address, int64_t value) {
  const int64_t limited = r4k_limit48(value);
  VSS3_WORD(state, false, address) = (int32_t)r4k_floor_step24(limited);
  VSS3_WORD(state, true, address) = (int32_t)((uint64_t)limited & 0xffffffu);
}

static int32_t vss3_front_greater_magnitude(int32_t held, int32_t sample) {
  const int32_t signed_sample = r4k_s24((uint32_t)sample);
  const int32_t signed_held = r4k_s24((uint32_t)held);
  return (signed_sample < 0 ? -signed_sample : signed_sample) >=
                 (signed_held < 0 ? -signed_held : signed_held)
             ? sample
             : held;
}

/* Modulo 64 addressing of the 0x700 and 0x740 belts; the belt bases are
 * 64-word aligned so the low six bits of the sum are what wrap. */
static uint32_t vss3_front_belt(uint32_t address, int32_t step) {
  return (address & ~(uint32_t)(BELT_WORDS - 1)) | ((address + (uint32_t)step) & (BELT_WORDS - 1));
}

/* X:0x2 and X:0x3 are re-seeded from X:0x1d and X:0x1e every block. */
static void vss3_front_reseed(r4k_vss3_state *state) {
  VSS3_WORD(state, false, 0x0002) = VSS3_WORD(state, false, 0x001d);
  VSS3_WORD(state, false, 0x0003) = VSS3_WORD(state, false, 0x001e);
}

/* P:0x7CA..0x849. Eight frames per channel through the shared input DC filter.
 * Channel 0 uses the long state at 0x781 and channel 1 the one at 0x782. */
static void vss3_front_input_dc(r4k_vss3_state *state, const int32_t input[R4K_CHUNK_FRAMES * 2]) {
  r4k_input_dc_state dc = {
      .history = {vss3_front_load_long(state, DC_STATE), vss3_front_load_long(state, DC_STATE + 1)},
  };
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    int32_t filtered[2];
    r4k_input_dc_process(&dc, VSS3_WORD(state, true, 0x0005), &input[frame * 2], filtered);
    for (unsigned channel = 0; channel < 2; ++channel) {
      VSS3_WORD(state, false, INPUT_BELT + frame * 8 + channel) = filtered[channel];
    }
  }
  vss3_front_store_long(state, DC_STATE, dc.history[0]);
  vss3_front_store_long(state, DC_STATE + 1, dc.history[1]);
}

/* P:0x84A..0x882. The previous block's output belt and the two status words go
 * out of the audio aperture. */
void r4k_vss3_aperture_read(const r4k_vss3_state *state,
                            int32_t output[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES]) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    output[frame] = VSS3_WORD(state, false, OUTPUT_BELT + frame * 8);
    output[R4K_CHUNK_FRAMES + frame] = VSS3_WORD(state, false, OUTPUT_BELT + frame * 8 + 1);
  }
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    output[2 * R4K_CHUNK_FRAMES + frame] = VSS3_WORD(state, true, 0x04a4 + frame);
    output[3 * R4K_CHUNK_FRAMES + frame] = VSS3_WORD(state, true, 0x04ac + frame);
  }
}

/* P:0x883..0x8F3. Two pole matrix on the input belt: -Y:0x488 on the left,
 * -Y:0x489 on the right. The firmware recomputes an unused second pair with
 * Y:0x4C8 after each store. */
static void vss3_front_input_matrix(r4k_vss3_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const unsigned pair = INPUT_BELT + frame * 8;
    const int32_t left = VSS3_WORD(state, false, pair);
    const int32_t right = VSS3_WORD(state, false, pair + 1);
    const int64_t a = vss3_front_mac(vss3_front_scaled(left), left, VSS3_WORD(state, true, 0x0488));
    const int64_t b =
        vss3_front_mac(vss3_front_scaled(right), right, VSS3_WORD(state, true, 0x0489));
    VSS3_WORD(state, false, pair) = r4k_round_store24(a);
    VSS3_WORD(state, false, pair + 1) = r4k_round_store24(b);
  }
}

/* P:0x8F8..0x906 and P:0x908..0x922. The input belt is copied to the filter
 * history and its two channels update the peak words Y:0x4A0/Y:0x4A1. */
static void vss3_front_input_copy(r4k_vss3_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < 2; ++channel) {
      VSS3_WORD(state, false, COPY_HISTORY + frame * 2 + channel) =
          VSS3_WORD(state, false, INPUT_BELT + frame * 8 + channel);
    }
  }
  for (unsigned channel = 0; channel < 2; ++channel) {
    int32_t peak = VSS3_WORD(state, true, 0x04a0 + channel);
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      peak = vss3_front_greater_magnitude(
          peak, VSS3_WORD(state, false, INPUT_BELT + frame * 8 + channel));
    }
    VSS3_WORD(state, true, 0x04a0 + channel) = peak;
  }
}

/* P:0x924..0x94E. Wet gain into the input belt. */
static void vss3_front_input_gain(r4k_vss3_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const unsigned pair = INPUT_BELT + frame * 8;
    for (unsigned channel = 0; channel < 2; ++channel) {
      VSS3_WORD(state, false, pair + channel) = r4k_round_store24(-vss3_front_mpy(
          VSS3_WORD(state, true, 0x0480 + channel), VSS3_WORD(state, false, pair + channel)));
    }
  }
}

/* P:0x2A8..0x2CF. The long term state memory is cleared in 256 word chunks,
 * 512 calls in total, and the trampoline at P:0x2E5 is a no-op afterwards. */
static void vss3_front_clear_step(r4k_vss3_state *state) {
  if (state->cleared) {
    return;
  }
  memset(&VSS3_WORD(state, false, INTERNAL_STATE), 0, INTERNAL_WORDS * sizeof(int32_t));
  memset(&VSS3_WORD(state, true, RESAMPLE_A), 0, RESAMPLE_WORDS * sizeof(int32_t));
  memset(&VSS3_WORD(state, true, RESAMPLE_B), 0, RESAMPLE_WORDS * sizeof(int32_t));
  if (VSS3_WORD(state, false, 0x0125) == CLEAR_DONE) {
    VSS3_WORD(state, false, 0x0125) = 0;
    VSS3_WORD(state, false, 0x0126) = 0x180000;
    state->cleared = true;
    return;
  }
  ++VSS3_WORD(state, false, 0x0125);
  VSS3_WORD(state, false, 0x0126) += CLEAR_WORDS;
}

/* P:0x1BD..0x212. One call packs four frames of the input belt into the output
 * belt as (mid, right); the firmware runs it twice per block. The 0x213 path
 * that would run the resampling FIR is selected by X:0x16 bit 0 and is off. */
static void vss3_wet_kernel(r4k_vss3_state *state, bool tank) {
  for (unsigned pair = 0; pair < 4; ++pair) {
    const uint32_t in = (uint32_t)VSS3_WORD(state, false, 0x0002);
    const int32_t left = VSS3_WORD(state, false, in);
    const int32_t right = VSS3_WORD(state, false, vss3_front_belt(in, 1));
    VSS3_WORD(state, false, 0x0002) = (int32_t)vss3_front_belt(vss3_front_belt(in, 1), 7);
    /* P:0x2E3: `add b,a; asr a` runs in the 56-bit accumulator, so the sum is
     * not clipped to 48 bits before the shift brings it back into range. */
    const int64_t sum = vss3_front_scaled(left) + vss3_front_scaled(right);
    const int32_t mid = (int32_t)r4k_floor_step24((sum - (sum & 1)) / 2);
    const uint32_t out = (uint32_t)VSS3_WORD(state, false, 0x0003);
    /* P:0x1D2/0x2E3: the raw half sum and the right word go through the tank,
     * which returns A = 0 while the long term state is still being cleared. */
    int32_t left_word = mid;
    int32_t right_word = right;
    if (tank) {
      int64_t tank_a = (sum - (sum & 1)) / 2;
      int64_t tank_b = vss3_front_scaled(right);
      vss3_tank_process(state, &tank_a, &tank_b, &state->plan);
      left_word = r4k_round_store24(tank_a);
      right_word = r4k_round_store24(tank_b);
    } else if (!state->cleared) {
      left_word = 0;
    }
    VSS3_WORD(state, false, out) = left_word;
    VSS3_WORD(state, false, vss3_front_belt(out, 1)) = right_word;
    VSS3_WORD(state, false, 0x0003) = (int32_t)vss3_front_belt(vss3_front_belt(out, 1), 7);
    vss3_front_clear_step(state);
  }
}

static uint32_t vss3_front_ring(int32_t value, uint32_t base, uint32_t words) {
  const uint32_t address = (uint32_t)value;
  return address - base < words ? address : base;
}

static uint32_t vss3_front_previous(uint32_t position, uint32_t base, uint32_t words) {
  return position == base ? base + words - 1 : position - 1;
}

static uint32_t vss3_front_next(uint32_t position, uint32_t base, uint32_t words) {
  return position == base + words - 1 ? base : position + 1;
}

static void vss3_wet_kernel_double_rate(r4k_vss3_state *state, bool tank) {
  const uint32_t dec_taps = (uint32_t)VSS3_WORD(state, true, 0x277);
  const uint32_t int_taps = (uint32_t)VSS3_WORD(state, false, 0x2c8);
  for (uint32_t frame = 0; frame < R4K_CHUNK_FRAMES; frame += 2) {
    uint32_t cursor =
        vss3_front_ring(VSS3_WORD(state, false, 0x17), INTERNAL_STATE, INTERNAL_WORDS);
    int32_t right = 0;
    for (uint32_t phase = 0; phase < 2; ++phase) {
      uint32_t address = INPUT_BELT + (frame + phase) * 8;
      right = VSS3_WORD(state, false, address + 1);
      VSS3_WORD(state, false, cursor) = r4k_store24(
          (vss3_front_scaled(VSS3_WORD(state, false, address)) + vss3_front_scaled(right)) >> 1);
      cursor = vss3_front_previous(cursor, INTERNAL_STATE, INTERNAL_WORDS);
    }
    VSS3_WORD(state, false, 0x17) = (int32_t)cursor;
    int64_t decimated = 0;
    for (uint32_t i = 0; i < dec_taps && i < INTERNAL_WORDS; ++i) {
      cursor = vss3_front_next(cursor, INTERNAL_STATE, INTERNAL_WORDS);
      decimated +=
          vss3_front_mpy(VSS3_WORD(state, false, cursor), VSS3_WORD(state, true, 0x278 + i));
    }
    int32_t wet_left = r4k_store24(decimated);
    int32_t wet_right = right;
    if (tank) {
      int64_t tank_a = decimated;
      int64_t tank_b = vss3_front_scaled(right);
      vss3_tank_process(state, &tank_a, &tank_b, &state->plan);
      wet_left = r4k_round_store24(tank_a);
      wet_right = r4k_round_store24(tank_b);
    } else if (!state->cleared) {
      wet_left = 0;
    }
    const int32_t wet[] = {wet_left, wet_right};
    vss3_front_clear_step(state);
    for (uint32_t channel = 0; channel < 2; ++channel) {
      const uint32_t base = RESAMPLE_A + 0x80 * channel;
      cursor = vss3_front_ring(VSS3_WORD(state, false, 0x18 + channel), base, RESAMPLE_WORDS);
      VSS3_WORD(state, true, cursor) = wet[channel];
      VSS3_WORD(state, false, 0x18 + channel) =
          (int32_t)vss3_front_previous(cursor, base, RESAMPLE_WORDS);
      int64_t a = 0, b = 0;
      for (uint32_t i = 0; i < int_taps && i < RESAMPLE_WORDS; ++i) {
        a += vss3_front_mpy(VSS3_WORD(state, true, cursor), VSS3_WORD(state, false, 0x2c9 + 2 * i));
        b += vss3_front_mpy(VSS3_WORD(state, true, cursor), VSS3_WORD(state, false, 0x2ca + 2 * i));
        cursor = vss3_front_next(cursor, base, RESAMPLE_WORDS);
      }
      VSS3_WORD(state, false, OUTPUT_BELT + frame * 8 + channel) = r4k_store24(a * 2);
      VSS3_WORD(state, false, OUTPUT_BELT + (frame + 1) * 8 + channel) = r4k_store24(b * 2);
    }
  }
}

/* P:0x953..0x993. The shared wet/dry mixer, byte identical to the fragment the
 * shared fixture pins at handler+0x1A2 on every image: the wet belt at X:0x700
 * (frame stride 8) is mixed with the dry copy at X:0x394 (frame stride 2) using
 * Y:0x482..Y:0x485 as wet L, dry L, wet R, dry R, and the result replaces the
 * wet belt. */
static void vss3_front_mix(r4k_vss3_state *state) {
  const r4k_mix_config config = {
      .wet = {VSS3_WORD(state, true, 0x0482), VSS3_WORD(state, true, 0x0484)},
      .dry = {VSS3_WORD(state, true, 0x0483), VSS3_WORD(state, true, 0x0485)},
  };
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const unsigned pair = OUTPUT_BELT + frame * 8;
    const int32_t wet[2] = {VSS3_WORD(state, false, pair), VSS3_WORD(state, false, pair + 1)};
    const int32_t dry[2] = {VSS3_WORD(state, false, COPY_HISTORY + frame * 2),
                            VSS3_WORD(state, false, COPY_HISTORY + frame * 2 + 1)};
    int32_t mixed[2];
    r4k_mix_process(&config, wet, dry, mixed);
    VSS3_WORD(state, false, pair) = mixed[0];
    VSS3_WORD(state, false, pair + 1) = mixed[1];
  }
}

/* P:0x994..0x9B1. Peak words Y:0x4A2/Y:0x4A3 from the output belt. */
static void vss3_front_output_peak(r4k_vss3_state *state) {
  for (unsigned channel = 0; channel < 2; ++channel) {
    int32_t peak = VSS3_WORD(state, true, 0x04a2 + channel);
    for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
      peak = vss3_front_greater_magnitude(
          peak, VSS3_WORD(state, false, OUTPUT_BELT + frame * 8 + channel));
    }
    VSS3_WORD(state, true, 0x04a2 + channel) = peak;
  }
}

/* P:0x9B1..0x9FF. Feedback section on the output belt, coefficients
 * Y:0x48A/Y:0x48B, history in Y:0x4B8..0x4C7 which the stage fills with the
 * unfiltered samples. */
static void vss3_front_output_filter(r4k_vss3_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const unsigned pair = OUTPUT_BELT + frame * 8;
    const int32_t left = VSS3_WORD(state, false, pair);
    const int32_t right = VSS3_WORD(state, false, pair + 1);
    VSS3_WORD(state, true, 0x04b8 + frame * 2) = left;
    VSS3_WORD(state, true, 0x04b8 + frame * 2 + 1) = right;
    VSS3_WORD(state, false, pair) = r4k_round_store24(
        vss3_front_mac(vss3_front_scaled(left), VSS3_WORD(state, true, 0x048a), left));
    VSS3_WORD(state, false, pair + 1) = r4k_round_store24(
        vss3_front_mac(vss3_front_scaled(right), VSS3_WORD(state, true, 0x048b), right));
  }
}

static int32_t vss3_front_noise(r4k_vss3_state *state, unsigned index, int32_t feedback) {
  const int32_t old = r4k_s24((uint32_t)VSS3_WORD(state, false, 0x392 + index));
  const uint32_t bias = (uint32_t)VSS3_WORD(state, true, 0x4b5) & 0xffffffu;
  const int32_t fresh = r4k_s24((uint32_t)((vss3_front_mpy(feedback, old) >> 1) + bias));
  VSS3_WORD(state, false, 0x392 + index) = fresh;
  return (int32_t)r4k_floor_step24((vss3_front_scaled(fresh) - vss3_front_scaled(old)) >> 1);
}

static void vss3_front_output_status(r4k_vss3_state *state) {
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    const int32_t osc_l = vss3_front_noise(state, 0, VSS3_WORD(state, true, 0x4b4));
    const int32_t osc_r = vss3_front_noise(state, 1, VSS3_WORD(state, true, 0x4b4));
    const int32_t level = VSS3_WORD(state, true, 0x48c);
    const int32_t noise_gain = VSS3_WORD(state, true, 0x4b7);
    const int32_t l =
        r4k_round_store24(-vss3_front_mpy(level, VSS3_WORD(state, true, 0x4b8 + 2 * frame)));
    const int32_t r =
        r4k_round_store24(-vss3_front_mpy(level, VSS3_WORD(state, true, 0x4b9 + 2 * frame)));
    VSS3_WORD(state, true, 0x4a4 + frame) =
        (int32_t)r4k_floor_step24(vss3_front_mac(vss3_front_scaled(l), osc_r, noise_gain));
    VSS3_WORD(state, true, 0x4ac + frame) = (int32_t)r4k_floor_step24(
        vss3_front_mac(vss3_front_scaled(r), osc_l, VSS3_WORD(state, true, 0x4b6)));
  }
}

static void vss3_front_gain_ramp(r4k_vss3_state *state) {
  unsigned pos = (uint32_t)VSS3_WORD(state, false, 0x20) & 0x7ff;
  for (unsigned i = 0; i < 4; ++i) {
    const unsigned target = (pos + 16) & 0x7ff;
    VSS3_WORD(state, true, pos) =
        r4k_job_smooth(VSS3_WORD(state, true, pos), VSS3_WORD(state, true, target),
                       VSS3_WORD(state, false, 0x390), VSS3_WORD(state, false, 0x391));
    pos = (pos & ~0xfu) | ((pos + 1) & 0xf);
  }
  VSS3_WORD(state, false, 0x20) = (int32_t)pos;
}

enum { ARENA_BASE = 0x180000, ARENA_WORDS = 0x20000, WORD_MASK = 0xffffff };

/* A2:A1:A0 is 56 bits: masking in unsigned arithmetic keeps both the implicit
 * left shifts and the wrap defined in C17. */

/* A 24-bit register or memory word enters the accumulator at A1. */
static inline int64_t vss3_tank_extend56(int32_t word) {
  return (int64_t)r4k_s24((uint32_t)word) * R4K_ACC_STEP;
}

static inline int64_t vss3_tank_mac_neg(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_acc56(accumulator - r4k_mpy(s1, s2));
}

/* MACR rounds at bit 23 and clears A0. */
static inline int64_t vss3_tank_macr(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_round_acc(r4k_mac(accumulator, s1, s2));
}

static inline int64_t vss3_tank_macr_neg(int64_t accumulator, int32_t s1, int32_t s2) {
  return r4k_round_acc(vss3_tank_mac_neg(accumulator, s1, s2));
}

static inline int64_t vss3_tank_add_word(int64_t accumulator, int32_t word) {
  return r4k_acc56(accumulator + vss3_tank_extend56(word));
}

/* The AGU applies M-modulo to every address register update; M = 0xFFFFFF is
 * linear, and a step of exactly +-(M + 1) skips the wrap correction. */
static inline uint32_t vss3_tank_advance(uint32_t address, int32_t delta, uint32_t mask) {
  if (mask == WORD_MASK || delta == (int32_t)(mask + 1) || delta == -(int32_t)(mask + 1)) {
    return (address + (uint32_t)delta) & WORD_MASK;
  }
  return (address & ~mask) | ((address + (uint32_t)delta) & mask);
}

static inline int32_t vss3_tank_x(const r4k_vss3_state *state, uint32_t address) {
  if (address >= R4K_VSS3_WORDS) {
    const uint32_t offset = address - ARENA_BASE;
    return offset < ARENA_WORDS ? r4k_s24((uint32_t)state->delay[0][offset]) : 0;
  }
  return r4k_s24((uint32_t)VSS3_WORD(state, false, address));
}

static inline int32_t vss3_tank_y(const r4k_vss3_state *state, uint32_t address) {
  if (address >= R4K_VSS3_WORDS) {
    const uint32_t offset = address - ARENA_BASE;
    return offset < ARENA_WORDS ? r4k_s24((uint32_t)state->delay[1][offset]) : 0;
  }
  return r4k_s24((uint32_t)VSS3_WORD(state, true, address));
}

static inline void vss3_tank_x_store(r4k_vss3_state *state, uint32_t address, int32_t word) {
  if (address >= R4K_VSS3_WORDS) {
    const uint32_t offset = address - ARENA_BASE;
    if (offset < ARENA_WORDS) {
      state->delay[0][offset] = word;
    }
  } else {
    VSS3_WORD(state, false, address) = word;
  }
}

static inline void vss3_tank_y_store(r4k_vss3_state *state, uint32_t address, int32_t word) {
  if (address >= R4K_VSS3_WORDS) {
    const uint32_t offset = address - ARENA_BASE;
    if (offset < ARENA_WORDS) {
      state->delay[1][offset] = word;
    }
  } else {
    VSS3_WORD(state, true, address) = word;
  }
}

static inline int32_t vss3_tank_load(const r4k_vss3_state *state, bool y, uint32_t address) {
  return y ? vss3_tank_y(state, address) : vss3_tank_x(state, address);
}

static inline void vss3_tank_store(r4k_vss3_state *state, bool y, uint32_t address, int32_t word) {
  if (y) {
    vss3_tank_y_store(state, address, word);
  } else {
    vss3_tank_x_store(state, address, word);
  }
}

/* The (Rn)+, (Rn)- and (Rn)+-Nn forms: read, then step the pointer. */
static inline int32_t vss3_tank_x_pass(const r4k_vss3_state *state, uint32_t *cursor, int32_t delta,
                                       uint32_t mask) {
  const int32_t word = vss3_tank_x(state, *cursor);
  *cursor = vss3_tank_advance(*cursor, delta, mask);
  return word;
}

static inline int32_t vss3_tank_y_pass(const r4k_vss3_state *state, uint32_t *cursor, int32_t delta,
                                       uint32_t mask) {
  const int32_t word = vss3_tank_y(state, *cursor);
  *cursor = vss3_tank_advance(*cursor, delta, mask);
  return word;
}

/* X0 or X1 takes A1 or B1 and hands back the value it held, which the paired
 * tfr loads into the accumulator. */
static inline int32_t vss3_tank_take(int32_t *register_file, int64_t accumulator) {
  const int32_t held = *register_file;
  *register_file = r4k_store24(accumulator);
  return held;
}

static void vss3_tank_input(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r) {
  r->r6 = 0x45;
  r->r4 = (uint32_t)vss3_tank_x(state, r->r6++);
  r->r1 = (uint32_t)vss3_tank_x(state, r->r6);
  r->m0 = 0x7fff;
  r->m1 = r->m0;
  r->m2 = r->m0;
  r->m7 = r->m0;
  r->n1 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->r1 = vss3_tank_advance(r->r1, -1, r->m1);
  vss3_tank_x_store(state, r->r6++, (int32_t)r->r1);
  vss3_tank_x_store(state, r->r1, r4k_store24(r->a));
  r->r1 = vss3_tank_advance(r->r1, r->n1, r->m1);
  r->r5 = (uint32_t)vss3_tank_x(state, r->r6++);
  r->r0 = (uint32_t)vss3_tank_x(state, r->r6++);
  r->x0 = vss3_tank_x(state, r->r1);
  r->n1 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->n7 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->r2 = (uint32_t)vss3_tank_x(state, r->r6++);
  r->r3 = (uint32_t)vss3_tank_x(state, r->r6++);
  r->r1 = (uint32_t)vss3_tank_x(state, r->r6);
  int32_t x1 = vss3_tank_x(state, r->r2);
  int32_t y0 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  int64_t a = r4k_mpy(y0, r->x0);
  vss3_tank_x_store(state, r->r2, r->x0);
  r->r2 = vss3_tank_advance(r->r2, 1, r->m2);
  a = r4k_mac(a, x1, vss3_tank_y_pass(state, &r->r4, 1, r->m4));
  x1 = vss3_tank_x_pass(state, &r->r1, -1, r->m1);
  r->r7 = r->r1;
  a = vss3_tank_macr(a, x1, vss3_tank_y_pass(state, &r->r4, 1, r->m4));
  x1 = vss3_tank_x_pass(state, &r->r2, 1, r->m2);
  y0 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  vss3_tank_x_store(state, r->r6++, (int32_t)r->r1);
  r->b = vss3_tank_extend56((int32_t)(r->r1 & 0x1f));
  vss3_tank_x_store(state, r->r1, r4k_store24(a));
  r->r1 = vss3_tank_advance(r->r1, r->n1, r->m1);
  r->r7 = vss3_tank_advance(r->r7, r->n7, r->m7);
  r->n7 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->n2 = -2;
  r->n6 = 5;
  const int32_t tap = vss3_tank_x_pass(state, &r->r7, r->n7, r->m7);
  vss3_tank_x_store(state, r->r2, tap);
  r->r2 = vss3_tank_advance(r->r2, 1, r->m2);
  vss3_tank_x_store(state, r->r2, vss3_tank_x(state, r->r7));
  r->r2 = vss3_tank_advance(r->r2, r->n2, r->m2);
  a = r4k_mpy(y0, r->x0);
  vss3_tank_x_store(state, r->r2, r->x0);
  r->r2 = vss3_tank_advance(r->r2, 1, r->m2);
  a = r4k_mac(a, x1, y0);
  x1 = vss3_tank_x(state, r->r3);
  r->r7 = r->r1;
  a = vss3_tank_macr_neg(a, x1, vss3_tank_y_pass(state, &r->r4, 1, r->m4));
  r->y1 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->n5 = 4;
  vss3_tank_x_store(state, r->r3, r4k_store24(a));
  r->r3 = vss3_tank_advance(r->r3, 1, r->m3);
  r->x1 = vss3_tank_x_pass(state, &r->r3, 1, r->m3);
  r->m2 = 1;
  r->y0 = vss3_tank_y(state, r->r7);
  vss3_tank_y_store(state, r->r7, r4k_store24(a));
  vss3_tank_x_store(state, r->r7, r->y0);
  vss3_tank_x_store(state, 6, r4k_store24(r->b));
  r->a = a;
}

static inline void vss3_tank_put_x(r4k_vss3_state *state, uint32_t *r, int32_t n, uint32_t m,
                                   int32_t word) {
  vss3_tank_x_store(state, *r, word);
  *r = vss3_tank_advance(*r, n, m);
}

/* The words the lattice's fourteen lanes read through R4. */
enum { LATTICE_COEFS = 14 * 15 };

/* `count` Y words read through a linear (Rn)+, with the pointer left behind
 * them: the words in place when the run lies in one region, else a copy read
 * one step at a time. For a stage that writes no Y word. */
static const int32_t *vss3_tank_y_run(const r4k_vss3_state *state, uint32_t *pointer,
                                      unsigned count, int32_t *copy) {
  uint32_t at = *pointer;
  if (R4K_LIKELY(at <= R4K_VSS3_WORDS - count)) {
    *pointer = at + count;
    return &VSS3_WORD(state, true, at);
  }
  const uint32_t offset = at - ARENA_BASE;
  if (offset <= ARENA_WORDS - count) {
    *pointer = at + count;
    return &state->delay[1][offset];
  }
  for (unsigned i = 0; i < count; ++i) {
    copy[i] = vss3_tank_y(state, at);
    at = vss3_tank_advance(at, 1, WORD_MASK);
  }
  *pointer = at;
  return copy;
}

/* The entry path leaves M0 = M1 = 0x7FFF, M2 = 1 and M3 = M4 = 0xFFFFFF, so
 * every step below has a constant window. The lattice writes X only, so its Y
 * coefficients are read as one run. */
static void vss3_tank_lattice(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r) {
  int64_t a = r->a, b = r->b;
  int32_t x0 = r->x0, x1 = r->x1, y0 = r->y0, y1 = r->y1;
  uint32_t r0 = r->r0, r1 = r->r5, r2 = r->r2, r3 = r->r3;
  int32_t copy[LATTICE_COEFS];
  const int32_t *coef = vss3_tank_y_run(state, &r->r4, LATTICE_COEFS, copy);
  const uint32_t m0 = 0x7fff, m2 = 1, linear = WORD_MASK;
  const int32_t n1 = 2;
  r->n1 = n1;
  for (unsigned lane = 0; lane < 14; lane++) {
    b = r4k_mpy(y1, x1);
    x0 = vss3_tank_x_pass(state, &r3, 1, linear);
    y0 = r4k_s24((uint32_t)*coef++);
    b = r4k_mac(b, y0, x0);
    x0 = vss3_tank_x_pass(state, &r3, 1, linear);
    y0 = r4k_s24((uint32_t)*coef);
    if (lane != 0)
      vss3_tank_put_x(state, &r0, 1, m0, r4k_store24(a));
    a = vss3_tank_extend56(x0);
    y1 = r4k_s24((uint32_t)*coef++);
    const int32_t direct = r4k_store24(b);
    b = vss3_tank_mac_neg(b, y0, x0);
    y0 = direct;
    a = vss3_tank_macr(a, y1, y0);
    if (lane == 0)
      x1 = vss3_tank_x_pass(state, &r1, 1, m0);
    else
      x0 = vss3_tank_x_pass(state, &r1, -1, m0);
    y1 = r4k_s24((uint32_t)*coef++);
    b = vss3_tank_macr_neg(b, y1, y0);
    if (lane == 0)
      x0 = vss3_tank_x(state, r1);
    else
      x1 = vss3_tank_x_pass(state, &r1, 1, m0);
    y0 = r4k_s24((uint32_t)*coef++);
    a = vss3_tank_extend56(vss3_tank_take(&x0, a));
    a = r4k_mac(a, x1, y0);
    x1 = vss3_tank_x_pass(state, &r1, -1, m0);
    y0 = r4k_s24((uint32_t)*coef++);
    vss3_tank_put_x(state, &r0, 1, m0, r4k_store24(b));
    b = r4k_mpy(x1, y0);
    y0 = r4k_s24((uint32_t)*coef++);
    b = vss3_tank_macr(b, y0, x0);
    vss3_tank_put_x(state, &r1, n1, m0, x0);
    y0 = r4k_s24((uint32_t)*coef++);
    a = r4k_mac(a, y0, x0);
    x1 = vss3_tank_x_pass(state, &r1, -1, m0);
    y0 = r4k_s24((uint32_t)*coef++);
    vss3_tank_put_x(state, &r1, n1, m0, r4k_store24(b));
    b = r4k_mpy(x1, y0);
    y0 = r4k_s24((uint32_t)*coef++);
    b = vss3_tank_macr(b, y0, x0);
    y0 = r4k_s24((uint32_t)*coef++);
    a = r4k_mac(a, x1, y0);
    x1 = vss3_tank_x_pass(state, &r1, -1, m0);
    y0 = r4k_s24((uint32_t)*coef++);
    vss3_tank_put_x(state, &r1, 1, m0, r4k_store24(b));
    b = r4k_mpy(x1, y0);
    y0 = r4k_s24((uint32_t)*coef++);
    b = vss3_tank_macr(b, y0, x0);
    x0 = vss3_tank_x_pass(state, &r2, 1, m2);
    y0 = r4k_s24((uint32_t)*coef++);
    a = r4k_mac(a, x1, y0);
    x1 = vss3_tank_x_pass(state, &r3, 1, linear);
    y0 = r4k_s24((uint32_t)*coef++);
    a = vss3_tank_macr(a, y0, x0);
    vss3_tank_put_x(state, &r1, lane == 13 ? 1 : n1, m0, r4k_store24(b));
    y0 = r4k_s24((uint32_t)*coef++);
    if (lane != 13)
      y1 = y0;
  }
  r->r0 = r0;
  r->r1 = r1;
  r->r2 = r2;
  r->r3 = r3;
  r->a = a;
  r->b = b;
  r->x0 = x0;
  r->x1 = x1;
  r->y0 = y0;
  r->y1 = y1;
}

static void vss3_tank_postlattice(r4k_vss3_state *state, r4k_vss3_postlattice_registers *regs) {
  int64_t a = regs->a;
  int64_t b;
  int32_t x0;
  int32_t x1 = regs->x1;
  int32_t y0 = regs->y0;
  int32_t y1;
  uint32_t r0 = regs->r0;
  uint32_t r1 = regs->r1;
  uint32_t r2 = regs->r2;
  uint32_t r3 = regs->r3;
  uint32_t r4 = regs->r4;
  uint32_t r5 = regs->r5;
  uint32_t r6 = regs->r6;
  uint32_t r7 = regs->r7;
  const uint32_t m0 = regs->m0;
  const uint32_t m1 = regs->m1;
  uint32_t m2 = regs->m7;
  uint32_t m3 = regs->m3;
  const uint32_t m4 = regs->m4;
  uint32_t m5 = regs->m5;
  const uint32_t m6 = regs->m6;
  int32_t n1, n3, n4;
  int32_t n5 = regs->n5;

  /* P:0x41A..0x429: fourteen words from X:0x65 with step N5, alternating into
   * A and B, so A takes the 0x65 + 8k group and B the 0x69 + 8k one. */
  x0 = vss3_tank_x_pass(state, &r5, n5, m5);
  vss3_tank_x_store(state, r0, r4k_store24(a));
  r0 = vss3_tank_advance(r0, 1, m0);
  a = vss3_tank_extend56(x0);
  x0 = vss3_tank_x_pass(state, &r5, n5, m5);
  b = vss3_tank_extend56(x0);
  x0 = vss3_tank_x_pass(state, &r5, n5, m5);
  for (unsigned pair = 0; pair < 5; ++pair) {
    a = vss3_tank_add_word(a, x0);
    x0 = vss3_tank_x_pass(state, &r5, n5, m5);
    b = vss3_tank_add_word(b, x0);
    x0 = vss3_tank_x_pass(state, &r5, n5, m5);
  }
  a = vss3_tank_add_word(a, x0);
  x0 = vss3_tank_x_pass(state, &r5, n5, m5);
  b = vss3_tank_add_word(b, x0);

  /* P:0x42A..0x42E: quarter scale, then A and B trade places with X0 and X1. */
  a = r4k_acc56(a >> 2);
  b = r4k_acc56(b >> 2);
  x0 = r4k_store24(a);
  a = vss3_tank_extend56(x1);
  x1 = r4k_store24(b);
  m5 = 0x7f;

  /* P:0x42F..0x437: the first X:(R3) pair scaled by Y:(R4), stored at X:(R0)+,
   * and X:0x08 takes Y0 = 0x7FFFFF, the gain the tail reads. */
  a = vss3_tank_macr(a, y0, x0);
  b = vss3_tank_extend56(vss3_tank_x_pass(state, &r3, 1, m3));
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_macr(b, y1, x1);
  r5 = (uint32_t)vss3_tank_x(state, r6);
  a = vss3_tank_extend56(vss3_tank_take(&x0, a));
  b = vss3_tank_extend56(vss3_tank_take(&x1, b));
  a = vss3_tank_macr_neg(a, y0, x0);
  y0 = 0x7fffff;
  b = vss3_tank_macr_neg(b, y1, x1);
  vss3_tank_x_store(state, 0x0008, y0);
  vss3_tank_x_store(state, r0, r4k_store24(a));
  r0 = vss3_tank_advance(r0, 1, m0);
  vss3_tank_x_store(state, r0, r4k_store24(b));
  r0 = vss3_tank_advance(r0, 1, m0);

  /* P:0x438..0x440: the next X:(R3) pair through the same stage. */
  a = vss3_tank_extend56(vss3_tank_x_pass(state, &r3, 1, m3));
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_macr(a, y0, x0);
  b = vss3_tank_extend56(vss3_tank_x_pass(state, &r3, 1, m3));
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_macr(b, y1, x1);
  a = vss3_tank_extend56(vss3_tank_take(&x0, a));
  b = vss3_tank_extend56(vss3_tank_take(&x1, b));
  a = vss3_tank_macr_neg(a, y0, x0);
  n4 = 2;
  b = vss3_tank_macr_neg(b, y1, x1);
  vss3_tank_x_store(state, r0, r4k_store24(a));
  r0 = vss3_tank_advance(r0, 1, m0);
  vss3_tank_x_store(state, r0, r4k_store24(b));
  r0 = vss3_tank_advance(r0, 1, m0);

  /* P:0x441..0x44A: the third pair; R3 then takes the pointer R5 read from
   * X:(R6), which walks the state buffer the rest of the section works on. */
  a = vss3_tank_extend56(vss3_tank_x_pass(state, &r3, 1, m3));
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_macr(a, y0, x0);
  b = vss3_tank_extend56(vss3_tank_x_pass(state, &r3, 1, m3));
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_macr(b, y1, x1);
  r3 = r5;
  a = vss3_tank_extend56(vss3_tank_take(&x0, a));
  b = vss3_tank_extend56(vss3_tank_take(&x1, b));
  a = vss3_tank_macr_neg(a, y0, x0);
  n1 = -2;
  b = vss3_tank_macr_neg(b, y1, x1);
  vss3_tank_x_store(state, r0, r4k_store24(a));
  r0 = vss3_tank_advance(r0, 1, m0);
  vss3_tank_x_store(state, r0, r4k_store24(b));

  /* P:0x44B..0x456: two interleaved filters read and rewrite their state in
   * place at X:(R1) with N1 toggling, then the pair is seeded for 0x45C. */
  b = vss3_tank_extend56(x1);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mpy(y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, 1, m1);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mac(a, x1, y0);
  x1 = vss3_tank_x_pass(state, &r1, 1, m1);
  a = vss3_tank_macr_neg(a, y1, x1);
  x0 = r4k_store24(b);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = r4k_mpy(y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, 1, m1);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = r4k_mac(b, x1, y0);
  x1 = vss3_tank_x_pass(state, &r1, n1, m1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_macr_neg(b, y1, x1);
  x0 = r4k_store24(a);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mpy(y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, -n1, m1);
  const int64_t held = b;
  b = r4k_mpy(x0, y1);
  x0 = r4k_store24(held);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_macr(a, y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, 1, m1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_macr(b, y0, x0);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);

  /* P:0x457..0x47F: the second half of that stage, doubled on the way out. The
   * exit keeps A at X:0xAA, B at X:0xAB and R7 = X:0x491 for the reflections. */
  a = r4k_acc56((int64_t)((uint64_t)a << 1));
  m3 = m5;
  b = r4k_acc56((int64_t)((uint64_t)b << 1));
  vss3_tank_x_store(state, r2, r4k_store24(a));
  r2 = vss3_tank_advance(r2, 1, m2);
  x0 = r4k_store24(a);
  vss3_tank_x_store(state, r2, r4k_store24(b));
  a = r4k_mpy(y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, 1, m1);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mac(a, x1, y0);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_macr_neg(a, y1, x1);
  x0 = vss3_tank_x_pass(state, &r3, -1, m3);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = -r4k_mpy(x0, y1);
  x0 = vss3_tank_x_pass(state, &r2, -1, m2);
  b = vss3_tank_mac_neg(b, x1, y0);
  x1 = r4k_store24(a);
  b = vss3_tank_macr(b, x1, y0);
  vss3_tank_x_store(state, r1, r4k_store24(a));
  r1 = vss3_tank_advance(r1, 1, m1);
  n3 = vss3_tank_y_pass(state, &r4, 1, m4);
  n5 = vss3_tank_y_pass(state, &r4, 1, m4);
  vss3_tank_x_store(state, r6, (int32_t)r3);
  r6 = vss3_tank_advance(r6, 1, m6);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mpy(y0, x0);
  vss3_tank_x_store(state, r1, x0);
  r1 = vss3_tank_advance(r1, 1, m1);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mac(a, x1, y0);
  x1 = vss3_tank_x(state, r1);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_macr_neg(a, y1, x1);
  x0 = r4k_store24(b);
  y1 = vss3_tank_y_pass(state, &r4, -1, m4);
  b = -r4k_mpy(x1, y0);
  vss3_tank_x_store(state, r3, x0);
  r3 = vss3_tank_advance(r3, n3, m3);
  y0 = vss3_tank_y_pass(state, &r5, -1, m5);
  b = vss3_tank_mac_neg(b, y1, y0);
  x1 = r4k_store24(a);
  y0 = vss3_tank_y_pass(state, &r4, n4, m4);
  b = vss3_tank_macr(b, x1, y0);
  vss3_tank_x_store(state, r1, r4k_store24(a));
  x0 = vss3_tank_x_pass(state, &r3, 1, m3);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = vss3_tank_extend56(vss3_tank_x_pass(state, &r2, 1, m2));
  vss3_tank_y_store(state, r5, r4k_store24(b));
  r5 = vss3_tank_advance(r5, n5, m5);
  b = vss3_tank_extend56(vss3_tank_x_pass(state, &r2, -1, m2));
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = vss3_tank_mac_neg(b, x0, y1);
  x1 = vss3_tank_x_pass(state, &r3, -1, m3);
  b = r4k_mac(b, y1, x1);
  x0 = vss3_tank_y_pass(state, &r3, 1, m3);
  b = vss3_tank_mac_neg(b, x1, y0);
  x1 = vss3_tank_y_pass(state, &r3, -1, m3);
  a = r4k_mac(a, x0, y1);
  x0 = vss3_tank_x_pass(state, &r5, 1, m5);
  a = vss3_tank_mac_neg(a, y1, x1);
  y1 = vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mac(a, x1, y0);
  y0 = vss3_tank_y_pass(state, &r4, 1, m4);
  b = r4k_mac(b, y0, x0);
  x1 = vss3_tank_x_pass(state, &r5, -1, m5);
  b = vss3_tank_mac_neg(b, x1, y0);
  x0 = vss3_tank_y_pass(state, &r5, 1, m5);
  b = vss3_tank_macr(b, y1, x1);
  x1 = vss3_tank_y_pass(state, &r5, -1, m5);
  r0 = r7;
  r1 = r7;
  a = vss3_tank_mac_neg(a, y0, x0);
  r7 = (uint32_t)vss3_tank_y_pass(state, &r4, 1, m4);
  a = r4k_mac(a, x1, y0);
  vss3_tank_x_store(state, r2, r4k_store24(b));
  r2 = vss3_tank_advance(r2, 1, m2);
  a = vss3_tank_macr_neg(a, y1, x1);
  vss3_tank_x_store(state, r2, r4k_store24(b));
  r2 = vss3_tank_advance(r2, -1, m2);
  m5 = m6;
  vss3_tank_x_store(state, r2, r4k_store24(a));
  m3 = m6;

  regs->a = a;
  regs->b = b;
  regs->x0 = x0;
  regs->x1 = x1;
  regs->y0 = y0;
  regs->y1 = y1;
  regs->r0 = r0;
  regs->r1 = r1;
  regs->r2 = r2;
  regs->r3 = r3;
  regs->r4 = r4;
  regs->r5 = r5;
  regs->r6 = r6;
  regs->r7 = r7;
  regs->m2 = m2;
  regs->m3 = m3;
  regs->m5 = m5;
  regs->n1 = n1;
  regs->n3 = n3;
  regs->n4 = n4;
  regs->n5 = n5;
}

static void vss3_tank_to_tail(const r4k_vss3_postlattice_registers *regs,
                              r4k_vss3_tail_registers *tail) {
  tail->a = regs->a;
  tail->b = regs->b;
  tail->x0 = regs->x0;
  tail->y0 = regs->y0;
  tail->r0 = regs->r0;
  tail->r1 = regs->r1;
  tail->r2 = regs->r2;
  tail->r3 = regs->r3;
  tail->r4 = regs->r4;
  tail->r5 = regs->r5;
  tail->r6 = regs->r6;
  tail->n0 = regs->n0;
  tail->n1 = regs->n1;
  tail->n2 = regs->n2;
}

static uint32_t vss3_tank_addr_x(const r4k_vss3_state *state, uint32_t address) {
  return (uint32_t)vss3_tank_x(state, address) & 0xffffff;
}

static uint32_t vss3_tank_addr_y(const r4k_vss3_state *state, uint32_t address) {
  return (uint32_t)vss3_tank_y(state, address) & 0xffffff;
}

static int64_t vss3_tank_modulation_sine(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r) {
  r->r1 = vss3_tank_advance(r->r1, r->n1 + 1, r->m1);
  r->x0 =
      (int32_t)((uint32_t)(vss3_tank_y(state, r->r1) + vss3_tank_y_pass(state, &r->r7, 1, r->m7)) &
                0x7fffff);
  const int64_t phase = vss3_tank_extend56(0x500) + r4k_mpy(0x100, r->x0);
  r->r5 = (uint32_t)(phase >> 24) & 0xffffff;
  r->y1 = (int32_t)(((uint32_t)phase & 0xffffff) >> 1);
  vss3_tank_y_store(state, r->r1, r->x0);
  r->r1 = vss3_tank_advance(r->r1, 1, r->m1);
  r->x1 = vss3_tank_y_pass(state, &r->r5, 1, r->m5);
  return r4k_mac(vss3_tank_extend56(r->x1), r->y1, vss3_tank_y(state, r->r5) - r->x1);
}

static void vss3_tank_modulation_deferred(r4k_vss3_state *state,
                                          r4k_vss3_postlattice_registers *r) {
  r->x0 = vss3_tank_x(state, r->r6++);
  r->r3 = vss3_tank_addr_x(state, r->r6++);
  r->x0 = vss3_tank_x(state, r->r6++);
  r->x0 = vss3_tank_x(state, r->r6++);
  r->r1 = vss3_tank_addr_x(state, r->r6++);
  r->r3 = vss3_tank_advance(r->r3, -1, r->m3);
  r->r5 = vss3_tank_addr_x(state, r->r3);
  r->x1 = vss3_tank_x(state, vss3_tank_advance(r->r3, 1, r->m3));
  r->x0 = vss3_tank_x(state, vss3_tank_advance(r->r3, 2, r->m3));
  vss3_tank_y_store(state, r->r5, r->x1);
  r->r5 = vss3_tank_advance(r->r5, -1, r->m5);
  vss3_tank_y_store(state, r->r5, r->x0);
  r->a = vss3_tank_extend56((int32_t)r->r5);
  r->x0 = 0x134;
  r->x1 = 0x136;
  if (r->r5 != 0x134 && r->r5 != 0x136) {
    r->x0 = vss3_tank_x(state, 0x12);
    r->x1 = vss3_tank_x(state, 0x13);
    vss3_tank_y_store(state, r->r1, r->x0);
    r->r1 = vss3_tank_advance(r->r1, 1, r->m1);
    vss3_tank_y_store(state, r->r1, r->x1);
    r->r1 = vss3_tank_advance(r->r1, 1, r->m1);
  }
}

static void vss3_tank_modulation(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r) {
  const int32_t phase = vss3_tank_x(state, 6);
  if ((phase & 1) != 0) {
    vss3_tank_modulation_deferred(state, r);
    return;
  }
  r->r4 = vss3_tank_addr_x(state, r->r6++);
  r->n4 = 2 * phase;
  r->y1 = 1;
  r->r4 = vss3_tank_advance(r->r4, r->n4, r->m4);
  const int32_t count = vss3_tank_y(state, r->r4) + 1;
  r->r3 = vss3_tank_addr_x(state, r->r6++);
  vss3_tank_y_store(state, r->r4, count & ~32);
  const int32_t interval = vss3_tank_x(state, r->r4 + 1);
  int64_t a, b;
  if ((count & 32) == 0) {
    r->r6 += 2;
    a = vss3_tank_extend56(vss3_tank_x(state, r->r4) + interval);
    r->x0 = interval;
  } else {
    r->n7 = 8 * r->n4;
    r->n1 = r->n7;
    r->r7 = vss3_tank_advance(vss3_tank_addr_x(state, r->r6++), r->n7, r->m7);
    r->r1 = vss3_tank_addr_x(state, r->r6++);
    b = vss3_tank_modulation_sine(state, r);
    b = r4k_acc56(vss3_tank_extend56(0x400000) + (b >> 1));
    a = vss3_tank_extend56(vss3_tank_x(state, r->r4) + interval);
    r->x0 = interval;
    if ((vss3_tank_y(state, r->r4) & 0x400) != 0) {
      a = b = vss3_tank_extend56(0x400000);
    }
    vss3_tank_x_store(state, r->r4, r4k_store24(a));
    vss3_tank_x_store(state, r->r4 + 1, r4k_store24(r4k_acc56(b - a) >> 5));
    r->x1 = 0x400000;
    r->y1 = 1;
  }
  r->n3 = 2;
  vss3_tank_x_store(state, r->r4++, r4k_store24(a));
  r->n4 = 3;
  r->x0 = r4k_store24(a);
  const int32_t gain = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  a = r4k_mpy(gain, r->x0);
  r->x1 = vss3_tank_x(state, r->r4);
  vss3_tank_x_store(state, r->r6++, r->x1);
  r->r1 = (uint32_t)r->x1 & 0xffffff;
  b = vss3_tank_extend56(vss3_tank_y_pass(state, &r->r4, 1, r->m4));
  r->x0 = r4k_store24(a);
  b = r4k_acc56(b + vss3_tank_extend56(r->x0));
  const uint32_t fraction = ((uint32_t)a & 0xffffff) >> 1;
  r->r5 = vss3_tank_addr_y(state, r->r4);
  r->r4 = vss3_tank_advance(r->r4, -r->n4, r->m4);
  vss3_tank_x_store(state, 0x12, r4k_store24(b));
  b = r4k_acc56(b + vss3_tank_extend56(r->y1));
  r->r1 = vss3_tank_advance(r->r1, 1, r->m1);
  const int32_t flags = vss3_tank_y(state, r->r4);
  r->x0 = vss3_tank_x(state, r->r4 + 3);
  r->y0 = (flags & 0x200) != 0 ? 0 : (int32_t)fraction;
  a = r4k_mpy(r->y0, r->x0);
  vss3_tank_x_store(state, r->r3++, r4k_store24(a));
  a = r4k_acc56(vss3_tank_extend56(r->x0) - a);
  vss3_tank_x_store(state, r->r3, r4k_store24(a));
  r->r3 = vss3_tank_advance(r->r3, -r->n3, r->m3);
  r->r4 += (uint32_t)r->n4;
  if ((flags & 0x80) == 0) {
    vss3_tank_x_store(state, 0x13, r4k_store24(b));
    vss3_tank_x_store(state, r->r3++, (int32_t)r->r5);
    b = 0;
  } else {
    r->x1 = r4k_store24(a);
    vss3_tank_y_store(state, r->r5, r4k_store24(b));
    r->r5 = vss3_tank_advance(r->r5, -1, r->m5);
    b = r4k_acc56(b + vss3_tank_extend56(r->y1));
    a = r4k_mpy(r->x1, r->x0);
    r->r1 = vss3_tank_advance(r->r1, -1, r->m1);
    vss3_tank_y_store(state, r->r1, r4k_store24(b));
    vss3_tank_y_store(state, r->r5++, r->x0);
    vss3_tank_y_store(state, r->r5, r4k_store24(a));
    vss3_tank_x_store(state, r->r3++, (int32_t)r->r5);
    vss3_tank_x_store(state, r->r3++, r4k_store24(a));
    vss3_tank_x_store(state, r->r3++, r->x0);
  }
  r->a = a;
  r->b = b;
}

static inline void vss3_tank_rotate_read(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r,
                                         bool y0, bool y1, bool y2, bool last) {
  const uint32_t h0 = vss3_tank_advance(r->r0, r->n0, r->m0),
                 h1 = vss3_tank_advance(r->r1, r->n1, r->m1),
                 h2 = vss3_tank_advance(r->r2, r->n2, r->m2);
  r->x0 = vss3_tank_load(state, y0, h0);
  r->x1 = vss3_tank_load(state, y1, h1);
  r->y0 = vss3_tank_load(state, y2, h2);
  r->n0 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  r->n1 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  if (!last)
    r->n2 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  vss3_tank_x_store(state, r->r7++, r->x0);
  vss3_tank_x_store(state, r->r7++, r->x1);
  vss3_tank_x_store(state, r->r7++, r->y0);
}

static inline void vss3_tank_rotate_write(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r,
                                          bool y0, bool y1, bool last) {
  r->x0 = vss3_tank_x(state, r->r7++);
  r->x1 = vss3_tank_x(state, r->r7);
  if (!last)
    r->r7++;
  const uint32_t h0 = vss3_tank_advance(r->r0, r->n0, r->m0),
                 h1 = vss3_tank_advance(r->r1, r->n1, r->m1);
  vss3_tank_store(state, y0, h0, r->x0);
  vss3_tank_store(state, y1, h1, r->x1);
  if (!last) {
    r->n0 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
    r->n1 = vss3_tank_y_pass(state, &r->r4, 1, r->m4);
  }
}

static inline void vss3_tank_terminal(r4k_vss3_state *state, r4k_vss3_postlattice_registers *r) {
  r4k_vss3_postlattice_registers regs = *r;
  const int32_t gain = vss3_tank_x(state, 0x10);
  const int32_t left = r4k_store24(r4k_mpy(vss3_tank_x(state, regs.r2), gain));
  const int32_t right =
      r4k_store24(r4k_mpy(vss3_tank_x(state, vss3_tank_advance(regs.r2, 1, regs.m2)), gain));
  regs.y1 = vss3_tank_x(state, vss3_tank_advance(regs.r2, 1, regs.m2));
  vss3_tank_x_store(state, 0x14, left);
  vss3_tank_x_store(state, 0x15, right);
  regs.m0 = regs.m1 = regs.m2 = 0x7fff;
  regs.r4 = vss3_tank_addr_x(state, regs.r6++);
  regs.r7 = vss3_tank_addr_x(state, regs.r6++);
  regs.r5 = vss3_tank_addr_x(state, regs.r6++);
  regs.r0 = vss3_tank_advance(vss3_tank_addr_y(state, regs.r5), 1, regs.m0);
  vss3_tank_y_store(state, regs.r5, (int32_t)regs.r0);
  regs.r1 = regs.r2 = regs.r0;
  regs.n0 = vss3_tank_y_pass(state, &regs.r4, 1, regs.m4);
  regs.n1 = vss3_tank_y_pass(state, &regs.r4, 1, regs.m4);
  regs.n2 = vss3_tank_y_pass(state, &regs.r4, 1, regs.m4);
  for (unsigned i = 0; i < 7; i++) {
    vss3_tank_rotate_read(state, &regs, false, false, false, false);
    vss3_tank_rotate_read(state, &regs, true, true, true, false);
  }
  vss3_tank_rotate_read(state, &regs, false, true, false, false);
  vss3_tank_rotate_read(state, &regs, true, false, true, true);
  for (unsigned i = 0; i < 7; i++) {
    vss3_tank_rotate_write(state, &regs, false, false, false);
    vss3_tank_rotate_write(state, &regs, true, true, false);
  }
  for (unsigned i = 0; i < 3; i++)
    vss3_tank_rotate_write(state, &regs, false, true, i == 2);
  regs.x0 = vss3_tank_x(state, regs.r6 + 4);
  regs.r6 += 5;
  const uint32_t destination = vss3_tank_addr_x(state, regs.r6);
  if (destination != 0) {
    regs.r3 = destination;
    for (unsigned i = 1; i <= 5; i++) {
      vss3_tank_y_store(state, regs.r3++, vss3_tank_x(state, regs.r6 + i));
    }
    vss3_tank_x_store(state, regs.r6, 0);
    regs.r6 += 6;
  }
  regs.a = vss3_tank_extend56(left);
  regs.b = vss3_tank_extend56(right);
  *r = regs;
}

static void vss3_tank_process(r4k_vss3_state *state, int64_t *a, int64_t *b,
                              const r4k_vss3_reflection_plan *plan) {
  r4k_vss3_postlattice_registers entry = {
      .a = *a,
      .b = *b,
      .m3 = 0xffffff,
      .m4 = 0xffffff,
      .m5 = 0xffffff,
      .m6 = 0xffffff,
  };
  vss3_tank_before_output(state, plan, &entry);
  vss3_tank_terminal(state, &entry);
  *a = entry.a;
  *b = entry.b;
}

void r4k_vss3_reflection_tail(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                              r4k_vss3_tail_registers *tail) {
  vss3_tail_reflections(state, plan, tail);
  vss3_tail_run(state, tail);
}

static void vss3_tank_reflection_core(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                                      r4k_vss3_postlattice_registers *r) {
  vss3_tank_input(state, r);
  vss3_tank_lattice(state, r);
  vss3_tank_postlattice(state, r);
  r4k_vss3_tail_registers tail;
  vss3_tank_to_tail(r, &tail);
  r4k_vss3_reflection_tail(state, plan, &tail);
  r->a = tail.a;
  r->b = tail.b;
  r->r2 = tail.r2;
  r->r6 = tail.r6;
  r->m1 = r->m7;
}

static void vss3_tank_before_output(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                                    r4k_vss3_postlattice_registers *r) {
  vss3_tank_reflection_core(state, plan, r);
  if (vss3_tank_addr_x(state, r->r6 - 1) == 0x5bc) {
    vss3_tank_modulation(state, r);
  } else {
    r->r6 = vss3_tank_advance(r->r6, r->n6, r->m6);
  }
}

static int64_t vss3_tail_acc(int32_t sample) {
  return (int64_t)r4k_s24((uint32_t)sample) * R4K_ACC_STEP;
}

static void vss3_tail_x_store(r4k_vss3_state *state, uint32_t address, int32_t sample) {
  if (address < R4K_VSS3_WORDS) {
    VSS3_WORD(state, false, address) = sample;
  }
}

static inline uint32_t vss3_tail_shift_line(uint32_t address, int32_t step) {
  if (step == 0x8000 || step == -0x8000) {
    return (address + (uint32_t)step) & 0xffffff;
  }
  return (address & 0xff8000) | ((address + (uint32_t)step) & 0x7fff);
}

static inline uint32_t vss3_tail_shift_pair(uint32_t address, int32_t step) {
  if (step == 2 || step == -2) {
    return address + (uint32_t)step;
  }
  return address ^ 1;
}

/* One tap of the 49 tap reflection schedule: the coefficient pointer walks by
 * one, the delay line steps by the word the previous tap read, and a scheduled
 * bit stores the accumulator that follows it. */
static inline void vss3_tail_tap(r4k_vss3_state *state, uint64_t bit,
                                 const r4k_vss3_reflection_plan *plan, r4k_vss3_tail_registers *t,
                                 uint32_t *delay, int32_t *step) {
  const uint32_t coefficient = t->r4++;
  t->a = r4k_mac(t->a, t->x0, t->y0);
  if ((plan->use_x & bit) != 0) {
    t->x0 = vss3_tank_x(state, *delay);
    t->y0 = vss3_tank_y(state, coefficient);
  } else {
    t->x0 = vss3_tank_x(state, coefficient);
    t->y0 = vss3_tank_y(state, *delay);
  }
  *delay = vss3_tail_shift_line(*delay, *step);
  *step = vss3_tank_y(state, t->r5++);
  if ((plan->save & bit) != 0) {
    int64_t *const result = (plan->save_b & bit) != 0 ? &t->b : &t->a;
    vss3_tail_x_store(state, t->r3++, r4k_store24(*result));
    *result = 0;
  }
}

static void vss3_tail_reflections(r4k_vss3_state *state, const r4k_vss3_reflection_plan *plan,
                                  r4k_vss3_tail_registers *tail) {
  r4k_vss3_tail_registers t = *tail;
  t.r5 = (uint32_t)vss3_tank_y(state, t.r4++) & 0xffffff;
  t.r3 = (uint32_t)vss3_tank_y(state, t.r4++) & 0xffffff;
  t.r2 = t.r1;
  t.n2 = vss3_tank_y(state, t.r5++);
  t.n0 = vss3_tank_y(state, t.r5++);
  t.n1 = vss3_tank_y(state, t.r5++);
  t.r4 = (uint32_t)vss3_tank_y(state, t.r4) & 0xffffff;
  t.r2 = vss3_tail_shift_line(t.r2, t.n2);
  t.n2 = vss3_tank_y(state, t.r5++);
  t.r0 = vss3_tail_shift_line(t.r0, t.n0);
  t.n0 = vss3_tank_y(state, t.r5++);
  t.r1 = vss3_tail_shift_line(t.r1, t.n1);
  t.n1 = vss3_tank_y(state, t.r5++);
  t.x0 = vss3_tank_x(state, t.r4++);
  t.y0 = vss3_tank_y(state, t.r2);
  t.r2 = vss3_tail_shift_line(t.r2, t.n2);
  t.n2 = vss3_tank_y(state, t.r5++);
  t.a = 0;
  t.b = 0;

  uint64_t bit = 1;
  for (unsigned group = 0; group < 16; ++group) {
    vss3_tail_tap(state, bit, plan, &t, &t.r0, &t.n0);
    vss3_tail_tap(state, bit << 1, plan, &t, &t.r1, &t.n1);
    vss3_tail_tap(state, bit << 2, plan, &t, &t.r2, &t.n2);
    bit <<= 3;
  }
  vss3_tail_tap(state, bit, plan, &t, &t.r0, &t.n0);
  *tail = t;
}

static inline int64_t vss3_tail_sum_reverb_lines(const r4k_vss3_state *state,
                                                 r4k_vss3_tail_registers *tail) {
  int64_t sum = r4k_mac(tail->a, r4k_s24((uint32_t)tail->x0), r4k_s24((uint32_t)tail->y0));
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r1));
  tail->r1 = vss3_tail_shift_line(tail->r1, tail->n1);
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r2));
  tail->r2 = vss3_tail_shift_line(tail->r2, tail->n2);
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r0));
  tail->r0 = vss3_tail_shift_line(tail->r0, tail->n0);
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r1));
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r2));
  sum = r4k_mac(sum, vss3_tank_x(state, tail->r4++), vss3_tank_y(state, tail->r0));
  return sum;
}

static inline int64_t vss3_tail_filter(r4k_vss3_state *state, uint32_t *cursor, uint32_t *coef,
                                       int32_t *history, int32_t sample, int32_t first_coef) {
  int64_t sum = r4k_mpy(*history, first_coef);
  vss3_tail_x_store(state, *cursor, sample);
  *cursor = vss3_tail_shift_pair(*cursor, 1);
  sum = r4k_mac(sum, sample, vss3_tank_y(state, (*coef)++));
  for (unsigned tap = 0; tap < 2; ++tap) {
    const int32_t saved = vss3_tank_x(state, *cursor);
    *cursor = vss3_tail_shift_pair(*cursor, tap == 1 ? -1 : 2);
    sum = r4k_mac(sum, saved, vss3_tank_y(state, (*coef)++));
  }
  const int32_t saved = vss3_tank_x(state, *cursor);
  *cursor = vss3_tail_shift_pair(*cursor, 2);
  /* S1 rounds at bit 23 and doubles accumulator-to-word transfers. */
  sum = r4k_round_word(2 * r4k_mac(sum, saved, vss3_tank_y(state, (*coef)++))) * (R4K_ACC_STEP / 2);
  *history = vss3_tank_x(state, *cursor);
  *cursor = vss3_tail_shift_pair(*cursor, -2);
  vss3_tail_x_store(state, *cursor, r4k_store24(2 * sum));
  *cursor = vss3_tail_shift_pair(*cursor, 2);
  return sum;
}

static void vss3_tail_run(r4k_vss3_state *state, r4k_vss3_tail_registers *tail) {
  r4k_vss3_tail_registers t = *tail;
  const int64_t sum = vss3_tail_sum_reverb_lines(state, &t);
  t.r1 = t.r3 + 2;
  if ((VSS3_WORD(state, false, 6) & 1) == 0) {
    t.r1 = vss3_tail_shift_pair(t.r1, 1);
  }
  --t.r3;
  t.r2 = (uint32_t)vss3_tank_y(state, t.r4++) & 0xffffff;
  int32_t s = r4k_store24(sum);
  int32_t history = vss3_tank_x(state, t.r1);
  int32_t c = vss3_tank_y(state, t.r4++);
  int64_t last = 0;
  for (unsigned stage = 0; stage < 4; ++stage) {
    const int64_t filtered = vss3_tail_filter(state, &t.r1, &t.r4, &history, s, c);
    const int32_t direct = vss3_tank_x(state, t.r3--);
    c = vss3_tank_y(state, t.r4++);
    last = r4k_acc56(2 * filtered + (vss3_tail_acc(direct) >> 1));
    s = vss3_tank_x(state, t.r3--);
    if (stage < 3) {
      vss3_tail_x_store(state, t.r2, r4k_store24(2 * last));
      t.r2 += stage != 2;
    }
  }
  int32_t w = vss3_tank_x(state, t.r2--);
  int32_t d = vss3_tank_y(state, t.r4++);
  int64_t a = r4k_mpy(c, w);
  c = vss3_tank_y(state, t.r4++);
  int64_t b = r4k_mpy(w, d);
  w = r4k_store24(2 * last);
  for (unsigned i = 0; i < 3; ++i) {
    d = vss3_tank_y(state, t.r4++);
    a = r4k_mac(a, c, w);
    c = vss3_tank_y(state, t.r4++);
    b = r4k_mac(b, d, w);
    w = vss3_tank_x(state, t.r2--);
  }
  b = r4k_mac(b, c, w);
  w = vss3_tank_x(state, t.r2++);
  b = r4k_acc56(4 * b);
  a = r4k_acc56(4 * r4k_mac(a, vss3_tank_y(state, t.r4++), w));
  const int32_t gain = vss3_tank_x(state, 8);
  t.a = r4k_mpy(gain, r4k_store24(a));
  t.b = r4k_mpy(gain, r4k_store24(b));
  vss3_tail_x_store(state, t.r2--, r4k_store24(t.b));
  vss3_tail_x_store(state, t.r2, r4k_store24(t.a));
  ++t.r6;
  *tail = t;
}

/* P:0x7BA..0xA3E: one interrupt. The aperture copy at P:0x84A has already
 * latched the previous block; the front end then runs the new one. */
void r4k_vss3_audio_block(r4k_vss3_state *state, const r4k_vss3_config *config, bool tank,
                          const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  vss3_config_update(state, config);
  VSS3_WORD(state, true, 0x000a) |= 1;
  vss3_front_reseed(state);
  vss3_front_input_dc(state, input);
  vss3_front_input_matrix(state);
  vss3_front_input_copy(state);
  vss3_front_input_gain(state);
  if ((VSS3_WORD(state, false, 0x16) & 1) != 0) {
    vss3_wet_kernel_double_rate(state, tank);
  } else {
    vss3_wet_kernel(state, tank);
    vss3_wet_kernel(state, tank);
  }
  vss3_front_mix(state);
  vss3_front_output_peak(state);
  vss3_front_output_filter(state);
  vss3_front_output_status(state);
  vss3_front_gain_ramp(state);
  VSS3_WORD(state, true, 0x000a) &= ~1;
}

/* --- configuration, processing and initialization ------------------------ */

static void vss3_config_coefficients(r4k_vss3_state *state, const r4k_vss3_config *config,
                                     bool first) {
  for (unsigned i = 0; i < R4K_VSS3_COEF_SPANS; ++i) {
    const r4k_vss3_coef_span *span = &r4k_vss3_coef_spans[i];
    const unsigned words = r4k_vss3_coef_words(span, config->sample_rate);
    for (unsigned j = 0; j < words; ++j) {
      const unsigned index = span->index + j;
      if (first || state->coef[index] != config->coef[index]) {
        VSS3_WORD(state, span->y, span->address + j) = config->coef[index];
      }
    }
  }
}

static void vss3_config_modulation(r4k_vss3_state *state, const r4k_vss3_config *config) {
  for (unsigned tap = 0; tap < R4K_VSS3_TAPS; ++tap) {
    state->delay[1][0x198001u + 32u * tap - 0x180000u] = config->ramp[tap];
    state->delay[1][0x198201u + 32u * tap - 0x180000u] = config->speed[tap];
  }
  for (unsigned side = 0; side < 2; ++side) {
    state->delay[1][0x1983c1u + 32u * side - 0x180000u] = config->stride[side];
  }
}

static void vss3_config_update(r4k_vss3_state *state, const r4k_vss3_config *config) {
  if (config == NULL || state->sample_rate == 0u || config->sample_rate != state->sample_rate) {
    return;
  }
  if (memcmp(config->coef, state->coef, sizeof config->coef) != 0) {
    vss3_config_coefficients(state, config, false);
    memcpy(state->coef, config->coef, sizeof config->coef);
  }
  const bool reseed = state->applied_mod_type != config->mod_type ||
                      memcmp(config->ramp, state->ramp, sizeof config->ramp) != 0;
  if (reseed) {
    /* Type edits reload the tap cursors even for types with the same phase profile. */
    state->applied_mod_type = config->mod_type;
    for (unsigned tap = 0; tap < R4K_VSS3_TAPS; ++tap) {
      const unsigned offset = 4 * tap;
      VSS3_WORD(state, false, 0x680 + offset) = config->coef[R4K_VSS3_MODULATION_GAIN + offset];
      VSS3_WORD(state, false, 0x681 + offset) = config->coef[R4K_VSS3_MODULATION_GAIN + offset + 1];
      for (unsigned i = 0; i < 3; ++i) {
        VSS3_WORD(state, true, 0x680 + offset + i) =
            config->coef[R4K_VSS3_MODULATION_SCHEDULE + offset + i];
      }
    }
  }
  if (reseed || memcmp(config->speed, state->speed, sizeof config->speed) != 0 ||
      memcmp(config->stride, state->stride, sizeof config->stride) != 0) {
    vss3_config_modulation(state, config);
    memcpy(state->ramp, config->ramp, sizeof config->ramp);
    memcpy(state->speed, config->speed, sizeof config->speed);
    memcpy(state->stride, config->stride, sizeof config->stride);
  }
  state->plan = config->plan;
}

static void vss3_settle(r4k_vss3_state *state, const r4k_vss3_config *config, unsigned blocks) {
  const int32_t silence[R4K_CHUNK_FRAMES * R4K_CHANNELS] = {0};
  for (unsigned block = 0; block < blocks; ++block) {
    r4k_vss3_audio_block(state, config, true, silence);
  }
}

/* One host block: the fresh aperture's wet streams, the two status streams
 * dropped. The chunk frame hands out the block before it. */
static void vss3_render(r4k_vss3_state *state, const r4k_vss3_config *config,
                        const int32_t input[R4K_CHUNK_FRAMES * R4K_CHANNELS],
                        int32_t output[R4K_CHUNK_FRAMES * R4K_CHANNELS]) {
  r4k_vss3_audio_block(state, config, true, input);
  int32_t aperture[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES];
  r4k_vss3_aperture_read(state, aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      output[R4K_CHANNELS * frame + channel] =
          r4k_s24((uint32_t)aperture[channel * R4K_CHUNK_FRAMES + frame]);
    }
  }
}

static void vss3_frame(r4k_vss3_state *state, const r4k_vss3_config *config,
                       const int32_t in[R4K_CHANNELS], int32_t out[R4K_CHANNELS]) {
  if (r4k_chunk_frame(&state->chunk, in, out)) {
    vss3_render(state, config, state->chunk.in, state->chunk.out);
  }
}

R4K_PROCESS_DEFINE(vss3, vss3_frame)

/* The state the firmware leaves after its overlay initialization: the pointer
 * words, the belt buffers, the DC filter coefficient and the system mixer's
 * trims. Preset words stay zero. */
static void vss3_reset(r4k_vss3_state *state) {
  memset(state, 0, sizeof *state);
  VSS3_WORD(state, false, 0x001a) = 0xffffff;
  VSS3_WORD(state, false, 0x001b) = 0x5101;
  VSS3_WORD(state, false, 0x001d) = INPUT_BELT;
  VSS3_WORD(state, false, 0x001e) = OUTPUT_BELT;
  VSS3_WORD(state, false, 0x0002) = INPUT_BELT;
  VSS3_WORD(state, false, 0x0003) = OUTPUT_BELT;
  VSS3_WORD(state, false, 0x001f) = COPY_HISTORY;
  VSS3_WORD(state, false, 0x0016) = 0x200;
  VSS3_WORD(state, false, 0x0017) = INTERNAL_STATE;
  VSS3_WORD(state, false, 0x0018) = RESAMPLE_A;
  VSS3_WORD(state, false, 0x0019) = RESAMPLE_B;
  VSS3_WORD(state, false, 0x0125) = 0;
  VSS3_WORD(state, false, 0x0126) = 0x180000;
  VSS3_WORD(state, false, 0x0020) = 0x480;
  VSS3_WORD(state, false, 0x0390) = 0x00bac7;
  VSS3_WORD(state, false, 0x0391) = 0xac0000;
  VSS3_WORD(state, false, 0x0392) = 0;
  VSS3_WORD(state, false, 0x0393) = 0x001234;
  VSS3_WORD(state, true, 0x0005) = 0xfff76c;
  VSS3_WORD(state, true, 0x04b4) = 0x0b2d9d;
  VSS3_WORD(state, true, 0x04b5) = 0x361963;
  for (unsigned i = 0; i < 4; ++i) {
    VSS3_WORD(state, true, 0x0498 + i) = 0x800000;
  }
  for (unsigned i = 0; i < 0x10; ++i) {
    VSS3_WORD(state, true, 0x0470 + i) = VSS3_WORD(state, true, 0x0480 + i);
  }
  const int32_t input_trim = r4k_swf_trim(0.6f);
  const int32_t output_trim = r4k_swf_trim(-1.2f);
  for (unsigned channel = 0; channel < 2; ++channel) {
    VSS3_WORD(state, true, 0x498 + channel) = input_trim;
    VSS3_WORD(state, true, 0x49a + channel) = output_trim;
  }
  VSS3_WORD(state, true, 0x49c) = -0x800000;
  VSS3_WORD(state, true, 0x4c8) = 0x0f9e4a;
}

void r4k_vss3_state_init(r4k_vss3_state *state, const r4k_vss3_config *config) {
  if (state == NULL || config == NULL || !r4k_rate_supported(config->sample_rate)) {
    return;
  }
  vss3_reset(state);
  vss3_config_coefficients(state, config, true);
  vss3_config_modulation(state, config);
  for (unsigned i = 0; i < sizeof r4k_tables_vss3_sine / sizeof *r4k_tables_vss3_sine; ++i) {
    VSS3_WORD(state, true, 0x500 + i) = r4k_s24(r4k_tables_vss3_sine[i]);
  }
  state->plan = config->plan;
  memcpy(state->coef, config->coef, sizeof state->coef);
  memcpy(state->ramp, config->ramp, sizeof state->ramp);
  memcpy(state->speed, config->speed, sizeof state->speed);
  memcpy(state->stride, config->stride, sizeof state->stride);
  state->sample_rate = config->sample_rate;
  state->applied_mod_type = config->mod_type;
  state->cleared = true;
  vss3_settle(state, config, STARTUP_BLOCKS);
  state->chunk = (r4k_chunk){0};
  int32_t aperture[R4K_VSS3_STREAMS * R4K_CHUNK_FRAMES];
  r4k_vss3_aperture_read(state, aperture);
  for (unsigned frame = 0; frame < R4K_CHUNK_FRAMES; ++frame) {
    for (unsigned channel = 0; channel < R4K_CHANNELS; ++channel) {
      state->chunk.out[R4K_CHANNELS * frame + channel] =
          r4k_s24((uint32_t)aperture[channel * R4K_CHUNK_FRAMES + frame]);
    }
  }
}
