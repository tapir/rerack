#include "h35k_cosim.h"
#include "h35k_dualshift.h"
#include "h35k_dualshift_setup.h"

#include <math.h>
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
  core->tracker_splice = sample_word(h35k_cosim_dsp_data(board, 3, 0x1E));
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
    voice->active_splice = (int16_t)h35k_cosim_mailbox(board, 2 * ch);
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

static int setup_program(int program, h35k_dualshift_config *config) {
  const int glitch = program == 611;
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
  return h35k_dualshift_setup_config(&raw, config);
}

typedef struct {
  unsigned requests;
  unsigned writes;
  int channel;
} tracker_trace;

static void observe_tracker(void *user, int dsp, uint16_t pc, int64_t tick) {
  (void)tick;
  tracker_trace *trace = user;
  if (dsp == 3 && pc == 0x08E2) {
    ++trace->requests;
  } else if (dsp == 3 && (pc == 0x0B4C || pc == 0x0B54)) {
    trace->channel = pc == 0x0B54;
    ++trace->writes;
  }
}

static int first_audio_frame(h35k_cosim *board) {
  for (unsigned f = 0;
       h35k_cosim_dsp_pc(board, 1) != 0x0902 || h35k_cosim_dsp_pc(board, 2) != 0x0902; ++f) {
    if (f >= 5u * H35K_DEVICE_RATE || h35k_cosim_run(board, NULL, NULL, NULL, NULL, 1) != 0) {
      return 0;
    }
  }
  return 1;
}

static int16_t glitch_tone(unsigned frame) {
  return (int16_t)(10000 * sin(6.283185307179586 * 110 * frame / H35K_DEVICE_RATE));
}

typedef struct {
  int16_t previous;
  unsigned jumps;
} crossing_trace;

static int check_step(crossing_trace *trace, unsigned frame, int16_t word, uint16_t base) {
  const int change = abs((int)word - trace->previous);
  trace->previous = word;
  /* Adjacent 110 Hz tone samples differ by at most ceil(10000 * 2pi * 110 / 44100).
   * The two writers are half a delay line apart. The converter can lag by one word. */
  if (frame >= H35K_SHIFT_CORE_DELAY_WORDS && change > 157) {
    if (((base + 1u) & 0x7FFFu) > 2u) {
      fprintf(stderr, "dualshift 611 frame %u: step %d away from writer, base %u\n", frame, change,
              base);
      return 0;
    }
    ++trace->jumps;
  }
  return 1;
}

static int check_crossings(h35k_cosim *board, const h35k_dualshift_config *config) {
  /* The real-time host reaches its main loop after audio has started. Restart
   * with its saved program to observe the first frame, not the end of boot. */
  if (h35k_cosim_reset(board) != 0 || !first_audio_frame(board)) {
    return 0;
  }
  h35k_dualshift_state native;
  h35k_dualshift_state_init(&native, config);
  crossing_trace rom[2] = {0}, lib[2] = {0};
  for (unsigned f = 0; f < 5u * H35K_SHIFT_CORE_DELAY_WORDS; ++f) {
    const int16_t tone = glitch_tone(f);
    const int16_t in[2] = {tone, tone};
    h35k_da_conversion events[H35K_DA_MAX_CONVERSIONS];
    h35k_cosim_clear_conversions(board);
    const size_t count = h35k_dualshift_process_conversions(&native, config, in, events);
    const int64_t start = (int64_t)h35k_cosim_sample_index(board) * H35K_DA_FRAME_EIGHTHS;
    if (h35k_cosim_run(board, in, in + 1, NULL, NULL, 1) != 0 ||
        h35k_cosim_conversion_count(board) != count || h35k_cosim_dsp_data(board, 3, 0x1E) != 0 ||
        native.core.tracker_splice != 0) {
      fprintf(stderr, "dualshift 611 frame %u: expected matching counts and a rejected search\n",
              f);
      return 0;
    }
    for (size_t i = 0; i < count; ++i) {
      int ch;
      int16_t word;
      int64_t at;
      if (h35k_cosim_conversion(board, i, &at, &ch, &word) != 0 || ch < 0 || ch >= 2 ||
          ch != events[i].channel || at - start != events[i].eighth ||
          !check_step(&rom[ch], f, word, h35k_cosim_dsp_data(board, ch + 1, k_base[ch])) ||
          !check_step(&lib[ch], f, events[i].word, native.core.voice[ch].base)) {
        return 0;
      }
    }
  }
  printf("dualshift 611: four delay wraps, real-time ROM %u/%u jumps at writers, native %u/%u\n",
         rom[0].jumps, rom[1].jumps, lib[0].jumps, lib[1].jumps);
  return rom[0].jumps == 8u && rom[1].jumps == 4u && lib[0].jumps == rom[0].jumps &&
         lib[1].jumps == rom[1].jumps;
}

