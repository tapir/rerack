#include "h35k_cosim.h"
#include "h35k_diatonicshift_setup.h"
#include "h35k_layeredshift_setup.h"
#include "h35k_patchfactory_setup.h"
#include "h35k_stutter_setup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { QUIET_FRAMES = 16384 };

#define DEFAULT_VALUE(name, member, label, min, max, value) .member = (value),

static int check_layered_delays(h35k_cosim *board) {
  static const int delays[][2] = {{30, 40}, {40, 30}, {30, 41}, {41, 30}};
  for (unsigned j = 0; j < sizeof delays / sizeof delays[0]; ++j) {
    h35k_layeredshift_setup_raw raw = {H35K_LAYEREDSHIFT_SETUP_KNOBS(DEFAULT_VALUE)};
    raw.left_delay = delays[j][0];
    raw.right_delay = delays[j][1];
    h35k_layeredshift_config config;
    if (h35k_layeredshift_setup_config(&raw, &config) != 0 ||
        h35k_cosim_nrpn(board, 5, raw.left_delay) != 0 ||
        h35k_cosim_nrpn(board, 7, raw.right_delay) != 0 ||
        h35k_cosim_run(board, NULL, NULL, NULL, NULL, QUIET_FRAMES) != 0) {
      return -1;
    }
    const int split = h35k_cosim_dsp_data(board, 3, 0x27) != 0;
    if (config.core.stereo_deglitch_both != split ||
        config.core.deglitch_offset[0] != h35k_cosim_dsp_data(board, 3, 0x20) ||
        config.core.deglitch_offset[1] != h35k_cosim_dsp_data(board, 3, 0x25)) {
      fprintf(stderr, "layeredshift: wrong analysis windows at %d/%d ms\n", raw.left_delay,
              raw.right_delay);
      return -1;
    }
  }
  printf("layeredshift: shared and separate DSP3 windows match at 10 and 11 ms in both orders\n");
  return 0;
}

static int check_quiet(const h35k_cosim *board, int program) {
  const int16_t silence[2] = {0};
  int16_t out[2];
  int left;
  int right = 0;
  if (program == 100) {
    const h35k_diatonicshift_setup_raw raw = {H35K_DIATONICSHIFT_SETUP_KNOBS(DEFAULT_VALUE)};
    h35k_diatonicshift_config config;
    h35k_diatonicshift_state state;
    if (h35k_diatonicshift_setup_config(&raw, &config) != 0) {
      return -1;
    }
    h35k_diatonicshift_state_init(&state, &config);
    for (unsigned i = 0; i < QUIET_FRAMES; ++i) {
      h35k_diatonicshift_process_frame(&state, &config, silence, out);
    }
    left = state.core.voice[0].active_splice;
    right = state.core.pitch_period;
    for (int ch = 0; ch < 2; ++ch) {
      if (state.core.voice[ch].synth_w != h35k_cosim_synth_word(board, ch)) {
        fprintf(stderr, "diatonicshift ch %d: synth %u, ROM %d\n", ch, state.core.voice[ch].synth_w,
                h35k_cosim_synth_word(board, ch));
        return -1;
      }
    }
  } else if (program == 101) {
    const h35k_layeredshift_setup_raw raw = {H35K_LAYEREDSHIFT_SETUP_KNOBS(DEFAULT_VALUE)};
    h35k_layeredshift_config config;
    h35k_layeredshift_state state;
    if (h35k_layeredshift_setup_config(&raw, &config) != 0) {
      return -1;
    }
    h35k_layeredshift_state_init(&state, &config);
    for (unsigned i = 0; i < QUIET_FRAMES; ++i) {
      h35k_layeredshift_process_frame(&state, &config, silence, out);
    }
    left = state.core.voice[0].active_splice;
    right = state.core.voice[1].active_splice;
  } else if (program == 111) {
    const h35k_patchfactory_setup_raw raw = {H35K_PATCHFACTORY_SETUP_KNOBS(DEFAULT_VALUE)};
    h35k_patchfactory_config config;
    h35k_patchfactory_state state;
    if (h35k_patchfactory_setup_config(&raw, &config) != 0) {
      return -1;
    }
    h35k_patchfactory_state_init(&state, &config);
    for (unsigned i = 0; i < QUIET_FRAMES; ++i) {
      h35k_patchfactory_process_frame(&state, &config, silence, out);
    }
    left = state.active_splice;
  } else if (program == 112) {
    const h35k_stutter_setup_raw raw = {H35K_STUTTER_SETUP_KNOBS(DEFAULT_VALUE)};
    h35k_stutter_config config;
    h35k_stutter_state state;
    if (h35k_stutter_setup_config(&raw, &config) != 0) {
      return -1;
    }
    h35k_stutter_state_init(&state, &config);
    for (unsigned i = 0; i < QUIET_FRAMES; ++i) {
      h35k_stutter_process_frame(&state, &config, silence, out);
    }
    left = state.voice[0].active_splice;
    right = state.voice[1].active_splice;
  } else {
    return 0;
  }

  const int pa1 = h35k_cosim_mailbox(board, 0);
  /* Patch Factory uses PA3 for noise, not tracking. */
  const int pa3 = program == 111 ? 0 : h35k_cosim_mailbox(board, 2);
  if (left != pa1 || right != pa3) {
    fprintf(stderr, "program %d: native tracker %d/%d, ROM %d/%d\n", program, left, right, pa1,
            pa3);
    return -1;
  }
  printf("program %d: tracker matches the quiet ROM after %d frames\n", program, QUIET_FRAMES);
  return 0;
}

