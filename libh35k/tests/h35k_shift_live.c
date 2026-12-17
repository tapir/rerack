#include "h35k_base.h"
#include "h35k_cosim.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define LIVE_CYCLES 104
#define LIVE_BLOCK 256u
#define LIVE_NOTE_FRAMES (96u * LIVE_BLOCK)
#define LIVE_REJECT_SETTLE 4096u

typedef enum { LIVE_NO_REJECTION, LIVE_FLOOR_REJECTION, LIVE_PEAK_REJECTION } rejection_case;
typedef enum { LIVE_NO_FADE, LIVE_STALE_FADE, LIVE_RECOVERY_FADE } fade_kind;

enum {
  LIVE_ABOVE_FLOOR = 0x0869,
  LIVE_PEAK_FOUND = 0x0871,
  LIVE_PASS_END = 0x0875,
  LIVE_RESULT = 0x0B45,
  LIVE_PUBLISH_PA1 = 0x0B4C,
  LIVE_PUBLISH_PA3 = 0x0B54,
  LIVE_RESULT_WORD = 0x1E,
  LIVE_SIGNED_SPLICE = 0x0E
};

static const unsigned k_period[2][2] = {{420, 500}, {560, 380}};

typedef struct {
  uint16_t normal_read, low_read, before_jump, after_jump, fade;
  int base, tap_a, phase, sample_a;
  int64_t first_fade_slot;
} shift_probe;

/* Read and store probes are after the instruction: the hook runs before its PC. */
static const shift_probe k_probe[2] = {
    {0x08FF, 0x09C2, 0x09DB, 0x09E0, 0x0971, 0x13, 0x10, 0x15, 0x18, 368},
    {0x0901, 0x09C6, 0x09FC, 0x0A01, 0x098E, 0x15, 0x12, 0x17, 0x1A, 632},
};

typedef struct {
  fade_kind kind;
  int16_t word;
  int blended;
} fade_sample;

typedef struct {
  int64_t tick;
  uint16_t word;
} splice_event;

typedef struct {
  splice_event read;
  int64_t faded_publication;
  int64_t max_read_age;
  int64_t max_fade_age;
  unsigned same_frame_reads;
  unsigned note_mask;
  uint16_t base_before;
  uint16_t jump;
  int low_read;
  int64_t jump_applied_at;
  int rejected_read;
  fade_kind fade;
  fade_sample samples[LIVE_BLOCK];
} shift_side;

typedef struct {
  const h35k_cosim *board;
  int program;
  rejection_case rejection;
  int64_t start;
  splice_event result;
  splice_event publication[2];
  int64_t published_result[2];
  int64_t max_refresh_gap[2];
  shift_side side[2];
  int64_t max_publish_age;
  int above_floor;
  int peak_found;
  int rejected;
  int64_t rejected_publish[2];
  unsigned stale_fades;
  unsigned fade_writes[3];
  unsigned failures;
} shift_live;

static void fail(shift_live *live, int dsp, uint16_t pc, int64_t tick, const char *what,
                 unsigned got, unsigned wanted) {
  if (live->failures++ == 0u) {
    fprintf(stderr, "program %d: DSP%d $%04X at cycle %lld: %s (%u != %u)\n", live->program, dsp,
            (unsigned)pc, (long long)(tick - live->start), what, got, wanted);
  }
}

static unsigned splice_box(int program, unsigned ch) {
  return program == 101 || program == 102 ? ch : 0u;
}

static int on_note(uint16_t word, unsigned expected) {
  return word + 1u >= expected && word <= expected + 1u;
}

static int sample_word(uint16_t word) { return word < 0x8000u ? (int)word : (int)word - 65536; }

static fade_sample predict_write(const h35k_cosim *board, int dsp, const shift_probe *probe,
                                 fade_kind kind) {
  const int a = sample_word(h35k_cosim_dsp_data(board, dsp, probe->sample_a));
  const int b = sample_word(h35k_cosim_dsp_data(board, dsp, probe->sample_a + 2));
  const int phase = h35k_cosim_dsp_data(board, dsp, probe->phase);
  const int64_t sum = (int64_t)phase * a + (int64_t)(32768 - phase) * b;
  const int16_t word = (int16_t)((sum >= 0 ? sum : sum - 32767) / 32768);
  return (fade_sample){kind, word, a != b && phase > 0 && phase < 32767};
}

