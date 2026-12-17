/* Two live checks of Multi-Shift's deglitch, on the unmodified board: the 6809
 * runs program 116 and real DSP3 searches its window while DSP1 and DSP2 shift.
 *
 * run_handoff: every time DSP3 publishes the lag it found, the shifter of that
 * side must hold that exact word as its splice length, and when the tap
 * distance leaves the window it must move by that word, restarting the
 * crossfade there.
 *
 * run_search: the library's analyzer must pick DSP3's own lag from the window
 * DSP3 actually gathered. Its `$0D80` corner holds the decimated words it
 * accumulated, a 16-word delay block a frame, so the check feeds those words
 * back through the library's decimation and correlation instead of replaying a
 * delay snapshot, which no single instant of the live board holds.
 */
#include "h35k_cosim.h"
#include "h35k_firmware.h"
#include "h35k_multishift.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIVE_BOOT_FRAMES (5 * 44100)
#define LIVE_FRAMES 150000
#define LIVE_SEARCH_FRAMES 120000
#define LIVE_BLOCK 500
#define LIVE_SETTLE 4000
#define LIVE_REPORT_MAX 8
#define LIVE_NEED_PUBLISHES 8u
#define LIVE_NEED_EDGES 3u
#define LIVE_NEED_READS 1000u

/* DSP program addresses. Each is the instruction named beside it, and the hook
 * runs before it, so the words the instructions before it wrote are read. */
enum {
  LIVE_READ_L = 0x08FE, /* past DSP1's IN $10,PA1 */
  LIVE_READ_R = 0x090E, /* past DSP2's IN $10,PA3 */
  LIVE_LOW_L = 0x092B,  /* DSP1's low-edge block, before it moves $1C */
  LIVE_LOW_L_END = 0x0935, /* past DSP1's SACL $1C */
  LIVE_HIGH_L = 0x093D,
  LIVE_HIGH_L_END = 0x0944,
  LIVE_LOW_R = 0x092E,
  LIVE_LOW_R_END = 0x0938,
  LIVE_HIGH_R = 0x0940,
  LIVE_HIGH_R_END = 0x0947,
  LIVE_PUBLISH_L = 0x098B, /* DSP3's OUT $57,PA1 */
  LIVE_PUBLISH_R = 0x099B, /* DSP3's OUT $58,PA3 */
  LIVE_GATHER = 0x0AC5,
  LIVE_ANALYZE = 0x0B6F
};

enum {
  LIVE_RATE = 0x50, /* and $51 for DSP2's shifter */
  LIVE_DIST = 0x1C,
  LIVE_XFADE = 0x23,
  LIVE_SPLICE = 0x10,
  LIVE_SHORTEST = 0x46,
  LIVE_SPLICE_LENGTH = 0x48,
  LIVE_WINDOW_LOW = 0x52, /* DSP1's; DSP2's is one up */
  LIVE_WINDOW_HIGH = 0x54,
  LIVE_LAG = 0x57, /* DSP3's left publish source; the right one is one up */
  LIVE_GATHERED = 0x0D80 /* DSP3's decimated window, the corner both sides share */
};

enum { LIVE_L_PITCH = 0, LIVE_R_PITCH = 3, LIVE_R_DEGLITCH = 35 };

typedef struct {
  int64_t published_at;
  int16_t published;
  unsigned publishes;
  unsigned consumed;
  int pending;
  unsigned off_nominal;
  unsigned reads;
  unsigned reads_before_any_publish;
  unsigned mismatched_reads;
  unsigned same_frame_handoffs;
  int64_t min_latency;
  int64_t max_latency;
  int64_t min_jump_age;
  int64_t max_jump_age;
  unsigned edges;
  unsigned bad_edges;
  int16_t edge_dist;
  int16_t edge_splice;
  int edge_low;
  int edge_open;
} live_side;

typedef struct {
  h35k_cosim *board;
  live_side side[2];
  unsigned off_grid_lags;
  unsigned mismatched_handoffs;
  unsigned reports;
} multishift_live;

static int16_t dsp_word(const h35k_cosim *board, int dsp, int address) {
  return (int16_t)h35k_cosim_dsp_data(board, dsp, address);
}

static int16_t magnitude(int16_t value) { return value < 0 ? (int16_t)-value : value; }