typedef struct {
  int program;
  uint16_t start;
  uint16_t finish;
} tracker_case;

typedef struct {
  const h35k_cosim *board;
  const tracker_case *test;
  h35k_deglitch_history history;
  h35k_deglitch_params params;
  int16_t delay[65536];
  int16_t splice;
  int16_t pitch;
  int16_t period;
  int16_t fraction;
  unsigned base;
  unsigned words;
  unsigned windows;
  unsigned wraps;
  int started;
  int failed;
} tracker_trace;

static int16_t data(const tracker_trace *trace, int addr) {
  return (int16_t)h35k_cosim_dsp_data(trace->board, 3, addr);
}

static void begin_window(tracker_trace *trace) {
  const int diatonic = trace->test->program == 100;
  if (trace->windows == 0u) {
    /* The board is already running. Align once, then carry native state across all passes. */
    for (int i = 0; i < 2; ++i) {
      trace->history.input[i] = data(trace, 0x3B + i);
      trace->history.output[i] = data(trace, 0x3D + i);
    }
    for (int i = 0; i < H35K_DEGLITCH_WORK_WORDS; ++i) {
      trace->history.work[i] = (int16_t)h35k_cosim_dsp_program(trace->board, 3, 0x0C08 + i);
    }
    trace->splice = diatonic ? (int16_t)h35k_cosim_mailbox(trace->board, 0) : data(trace, 0x1E);
    trace->pitch = (int16_t)h35k_cosim_mailbox(trace->board, 2);
    trace->period = data(trace, 0x1C);
    trace->fraction = data(trace, 0x1D);
  }
  trace->params = (h35k_deglitch_params){
      .table_words = data(trace, 0x21),
      .shortest = data(trace, diatonic ? 0x25 : 0x22),
      .multiplier = data(trace, 0x23),
      .scale = data(trace, 0x24),
      .threshold = data(trace, 0x26),
      .floor_level = data(trace, 0x2D),
  };
  for (int i = 0; i < 5; ++i) {
    trace->params.filter[i] = data(trace, 0x28 + i);
  }
  trace->started = 1;
  trace->words = 0;
  trace->base = 0;
}