static void observe(void *user, int dsp, uint16_t pc, int64_t tick) {
  shift_live *live = user;
  const h35k_cosim *board = live->board;
  const unsigned frame = (unsigned)((tick - live->start) / LIVE_CYCLES);
  const unsigned segment = frame / LIVE_NOTE_FRAMES;
  if (dsp == 3) {
    if (live->rejection != LIVE_NO_REJECTION) {
      if (pc == LIVE_ABOVE_FLOOR) {
        live->above_floor = 1;
      } else if (pc == LIVE_PEAK_FOUND) {
        live->peak_found = 1;
      } else if (pc == LIVE_PASS_END) {
        const int expected = live->rejection == LIVE_PEAK_REJECTION;
        live->rejected = segment == 1u && frame >= LIVE_NOTE_FRAMES + LIVE_REJECT_SETTLE &&
                         live->above_floor == expected && !live->peak_found;
        live->above_floor = 0;
        live->peak_found = 0;
      }
    }
    if (pc == LIVE_RESULT) {
      live->result = (splice_event){tick, h35k_cosim_dsp_data(board, 3, LIVE_RESULT_WORD)};
    } else if ((pc == LIVE_PUBLISH_PA1 || pc == LIVE_PUBLISH_PA3) && live->result.tick != 0) {
      const unsigned box = pc == LIVE_PUBLISH_PA1 ? 0u : 1u;
      const uint16_t word = h35k_cosim_dsp_data(board, 3, LIVE_RESULT_WORD);
      live->rejected_publish[box] = live->rejected ? tick : 0;
      if (word != live->result.word) {
        fail(live, dsp, pc, tick, "publication differs from completed search", word,
             live->result.word);
      }
      /* A failed search can broadcast the previous result again. */
      if (live->published_result[box] != live->result.tick) {
        if (live->published_result[1u - box] != live->result.tick) {
          const int64_t age = tick - live->result.tick;
          if (age > live->max_publish_age) {
            live->max_publish_age = age;
          }
        }
        const int64_t previous = live->publication[box].tick;
        if (previous != 0 && tick - previous > live->max_refresh_gap[box]) {
          live->max_refresh_gap[box] = tick - previous;
        }
        live->published_result[box] = live->result.tick;
        live->publication[box] = (splice_event){tick, word};
      }
    }
    return;
  }

  const unsigned ch = (unsigned)(dsp - 1);
  const shift_probe *probe = &k_probe[ch];
  shift_side *side = &live->side[ch];
  if (pc == probe->normal_read || pc == probe->low_read) {
    const unsigned box = splice_box(live->program, ch);
    const splice_event publication = live->publication[box];
    side->read.word = h35k_cosim_dsp_data(board, dsp, LIVE_SIGNED_SPLICE);
    side->low_read = pc == probe->low_read;
    if (publication.tick == 0) {
      return;
    }
    if (side->read.word != publication.word) {
      fail(live, dsp, pc, tick, "mailbox read differs from publication", side->read.word,
           publication.word);
    }
    side->rejected_read = live->rejected_publish[box] != 0 && segment == 1u &&
                          on_note(side->read.word, k_period[1][0]);
    if (side->read.tick != publication.tick) {
      const int64_t age = tick - publication.tick;
      if (age > side->max_read_age) {
        side->max_read_age = age;
      }
      if (tick / LIVE_CYCLES == publication.tick / LIVE_CYCLES) {
        ++side->same_frame_reads;
      }
      side->read.tick = publication.tick;
    }
  } else if (pc == probe->before_jump) {
    side->base_before = h35k_cosim_dsp_data(board, dsp, probe->base);
    side->jump = h35k_cosim_dsp_data(board, dsp, LIVE_SIGNED_SPLICE);
    const uint16_t wanted = side->low_read ? (uint16_t)(0u - side->read.word) : side->read.word;
    if (side->jump != wanted) {
      fail(live, dsp, pc, tick, "jump did not use signed mailbox lag", side->jump, wanted);
    }
  } else if (pc == probe->after_jump) {
    const uint16_t base = h35k_cosim_dsp_data(board, dsp, probe->base);
    const uint16_t wanted = (uint16_t)(side->base_before - side->jump);
    if (base != wanted) {
      fail(live, dsp, pc, tick, "tap did not move by signed lag", base, wanted);
    }
    side->jump_applied_at = tick;
  } else if (pc == probe->fade && side->jump_applied_at != 0) {
    const unsigned frames = (unsigned)(tick / LIVE_CYCLES - side->jump_applied_at / LIVE_CYCLES);
    if (frames != 1u) {
      fail(live, dsp, pc, tick, "frames from tap jump to crossfade", frames, 1u);
    }
    side->jump_applied_at = 0;
    const uint16_t tap_a = h35k_cosim_dsp_data(board, dsp, probe->tap_a);
    const uint16_t tap_b = h35k_cosim_dsp_data(board, dsp, probe->tap_a + 1);
    if ((uint16_t)(tap_b - tap_a) != side->jump) {
      fail(live, dsp, pc, tick, "crossfade taps are not spaced by signed lag",
           (uint16_t)(tap_b - tap_a), side->jump);
    }
    side->fade = LIVE_NO_FADE;
    if (live->rejection != LIVE_NO_REJECTION && segment == 1u && side->rejected_read) {
      live->stale_fades |= 1u << ch;
      side->fade = LIVE_STALE_FADE;
    } else if (live->rejection != LIVE_NO_REJECTION && segment == 2u &&
               on_note(side->read.word, k_period[ch][1])) {
      side->fade = LIVE_RECOVERY_FADE;
    }
    if (side->read.tick != 0 && side->faded_publication != side->read.tick) {
      side->faded_publication = side->read.tick;
      const unsigned dual = live->program == 102;
      const unsigned source = dual ? ch : 0u;
      const unsigned note = dual ? segment / 2u : segment;
      if (note < 2u && (!dual || segment != 1u) &&
          on_note(side->read.word, k_period[source][note])) {
        side->note_mask |= 1u << note;
      }
      const int64_t age = tick - side->read.tick;
      if (age > side->max_fade_age) {
        side->max_fade_age = age;
      }
    }
  }
  if (pc == probe->fade && side->fade != LIVE_NO_FADE) {
    side->samples[frame % LIVE_BLOCK] = predict_write(board, dsp, probe, side->fade);
  }
}