static void report(multishift_live *live, const char *what, unsigned side, int64_t frame, int got,
                   int want) {
  if (live->reports < LIVE_REPORT_MAX) {
    fprintf(stderr, "multishift: %s, side %u, frame %lld: %d, expected %d\n", what, side,
            (long long)frame, got, want);
  }
  ++live->reports;
}

/* The lag DSP3 publishes is the correlation's argmax: a lag on the fourth-sample
 * grid from the shortest lag up to the splice the host sent. */
static void observe_publish(multishift_live *live, unsigned side, int64_t frame) {
  live_side *state = &live->side[side];
  const int16_t lag = dsp_word(live->board, 3, LIVE_LAG + (int)side);
  const int16_t shortest = dsp_word(live->board, 3, LIVE_SHORTEST + (int)side);
  const int16_t splice = dsp_word(live->board, 3, LIVE_SPLICE_LENGTH + (int)side);
  const int16_t size = magnitude(lag);
  if (size < shortest || size >= splice || (size - shortest) % 4 != 0) {
    report(live, "published lag off the search grid", side, frame, size, splice);
    ++live->off_grid_lags;
  }
  if (size != splice) {
    ++state->off_nominal;
  }
  state->published = lag;
  state->published_at = frame;
  state->pending = 1;
  ++state->publishes;
}

static void observe_read(multishift_live *live, unsigned side, int64_t frame) {
  live_side *state = &live->side[side];
  const int16_t held = dsp_word(live->board, (int)side + 1, LIVE_SPLICE);
  ++state->reads;
  if (state->publishes == 0u) {
    ++state->reads_before_any_publish;
    return;
  }
  if (held != state->published) {
    report(live, "splice read differs from the last publication", side, frame, held,
           state->published);
    ++state->mismatched_reads;
    return;
  }
  if (state->pending != 0) {
    state->pending = 0;
    ++state->consumed;
    const int64_t latency = frame - state->published_at;
    if (latency < state->min_latency) {
      state->min_latency = latency;
    }
    if (latency > state->max_latency) {
      state->max_latency = latency;
    }
    if (latency == 0) {
      ++state->same_frame_handoffs;
    }
  }
}

static void observe_edge_open(multishift_live *live, unsigned side, int low, int64_t frame) {
  live_side *state = &live->side[side];
  const int window = low != 0 ? LIVE_WINDOW_LOW : LIVE_WINDOW_HIGH;
  const int16_t edge = dsp_word(live->board, (int)side + 1, window + (int)side);
  state->edge_dist = dsp_word(live->board, (int)side + 1, LIVE_DIST);
  state->edge_splice = dsp_word(live->board, (int)side + 1, LIVE_SPLICE);
  state->edge_low = low;
  state->edge_open = 1;
  const int outside = low != 0 ? state->edge_dist <= edge : state->edge_dist >= edge;
  if (outside == 0) {
    report(live, "tap distance jumped from inside its window", side, frame, state->edge_dist, edge);
    ++state->bad_edges;
  }
  if (state->publishes != 0u && state->edge_splice != state->published) {
    report(live, "the jump used a splice that was not published", side, frame, state->edge_splice,
           state->published);
    ++live->mismatched_handoffs;
  }
}

