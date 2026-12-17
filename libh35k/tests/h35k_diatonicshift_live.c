#include "h35k_cosim.h"
#include "h35k_diatonicshift_setup.h"
#include "h35k_firmware.h"

#include <stdio.h>
#include <stdlib.h>

#define LIVE_NOTE_CHANGE 12000u
#define LIVE_FRAMES 27000u

/* Diatonic's DSP3 overlay publishes the splice on PA1 at $0867 and republishes
 * PA3 at $0875 only when its second search passes peak selection and
 * refinement; either reject restarts the pass at its head and leaves PA3
 * holding the previous word. */
#define DSP3_OVERLAY 0x0312
#define DSP3_PEAK_REJECT 0x086D
#define DSP3_REFINE_REJECT 0x0871
#define DSP3_PASS_HEAD 0x082E

static const unsigned k_period[2] = {420, 500};

typedef struct {
  int64_t at;
  uint16_t word;
} bus_word;

typedef struct {
  int divide;
  bus_word write;
  int64_t next_edge;
  int64_t first_new_edge;
  unsigned pending_note;
  unsigned notes_at_new_rate;
  unsigned mid_period_writes;
  int64_t max_host_delay;
  int64_t max_edge_delay;
} synth_trace;

typedef struct {
  const h35k_cosim *board;
  const h35k_diatonicshift_config *config;
  bus_word published[2];
  bus_word read[2];
  synth_trace synth[2];
  unsigned note;
  int64_t note_read_at;
  int64_t max_read_age[2];
  unsigned updated_boxes;
  int mixed_note;
  unsigned mixed_retunes;
  uint16_t pc;
  int pass_pa1;
  unsigned peak_held;
  unsigned refine_held;
  int64_t held_at;
  int64_t stale_pa3_at;
  unsigned stale_pairs;
  bus_word stale_read[2];
  bus_word mixed_read[2];
  int recovery_word;
  int failed;
} pitch_trace;

static void observe_bus(void *user, int dsp, int port, uint16_t word, int64_t at) {
  pitch_trace *trace = user;
  if (dsp == 0 && port == 0) {
    const unsigned ch = (word >> 12) & 1u;
    bus_word *write = &trace->synth[ch].write;
    if (write->at >= 0) {
      fprintf(stderr, "diatonicshift: two writes to synth %u in one frame\n", ch);
      trace->failed = 1;
    }
    *write = (bus_word){at, word & 0x0FFFu};
  } else if ((dsp == 0 || dsp == 3) && (port == 1 || port == 3)) {
    const unsigned box = port == 1 ? 0u : 1u;
    if (dsp == 3) {
      if (port == 1) {
        trace->pass_pa1 = 1;
      } else {
        trace->held_at = -1;
        trace->stale_pa3_at = -1;
      }
      trace->published[box] = (bus_word){at, word};
      return;
    }
    const bus_word published = trace->published[box];
    if (published.at >= 0 && (published.at > at || word != published.word)) {
      fprintf(stderr, "diatonicshift: PA%d read %u, last publication %u\n", port, word,
              published.word);
      trace->failed = 1;
    }
    if (published.at >= 0 && word != trace->read[box].word) {
      trace->updated_boxes |= 1u << box;
      if (at - published.at > trace->max_read_age[box]) {
        trace->max_read_age[box] = at - published.at;
      }
    }
    trace->read[box] = (bus_word){at, word};
    if (box == 1) {
      if (trace->held_at >= 0 && at > trace->held_at) {
        trace->stale_pa3_at = at;
      }
      if (trace->recovery_word < 0 && trace->mixed_read[0].at >= 0 &&
          at > trace->mixed_read[0].at && published.at > trace->mixed_read[0].at &&
          word != trace->mixed_read[1].word) {
        trace->recovery_word = word;
      }
    } else if (trace->stale_pa3_at >= 0 && at > trace->stale_pa3_at &&
               trace->published[1].at <= trace->stale_pa3_at) {
      trace->stale_pairs++;
      trace->stale_read[0] = trace->read[0];
      trace->stale_read[1] = trace->read[1];
      trace->stale_pa3_at = -1;
    }
  }
}

/* The hook runs before each DSP3 instruction: a taken reject shows as $082E
 * straight after $086D or $0871, where the untaken path continues at $086F or
 * $0873. */
static void observe_dsp(void *user, int dsp, uint16_t pc, int64_t at) {
  pitch_trace *trace = user;
  if (dsp != 3) {
    return;
  }
  const int pass_head = pc == DSP3_PASS_HEAD;
  if (pass_head && (trace->pc == DSP3_PEAK_REJECT || trace->pc == DSP3_REFINE_REJECT) &&
      trace->pass_pa1 && trace->published[1].at >= 0 &&
      trace->published[1].at < trace->published[0].at) {
    if (trace->pc == DSP3_PEAK_REJECT) {
      trace->peak_held++;
    } else {
      trace->refine_held++;
    }
    trace->held_at = at * 8;
  }
  if (pass_head) {
    trace->pass_pa1 = 0;
  }
  trace->pc = pc;
}

