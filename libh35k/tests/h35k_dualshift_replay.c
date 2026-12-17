#include "h35k_cosim.h"
#include "h35k_dualshift.h"
#include "h35k_dualshift_setup.h"

#include <stdio.h>
#include <stdlib.h>

#define JUMP_TIMEOUT 7000u

static const uint16_t k_jump_pc[2] = {0x09E0, 0x0A01};
static const uint16_t k_fade_pc[2] = {0x0971, 0x098E};
static const int k_base[2] = {0x13, 0x15};
static const int k_phase[2] = {0x15, 0x17};
static const int k_sample_a[2] = {0x18, 0x1A};
static const int k_first_blend_slot[2] = {368, 632};

typedef struct {
  const h35k_cosim *board;
  unsigned jumped;
  unsigned blended;
  int zero_lag;
} splice_trace;

static void observe_splice(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  if (dsp < 1 || dsp > 2) {
    return;
  }
  splice_trace *trace = user;
  const unsigned ch = (unsigned)(dsp - 1);
  if (pc == k_jump_pc[ch] &&
      (h35k_cosim_dsp_data(trace->board, dsp, 0x0D) == 0u) == trace->zero_lag) {
    trace->jumped |= 1u << ch;
  } else if (pc == k_fade_pc[ch]) {
    const uint16_t phase = h35k_cosim_dsp_data(trace->board, dsp, k_phase[ch]);
    const int a = k_sample_a[ch];
    if (phase > 0u && phase < 0x7FFFu &&
        h35k_cosim_dsp_data(trace->board, dsp, a) !=
            h35k_cosim_dsp_data(trace->board, dsp, a + 2)) {
      trace->blended |= 1u << ch;
    }
  }
}

static int16_t sample_word(uint16_t word) {
  return (int16_t)(word < 0x8000u ? (int)word : (int)word - 65536);
}

static int seed_replay(h35k_dualshift_state *native, const h35k_dualshift_config *config,
                       const h35k_cosim *board, int64_t start, int16_t prior_left) {
  h35k_dualshift_state_init(native, config);
  /* The first silent step enters the fade without depending on private stage values. */
  h35k_da_conversion unused[H35K_DA_MAX_CONVERSIONS];
  (void)h35k_dualshift_process_conversions(native, config, (const int16_t[2]){0}, unused);

  h35k_shift_core_state *core = &native->core;
  core->write_ptr = h35k_cosim_dsp_data(board, 1, 0x0F);
  core->left_write_prev = (uint16_t)(core->write_ptr + config->core.glide);
  core->right_write_ptr = h35k_cosim_dsp_data(board, 2, 0x10);
  core->prev_left_fb_in = prior_left;
  for (int addr = 0; addr < H35K_SHIFT_CORE_DELAY_WORDS; ++addr) {
    core->delay[addr] = sample_word(h35k_cosim_delay_word(board, addr));
  }
  for (int ch = 0; ch < 2; ++ch) {
    const int dsp = ch + 1;
    h35k_shift_core_voice *voice = &core->voice[ch];
    const int64_t edge = h35k_cosim_synth_next_edge(board, ch) - start;
    if (edge < 0 || edge >= H35K_DA_FRAME_EIGHTHS) {
      return -1;
    }
    voice->base = h35k_cosim_dsp_data(board, dsp, k_base[ch]);
    voice->phase = sample_word(h35k_cosim_dsp_data(board, dsp, k_phase[ch]));
    voice->splice_off = sample_word(h35k_cosim_dsp_data(board, dsp, 0x0D));
    voice->out[0] = sample_word(h35k_cosim_dsp_data(board, dsp, 0));
    voice->out[1] = sample_word(h35k_cosim_dsp_data(board, dsp, 1));
    voice->written = 0;
    voice->converter = (h35k_da_voice){.next = (int16_t)edge,
                                       .queued = sample_word(h35k_cosim_da_latch(board, ch)),
                                       .held = sample_word(h35k_cosim_da_converter(board, ch)),
                                       .needs_word = (uint8_t)h35k_cosim_da_need(board, ch)};
  }
  /* The DSP's saved output index predates the writes using the current pair. */
  for (size_t i = 0; i < h35k_cosim_da_event_count(board); ++i) {
    int64_t at;
    int ch;
    int16_t word;
    if (h35k_cosim_da_event(board, i, &at, &ch, &word) != 0 || ch < 0 || ch >= 2) {
      return -1;
    }
    if (at % H35K_DA_FRAME_EIGHTHS >= k_first_blend_slot[ch]) {
      ++core->voice[ch].written;
    }
  }
  return 0;
}

static int compare(const h35k_cosim *board, unsigned frame, int64_t start, unsigned lanes,
                   const h35k_da_conversion *native, size_t count, unsigned checked[2]) {
  if (h35k_cosim_conversion_count(board) != count) {
    fprintf(stderr, "dualshift replay frame %u: ROM %zu conversions, native %zu\n", frame,
            h35k_cosim_conversion_count(board), count);
    return -1;
  }
  for (size_t i = 0; i < count; ++i) {
    int64_t at;
    int ch;
    int16_t word;
    if (h35k_cosim_conversion(board, i, &at, &ch, &word) != 0 || ch < 0 || ch >= 2) {
      return -1;
    }
    const unsigned selected = lanes & (1u << (unsigned)ch);
    if (at - start != native[i].eighth || ch != native[i].channel ||
        (selected != 0u && word != native[i].word)) {
      fprintf(stderr, "dualshift replay frame %u: ROM (%lld, %d, %d), native (%u, %u, %d)\n", frame,
              (long long)(at - start), ch, word, (unsigned)native[i].eighth,
              (unsigned)native[i].channel, native[i].word);
      return -1;
    }
    if (selected != 0u && word != 0) {
      ++checked[ch];
    }
  }
  return 0;
}