static void observe_edge_close(multishift_live *live, unsigned side, int64_t frame) {
  live_side *state = &live->side[side];
  if (state->edge_open == 0) {
    report(live, "an edge block ended without opening", side, frame, 0, 0);
    ++live->reports;
    ++state->bad_edges;
    return;
  }
  state->edge_open = 0;
  const int16_t moved = (int16_t)((uint16_t)dsp_word(live->board, (int)side + 1, LIVE_DIST) -
                                  (uint16_t)state->edge_dist);
  const int16_t wanted = (int16_t)(state->edge_low != 0 ? magnitude(state->edge_splice)
                                                        : -magnitude(state->edge_splice));
  if (moved != wanted) {
    report(live, "the jump moved the distance by another word", side, frame, moved, wanted);
    ++state->bad_edges;
  }
  if (dsp_word(live->board, (int)side + 1, LIVE_XFADE) != 0) {
    report(live, "the crossfade did not restart at the jump", side, frame,
           dsp_word(live->board, (int)side + 1, LIVE_XFADE), 0);
    ++state->bad_edges;
  }
  if (state->publishes != 0u) {
    const int64_t age = frame - state->published_at;
    if (age < state->min_jump_age) {
      state->min_jump_age = age;
    }
    if (age > state->max_jump_age) {
      state->max_jump_age = age;
    }
  }
  ++state->edges;
}

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  multishift_live *live = user;
  (void)tick;
  if (dsp == 3) {
    if (pc == LIVE_PUBLISH_L || pc == LIVE_PUBLISH_R) {
      observe_publish(live, pc == LIVE_PUBLISH_L ? 0u : 1u,
                      (int64_t)h35k_cosim_sample_index(live->board));
    }
    return;
  }
  if (dsp != 1 && dsp != 2) {
    return;
  }
  const unsigned side = (unsigned)(dsp - 1);
  const int left = dsp == 1;
  const int64_t frame = (int64_t)h35k_cosim_sample_index(live->board);
  if (pc == (left != 0 ? LIVE_READ_L : LIVE_READ_R)) {
    observe_read(live, side, frame);
  } else if (pc == (left != 0 ? LIVE_LOW_L : LIVE_LOW_R)) {
    observe_edge_open(live, side, 1, frame);
  } else if (pc == (left != 0 ? LIVE_HIGH_L : LIVE_HIGH_R)) {
    observe_edge_open(live, side, 0, frame);
  } else if (pc == (left != 0 ? LIVE_LOW_L_END : LIVE_LOW_R_END)) {
    observe_edge_close(live, side, frame);
  } else if (pc == (left != 0 ? LIVE_HIGH_L_END : LIVE_HIGH_R_END)) {
    observe_edge_close(live, side, frame);
  }
}

static h35k_cosim *open_program(int program) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.bio_phase = 90;
  config.nmi_period_samples = 64;
  h35k_cosim *board = h35k_cosim_create(&config);
  if (board == NULL || h35k_cosim_boot(board, LIVE_BOOT_FRAMES) != 0 ||
      h35k_cosim_load_program(board, program) < 0 ||
      h35k_cosim_host_ram(board, 0x600Au) != (uint16_t)program) {
    fprintf(stderr, "multishift: could not load unmodified program %d\n", program);
    h35k_cosim_destroy(board);
    return NULL;
  }
  return board;
}

/* A knob turn through the board's own NRPN path, then the frames the OS needs
 * to hand it to the DSPs. */
static int turn_knob(h35k_cosim *board, int parameter, int value) {
  return h35k_cosim_nrpn(board, parameter, value) == 0 &&
                 h35k_firmware_run_silence(board, LIVE_SETTLE) == 0
             ? 0
             : -1;
}

static int run_audio(h35k_cosim *board, unsigned frames, uint32_t seed) {
  static int16_t left[LIVE_BLOCK];
  static int16_t right[LIVE_BLOCK];
  for (unsigned start = 0; start < frames; start += LIVE_BLOCK) {
    const unsigned count = frames - start < LIVE_BLOCK ? frames - start : LIVE_BLOCK;
    for (unsigned i = 0; i < count; ++i) {
      seed = 1664525u * seed + 1013904223u;
      right[i] = (int16_t)(seed >> 16);
      left[i] = (int16_t)(seed >> 17);
    }
    if (h35k_cosim_run(board, left, right, NULL, NULL, count) != 0) {
      return -1;
    }
  }
  return 0;
}

static int side_ok(const multishift_live *live, unsigned side) {
  const live_side *state = &live->side[side];
  const int ok = state->publishes >= LIVE_NEED_PUBLISHES && state->edges >= LIVE_NEED_EDGES &&
                 state->reads >= LIVE_NEED_READS && state->off_nominal >= LIVE_NEED_EDGES &&
                 state->mismatched_reads == 0u && state->bad_edges == 0u &&
                 state->consumed + 1u >= state->publishes;
  printf("Multi-Shift side %u: %u splice searches published, %u read by the shifter, %u jumps "
         "applied, %u reads checked\n",
         side, state->publishes, state->consumed, state->edges,
         state->reads - state->reads_before_any_publish);
  printf("  hand-off %lld..%lld frames after the publication (%u in the same frame), jump "
         "%lld..%lld frames after it\n",
         (long long)state->min_latency, (long long)state->max_latency, state->same_frame_handoffs,
         (long long)state->min_jump_age, (long long)state->max_jump_age);
  return ok;
}

