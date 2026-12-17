#include "h35k_cosim.h"
#include "h35k_reverseshift.h"
#include "h35k_reverseshift_setup.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define LIVE_FRAMES (3u * H35K_DEVICE_RATE)

typedef struct {
  unsigned frame;
  int channel;
  int pitch;
} pitch_edit;

static const pitch_edit k_edits[] = {
    {42000u, 0, 700}, {43000u, 1, -900}, {72000u, 0, -1000}, {73000u, 1, 1100}};

typedef struct {
  int64_t at;
  int channel;
  int word;
  unsigned count;
} divide_write;

static void observe_write(void *user, int dsp, int port, uint16_t word, int64_t at) {
  if (dsp == 0 && port == 0) {
    divide_write *write = user;
    const int same_frame = at / H35K_DA_FRAME_EIGHTHS == write->at / H35K_DA_FRAME_EIGHTHS;
    *write =
        (divide_write){at, (word >> 12) & 1, word & 0x0FFF, same_frame ? write->count + 1u : 1u};
  }
}

static int start_rom(h35k_cosim *board) {
  if (h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) != 0 ||
      h35k_cosim_program_change(board, 104) != 0) {
    return -1;
  }
  /* The first steady-loop frame, before the two read heads have moved. */
  for (unsigned f = 0; f < H35K_DEVICE_RATE; ++f) {
    if (h35k_cosim_dsp_pc(board, 1) == 0x0901u && h35k_cosim_dsp_pc(board, 2) == 0x0902u) {
      return h35k_cosim_rate_mode(board) == 2 ? 0 : -1;
    }
    if (h35k_cosim_run(board, NULL, NULL, NULL, NULL, 1u) != 0) {
      return -1;
    }
  }
  return -1;
}

static int compare(const h35k_cosim *board, unsigned frame, int64_t start,
                   const h35k_da_conversion *native, size_t count, unsigned wet_off_grid[2]) {
  const size_t rom_count = h35k_cosim_conversion_count(board);
  if (rom_count != count) {
    fprintf(stderr, "reverseshift frame %u: ROM %zu conversions, native %zu\n", frame, rom_count,
            count);
    return -1;
  }
  for (size_t i = 0; i < count; ++i) {
    int64_t tick;
    int channel;
    int16_t word;
    if (h35k_cosim_conversion(board, i, &tick, &channel, &word) != 0) {
      return -1;
    }
    const int64_t eighth = tick - start;
    if (eighth != native[i].eighth || channel != native[i].channel || word != native[i].word) {
      fprintf(stderr, "reverseshift frame %u: ROM (%lld, %d, %d), native (%u, %u, %d)\n", frame,
              (long long)eighth, channel, word, (unsigned)native[i].eighth,
              (unsigned)native[i].channel, native[i].word);
      return -1;
    }
    if (eighth != 0 && word != 0 && channel >= 0 && channel < 2) {
      ++wet_off_grid[channel];
    }
  }
  return 0;
}

static int align_write(const divide_write *write, int64_t first, int period, int64_t end) {
  int64_t last = first;
  while (last + period < end) {
    last += period;
  }
  /* A frame-atomic edit cannot split the reloads inside one frame. */
  if (write->count != 1u || write->at >= end || (write->at >= first && write->at < last)) {
    fprintf(stderr, "reverseshift: cannot align channel %d divide write at %lld\n", write->channel,
            (long long)write->at);
    return -1;
  }
  return write->at < first && first < end;
}