static void check_window(tracker_trace *trace) {
  const int program = trace->test->program;
  int16_t expected = data(trace, 0x1E);
  if (program == 100) {
    h35k_deglitch_analyze_diatonic(&trace->params, trace->delay, 0, &trace->history, &trace->splice,
                                   &trace->pitch);
    expected = (int16_t)h35k_cosim_mailbox(trace->board, 0);
    trace->failed = trace->pitch != h35k_cosim_mailbox(trace->board, 2);
  } else if (program == 103) {
    h35k_deglitch_analyze_stereo(&trace->params, trace->delay, 0, 0x8000, data(trace, 0x27),
                                 &trace->history, &trace->period, &trace->fraction, &trace->splice);
  } else {
    h35k_deglitch_analyze(&trace->params, trace->delay, 0, &trace->history, &trace->splice);
  }
  ++trace->windows;
  trace->failed |= trace->splice != expected;
  for (int i = 0; i < H35K_DEGLITCH_WORK_WORDS; ++i) {
    const int16_t word = (int16_t)h35k_cosim_dsp_program(trace->board, 3, 0x0C08 + i);
    if (trace->history.work[i] != word) {
      fprintf(stderr, "program %d window %u at $%04X: native %d, DSP3 %d\n", program,
              trace->windows, 0x0C08 + i, trace->history.work[i], word);
      trace->failed = 1;
      break;
    }
  }
  for (int i = 0; i < 2; ++i) {
    trace->failed |= trace->history.input[i] != data(trace, 0x3B + i) ||
                     trace->history.output[i] != data(trace, 0x3D + i);
  }
  if (trace->failed) {
    fprintf(stderr,
            "program %d window %u: splice %d vs %d, pitch %d vs %d, history %d/%d vs %d/%d\n",
            program, trace->windows, trace->splice, expected, trace->pitch,
            h35k_cosim_mailbox(trace->board, 2), trace->history.output[0], trace->history.output[1],
            data(trace, 0x3D), data(trace, 0x3E));
  }
}

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  tracker_trace *trace = user;
  (void)tick;
  if (dsp != 3 || trace->failed) {
    return;
  }
  const int stereo = trace->test->program == 103;
  if (pc == trace->test->start) {
    begin_window(trace);
  } else if (!trace->started) {
    return;
  } else if (stereo && pc == 0x0910) {
    trace->base = 0x8000u;
    trace->words = 0;
  } else if (pc == 0x0A20) {
    for (int i = 0; i < 64; ++i) {
      trace->delay[(uint16_t)(trace->base + 63u - trace->words - (unsigned)i)] =
          data(trace, 0x40 + i);
    }
    trace->words += 64;
  } else if (pc == (stereo ? 0x08A3 : 0x08A8) && data(trace, 0) < 0) {
    ++trace->wraps;
  } else if (pc == trace->test->finish && trace->words != 0u) {
    trace->started = 0;
    check_window(trace);
  }
}

static int check_windows(h35k_cosim *board, const tracker_case *test) {
  static const int levels[] = {0, 5,  10, 35,   80, 40,   130,   0,     2900, 0,
                               9, 15, 0,  9400, 0,  1800, 31100, 18000, 180,  4};
  enum { FRAMES = 10000 };
  int16_t left[FRAMES], right[FRAMES];
  tracker_trace trace = {.board = board, .test = test};
  h35k_cosim_set_dsp_hook(board, observe, &trace);
  for (unsigned j = 0; j < sizeof levels / sizeof levels[0] && !trace.failed; ++j) {
    const int stereo = test->program == 103;
    if (stereo && j == 14u && h35k_cosim_nrpn(board, 11, 1) != 0) {
      trace.failed = 1;
      break;
    }
    const int right_level = stereo && j >= 14u ? 65 : levels[j];
    for (unsigned i = 0; i < FRAMES; ++i) {
      left[i] = (int16_t)(levels[j] * sin(6.283185307179586 * i / 400));
      right[i] = (int16_t)(right_level * sin(6.283185307179586 * i / 340));
    }
    trace.failed |= h35k_cosim_run(board, left, right, NULL, NULL, FRAMES) != 0;
  }
  h35k_cosim_set_dsp_hook(board, NULL, NULL);
  if (test->program == 103 && !data(&trace, 0x27)) {
    return -1;
  }
  printf("program %d: %u ROM tracker windows, wrapped searches: %u\n", test->program, trace.windows,
         trace.wraps);
  return trace.failed || trace.windows < 100u || (test->program <= 103 && !trace.wraps) ? -1 : 0;
}

int main(void) {
  const tracker_case tests[] = {
      {100, 0x0832, 0x082E}, {101, 0x0844, 0x0875}, {102, 0x0844, 0x0875}, {103, 0x082E, 0x082C},
      {111, 0x083C, 0x086F}, {112, 0x0841, 0x0872}, {611, 0x0844, 0x0875},
  };
  int result = EXIT_SUCCESS;
  for (unsigned i = 0; i < sizeof tests / sizeof tests[0]; ++i) {
    const int program = tests[i].program;
    const int algorithm = program == 611 ? 102 : program;
    h35k_cosim_config cfg;
    h35k_cosim_config_default(&cfg);
    cfg.bio_phase = 90;
    cfg.nmi_period_samples = 64;
    h35k_cosim *board = h35k_cosim_create(&cfg);
    if (board == NULL || h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) != 0 ||
        h35k_cosim_load_program(board, program) < 0 ||
        h35k_cosim_host_ram(board, 0x600Au) != (uint16_t)algorithm ||
        h35k_cosim_run(board, NULL, NULL, NULL, NULL, QUIET_FRAMES) != 0 ||
        check_quiet(board, program) != 0 || check_windows(board, &tests[i]) != 0 ||
        (program == 101 && check_layered_delays(board) != 0)) {
      fprintf(stderr, "program %d: tracker check failed\n", program);
      result = EXIT_FAILURE;
    }
    h35k_cosim_destroy(board);
  }
  return result;
}