static int16_t triangle(unsigned frame, unsigned period) {
  const unsigned x = frame % period;
  const unsigned rise = x < period / 2u ? x : period - x;
  return (int16_t)((int)(rise * 48000u / period) - 12000);
}

static int check_fade_writes(shift_live *live) {
  for (size_t i = 0; i < h35k_cosim_da_event_count(live->board); ++i) {
    int64_t eighth;
    int ch;
    int16_t word;
    if (h35k_cosim_da_event(live->board, i, &eighth, &ch, &word) != 0 || ch < 0 || ch >= 2) {
      return -1;
    }
    const int64_t at = eighth - live->start * 8;
    /* The tap reads reset the output index; this slot always uses the first blend. */
    if (at % (LIVE_CYCLES * 8) < k_probe[ch].first_fade_slot) {
      continue;
    }
    const unsigned frame = (unsigned)(at / (LIVE_CYCLES * 8));
    fade_sample *sample = &live->side[ch].samples[frame % LIVE_BLOCK];
    if (sample->kind == LIVE_NO_FADE) {
      continue;
    }
    if (word != sample->word) {
      fprintf(stderr, "dualshift frame %u ch %d: crossfade D/A word %d, expected %d\n", frame, ch,
              word, sample->word);
      return -1;
    }
    if (word != 0 && sample->blended) {
      live->fade_writes[sample->kind] |= 1u << (unsigned)ch;
    }
    sample->kind = LIVE_NO_FADE;
  }
  return 0;
}