static int16_t triangle(unsigned frame, unsigned period) {
  const unsigned x = frame % period;
  const unsigned rise = x < period / 2u ? x : period - x;
  return (int16_t)((int)(rise * 48000u / period) - 12000);
}

static int near_period(unsigned value, unsigned wanted, unsigned margin) {
  return value + margin >= wanted && value <= wanted + margin;
}

static int observe_note(pitch_trace *pitch, unsigned frame) {
  const unsigned note = h35k_firmware_read_word(pitch->board, 0x70E6u);
  if (note == pitch->note) {
    return 0;
  }
  const unsigned splice = pitch->read[0].word;
  const unsigned period = pitch->read[1].word;
  const unsigned divisor = splice > period && period != 0u ? (period / 4u + splice) / period : 0u;
  const unsigned expected = divisor != 0u ? splice * 10u / divisor : period * 10u;
  if (note != expected || pitch->read[1].at < 0 || pitch->read[0].at <= pitch->read[1].at) {
    fprintf(stderr, "diatonicshift frame %u: tracked note %u, expected %u after PA3 then PA1\n",
            frame, note, expected);
    return -1;
  }
  pitch->note = note;
  pitch->note_read_at = pitch->read[0].at;
  pitch->mixed_note = near_period(period, k_period[0], 1u) && near_period(splice, k_period[1], 1u);
  if (pitch->mixed_note) {
    if (pitch->read[1].at != pitch->stale_read[1].at ||
        pitch->read[0].at != pitch->stale_read[0].at) {
      fprintf(stderr,
              "diatonicshift frame %u: mixed pair %u/%u is not a held secondary search's pair\n",
              frame, splice, period);
      return -1;
    }
    pitch->mixed_read[0] = pitch->read[0];
    pitch->mixed_read[1] = pitch->read[1];
  }
  return 0;
}

static int apply_retune(pitch_trace *pitch, int ch) {
  synth_trace *trace = &pitch->synth[ch];
  const bus_word write = trace->write;
  trace->write.at = -1;
  if (write.word == trace->divide) {
    return 0;
  }
  int16_t expected[2];
  h35k_diatonicshift_synth_words(pitch->config, (int16_t)pitch->note, expected);
  if (write.word != expected[ch] || write.at >= trace->next_edge ||
      write.at < pitch->note_read_at) {
    fprintf(stderr,
            "diatonicshift: synth %d divide word %u at %lld, expected %d before edge %lld\n", ch,
            write.word, (long long)write.at, expected[ch], (long long)trace->next_edge);
    return -1;
  }
  const int mid_period = trace->next_edge - write.at < 4096 - trace->divide;
  trace->divide = write.word;
  trace->first_new_edge = trace->next_edge + 4096 - trace->divide;
  trace->pending_note = 0;
  for (unsigned note = 0; note < 2; ++note) {
    const unsigned period = k_period[note] * 10u;
    if (near_period(pitch->note, period, 10u)) {
      trace->pending_note = 1u << note;
      trace->mid_period_writes += mid_period ? 1u : 0u;
      if (pitch->mixed_note) {
        pitch->mixed_retunes |= 1u << (unsigned)ch;
      }
      const int64_t host_delay = write.at - pitch->note_read_at;
      if (host_delay > trace->max_host_delay) {
        trace->max_host_delay = host_delay;
      }
      const int64_t edge_delay = trace->first_new_edge - write.at;
      if (edge_delay > trace->max_edge_delay) {
        trace->max_edge_delay = edge_delay;
      }
    }
  }
  return 0;
}

static int observe_conversions(pitch_trace *pitch) {
  for (size_t i = 0; i < h35k_cosim_conversion_count(pitch->board); ++i) {
    int64_t edge;
    int ch;
    int16_t word;
    if (h35k_cosim_conversion(pitch->board, i, &edge, &ch, &word) != 0 || ch < 0 || ch >= 2) {
      return -1;
    }
    synth_trace *trace = &pitch->synth[ch];
    /* A write on the edge itself is too late for that reload. */
    if (trace->write.at >= 0 && trace->write.at < edge && apply_retune(pitch, ch) != 0) {
      return -1;
    }
    if (edge != trace->next_edge) {
      fprintf(stderr, "diatonicshift: ch %d conversion at %lld, expected %lld\n", ch,
              (long long)edge, (long long)trace->next_edge);
      return -1;
    }
    if (trace->pending_note != 0 && word != 0 && edge >= trace->first_new_edge) {
      trace->notes_at_new_rate |= trace->pending_note;
      trace->pending_note = 0;
    }
    trace->next_edge += 4096 - trace->divide;
  }
  const int64_t end = (int64_t)h35k_cosim_sample_index(pitch->board) * H35K_DA_FRAME_EIGHTHS;
  for (int ch = 0; ch < 2; ++ch) {
    if (pitch->synth[ch].next_edge < end) {
      fprintf(stderr, "diatonicshift: ch %d missing conversion at %lld\n", ch,
              (long long)pitch->synth[ch].next_edge);
      return -1;
    }
    if (pitch->synth[ch].write.at >= 0 && apply_retune(pitch, ch) != 0) {
      return -1;
    }
  }
  return 0;
}