static int replay_splices(h35k_cosim *board, splice_trace *trace, int program) {
  const int glitch = program == 611;
  /* On 102 stop before the next search. On 611 let the taps wrap through a full delay line. */
  const unsigned warmup = glitch ? H35K_SHIFT_CORE_DELAY_WORDS / 2u : 19000u;
  const unsigned replay_frames = glitch ? H35K_SHIFT_CORE_DELAY_WORDS : 128u;
  const unsigned limit = warmup + 2u * replay_frames + JUMP_TIMEOUT;
  const h35k_dualshift_setup_raw raw = {.left_mix = 100,
                                        .right_mix = 100,
                                        .left_pitch = 1200,
                                        .left_delay = glitch ? 0 : 25,
                                        .right_pitch = glitch ? -1200 : 700,
                                        .right_delay = glitch ? 0 : 25,
                                        .low_note = glitch ? 46 : 12,
                                        .high_note = glitch ? 0 : 2,
                                        .source = glitch ? 95 : 94,
                                        .sustain = 1};
  h35k_dualshift_config config;
  if (h35k_dualshift_setup_config(&raw, &config) != 0) {
    return -1;
  }
  for (int ch = 0; ch < 2; ++ch) {
    const int dsp = ch + 1;
    if (h35k_cosim_synth_word(board, ch) != config.core.synth_word[ch] ||
        h35k_cosim_dsp_data(board, dsp, 0x41) != (uint16_t)config.core.delay_target[ch] ||
        h35k_cosim_dsp_data(board, dsp, 0x42) != (uint16_t)config.core.splice_step[ch] ||
        h35k_cosim_dsp_data(board, dsp, 0x47) != config.core.glide) {
      fprintf(stderr, "dualshift replay: native config differs from program %d on channel %d\n",
              program, ch);
      return -1;
    }
  }

  h35k_dualshift_state native;
  int16_t prior_left = 0;
  unsigned lanes = 0, remaining = 0, replayed = 0, blended = 0, checked[2] = {0};
  for (unsigned f = 0; f < limit && replayed != 3u; ++f) {
    const int64_t start = (int64_t)h35k_cosim_sample_index(board) * H35K_DA_FRAME_EIGHTHS;
    if (remaining == 0u && f >= warmup) {
      lanes = trace->jumped & ~replayed;
      if (lanes != 0u) {
        if (seed_replay(&native, &config, board, start, prior_left) != 0) {
          return -1;
        }
        remaining = replay_frames;
      }
    }
    const uint32_t a = 1664525u * (f + 1u) + 1013904223u;
    const uint32_t b = 1664525u * a + 1013904223u;
    const int16_t in[2] = {(int16_t)((int)(a >> 16) - 32768), (int16_t)((int)(b >> 16) - 32768)};
    trace->jumped = 0;
    trace->blended = 0;
    h35k_cosim_clear_conversions(board);
    h35k_cosim_clear_da_events(board);
    if (h35k_cosim_run(board, &in[0], &in[1], NULL, NULL, 1u) != 0) {
      return -1;
    }
    prior_left = in[0];
    if (remaining != 0u) {
      h35k_da_conversion conversions[H35K_DA_MAX_CONVERSIONS];
      const size_t count = h35k_dualshift_process_conversions(&native, &config, in, conversions);
      if (compare(board, f, start, lanes, conversions, count, checked) != 0) {
        return -1;
      }
      blended |= trace->blended & lanes;
      if (--remaining == 0u) {
        replayed |= lanes;
      }
    }
  }
  const unsigned min_right = glitch ? replay_frames / 4u : replay_frames;
  if (replayed != 3u || blended != (glitch ? 0u : 3u) || checked[0] < replay_frames ||
      checked[1] < min_right) {
    fprintf(stderr, "dualshift replay: covered %#x, blended %#x, wet words %u/%u\n", replayed,
            blended, checked[0], checked[1]);
    return -1;
  }
  printf("dualshift %d: ROM timestamps and wet words matched for %u frames "
         "on each side (%u/%u nonzero words)\n",
         program, replay_frames, checked[0], checked[1]);
  return 0;
}

static int replay_program(int program) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 90;
  cfg.nmi_period_samples = 64;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  int ok = 0;
  if (board != NULL && h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) == 0 &&
      h35k_cosim_load_program(board, program) >= 0 && h35k_cosim_host_ram(board, 0x600Au) == 102u) {
    splice_trace trace = {.board = board, .zero_lag = program == 611};
    h35k_cosim_set_dsp_hook(board, observe_splice, &trace);
    ok = replay_splices(board, &trace, program) == 0;
    h35k_cosim_set_dsp_hook(board, NULL, NULL);
  }
  h35k_cosim_destroy(board);
  if (!ok) {
    fprintf(stderr, "dualshift %d: post-splice replay failed\n", program);
  }
  return ok;
}

int main(void) { return replay_program(102) && replay_program(611) ? EXIT_SUCCESS : EXIT_FAILURE; }