static int run_audio(h35k_cosim *board, const divide_write *write) {
  h35k_reverseshift_setup_raw raw = {
      .left_mix = 100, .right_mix = 100, .left_length = 1399, .right_length = 1400, .sustain = 1};
  h35k_reverseshift_config config;
  h35k_reverseshift_state state;
  if (h35k_reverseshift_setup_config(&raw, &config) != 0) {
    return -1;
  }
  h35k_reverseshift_state_init(&state, &config);
  const int64_t origin = (int64_t)h35k_cosim_sample_index(board) * H35K_DA_FRAME_EIGHTHS;
  for (int ch = 0; ch < 2; ++ch) {
    if (h35k_cosim_synth_next_edge(board, ch) != origin ||
        h35k_cosim_synth_word(board, ch) != config.core.synth_word[ch]) {
      fprintf(stderr, "reverseshift: channel %d did not start at the expected converter phase\n",
              ch);
      return -1;
    }
  }

  int requested[2] = {0};
  unsigned wet_off_grid[2] = {0};
  unsigned edits_seen[2] = {0};
  unsigned in_frame = 0;
  uint32_t seed = 56u;
  size_t conversions = 0;
  size_t edit = 0;
  for (unsigned frame = 0; frame < LIVE_FRAMES; ++frame) {
    if (edit < sizeof k_edits / sizeof k_edits[0] && frame == k_edits[edit].frame) {
      const pitch_edit change = k_edits[edit++];
      requested[change.channel] = change.pitch;
      if (h35k_cosim_nrpn(board, 4 + 2 * change.channel, change.pitch) != 0) {
        return -1;
      }
    }
    const int64_t start = origin + (int64_t)frame * H35K_DA_FRAME_EIGHTHS;
    const int64_t edge[2] = {h35k_cosim_synth_next_edge(board, 0),
                             h35k_cosim_synth_next_edge(board, 1)};
    seed = seed * 1664525u + 1013904223u;
    const int16_t in[2] = {(int16_t)((int)(seed >> 17) - 16384),
                           (int16_t)((int)(seed & 0x7FFFu) - 16384)};
    h35k_cosim_clear_conversions(board);
    if (h35k_cosim_run(board, &in[0], &in[1], NULL, NULL, 1u) != 0) {
      return -1;
    }
    h35k_reverseshift_config next;
    const h35k_reverseshift_config *active = &config;
    const int has_write = write->count != 0 && write->at >= start;
    if (has_write) {
      const int ch = write->channel;
      const int same_frame = align_write(write, edge[ch], 4096 - config.core.synth_word[ch],
                                         start + H35K_DA_FRAME_EIGHTHS);
      int *const pitch[2] = {&raw.left_pitch, &raw.right_pitch};
      if (same_frame < 0 || *pitch[ch] == requested[ch]) {
        return -1;
      }
      if (edits_seen[ch] != 0u && (edge[ch] - start) % H35K_DA_FRAME_EIGHTHS == 0) {
        fprintf(stderr, "reverseshift frame %u: repeat edit on channel %d was on-grid\n", frame,
                ch);
        return -1;
      }
      *pitch[ch] = requested[ch];
      if (h35k_reverseshift_setup_config(&raw, &next) != 0 ||
          write->word != next.core.synth_word[ch]) {
        fprintf(stderr, "reverseshift frame %u: unexpected divide word %d on channel %d\n", frame,
                write->word, ch);
        return -1;
      }
      ++edits_seen[ch];
      if (same_frame) {
        active = &next;
        in_frame |= 1u << (unsigned)ch;
      }
    }
    h35k_da_conversion native[H35K_DA_MAX_CONVERSIONS];
    const size_t count = h35k_reverseshift_process_conversions(&state, active, in, native);
    if (compare(board, frame, start, native, count, wet_off_grid) != 0) {
      return -1;
    }
    if (has_write) {
      config = next;
    }
    conversions += count;
  }
  if (edits_seen[0] != 2u || edits_seen[1] != 2u || in_frame != 1u) {
    fprintf(stderr, "reverseshift: edits seen %u/%u, same-frame mask %#x\n", edits_seen[0],
            edits_seen[1], in_frame);
    return -1;
  }
  if (h35k_cosim_host_ram(board, 0x600Au) != 104u) {
    fprintf(stderr, "reverseshift: the host did not finish loading program 104\n");
    return -1;
  }
  if (wet_off_grid[0] < 1000u || wet_off_grid[1] < 1000u) {
    fprintf(stderr, "reverseshift: pitch edits did not produce enough off-grid audio\n");
    return -1;
  }
  printf("reverseshift: %zu ROM conversion words and timestamps matched over %u frames\n",
         conversions, LIVE_FRAMES);
  return 0;
}

int main(void) {
  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.bio_phase = 90;
  cfg.nmi_period_samples = 64;
  h35k_cosim *board = h35k_cosim_create(&cfg);
  divide_write write = {0};
  int ok = 0;
  if (board != NULL && start_rom(board) == 0) {
    h35k_cosim_set_global_hook(board, observe_write, &write);
    ok = run_audio(board, &write) == 0;
    h35k_cosim_set_global_hook(board, NULL, NULL);
  }
  h35k_cosim_destroy(board);
  if (!ok) {
    fprintf(stderr, "reverseshift: live ROM conversion check failed\n");
  }
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
