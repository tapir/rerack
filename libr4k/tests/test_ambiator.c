/* The Ambiator stage fixtures: the coefficient ramp, the decimator, the
 * interpolator, a line's diffusers, the tap mixer, the input filter and a whole
 * wet block at both rates, each replayed from the fixture. R4K_LIVE_REFERENCE
 * records the same cases in the emulator instead of reading them.
 */
#include "r4k_ambiator_internal.h"
#include "r4k_fixture_stream.h"

#ifdef R4K_LIVE_REFERENCE
#include "r4k_dsp.h"
#endif

#include <stdlib.h>
#include <string.h>

static const char fixture_magic[] = "R4KAM001";

struct r4k_dsp;

static int32_t next_word(uint32_t *state) {
  *state = 1664525u * *state + 1013904223u;
  return (int32_t)(*state >> 8);
}

static bool check_ramp(FILE *file, struct r4k_dsp *dsp) {
  enum { PASSES = 96, BASE = 0x200, SPEED = 0xa, THRESHOLD = 0xb, MODULO = 0xa, CURSOR = 0xb };
  (void)dsp;
  bool ok = true;
  const int32_t speeds[] = {0x66666, 0x1e8480, 0x7fffff};
  const int32_t thresholds[] = {0x15, 0x0a, 0xfffc00};
  uint32_t seed = 0x8ba98cbc;
  for (size_t scenario = 0; ok && scenario < sizeof(speeds) / sizeof(*speeds); ++scenario) {
    int32_t live[R4K_AMBIATOR_COEFS];
    uint16_t next = R4K_AMBIATOR_COEFS - 2;
    int32_t target[R4K_AMBIATOR_COEFS];
    for (unsigned i = 0; i < R4K_AMBIATOR_COEFS; ++i) {
      live[i] = next_word(&seed);
      target[i] = i % 4 == 0 ? live[i] + 1 : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, BASE + i, (uint32_t)target[i]);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, BASE + i, (uint32_t)live[i]);
#endif
    }
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, SPEED, (uint32_t)speeds[scenario]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, THRESHOLD, (uint32_t)thresholds[scenario]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, MODULO, R4K_AMBIATOR_COEFS - 1);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, CURSOR, BASE + next);
#endif
    for (size_t pass = 0; ok && pass < PASSES; ++pass) {
      const unsigned first = next;
      uint32_t expected_cursor = 0;
#ifdef R4K_LIVE_REFERENCE
      if (r4k_dsp_run_ambiator_ramp(dsp) != 0) {
        fputs("firmware did not finish Ambiator coefficient ramp\n", stderr);
        ok = false;
        break;
      }
      expected_cursor = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, CURSOR);
      if (expected_cursor < BASE || expected_cursor >= BASE + R4K_AMBIATOR_COEFS) {
        fputs("Ambiator coefficient ramp cursor out of bounds\n", stderr);
        ok = false;
        break;
      }
      expected_cursor -= BASE;
#endif
      const size_t index = scenario * PASSES + pass;
      r4k_ambiator_ramp_advance(live, &next, target, speeds[scenario], thresholds[scenario]);
      ok = r4k_fixture_check_word(file, "Ambiator ramp cursor", index, next, expected_cursor);
      for (unsigned i = 0; ok && i < R4K_AMBIATOR_RAMP_STEP; ++i) {
        const unsigned address = (first + i) % R4K_AMBIATOR_COEFS;
        uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
        word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, BASE + address);
#endif
        ok = r4k_fixture_check_word(file, "Ambiator ramp coefficient",
                                    index * R4K_AMBIATOR_RAMP_STEP + i,
                                    (uint32_t)live[address] & 0xffffffu, word);
      }
    }
  }
  return ok;
}