static int run_glitch(h35k_cosim *board, int atomic) {
  h35k_dualshift_config config;
  if (setup_program(611, &config) != 0 || h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) != 0 ||
      !first_audio_frame(board)) {
    return 0;
  }
  tracker_trace trace = {0};
  const int16_t original = config.core.deglitch.threshold;
  int edited = 0;
  if (atomic) {
    h35k_cosim_set_atomic_host(board, 1);
    h35k_cosim_set_dsp_hook(board, observe_tracker, &trace);
  }
  h35k_dualshift_state native;
  h35k_dualshift_state_init(&native, &config);
  unsigned checked[2] = {0};
  const unsigned frames = 2u * H35K_SHIFT_CORE_DELAY_WORDS;
  for (unsigned f = 0; f < frames; ++f) {
    const int64_t start = (int64_t)h35k_cosim_sample_index(board) * H35K_DA_FRAME_EIGHTHS;
    const int16_t tone = glitch_tone(f);
    const int16_t in[2] = {tone, tone};
    h35k_da_conversion events[H35K_DA_MAX_CONVERSIONS];
    const h35k_deglitch_clock *clock = &native.core.tracker_clock;
    const int due = clock->wait == 0u && clock->collected == 0u ? clock->channel : -1;
    trace.channel = -1;
    h35k_cosim_clear_conversions(board);
    const size_t count = h35k_dualshift_process_conversions(&native, &config, in, events);
    if (h35k_cosim_run(board, in, in + 1, NULL, NULL, 1) != 0 ||
        compare(board, f, start, 3u, events, count, checked) != 0) {
      return 0;
    }
    const int wrong_source =
        due >= 0 && (uint16_t)clock->params.threshold != h35k_cosim_dsp_data(board, 3, 0x26);
    if (atomic && (wrong_source || due != trace.channel)) {
      fprintf(stderr, "dualshift 611 frame %u: native write %d, ROM %d, threshold %d/%u\n", f, due,
              trace.channel, clock->params.threshold, h35k_cosim_dsp_data(board, 3, 0x26));
      return 0;
    }
    /* A Source edit just after the request must miss this search, not the next one. */
    if (trace.requests == 1u && !edited) {
      if (h35k_cosim_nrpn(board, H35K_DUALSHIFT_SOURCE, 5) != 0) {
        return 0;
      }
      (void)h35k_deglitch_setup(46, 0, 5, &config.core.deglitch);
      edited = 1;
    }
  }
  printf("dualshift 611: %u frames from rest, %s, %u/%u nonzero words\n", frames,
         atomic ? "atomic Source edit" : "queued controls", checked[0], checked[1]);
  return checked[0] >= frames && checked[1] >= frames / 4u &&
         (!atomic || (edited && trace.writes > 100u &&
                      native.core.tracker_clock.params.threshold != original));
}

static int glitch_from_rest(int atomic) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 90;
  cfg.nmi_period_samples = 64;
  cfg.instant_host = 1;
  cfg.boot_program = 611;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  const int ok = board != NULL && run_glitch(board, atomic);
  h35k_cosim_destroy(board);
  return ok;
}