static int check_overlay(const h35k_cosim *board) {
  const int tag = h35k_cosim_loaded_tag(board, 3);
  if (tag != DSP3_OVERLAY || h35k_cosim_dsp_program(board, 3, DSP3_PEAK_REJECT) != 0xFE00 ||
      h35k_cosim_dsp_program(board, 3, DSP3_PEAK_REJECT + 1) != DSP3_PASS_HEAD ||
      h35k_cosim_dsp_program(board, 3, DSP3_REFINE_REJECT) != 0xFE00 ||
      h35k_cosim_dsp_program(board, 3, DSP3_REFINE_REJECT + 1) != DSP3_PASS_HEAD) {
    fprintf(stderr, "diatonicshift: DSP3 overlay %#x has reject branches %#x/%#x\n", (unsigned)tag,
            (unsigned)h35k_cosim_dsp_program(board, 3, DSP3_PEAK_REJECT),
            (unsigned)h35k_cosim_dsp_program(board, 3, DSP3_REFINE_REJECT));
    return -1;
  }
  return 0;
}

static int check_retunes(h35k_cosim *board) {
  const h35k_diatonicshift_setup_raw raw = {.key = 0, .left_voice = 9, .right_voice = 11};
  h35k_diatonicshift_config config;
  if (h35k_cosim_nrpn(board, 35, 0) != 0 || h35k_firmware_run_silence(board, 4000) != 0 ||
      h35k_firmware_read_word(board, 0x70CCu) != 0u ||
      h35k_diatonicshift_setup_config(&raw, &config) != 0 || check_overlay(board) != 0) {
    return -1;
  }
  pitch_trace pitch = {.board = board,
                       .config = &config,
                       .note = h35k_firmware_read_word(board, 0x70E6u),
                       .note_read_at = -1,
                       .held_at = -1,
                       .stale_pa3_at = -1,
                       .recovery_word = -1};
  for (int ch = 0; ch < 2; ++ch) {
    pitch.published[ch].at = -1;
    pitch.read[ch] =
        (bus_word){-1, (uint16_t)h35k_firmware_read_word(board, ch == 0 ? 0x70E4u : 0x70E2u)};
    pitch.stale_read[ch].at = -1;
    pitch.mixed_read[ch].at = -1;
    pitch.synth[ch].divide = h35k_cosim_synth_word(board, ch);
    pitch.synth[ch].next_edge = h35k_cosim_synth_next_edge(board, ch);
    pitch.synth[ch].write.at = -1;
  }
  h35k_cosim_set_global_hook(board, observe_bus, &pitch);
  h35k_cosim_set_dsp_hook(board, observe_dsp, &pitch);
  for (unsigned f = 0; f < LIVE_FRAMES; ++f) {
    const int16_t in = triangle(f, k_period[f < LIVE_NOTE_CHANGE ? 0 : 1]);
    h35k_cosim_clear_conversions(board);
    if (h35k_cosim_run(board, &in, NULL, NULL, NULL, 1u) != 0 || pitch.failed ||
        observe_note(&pitch, f) != 0 || observe_conversions(&pitch) != 0) {
      pitch.failed = 1;
      break;
    }
  }
  h35k_cosim_set_global_hook(board, NULL, NULL);
  h35k_cosim_set_dsp_hook(board, NULL, NULL);
  const synth_trace *synth = pitch.synth;
  if (pitch.failed || pitch.updated_boxes != 3u || pitch.mixed_retunes != 3u ||
      synth[0].notes_at_new_rate != 3u || synth[1].notes_at_new_rate != 3u ||
      synth[0].mid_period_writes == 0u || synth[1].mid_period_writes == 0u) {
    fprintf(stderr,
            "diatonicshift: read coverage %#x, mixed estimates %#x, conversion coverage %#x/%#x, "
            "mid-period writes %u/%u\n",
            pitch.updated_boxes, pitch.mixed_retunes, synth[0].notes_at_new_rate,
            synth[1].notes_at_new_rate, synth[0].mid_period_writes, synth[1].mid_period_writes);
    return -1;
  }
  if (pitch.peak_held == 0u || pitch.refine_held == 0u || pitch.mixed_read[0].at < 0 ||
      pitch.recovery_word < 0 || !near_period((unsigned)pitch.recovery_word, k_period[1], 1u)) {
    fprintf(stderr,
            "diatonicshift: held rejects %u peak/%u refinement, stale pairs %u, mixed %u/%u, "
            "recovered %d\n",
            pitch.peak_held, pitch.refine_held, pitch.stale_pairs,
            (unsigned)pitch.mixed_read[0].word, (unsigned)pitch.mixed_read[1].word,
            pitch.recovery_word);
    return -1;
  }
  printf("diatonicshift: DSP3 overlay %#x held PA3 through %u peak and %u refinement rejects after "
         "a fresh PA1; %u stale pairs, mixed %u/%u, fresh PA3 %u recovered\n",
         (unsigned)DSP3_OVERLAY, pitch.peak_held, pitch.refine_held, pitch.stale_pairs,
         (unsigned)pitch.mixed_read[0].word, (unsigned)pitch.mixed_read[1].word,
         (unsigned)pitch.recovery_word);
  printf("diatonicshift: both notes reached both D/As; maximum delays in eighths of a DSP tick: "
         "PA1/PA3 to host read %lld/%lld, PA1 read to divide write %lld/%lld, "
         "write to first edge at new rate %lld/%lld\n",
         (long long)pitch.max_read_age[0], (long long)pitch.max_read_age[1],
         (long long)synth[0].max_host_delay, (long long)synth[1].max_host_delay,
         (long long)synth[0].max_edge_delay, (long long)synth[1].max_edge_delay);
  return 0;
}