static bool check_decimator(FILE *file, struct r4k_dsp *dsp) {
  enum { PASSES = 125, HISTORY = 0x400, COEFFICIENTS = 0x394, INPUT = 0x740 };
  (void)dsp;
  const unsigned counts[] = {1, 110, 150, R4K_AMBIATOR_DECIMATOR_WORDS};
  uint32_t seed = 0xa13bb504;
  for (size_t scenario = 0; scenario < sizeof(counts) / sizeof(*counts); ++scenario) {
    int32_t history[R4K_AMBIATOR_DECIMATOR_WORDS] = {0};
    unsigned next = 0;
    int32_t taps[R4K_AMBIATOR_DECIMATOR_WORDS];
    for (unsigned i = 0; i < R4K_AMBIATOR_DECIMATOR_WORDS; ++i) {
      taps[i] = scenario == 0 ? 0x400000 : next_word(&seed);
      if (scenario == 2) {
        taps[i] /= 32;
      }
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, COEFFICIENTS + 1 + i, (uint32_t)taps[i]);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, HISTORY + i, 0);
#endif
    }
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, COEFFICIENTS, counts[scenario]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x0c, HISTORY);
#endif
    for (size_t pass = 0; pass < PASSES; ++pass) {
      int32_t input[4];
      for (unsigned i = 0; i < 4; ++i) {
        input[i] = pass % 3 == 0 ? 0x800000 + (int32_t)i : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
        r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, INPUT + 8 * (i / 2) + i % 2, (uint32_t)input[i]);
#endif
      }
      uint32_t expected = 0;
      uint32_t expected_cursor = 0;
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x02, INPUT);
      if (r4k_dsp_run_ambiator_decimator(dsp) != 0) {
        fputs("firmware did not finish Ambiator FIR decimator\n", stderr);
        return false;
      }
      expected = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 6);
      expected_cursor = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x0c) - HISTORY;
#endif
      const int32_t native = r4k_ambiator_decimate(history, &next, input, taps, counts[scenario]);
      const size_t index = scenario * PASSES + pass;
      if (!r4k_fixture_check_word(file, "Ambiator decimator output", index,
                                  (uint32_t)native & 0xffffffu, expected) ||
          !r4k_fixture_check_word(file, "Ambiator decimator cursor", index, next,
                                  expected_cursor)) {
        return false;
      }
    }
  }
  return true;
}

static bool check_interpolator(FILE *file, struct r4k_dsp *dsp) {
  enum { PASSES = 125, LEFT = 0x480, RIGHT = 0x500, COEFFICIENTS = 0x4c8, OUTPUT = 0x700 };
  (void)dsp;
  const unsigned counts[] = {1, 55, 75, R4K_AMBIATOR_INTERPOLATOR_WORDS};
  uint32_t seed = 0x8664ac4e;
  for (size_t scenario = 0; scenario < sizeof(counts) / sizeof(*counts); ++scenario) {
    int32_t history[R4K_CHANNELS][R4K_AMBIATOR_INTERPOLATOR_WORDS] = {{0}};
    unsigned next = 0;
    int32_t taps[2 * R4K_AMBIATOR_INTERPOLATOR_WORDS];
    for (unsigned i = 0; i < 2 * R4K_AMBIATOR_INTERPOLATOR_WORDS; ++i) {
      taps[i] = scenario == 0 ? 0x400000 / (int32_t)(1 + i) : next_word(&seed);
      if (scenario == 2) {
        taps[i] /= 64;
      }
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, COEFFICIENTS + 1 + i, (uint32_t)taps[i]);
#endif
    }
#ifdef R4K_LIVE_REFERENCE
    for (unsigned i = 0; i < R4K_AMBIATOR_INTERPOLATOR_WORDS; ++i) {
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, LEFT + i, 0);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, RIGHT + i, 0);
    }
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, COEFFICIENTS, counts[scenario]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x0d, LEFT);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x0e, RIGHT);
#endif
    for (size_t pass = 0; pass < PASSES; ++pass) {
      const int32_t wet[] = {pass % 3 == 0 ? 0x800000 : next_word(&seed), next_word(&seed)};
      // cppcheck-suppress constVariable -- live-reference build writes it
      uint32_t expected[4] = {0};
      // cppcheck-suppress constVariable -- live-reference build writes it
      uint32_t cursor[2] = {0};
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x03, OUTPUT);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x07, (uint32_t)wet[0]);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x08, (uint32_t)wet[1]);
      if (r4k_dsp_run_ambiator_interpolator(dsp) != 0) {
        fputs("firmware did not finish Ambiator FIR interpolator\n", stderr);
        return false;
      }
      for (unsigned i = 0; i < 4; ++i) {
        expected[i] = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, OUTPUT + 8 * (i / 2) + i % 2);
      }
      cursor[0] = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x0d) - LEFT;
      cursor[1] = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x0e) - RIGHT;