static int replay_splices(h35k_cosim *board, splice_trace *trace, int program) {
  const int glitch = program == 611;
  /* On 102 stop before the next search. On 611 let the taps wrap through a full delay line. */
  const unsigned warmup = glitch ? H35K_SHIFT_CORE_DELAY_WORDS / 2u : 19000u;
  const unsigned replay_frames = glitch ? H35K_SHIFT_CORE_DELAY_WORDS : 128u;
  const unsigned limit = warmup + 2u * replay_frames + JUMP_TIMEOUT;
  h35k_dualshift_config config;
  if (setup_program(program, &config) != 0) {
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

static int check_start(h35k_cosim *board, int program) {
  h35k_dualshift_config config;
  if (setup_program(program, &config) != 0 || h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) != 0 ||
      h35k_cosim_host_ram(board, 0x600Au) != 102u) {
    return 0;
  }
  h35k_dualshift_state native;
  h35k_dualshift_state_init(&native, &config);
  if (program == 102) {
    for (unsigned i = 0; i < 36000u; ++i) {
      const int16_t tone = (int16_t)(10000 * sin(6.283185307179586 * i / 400));
      const int16_t in[2] = {tone, tone};
      h35k_da_conversion events[H35K_DA_MAX_CONVERSIONS];
      (void)h35k_dualshift_process_conversions(&native, &config, in, events);
      if (h35k_cosim_run(board, in, in + 1, NULL, NULL, 1) != 0) {
        return 0;
      }
    }
    if (native.core.tracker_splice != 400 || h35k_cosim_dsp_data(board, 3, 0x1E) != 400 ||
        h35k_cosim_load_program(board, 611) < 0 || setup_program(611, &config) != 0) {
      return 0;
    }
  }
  if (h35k_cosim_synth_word(board, 1) != config.core.synth_word[1] ||
      h35k_cosim_dsp_data(board, 1, 0x41) != (uint16_t)config.core.delay_target[0]) {
    return 0;
  }

  /* Silence leaves the last successful search intact, even across a preset load. */
  for (unsigned i = 0; i < 32768u; ++i) {
    h35k_da_conversion events[H35K_DA_MAX_CONVERSIONS];
    (void)h35k_dualshift_process_conversions(&native, &config, (const int16_t[2]){0}, events);
  }
  if (h35k_cosim_run(board, NULL, NULL, NULL, NULL, 32768) != 0) {
    return 0;
  }
  const int held = h35k_cosim_dsp_data(board, 3, 0x1E);
  if (held != (program == 611 ? 0 : 400) || held != native.core.tracker_splice ||
      held != h35k_cosim_mailbox(board, 0) || held != h35k_cosim_mailbox(board, 2) ||
      held != native.core.voice[0].active_splice || held != native.core.voice[1].active_splice) {
    fprintf(stderr, "dualshift %d to 611: DSP3 %d (%d/%d), native %d (%d/%d)\n", program, held,
            h35k_cosim_mailbox(board, 0), h35k_cosim_mailbox(board, 2), native.core.tracker_splice,
            native.core.voice[0].active_splice, native.core.voice[1].active_splice);
    return 0;
  }
  printf("dualshift 611: %s, ROM and native hold %d samples\n",
         program == 611 ? "cold start" : "after 102", held);
  return program != 611 || check_crossings(board, &config);
}

static int saved_program(int program) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 90;
  cfg.nmi_period_samples = 64;
  cfg.boot_program = program;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  const int ok = board != NULL && check_start(board, program);
  h35k_cosim_destroy(board);
  return ok;
}

int main(void) {
  return glitch_from_rest(0) && glitch_from_rest(1) && saved_program(611) && saved_program(102) &&
                 replay_program(102) && replay_program(611)
             ? EXIT_SUCCESS
             : EXIT_FAILURE;
}