static int check_scales(h35k_cosim *board) {
  const uint16_t scale1 = 0x7016u;
  const uint16_t scale2 = 0x702Eu;
  const unsigned scale2_before = h35k_firmware_read_word(board, scale2);
  if (h35k_cosim_nrpn(board, 23, 300) != 0 || h35k_firmware_read_word(board, scale1) != 300u ||
      h35k_firmware_read_word(board, scale2) != scale2_before) {
    fprintf(stderr, "diatonicshift: stock NRPN 23 did not alias Scale 1\n");
    return -1;
  }
  const int nav[] = {H35K_KEY_PARAMETER, H35K_KEY_PARAMETER, H35K_KEY_PARAMETER,
                     H35K_KEY_SOFT4,     H35K_KEY_SOFT2,     H35K_KEY_SOFT2};
  for (size_t i = 0u; i < sizeof nav / sizeof nav[0]; ++i) {
    if (h35k_cosim_press(board, nav[i]) != 0) {
      return -1;
    }
  }
  const int entry[] = {H35K_KEY_7, H35K_KEY_0, H35K_KEY_0, H35K_KEY_ENTER};
  for (size_t i = 0u; i < sizeof entry / sizeof entry[0]; ++i) {
    if (h35k_cosim_press(board, entry[i]) != 0) {
      return -1;
    }
  }
  const h35k_diatonicshift_setup_raw raw = {.scale_1 = {300}, .scale_2 = {700}};
  h35k_diatonicshift_config native;
  if (h35k_diatonicshift_setup_config(&raw, &native) != 0 ||
      h35k_firmware_read_word(board, scale1) != (uint16_t)native.scale_1[0] ||
      h35k_firmware_read_word(board, scale2) != (uint16_t)native.scale_2[0]) {
    fprintf(stderr, "diatonicshift: the Scale 2 panel edit did not match native setup\n");
    return -1;
  }
  return 0;
}

int main(void) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.bio_phase = 90;
  config.instant_host = 1;
  config.boot_program = 100;
  h35k_cosim *board = h35k_cosim_create(&config);
  if (board == NULL || h35k_cosim_boot(board, 5 * 44100) != 0 ||
      h35k_cosim_host_ram(board, 0x600Au) != 100u) {
    fprintf(stderr, "diatonicshift: could not initialize program 100\n");
    h35k_cosim_destroy(board);
    return EXIT_FAILURE;
  }
  const int result = check_scales(board);
  h35k_cosim_destroy(board);
  if (result != 0) {
    return EXIT_FAILURE;
  }
  puts("Diatonic Shift: stock MIDI aliases Scale 2; the panel and native setup keep the scales "
       "separate");

  config.instant_host = 0;
  config.boot_program = 0;
  config.nmi_period_samples = 64;
  board = h35k_cosim_create(&config);
  const int ok = board != NULL && h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) == 0 &&
                 h35k_cosim_load_program(board, 100) >= 0 &&
                 h35k_cosim_host_ram(board, 0x600Au) == 100u && check_retunes(board) == 0;
  h35k_cosim_destroy(board);
  return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}