#endif
      int32_t output[4];
      r4k_ambiator_interpolate(history, &next, wet, taps, counts[scenario], output);
      const size_t index = scenario * PASSES + pass;
      for (unsigned i = 0; i < 4; ++i) {
        if (!r4k_fixture_check_word(file, "Ambiator interpolator output", 4 * index + i,
                                    (uint32_t)output[i] & 0xffffffu, expected[i])) {
          return false;
        }
      }
      if (!r4k_fixture_check_word(file, "Ambiator interpolator L cursor", index, next, cursor[0]) ||
          !r4k_fixture_check_word(file, "Ambiator interpolator R cursor", index, next, cursor[1])) {
        return false;
      }
    }
  }
  return true;
}

static bool check_diffuser(FILE *file, struct r4k_dsp *dsp) {
  (void)dsp;
  uint32_t seed = 0xa53c6c92;
  for (size_t trial = 0; trial < 256; ++trial) {
    const int32_t tap = trial % 4 == 0 ? 0x800000 : next_word(&seed);
    int32_t coefficients[4];
    int32_t delay[3];
    for (unsigned i = 0; i < 4; ++i) {
      coefficients[i] = trial % 4 == 0 ? 0x800000 + (int32_t)i : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x218 + i, (uint32_t)coefficients[i]);
#endif
    }
    for (unsigned i = 0; i < 3; ++i) {
      delay[i] = trial % 4 == 0 ? 0x7fffff : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      const uint32_t cell = 0x180000 + 0x400 * i;
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x10f + i, cell);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x10f + i, 0x1df);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, cell, (uint32_t)delay[i]);
#endif
    }
    // cppcheck-suppress constVariable -- live-reference build writes it
    uint32_t expected[3] = {0};
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x189000, (uint32_t)tap);
    if (r4k_dsp_run_ambiator_diffuser(dsp, expected) != 0) {
      fputs("firmware did not finish Ambiator diffuser\n", stderr);
      return false;
    }
#endif
    int32_t *cells[] = {&delay[0], &delay[1], &delay[2]};
    const uint64_t native = (uint64_t)r4k_ambiator_diffuse(tap, coefficients, cells);
    const uint32_t acc[] = {(uint32_t)(native & 0xffffffu), (uint32_t)((native >> 24) & 0xffffffu),
                            (uint32_t)((native >> 48) & 0xffu)};
    for (unsigned i = 0; i < 3; ++i) {
      uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
      word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x180000 + 0x400 * i);
#endif
      if (!r4k_fixture_check_word(file, "Ambiator diffuser accumulator", 3 * trial + i, acc[i],
                                  expected[i]) ||
          !r4k_fixture_check_word(file, "Ambiator diffuser delay", 3 * trial + i,
                                  (uint32_t)delay[i] & 0xffffffu, word)) {
        return false;
      }
    }
  }
  return true;
}

static bool check_tap_mix(FILE *file, struct r4k_dsp *dsp) {
  enum { TAPS = R4K_AMBIATOR_TAPS, MIXES = R4K_AMBIATOR_TAP_MIXES, PEAKS = MIXES - 1 };
  (void)dsp;
  uint32_t seed = 0x8acfa981;
  for (size_t trial = 0; trial < 256; ++trial) {
    int32_t taps[TAPS];
    int32_t gains[TAPS * MIXES];
    r4k_ambiator_taps state = {0};
    for (unsigned tap = 0; tap < TAPS; ++tap) {
      taps[tap] = trial % 4 == 0 ? 0x800000 : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      const uint32_t address = tap == 0 ? 0x189000 : 0x11a + 15 * (tap - 1);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address, (uint32_t)taps[tap]);
#endif
    }
    for (unsigned i = 0; i < TAPS * MIXES; ++i) {
      gains[i] = trial % 4 == 0 ? 0x800000 - (int32_t)(i % 2) : next_word(&seed);
      if (trial % 4 == 1) {
        gains[i] /= 32;
      }
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x334 + i, (uint32_t)gains[i]);
#endif
    }
    for (unsigned mix = 0; mix < PEAKS; ++mix) {
      state.peaks[mix] = trial % 4 == 1 ? 0x800000 : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x0d + mix, (uint32_t)state.peaks[mix]);