static int check_handoffs(h35k_cosim *board, int program, rejection_case rejection) {
  shift_live live = {.board = board,
                     .program = program,
                     .rejection = rejection,
                     .start = (int64_t)h35k_cosim_sample_index(board) * LIVE_CYCLES};
  h35k_cosim_set_dsp_hook(board, observe, &live);
  int result = 0;
  const unsigned dual = program == 102;
  uint32_t seed = 41u;
  for (unsigned segment = 0; segment < 2u + dual && result == 0; ++segment) {
    const unsigned note = dual ? segment / 2u : segment;
    for (unsigned f = 0; f < LIVE_NOTE_FRAMES && result == 0; f += LIVE_BLOCK) {
      int16_t input[2][LIVE_BLOCK];
      for (unsigned i = 0; i < LIVE_BLOCK; ++i) {
        for (unsigned ch = 0; ch < 2; ++ch) {
          if (dual && segment == 1u) {
            seed = 1664525u * seed + 1013904223u;
            input[ch][i] =
                rejection == LIVE_PEAK_REJECTION ? (int16_t)((int)(seed >> 16) - 32768) : 0;
          } else {
            const int tone = triangle(f + i, k_period[ch][note]);
            int dither = 0;
            if (dual && segment == 2u) {
              /* Exactly periodic taps would make an incorrect blend sound identical. */
              seed = 1664525u * seed + 1013904223u;
              dither = (int)(seed >> 26) - 32;
            }
            input[ch][i] = (int16_t)(tone + dither);
          }
          live.side[ch].samples[i].kind = LIVE_NO_FADE;
        }
      }
      h35k_cosim_clear_da_events(board);
      result = h35k_cosim_run(board, input[0], input[1], NULL, NULL, LIVE_BLOCK);
      if (result == 0 && dual && segment != 0u) {
        result = check_fade_writes(&live);
      }
    }
  }
  h35k_cosim_set_dsp_hook(board, NULL, NULL);
  if (result != 0 || live.failures != 0u) {
    return -1;
  }
  if (dual) {
    const char *reason =
        rejection == LIVE_PEAK_REJECTION ? "no peak above threshold" : "below floor";
    if (live.stale_fades != 3u || live.fade_writes[LIVE_RECOVERY_FADE] != 3u ||
        (rejection == LIVE_PEAK_REJECTION && live.fade_writes[LIVE_STALE_FADE] != 3u)) {
      fprintf(stderr, "dualshift (%s): stale fades %#x, blended D/A writes stale/new %#x/%#x\n",
              reason, live.stale_fades, live.fade_writes[LIVE_STALE_FADE],
              live.fade_writes[LIVE_RECOVERY_FADE]);
      return -1;
    }
    printf("dualshift (%s): both shifters used the stale right lag, then recovered; "
           "crossfade D/A writes matched\n",
           reason);
  }
  for (unsigned ch = 0; ch < 2; ++ch) {
    const shift_side *side = &live.side[ch];
    if (side->note_mask != 3u || side->same_frame_reads == 0u || side->max_read_age < LIVE_CYCLES ||
        side->max_fade_age == 0) {
      fprintf(stderr,
              "program %d ch %u: incomplete splice coverage (notes %#x, "
              "%u same-frame reads, max read age %lld ticks)\n",
              program, ch, side->note_mask, side->same_frame_reads, (long long)side->max_read_age);
      return -1;
    }
    printf("program %d ch %u: both notes reached crossfades; max mailbox refresh gap %lld frames, "
           "result-to-first-publish %lld, publish-to-read %lld, publish-to-fade %lld ticks "
           "(%u same-frame reads)\n",
           program, ch, (long long)(live.max_refresh_gap[splice_box(program, ch)] / LIVE_CYCLES),
           (long long)live.max_publish_age, (long long)side->max_read_age,
           (long long)side->max_fade_age, side->same_frame_reads);
  }
  return 0;
}

static int run_case(int program, rejection_case rejection) {
  h35k_cosim_config config;
  h35k_cosim_config_default(&config);
  config.bio_phase = 90;
  config.nmi_period_samples = 64;
  h35k_cosim *board = h35k_cosim_create(&config);
  const int ok = board != NULL && h35k_cosim_boot(board, 5 * H35K_DEVICE_RATE) == 0 &&
                 h35k_cosim_load_program(board, program) >= 0 &&
                 h35k_cosim_host_ram(board, 0x600Au) == (uint16_t)program &&
                 (program != 101 ||
                  (h35k_cosim_nrpn(board, 4, 700) == 0 && h35k_cosim_nrpn(board, 6, -700) == 0 &&
                   h35k_cosim_run(board, NULL, NULL, NULL, NULL, 4000) == 0)) &&
                 check_handoffs(board, program, rejection) == 0;
  h35k_cosim_destroy(board);
  if (!ok) {
    fprintf(stderr, "program %d: live splice handoff check failed\n", program);
  }
  return ok ? 0 : -1;
}

int main(void) {
  for (int program = 100; program <= 103; ++program) {
    if (run_case(program, program == 102 ? LIVE_FLOOR_REJECTION : LIVE_NO_REJECTION) != 0) {
      return EXIT_FAILURE;
    }
  }
  return run_case(102, LIVE_PEAK_REJECTION) == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