/* Both shifters an octave apart: the tap distance crosses its window once per
 * ~700 frames, so the board's own searches and jumps arrive often. */
static int run_handoff(void) {
  h35k_cosim *board = open_program(116);
  if (board == NULL) {
    return EXIT_FAILURE;
  }
  multishift_live live = {.board = board};
  for (unsigned side = 0; side < 2u; ++side) {
    live.side[side].min_latency = INT64_MAX;
    live.side[side].max_latency = INT64_MIN;
    live.side[side].min_jump_age = INT64_MAX;
    live.side[side].max_jump_age = INT64_MIN;
  }
  /* A 1200-cent edit leaves -2048 (0xF800) in the up-shifter's rate and 1024 in
   * the down-shifter's: one sample of window a frame either way. */
  if (turn_knob(board, LIVE_L_PITCH, 1200) != 0 || turn_knob(board, LIVE_R_PITCH, -1200) != 0 ||
      h35k_firmware_read_word(board, 0x70A6u) != 1200u ||
      (uint16_t)dsp_word(board, 1, LIVE_RATE) != 0xF800u ||
      (uint16_t)dsp_word(board, 2, LIVE_RATE + 1) != 0x0400u) {
    fprintf(stderr, "multishift: the pitch knobs did not land: page %u, rates %d and %d\n",
            h35k_firmware_read_word(board, 0x70A6u), dsp_word(board, 1, LIVE_RATE),
            dsp_word(board, 2, LIVE_RATE + 1));
    h35k_cosim_destroy(board);
    return EXIT_FAILURE;
  }
  h35k_cosim_set_dsp_hook(board, observe, &live);
  const int audio = run_audio(board, LIVE_FRAMES, 116u);
  h35k_cosim_destroy(board);
  const int ok = audio == 0 && live.off_grid_lags == 0u && live.mismatched_handoffs == 0u &&
                 side_ok(&live, 0u) != 0 && side_ok(&live, 1u) != 0;
  if (ok == 0) {
    fprintf(stderr, "multishift: %u lags off the grid, %u jumps off the hand-off\n",
            live.off_grid_lags, live.mismatched_handoffs);
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

typedef struct {
  h35k_cosim *board;
  h35k_multishift_state *state;
  h35k_multishift_config config;
  unsigned published;
  unsigned matched;
  unsigned off_nominal;
  unsigned reports;
  int16_t native;
  int gathered;
  int ready;
} search_live;

/* The library's analyzer on the window DSP3 gathered: `$0D80` holds its
 * decimated words, and each of them is the mean of four delay words. Writing
 * the word at all four addresses of its group, from the base the low-edge test
 * and a zero window_low select, makes the library's own decimation hand the
 * correlation exactly the array DSP3's did. */
static int16_t replay_search(search_live *live, unsigned side) {
  const int16_t splice = dsp_word(live->board, 3, LIVE_SPLICE_LENGTH);
  const int16_t span = (int16_t)(((splice >> 2) & ~0x1F) + 0x20);
  const unsigned total = (unsigned)(uint16_t)((splice + span) >> 2);
  const unsigned blocks = (total + 3u) / 4u;
  const unsigned words = blocks * 16u;
  const uint16_t write = 0x8000u;
  h35k_multishift_state *state = live->state;
  memset(&live->config, 0, sizeof live->config);
  for (unsigned s = 0; s < H35K_CHANNELS; ++s) {
    h35k_multishift_side_params *sp = &live->config.side[s];
    sp->window_high = 0x7FFF;
    sp->splice_samples = dsp_word(live->board, 3, LIVE_SPLICE_LENGTH + (int)s);
    sp->shortest = dsp_word(live->board, 3, LIVE_SHORTEST + (int)s);
    sp->deglitch = (uint8_t)(dsp_word(live->board, 3, LIVE_SPLICE_LENGTH + 2 + (int)s) != 0);
  }
  /* Both rates stay zero: the rate only steps the tap distance, and the search
   * runs on the frame the distance leaves the window's low edge. */
  /* Reset tap positions without losing the previous window's normalized tail. */
  int16_t work[H35K_MULTISHIFT_WORK_WORDS];
  if (live->published == 0u) {
    for (int i = 0; i < H35K_MULTISHIFT_WORK_WORDS; ++i) {
      work[i] = (int16_t)h35k_cosim_dsp_program(live->board, 3, LIVE_GATHERED + i);
    }
  } else {
    memcpy(work, state->search_work, sizeof work);
  }
  h35k_multishift_state_init(state, &live->config);
  memcpy(state->search_work, work, sizeof work);
  state->write_pos[side] = write;
  state->tap_dist[side] = 0;
  state->tap_frac[side] = 0;
  state->steady[side] = 1u;
  for (unsigned j = 0; j < words / 4u; ++j) {
    const int16_t gathered =
        (int16_t)h35k_cosim_dsp_program(live->board, 3, (int)LIVE_GATHERED + (int)j);
    for (unsigned k = 0; k < 4u; ++k) {
      state->delay[(uint16_t)(write - total * 4u + 4u * j + k)] = gathered;
    }
  }
  const int16_t in[H35K_CHANNELS] = {0, 0};
  int16_t out[H35K_CHANNELS];
  h35k_multishift_process_frame(state, &live->config, in, out);
  return magnitude(state->splice_jump[side]);
}

static void observe_search(void *user, int dsp, uint16_t pc, int64_t tick) {
  search_live *live = user;
  (void)tick;
  if (dsp != 3) {
    return;
  }
  if (pc == LIVE_GATHER) {
    live->gathered = 1;
  }
  /* The normalizer overwrites this window before the result is published. */
  if (pc == LIVE_ANALYZE && live->gathered != 0) {
    live->gathered = 0;
    live->native = replay_search(live, 0u);
    live->ready = 1;
  }
  if (pc != LIVE_PUBLISH_L || live->ready == 0) {
    return;
  }
  live->ready = 0;
  const int16_t published = magnitude(dsp_word(live->board, 3, LIVE_LAG));
  const int16_t nominal = dsp_word(live->board, 3, LIVE_SPLICE_LENGTH);
  const int16_t native = live->native;
  ++live->published;
  if (published != nominal) {
    ++live->off_nominal;
  }
  for (int i = 0; i < H35K_MULTISHIFT_WORK_WORDS; ++i) {
    const int16_t word = (int16_t)h35k_cosim_dsp_program(live->board, 3, LIVE_GATHERED + i);
    if (live->state->search_work[i] != word) {
      if (live->reports++ < LIVE_REPORT_MAX) {
        fprintf(stderr, "multishift: window %u at $%04X: native %d, DSP3 %d\n", live->published,
                LIVE_GATHERED + i, live->state->search_work[i], word);
      }
      return;
    }
  }
  if (native == published) {
    ++live->matched;
  } else if (live->reports < LIVE_REPORT_MAX) {
    fprintf(stderr, "multishift: search on the DSP3 window gave %d, the board published %d\n",
            native, published);
    ++live->reports;
  }
}

/* One shifter searching: with the right side's Deglitch off, DSP3's shared
 * `$0D80` corner holds only the left window. */
static int run_search(void) {
  h35k_cosim *board = open_program(116);
  if (board == NULL) {
    return EXIT_FAILURE;
  }
  search_live live = {.board = board, .state = calloc(1, sizeof *live.state)};
  if (live.state == NULL || turn_knob(board, LIVE_L_PITCH, 1200) != 0 ||
      turn_knob(board, LIVE_R_DEGLITCH, 0) != 0 || dsp_word(board, 3, LIVE_SHORTEST) <= 0 ||
      dsp_word(board, 3, LIVE_SPLICE_LENGTH) <= 0) {
    fprintf(stderr, "multishift: could not set one shifter searching\n");
    free(live.state);
    h35k_cosim_destroy(board);
    return EXIT_FAILURE;
  }
  h35k_cosim_set_dsp_hook(board, observe_search, &live);
  const int audio = run_audio(board, LIVE_SEARCH_FRAMES, 42u);
  h35k_cosim_destroy(board);
  free(live.state);
  printf("Multi-Shift search: %u windows gathered by DSP3, %u reproduced by the library, %u off "
         "the nominal splice\n",
         live.published, live.matched, live.off_nominal);
  if (audio != 0 || live.published < LIVE_NEED_PUBLISHES || live.matched != live.published ||
      live.off_nominal < LIVE_NEED_EDGES) {
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}

int main(void) {
  return run_handoff() == EXIT_SUCCESS && run_search() == EXIT_SUCCESS ? EXIT_SUCCESS
                                                                       : EXIT_FAILURE;
}