#endif
    }
    // cppcheck-suppress constVariable -- live-reference build writes it
    uint32_t wet[2] = {0};
    uint32_t feedback = 0;
#ifdef R4K_LIVE_REFERENCE
    if (r4k_dsp_run_ambiator_tap_mix(dsp) != 0) {
      fputs("firmware did not finish Ambiator tap mixer\n", stderr);
      return false;
    }
    wet[0] = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 7);
    wet[1] = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 8);
    feedback = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x10c);
#endif
    r4k_ambiator_mix_taps(&state, taps, gains);
    if (!r4k_fixture_check_word(file, "Ambiator tap left", trial,
                                (uint32_t)state.wet[0] & 0xffffffu, wet[0]) ||
        !r4k_fixture_check_word(file, "Ambiator tap right", trial,
                                (uint32_t)state.wet[1] & 0xffffffu, wet[1]) ||
        !r4k_fixture_check_word(file, "Ambiator tap feedback", trial,
                                (uint32_t)state.feedback & 0xffffffu, feedback)) {
      return false;
    }
    for (unsigned mix = 0; mix < PEAKS; ++mix) {
      uint32_t peak = 0;
#ifdef R4K_LIVE_REFERENCE
      peak = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x0d + mix);
#endif
      if (!r4k_fixture_check_word(file, "Ambiator tap peak", trial * PEAKS + mix,
                                  (uint32_t)state.peaks[mix] & 0xffffffu, peak)) {
        return false;
      }
    }
  }
  return true;
}

static bool check_filter(FILE *file, struct r4k_dsp *dsp) {
  (void)dsp;
  uint32_t seed = 0x94a95240u;
  r4k_ambiator_filter state;
  int32_t coefficients[R4K_AMBIATOR_FILTER_COEFFICIENTS];
  r4k_ambiator_filter_init(&state, 0x189000, 32);
  for (unsigned i = 0; i < R4K_AMBIATOR_FILTER_COEFFICIENTS; ++i) {
    coefficients[i] = next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x200 + i, (uint32_t)coefficients[i]);
#endif
  }
#ifdef R4K_LIVE_REFERENCE
  for (unsigned i = 0; i < 13; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x100 + i, (uint32_t)state.x[i]);
  }
  for (unsigned i = 0; i < 12; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x100 + i, (uint32_t)state.y[i]);
  }
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x0c, (uint32_t)state.hold);
#endif
  for (size_t trial = 0; trial < 256; ++trial) {
    const uint32_t left = (uint32_t)next_word(&seed);
    const uint32_t right = (uint32_t)next_word(&seed);
    uint32_t address = 0;
    uint32_t expected = 0;
    uint32_t hold = 0;
#ifdef R4K_LIVE_REFERENCE
    address = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x100);
    if (r4k_dsp_run_ambiator_filter(dsp, left, right) != 0) {
      fputs("firmware did not finish Ambiator input filter\n", stderr);
      return false;
    }
    expected = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, address);
    hold = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x0c);
#endif
    const r4k_ambiator_filter_output out =
        r4k_ambiator_filter_process(&state, coefficients, (int32_t)left, (int32_t)right);
    if (!r4k_fixture_check_word(file, "Ambiator filter address", trial, (uint32_t)out.address,
                                address) ||
        !r4k_fixture_check_word(file, "Ambiator filter output", trial,
                                (uint32_t)out.sample & 0xffffffu, expected) ||
        !r4k_fixture_check_word(file, "Ambiator filter peak", trial,
                                (uint32_t)state.hold & 0xffffffu, hold)) {
      return false;
    }
    for (unsigned i = 0; i < 13; ++i) {
      uint32_t x = 0;
      uint32_t y = 0;
#ifdef R4K_LIVE_REFERENCE
      x = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x100 + i);
      y = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0x100 + i);
#endif
      const size_t index = 13 * trial + i;
      if (!r4k_fixture_check_word(file, "Ambiator filter X state", index,
                                  (uint32_t)state.x[i] & 0xffffffu, x) ||
          (i < 12 && !r4k_fixture_check_word(file, "Ambiator filter Y state", index,
                                             (uint32_t)state.y[i] & 0xffffffu, y))) {
        return false;
      }
    }
  }
  return true;
}

static bool check_wet(FILE *file, struct r4k_dsp *dsp, bool half_rate) {
  enum { EXT = 0x180000, START = 0x200, WORDS = 31, BLOCKS = 96, BANK = 0x200 };
  (void)dsp;
  uint32_t seed = 0xb24e19c4;
  static r4k_ambiator_state state;
  memset(&state, 0, sizeof(state));
  state.input_start = START;
  r4k_ambiator_config config = {0};
  const int32_t fir[] = {0x40000, 0x80000, 0x180000, 0x180000, 0x80000, 0x40000};
  memcpy(config.fir, fir, sizeof(fir));
  config.fir_count = sizeof(fir) / sizeof(*fir);
  config.ramp_speed = 0x1e8480;
  config.ramp_threshold = 0xa;
  config.half_rate = half_rate;
  r4k_ambiator_filter_init(&state.input, START, WORDS);
  for (unsigned i = 0; i < START + WORDS; ++i) {
    state.arena[i] = next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, EXT + i, (uint32_t)state.arena[i]);
#endif
  }
  for (unsigned i = 0; i < R4K_AMBIATOR_LINES; ++i) {
    r4k_ambiator_line *line = &state.lines[i];
    line->lag = 1 + 2 * i;
#ifdef R4K_LIVE_REFERENCE
    const unsigned address = 0x10d + 15 * i;
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address, line->lag);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address + 1, EXT + START);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, address + 1, WORDS);
#endif
    for (unsigned j = 0; j < R4K_AMBIATOR_DIFFUSERS; ++j) {
      const unsigned start = 32 * i + (i % 3 == 0 ? 0 : 8 * j);
      const unsigned words = i % 4 == 0 ? 1 : 3 + j;
      const unsigned cursor = start + (i + j) % (words == 1 ? 2 : words);
      line->allpass[j] = (r4k_ambiator_delay){.start = start, .cursor = cursor, .words = words};
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address + 2 + j, EXT + cursor);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, address + 2 + j, words - 1);
#endif
    }
    for (unsigned j = 0; j < 10; ++j) {
      line->x[j] = next_word(&seed);
      line->y[j] = next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, address + 5 + j, (uint32_t)line->x[j]);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, address + 5 + j, (uint32_t)line->y[j]);
#endif
    }
  }
  for (unsigned i = 0; i < R4K_AMBIATOR_COEFS; ++i) {
    state.coef[i] = next_word(&seed) / 4;
    config.coef[i] = next_word(&seed) / 8;
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, BANK + i, (uint32_t)config.coef[i]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, BANK + i, (uint32_t)state.coef[i]);
#endif
  }
#ifdef R4K_LIVE_REFERENCE
  for (unsigned i = 0; i < 13; ++i) {
    const uint32_t x = (uint32_t)state.input.x[i] + (i == 1 ? EXT : 0);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x100 + i, x);
    if (i < 12) {
      const uint32_t y = (uint32_t)state.input.y[i] + (i == 0 ? EXT : 0);
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x100 + i, y);
    }
  }
  for (unsigned i = 0; i < R4K_AMBIATOR_TAP_MIXES; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0xc + i, 0);
  }
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 4, 0);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 9, half_rate ? 1 : 0);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0xa, (uint32_t)config.ramp_speed);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0xb, (uint32_t)config.ramp_threshold);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0xa, R4K_AMBIATOR_COEFS - 1);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0xb, BANK);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0xc, 0x400);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0xd, 0x480);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0xe, 0x500);
  for (unsigned i = 0; i < R4K_AMBIATOR_DECIMATOR_WORDS; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x400 + i, 0);
  }
  for (unsigned i = 0; i < R4K_AMBIATOR_INTERPOLATOR_WORDS; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x480 + i, 0);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x500 + i, 0);
  }
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x394, config.fir_count);
  r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x4c8, config.fir_count / 2);
  for (unsigned i = 0; i < config.fir_count; ++i) {
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_Y, 0x395 + i, (uint32_t)fir[i]);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x4c9 + i, (uint32_t)fir[i]);
  }
#endif
  for (size_t block = 0; block < BLOCKS; ++block) {
    int32_t input[R4K_AMBIATOR_WET_WORDS];
    int32_t output[R4K_AMBIATOR_WET_WORDS];
    for (unsigned i = 0; i < R4K_AMBIATOR_WET_WORDS; ++i) {
      input[i] = block % 9 == 0 ? 0 : next_word(&seed);
#ifdef R4K_LIVE_REFERENCE
      r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 0x740 + 8 * (i / 2) + i % 2, (uint32_t)input[i]);
#endif
    }
    uint32_t feedback = 0;
    uint32_t cursor = 0;
#ifdef R4K_LIVE_REFERENCE
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 2, 0x740);
    r4k_dsp_write(dsp, DSP56300_MEM_SPACE_X, 3, 0x700);
    if (r4k_dsp_run_ambiator_wet(dsp) != 0) {
      fputs("firmware did not finish Ambiator wet block\n", stderr);
      return false;
    }
    feedback = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x10c);
    cursor = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_Y, 0xb) - BANK;
#endif
    r4k_ambiator_wet_block(&state, &config, input, output);
    if (!r4k_fixture_check_word(file, "Ambiator wet feedback", block,
                                (uint32_t)state.mix.feedback & 0xffffffu, feedback) ||
        !r4k_fixture_check_word(file, "Ambiator wet ramp cursor", block, state.coef_next, cursor)) {
      return false;
    }
    for (unsigned i = 0; i < R4K_AMBIATOR_WET_WORDS; ++i) {
      uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
      word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, 0x700 + 8 * (i / 2) + i % 2);
#endif
      const size_t index = block * R4K_AMBIATOR_WET_WORDS + i;
      const char *stage =
          half_rate ? "Ambiator half-rate wet output" : "Ambiator full-rate wet output";
      if (!r4k_fixture_check_word(file, stage, index, (uint32_t)output[i] & 0xffffffu, word)) {
        return false;
      }
    }
  }
  for (unsigned i = 0; i < START + WORDS; ++i) {
    uint32_t word = 0;
#ifdef R4K_LIVE_REFERENCE
    word = r4k_dsp_read(dsp, DSP56300_MEM_SPACE_X, EXT + i);
#endif
    if (!r4k_fixture_check_word(file, "Ambiator wet delay", i, (uint32_t)state.arena[i] & 0xffffffu,
                                word)) {
      return false;
    }
  }
  return true;
}

static bool check(const char *fixture, const char *image) {
  struct r4k_dsp *dsp = NULL;
#ifdef R4K_LIVE_REFERENCE
  dsp = r4k_dsp_create(image);
  if (dsp == NULL || r4k_dsp_boot(dsp) != 0 || r4k_dsp_start(dsp) != 0) {
    r4k_dsp_destroy(dsp);
    fputs("could not start Ambiator firmware\n", stderr);
    return false;
  }
  FILE *file = fopen(fixture, "wb");
#else
  (void)image;
  FILE *file = fopen(fixture, "rb");
#endif
  bool ok = file != NULL && r4k_fixture_header(file, fixture_magic);
  if (!ok) {
    fprintf(stderr, "%s: invalid Ambiator fixture header\n", fixture);
  } else {
    ok = check_ramp(file, dsp) && check_decimator(file, dsp) && check_interpolator(file, dsp) &&
         check_diffuser(file, dsp) && check_tap_mix(file, dsp) && check_filter(file, dsp) &&
         check_wet(file, dsp, false) && check_wet(file, dsp, true) && r4k_fixture_end(file);
  }
  if (file != NULL && fclose(file) != 0) {
    ok = false;
  }
#ifdef R4K_LIVE_REFERENCE
  r4k_dsp_destroy(dsp);
#endif
  return ok;
}

int main(int argc, char **argv) {
#ifdef R4K_LIVE_REFERENCE
  if (argc != 3) {
    fprintf(stderr, "usage: %s dsp_image output_fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  return check(argv[2], argv[1]) ? EXIT_SUCCESS : EXIT_FAILURE;
#else
  if (argc != 2) {
    fprintf(stderr, "usage: %s fixture\n", argv[0]);
    return EXIT_FAILURE;
  }
  if (!check(argv[1], NULL)) {
    return EXIT_FAILURE;
  }
  puts("Ambiator fixture: individual stages and configured wet blocks match");
  return EXIT_SUCCESS;
#endif
}
