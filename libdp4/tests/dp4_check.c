/* The checker: replays every fixture through the native library, offline, and
 * checks the description each effect gives of itself. Prints one PASS or FAIL line
 * per fixture, at most five detail lines per fixture, and exits non-zero when
 * anything failed.
 *
 *   dp4_check                    require every registered fixture in tests/fixtures
 *   dp4_check <dir> [...]        every fixture in those directories
 *   dp4_check <file> [...]       those fixtures
 *
 * A fixture's file name, without its directory and ".bin", names its effect.
 */
#include "dp4_convert.h"
#include "dp4_effect.h"
#include "dp4_fixture.h"
#include "dp4_signal.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIXTURE_DIR "tests/fixtures"
#define DETAIL_MAX 5u
#define CHUNK_MAX 1024u
#define PATH_MAX_BYTES 512u
#define DIRECTORY_MAX 512u

static unsigned item_failures;
static unsigned item_shown;

static void __attribute__((format(printf, 1, 2))) detail(const char *format, ...) {
  va_list args;
  if (item_shown >= DETAIL_MAX) {
    return;
  }
  item_shown++;
  fputs("     ", stdout);
  va_start(args, format);
  vprintf(format, args);
  va_end(args);
  putchar('\n');
}

static void failed(void) { item_failures++; }

/* --- the knob lists ------------------------------------------------------ */

/* A row of a DP4_X_SETUP_KNOBS list, holding the columns this check reads: the knob's label, its
 * edit window and its factory preset. */
typedef struct {
  const char *name;
  int min;
  int max;
  int def;
} list_knob;

typedef struct {
  const char *effect; /* the fixture stem */
  const list_knob *rows;
  unsigned count;
} knob_list;

#define KNOB_ROW(key, member, name, minimum, maximum, def) {name, minimum, maximum, def},
#define KNOB_COUNT(table) (unsigned)(sizeof table / sizeof table[0])

static const list_knob k_no_effect_knobs[] = {DP4_NO_EFFECT_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_hall_reverb_knobs[] = {DP4_HALL_REVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_large_room_rev_knobs[] = {DP4_LARGE_ROOM_REV_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_small_room_rev_knobs[] = {DP4_SMALL_ROOM_REV_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_nonlin_reverb1_knobs[] = {DP4_NONLIN_REVERB1_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_large_plate_knobs[] = {DP4_LARGE_PLATE_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_small_plate_knobs[] = {DP4_SMALL_PLATE_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_gated_reverb_knobs[] = {DP4_GATED_REVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_reverse_reverb_knobs[] = {DP4_REVERSE_REVERB_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_multitap_delay_knobs[] = {DP4_MULTITAP_DELAY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_dual_delay_knobs[] = {DP4_DUAL_DELAY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_parametric_eq_knobs[] = {DP4_PARAMETRIC_EQ_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_vcf_distortion_knobs[] = {DP4_VCF_DISTORTION_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_speaker_cabinet_knobs[] = {DP4_SPEAKER_CABINET_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_compressor_knobs[] = {DP4_EQ_COMPRESSOR_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_expander_knobs[] = {DP4_EXPANDER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_inverse_expander_knobs[] = {DP4_INVERSE_EXPANDER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_voice_chorus8_knobs[] = {DP4_VOICE_CHORUS8_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_chorus_ddl_knobs[] = {DP4_EQ_CHORUS_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_flanger_knobs[] = {DP4_FLANGER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_phaser_ddl_knobs[] = {DP4_PHASER_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_pitchshift_ddl_knobs[] = {DP4_PITCHSHIFT_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_vanderpol_filter_knobs[] = {DP4_VANDERPOL_FILTER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_sine_noise_gen_knobs[] = {DP4_SINE_NOISE_GEN_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_tremolo_ddl_knobs[] = {DP4_EQ_TREMOLO_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_vibrato_ddl_knobs[] = {DP4_EQ_VIBRATO_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_panner_ddl_knobs[] = {DP4_EQ_PANNER_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_deesser_knobs[] = {DP4_DEESSER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_tunable_speaker_knobs[] = {DP4_TUNABLE_SPEAKER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_nonlin_reverb2_knobs[] = {DP4_NONLIN_REVERB2_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_flanger_ddl_knobs[] = {DP4_EQ_FLANGER_DDL_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_eq_ddl_with_lfo_knobs[] = {DP4_EQ_DDL_WITH_LFO_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_reverse_reverb2_knobs[] = {DP4_REVERSE_REVERB2_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_rumble_knobs[] = {DP4_RUMBLE_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_ddl_2u_knobs[] = {DP4_DDL_2U_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_pitch_shift_2u_knobs[] = {DP4_PITCH_SHIFT_2U_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_vocoder_knobs[] = {DP4_VOCODER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_nonlin_reverb3_knobs[] = {DP4_NONLIN_REVERB3_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_guitar_amp1_knobs[] = {DP4_GUITAR_AMP1_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_guitar_amp2_knobs[] = {DP4_GUITAR_AMP2_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_guitar_amp3_knobs[] = {DP4_GUITAR_AMP3_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_ducker_gate_knobs[] = {DP4_DUCKER_GATE_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_ring_modulator_knobs[] = {DP4_RING_MODULATOR_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_octave_divider_knobs[] = {DP4_OCTAVE_DIVIDER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_keyed_expander_knobs[] = {DP4_KEYED_EXPANDER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_tempo_delay_knobs[] = {DP4_TEMPO_DELAY_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_rotating_speaker_knobs[] = {DP4_ROTATING_SPEAKER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_pitch_shifter_knobs[] = {DP4_PITCH_SHIFTER_SETUP_KNOBS(KNOB_ROW)};
static const list_knob k_fast_pitch_shift_knobs[] = {DP4_FAST_PITCH_SHIFT_SETUP_KNOBS(KNOB_ROW)};

#undef KNOB_ROW

static const knob_list k_knob_lists[] = {
    {"no_effect", k_no_effect_knobs, KNOB_COUNT(k_no_effect_knobs)},
    {"hall_reverb", k_hall_reverb_knobs, KNOB_COUNT(k_hall_reverb_knobs)},
    {"large_room_rev", k_large_room_rev_knobs, KNOB_COUNT(k_large_room_rev_knobs)},
    {"small_room_rev", k_small_room_rev_knobs, KNOB_COUNT(k_small_room_rev_knobs)},
    {"nonlin_reverb1", k_nonlin_reverb1_knobs, KNOB_COUNT(k_nonlin_reverb1_knobs)},
    {"large_plate", k_large_plate_knobs, KNOB_COUNT(k_large_plate_knobs)},
    {"small_plate", k_small_plate_knobs, KNOB_COUNT(k_small_plate_knobs)},
    {"gated_reverb", k_gated_reverb_knobs, KNOB_COUNT(k_gated_reverb_knobs)},
    {"reverse_reverb", k_reverse_reverb_knobs, KNOB_COUNT(k_reverse_reverb_knobs)},
    {"multitap_delay", k_multitap_delay_knobs, KNOB_COUNT(k_multitap_delay_knobs)},
    {"dual_delay", k_dual_delay_knobs, KNOB_COUNT(k_dual_delay_knobs)},
    {"parametric_eq", k_parametric_eq_knobs, KNOB_COUNT(k_parametric_eq_knobs)},
    {"vcf_distortion", k_vcf_distortion_knobs, KNOB_COUNT(k_vcf_distortion_knobs)},
    {"speaker_cabinet", k_speaker_cabinet_knobs, KNOB_COUNT(k_speaker_cabinet_knobs)},
    {"eq_compressor", k_eq_compressor_knobs, KNOB_COUNT(k_eq_compressor_knobs)},
    {"expander", k_expander_knobs, KNOB_COUNT(k_expander_knobs)},
    {"inverse_expander", k_inverse_expander_knobs, KNOB_COUNT(k_inverse_expander_knobs)},
    {"voice_chorus8", k_voice_chorus8_knobs, KNOB_COUNT(k_voice_chorus8_knobs)},
    {"eq_chorus_ddl", k_eq_chorus_ddl_knobs, KNOB_COUNT(k_eq_chorus_ddl_knobs)},
    {"flanger", k_flanger_knobs, KNOB_COUNT(k_flanger_knobs)},
    {"phaser_ddl", k_phaser_ddl_knobs, KNOB_COUNT(k_phaser_ddl_knobs)},
    {"pitchshift_ddl", k_pitchshift_ddl_knobs, KNOB_COUNT(k_pitchshift_ddl_knobs)},
    {"vanderpol_filter", k_vanderpol_filter_knobs, KNOB_COUNT(k_vanderpol_filter_knobs)},
    {"sine_noise_gen", k_sine_noise_gen_knobs, KNOB_COUNT(k_sine_noise_gen_knobs)},
    {"eq_tremolo_ddl", k_eq_tremolo_ddl_knobs, KNOB_COUNT(k_eq_tremolo_ddl_knobs)},
    {"eq_vibrato_ddl", k_eq_vibrato_ddl_knobs, KNOB_COUNT(k_eq_vibrato_ddl_knobs)},
    {"eq_panner_ddl", k_eq_panner_ddl_knobs, KNOB_COUNT(k_eq_panner_ddl_knobs)},
    {"deesser", k_deesser_knobs, KNOB_COUNT(k_deesser_knobs)},
    {"tunable_speaker", k_tunable_speaker_knobs, KNOB_COUNT(k_tunable_speaker_knobs)},
    {"nonlin_reverb2", k_nonlin_reverb2_knobs, KNOB_COUNT(k_nonlin_reverb2_knobs)},
    {"eq_flanger_ddl", k_eq_flanger_ddl_knobs, KNOB_COUNT(k_eq_flanger_ddl_knobs)},
    {"eq_ddl_with_lfo", k_eq_ddl_with_lfo_knobs, KNOB_COUNT(k_eq_ddl_with_lfo_knobs)},
    {"reverse_reverb2", k_reverse_reverb2_knobs, KNOB_COUNT(k_reverse_reverb2_knobs)},
    {"rumble", k_rumble_knobs, KNOB_COUNT(k_rumble_knobs)},
    {"ddl_2u", k_ddl_2u_knobs, KNOB_COUNT(k_ddl_2u_knobs)},
    {"pitch_shift_2u", k_pitch_shift_2u_knobs, KNOB_COUNT(k_pitch_shift_2u_knobs)},
    {"vocoder", k_vocoder_knobs, KNOB_COUNT(k_vocoder_knobs)},
    {"nonlin_reverb3", k_nonlin_reverb3_knobs, KNOB_COUNT(k_nonlin_reverb3_knobs)},
    {"guitar_amp1", k_guitar_amp1_knobs, KNOB_COUNT(k_guitar_amp1_knobs)},
    {"guitar_amp2", k_guitar_amp2_knobs, KNOB_COUNT(k_guitar_amp2_knobs)},
    {"guitar_amp3", k_guitar_amp3_knobs, KNOB_COUNT(k_guitar_amp3_knobs)},
    {"ducker_gate", k_ducker_gate_knobs, KNOB_COUNT(k_ducker_gate_knobs)},
    {"ring_modulator", k_ring_modulator_knobs, KNOB_COUNT(k_ring_modulator_knobs)},
    {"octave_divider", k_octave_divider_knobs, KNOB_COUNT(k_octave_divider_knobs)},
    {"keyed_expander", k_keyed_expander_knobs, KNOB_COUNT(k_keyed_expander_knobs)},
    {"tempo_delay", k_tempo_delay_knobs, KNOB_COUNT(k_tempo_delay_knobs)},
    {"rotating_speaker", k_rotating_speaker_knobs, KNOB_COUNT(k_rotating_speaker_knobs)},
    {"pitch_shifter", k_pitch_shifter_knobs, KNOB_COUNT(k_pitch_shifter_knobs)},
    {"fast_pitch_shift", k_fast_pitch_shift_knobs, KNOB_COUNT(k_fast_pitch_shift_knobs)},
};

#undef KNOB_COUNT

static uint32_t next_random(uint32_t *state) {
  *state = *state * 1664525u + 1013904223u;
  return *state >> 8;
}

/* Bits 15..0 of a word, sign-extended: what a Q15 sample is worth whichever way
 * the kernel left the bits above it. */
static int32_t q15_word(int32_t value) {
  const int32_t word = value & 0x7FFF;
  return (value & 0x8000) != 0 ? word - 0x8000 : word;
}

/* The knobs a setting moves from the defaults, for a failure message: up to the
 * first two, and how many more there are. */
static void segment_label(const dp4_effect *effect, const int32_t *values, char *buffer,
                          size_t bytes) {
  unsigned changed[2] = {0, 0};
  unsigned count = 0;
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    if (values[knob] != effect->knob[knob].def) {
      if (count < 2u) {
        changed[count] = knob;
      }
      count++;
    }
  }
  if (count == 0u) {
    snprintf(buffer, bytes, "defaults");
  } else if (count == 1u) {
    snprintf(buffer, bytes, "%.24s = %d", effect->knob[changed[0]].name, (int)values[changed[0]]);
  } else if (count == 2u) {
    snprintf(buffer, bytes, "%.20s = %d, %.20s = %d", effect->knob[changed[0]].name,
             (int)values[changed[0]], effect->knob[changed[1]].name, (int)values[changed[1]]);
  } else {
    snprintf(buffer, bytes, "%.20s = %d (+%u)", effect->knob[changed[0]].name,
             (int)values[changed[0]], count - 1u);
  }
}

/* The effect's knob list against its fixture knob table: one row per fixture knob, in the same
 * order, with the same edit window and factory preset and a label starting with the name the
 * fixture records (it holds 23 bytes). The labels can repeat (Pitch Shifter has two Fines), so a
 * row is its knob's place in the struct. */
static void check_knob_list(const dp4_effect *effect) {
  /* The framework's own stand-in is no library effect: its knobs are the framework's. */
  if (strcmp(effect->name, "selftest") == 0) {
    return;
  }
  const knob_list *list = NULL;
  for (size_t i = 0; i < sizeof k_knob_lists / sizeof k_knob_lists[0]; i++) {
    if (strcmp(effect->name, k_knob_lists[i].effect) == 0) {
      list = &k_knob_lists[i];
    }
  }
  if (list == NULL) {
    detail("%s has no knob list", effect->name);
    failed();
    return;
  }
  if (list->count != effect->knobs) {
    detail("%s: %u knob list rows, %u fixture knobs", effect->name, list->count, effect->knobs);
    failed();
    return;
  }
  for (unsigned knob = 0; knob < effect->knobs; knob++) {
    const dp4_knob *want = &effect->knob[knob];
    const list_knob *row = &list->rows[knob];
    if (strncmp(row->name, want->name, DP4_FIXTURE_NAME - 1u) != 0) {
      detail("%s: knob %u is row %.24s, fixture %.24s", effect->name, knob, row->name, want->name);
      failed();
    } else if (row->min != want->min || row->max != want->max || row->def != want->def) {
      detail("%s: %s is %d..%d (%d), its knob list row %d..%d (%d)", effect->name, want->name,
             want->min, want->max, want->def, row->min, row->max, row->def);
      failed();
    }
  }
}

static int check_knobs(const dp4_effect *effect, const dp4_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = dp4_fixture_records(fixture, DP4_FIX_KNOBS, &count, &size);
  int ok = records != NULL && count == effect->knobs;
  for (unsigned knob = 0; ok && knob < effect->knobs; knob++) {
    dp4_fixture_knob entry;
    dp4_fixture_get_knob((const unsigned char *)records + (size_t)size * knob, &entry);
    const dp4_knob *want = &effect->knob[knob];
    ok = strcmp(entry.name, want->name) == 0 && entry.min == want->min && entry.max == want->max &&
         entry.def == want->def;
  }
  if (!ok) {
    detail("the fixture's knob table is not the effect's: re-record it");
  }
  return ok;
}

static unsigned check_setup(const dp4_effect *effect, const dp4_fixture *fixture) {
  uint32_t count = 0;
  uint32_t size = 0;
  const void *records = dp4_fixture_records(fixture, DP4_FIX_SETUP, &count, &size);
  unsigned knobs = effect->knobs;
  unsigned words = effect->word_count;
  if (records == NULL || count == 0u || size != 4u * (knobs + words)) {
    detail("the fixture holds no usable setup records");
    failed();
    return 0;
  }
  int32_t *values = malloc((knobs + words) * sizeof *values);
  int32_t *mine = malloc(words * sizeof *mine);
  if (values == NULL || mine == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(mine);
    return 0;
  }
  for (uint32_t record = 0; record < count; record++) {
    dp4_fixture_get_i32((const unsigned char *)records + (size_t)size * record, knobs + words,
                        values);
    if (effect->setup(values, mine) != 0) {
      char label[64];
      segment_label(effect, values, label, sizeof label);
      detail("setting %u (%s) has no native setup", record, label);
      failed();
      continue;
    }
    for (unsigned word = 0; word < words; word++) {
      uint32_t want = (uint32_t)values[knobs + word] & 0xFFFFFFu;
      uint32_t got = (uint32_t)mine[word] & 0xFFFFFFu;
      if (want != got) {
        char label[64];
        segment_label(effect, values, label, sizeof label);
        detail("setting %u (%s) word %u: %06X, firmware %06X", record, label, word, got, want);
        failed();
        break;
      }
    }
  }
  free(values);
  free(mine);
  return count;
}

typedef struct {
  const dp4_effect *effect;
  const int32_t *values; /* knobs per segment */
  const uint32_t *frames;
  unsigned segments;
  const int32_t *input_left;
  const int32_t *input_right;
  float *f32_left;
  float *f32_right;
  const unsigned char *outputs;
} audio_job;

/* The entry points one run replays: the two planar ones and the interleaved one
 * chunk alike, the frame one a frame at a time. */
typedef enum {
  AUDIO_SPLIT,
  AUDIO_FLOAT,
  AUDIO_INTERLEAVED,
  AUDIO_FRAME,
} audio_mode;

static const char *audio_mode_name(audio_mode mode) {
  switch (mode) {
  case AUDIO_FLOAT:
    return "float";
  case AUDIO_INTERLEAVED:
    return "interleaved";
  case AUDIO_FRAME:
    return "frame";
  case AUDIO_SPLIT:
  default:
    return "Q15";
  }
}

/* One chunked pass over the whole run through one entry point. */
static unsigned audio_run(const audio_job *job, audio_mode mode, uint32_t seed) {
  const dp4_effect *effect = job->effect;
  unsigned knobs = effect->knobs;
  unsigned mismatches = 0;
  int32_t *scratch_left = malloc(CHUNK_MAX * sizeof *scratch_left);
  int32_t *scratch_right = malloc(CHUNK_MAX * sizeof *scratch_right);
  int32_t *pairs = malloc(2u * CHUNK_MAX * sizeof *pairs);
  int32_t *got_left = malloc(CHUNK_MAX * sizeof *got_left);
  int32_t *got_right = malloc(CHUNK_MAX * sizeof *got_right);
  int32_t *current = malloc(knobs * sizeof *current);
  if (scratch_left == NULL || scratch_right == NULL || pairs == NULL || got_left == NULL ||
      got_right == NULL || current == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  memcpy(current, job->values, knobs * sizeof *current);
  void *instance = effect->open(current);
  if (instance == NULL) {
    detail("the effect refused its default setting");
    failed();
    goto done;
  }
  size_t position = 0;
  for (unsigned index = 0; index < job->segments; index++) {
    const int32_t *setting = job->values + (size_t)index * knobs;
    if (index != 0u) {
      for (unsigned knob = 0; knob < knobs; knob++) {
        if (setting[knob] != current[knob] &&
            effect->set_knob(instance, knob, setting[knob]) != 0) {
          detail("the effect refused %s = %d", effect->knob[knob].name, (int)setting[knob]);
          failed();
        }
      }
      memcpy(current, setting, knobs * sizeof *current);
    }
    size_t end = position + job->frames[index];
    while (position < end) {
      size_t chunk = 1u + next_random(&seed) % CHUNK_MAX;
      if (chunk > end - position) {
        chunk = end - position;
      }
      /* The paired entry points also prove that input bits above bit 15 are ignored. */
      const int paired = mode == AUDIO_INTERLEAVED || mode == AUDIO_FRAME;
      const int32_t high = paired ? 0x5A5A0000 : 0;
      for (size_t frame = 0; frame < chunk; frame++) {
        pairs[2u * frame] = job->input_left[position + frame] ^ high;
        pairs[2u * frame + 1u] = job->input_right[position + frame] ^ high;
      }
      switch (mode) {
      case AUDIO_SPLIT:
        effect->split(instance, job->input_left + position, job->input_right + position,
                      scratch_left, scratch_right, chunk);
        break;
      case AUDIO_FLOAT:
        effect->f32(instance, job->f32_left + position, job->f32_right + position,
                    job->f32_left + position, job->f32_right + position, chunk);
        dp4_f32_to_q15(scratch_left, job->f32_left + position, chunk);
        dp4_f32_to_q15(scratch_right, job->f32_right + position, chunk);
        break;
      case AUDIO_INTERLEAVED:
        effect->interleaved(instance, pairs, pairs, chunk);
        break;
      case AUDIO_FRAME:
        for (size_t frame = 0; frame < chunk; frame++) {
          effect->frame(instance, pairs + 2u * frame, pairs + 2u * frame);
        }
        break;
      }
      for (size_t frame = 0; frame < chunk; frame++) {
        got_left[frame] = paired != 0 ? pairs[2u * frame] : scratch_left[frame];
        got_right[frame] = paired != 0 ? pairs[2u * frame + 1u] : scratch_right[frame];
      }
      for (size_t frame = position; frame < end && frame < position + chunk; frame++) {
        int32_t want_left = 0;
        int32_t want_right = 0;
        dp4_fixture_get_output(job->outputs + frame * DP4_FIX_OUTPUT_SIZE, &want_left, &want_right);
        const int32_t have_left = q15_word(got_left[frame - position]);
        const int32_t have_right = q15_word(got_right[frame - position]);
        if (have_left != want_left || have_right != want_right) {
          char label[64];
          segment_label(effect, setting, label, sizeof label);
          detail("segment %u (%s) frame %zu %s: %d/%d, firmware %d/%d", index, label, frame,
                 audio_mode_name(mode), (int)have_left, (int)have_right, (int)want_left,
                 (int)want_right);
          mismatches++;
          failed();
        }
      }
      position += chunk;
    }
  }
  effect->close(instance);

done:
  free(scratch_left);
  free(scratch_right);
  free(pairs);
  free(got_left);
  free(got_right);
  free(current);
  return mismatches;
}

static size_t check_audio(const dp4_effect *effect, const dp4_fixture *fixture) {
  unsigned knobs = effect->knobs;
  uint32_t segments = 0;
  uint32_t segment_size = 0;
  uint32_t output_count = 0;
  uint32_t output_size = 0;
  const void *segment_records =
      dp4_fixture_records(fixture, DP4_FIX_SEGMENT, &segments, &segment_size);
  const void *outputs = dp4_fixture_records(fixture, DP4_FIX_OUTPUT, &output_count, &output_size);
  if (segment_records == NULL || outputs == NULL || segments == 0u || output_count == 0u ||
      output_size != DP4_FIX_OUTPUT_SIZE) {
    detail("the fixture holds no audio run");
    failed();
    return 0;
  }
  if (segment_size != 4u * (knobs + 1u)) {
    detail("segment records are %u bytes", segment_size);
    failed();
    return 0;
  }
  int32_t *values = malloc((size_t)segments * knobs * sizeof *values);
  uint32_t *frames = malloc(segments * sizeof *frames);
  if (values == NULL || frames == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(frames);
    return 0;
  }
  size_t total = 0;
  for (uint32_t index = 0; index < segments; index++) {
    uint32_t count = 0;
    dp4_fixture_get_segment((const unsigned char *)segment_records + (size_t)segment_size * index,
                            knobs, values + (size_t)index * knobs, &count);
    frames[index] = count;
    total += count;
  }
  if (total != output_count) {
    detail("the segments hold %zu frames, the outputs %u", total, output_count);
    failed();
    free(values);
    free(frames);
    return 0;
  }
  audio_job job;
  memset(&job, 0, sizeof job);
  job.effect = effect;
  job.values = values;
  job.frames = frames;
  job.segments = segments;
  job.outputs = outputs;
  int32_t *input_left = malloc(total * sizeof *input_left);
  int32_t *input_right = malloc(total * sizeof *input_right);
  float *f32_left = malloc(total * sizeof *f32_left);
  float *f32_right = malloc(total * sizeof *f32_right);
  if (input_left == NULL || input_right == NULL || f32_left == NULL || f32_right == NULL) {
    detail("out of memory");
    failed();
    goto done;
  }
  dp4_signal signal;
  if (dp4_signal_init(&signal, DP4_EFFECT_RATE) != 0) {
    detail("the generated signal refused %u Hz", DP4_EFFECT_RATE);
    failed();
    goto done;
  }
  dp4_signal_fill(&signal, input_left, input_right, total);
  job.input_left = input_left;
  job.input_right = input_right;
  job.f32_left = f32_left;
  job.f32_right = f32_right;
  dp4_q15_to_f32(f32_left, input_left, total);
  dp4_q15_to_f32(f32_right, input_right, total);
  for (int mode = AUDIO_SPLIT; mode <= AUDIO_FRAME; mode++) {
    audio_run(&job, (audio_mode)mode, 0x12345678u);
  }

done:
  free(input_left);
  free(input_right);
  free(f32_left);
  free(f32_right);
  free(values);
  free(frames);
  return total;
}

/* A knob is forced into the range its value byte holds, which is wider than the
 * descriptor window a knob edit reaches: one step past either end of the byte range
 * must give the words the end itself gives, the other knobs at their defaults. */
static void check_range(const dp4_effect *effect) {
  const dp4_segment defaults = {DP4_ALL, 0, 0};
  unsigned knobs = effect->knobs;
  unsigned words = effect->word_count;
  int32_t *values = malloc(knobs * sizeof *values);
  int32_t *at_end = malloc(words * sizeof *at_end);
  int32_t *past_end = malloc(words * sizeof *past_end);
  if (values == NULL || at_end == NULL || past_end == NULL) {
    detail("out of memory");
    failed();
    free(values);
    free(at_end);
    free(past_end);
    return;
  }
  dp4_effect_values(effect, &defaults, values);
  for (unsigned knob = 0; knob < knobs; knob++) {
    const dp4_knob *record = &effect->knob[knob];
    for (unsigned side = 0; side < 2u; side++) {
      const int low = record->bytes == 2u ? 0 : (record->min < 0 ? -0x80 : 0);
      const int high = record->bytes == 2u ? 0xFFFF : (record->min < 0 ? 0x7F : 0xFF);
      const int edge = side == 0u ? low : high;
      const int past = side == 0u ? low - 1 : high + 1;
      values[knob] = edge;
      const int edge_ok = effect->setup(values, at_end);
      values[knob] = past;
      const int past_ok = effect->setup(values, past_end);
      values[knob] = record->def;
      if (edge_ok != 0 || past_ok != 0) {
        detail("%s = %d or %d has no setup", record->name, edge, past);
        failed();
        continue;
      }
      for (unsigned word = 0; word < words; word++) {
        const uint32_t want = (uint32_t)at_end[word] & 0xFFFFFFu;
        const uint32_t got = (uint32_t)past_end[word] & 0xFFFFFFu;
        if (want != got) {
          detail("%s = %d %06X, but = %d %06X (word %u)", record->name, edge, want, past, got,
                 word);
          failed();
          break;
        }
      }
    }
  }
  free(values);
  free(at_end);
  free(past_end);
}

/* The fixture at `path`: its description, its knob table, its setup words, the
 * descriptor windows, the setup's refusals and its audio run. */
static unsigned check_fixture(const char *path) {
  char stem[PATH_MAX_BYTES];
  const char *base = strrchr(path, '/');
  base = base != NULL ? base + 1 : path;
  snprintf(stem, sizeof stem, "%s", base);
  char *dot = strrchr(stem, '.');
  if (dot != NULL && strcmp(dot, ".bin") == 0) {
    *dot = '\0';
  }
  item_failures = 0;
  item_shown = 0;
  const dp4_effect *effect = dp4_effect_find(stem);
  if (effect == NULL) {
    printf("%-17s FAIL  no effect is called that\n", stem);
    return 1;
  }
  const char *broken = dp4_effect_check(effect);
  if (broken != NULL) {
    printf("%-17s FAIL  %s\n", effect->name, broken);
    return 1;
  }
  dp4_fixture fixture;
  if (dp4_fixture_load(&fixture, path) != 0) {
    printf("%-17s FAIL  cannot load %s\n", effect->name, path);
    return 1;
  }
  unsigned settings = 0;
  size_t frames = 0;
  const int knobs_ok = check_knobs(effect, &fixture);
  check_knob_list(effect);
  if (knobs_ok == 0) {
    failed();
  }
  if (effect->rejects() != 0) {
    detail("the setup accepts a NULL pointer or a context without a rate");
    failed();
  }
  if (knobs_ok != 0) {
    check_range(effect);
    settings = check_setup(effect, &fixture);
    frames = check_audio(effect, &fixture);
  }
  dp4_fixture_free(&fixture);
  const int ok = item_failures == 0;
  printf("%-17s %s  %u settings, %zu frames (Q15, float, interleaved and frame), descriptor "
         "windows, knob lists, refusals\n",
         effect->name, ok ? "PASS" : "FAIL", settings, frames);
  return ok != 0 ? 0u : 1u;
}

static int has_bin_suffix(const char *name) {
  size_t length = strlen(name);
  return length > 4u && strcmp(name + length - 4u, ".bin") == 0;
}

static int compare_names(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}

/* Every fixture in `directory`, in name order. */
static unsigned check_directory(const char *directory) {
  DIR *dir = opendir(directory);
  if (dir == NULL) {
    fprintf(stderr, "dp4: cannot read the directory %s\n", directory);
    return 1;
  }
  static char names[DIRECTORY_MAX][PATH_MAX_BYTES];
  unsigned count = 0;
  const struct dirent *entry;
  errno = 0;
  while ((entry = readdir(dir)) != NULL) {
    if (!has_bin_suffix(entry->d_name)) {
      continue;
    }
    if (count == DIRECTORY_MAX) {
      fprintf(stderr, "dp4: %s holds more than %u fixtures\n", directory, DIRECTORY_MAX);
      closedir(dir);
      return 1;
    }
    const int length =
        snprintf(names[count], sizeof names[count], "%s/%s", directory, entry->d_name);
    if (length < 0 || (size_t)length >= sizeof names[count]) {
      fprintf(stderr, "dp4: fixture path too long: %s/%s\n", directory, entry->d_name);
      closedir(dir);
      return 1;
    }
    count++;
    errno = 0;
  }
  const int read_error = errno;
  if (closedir(dir) != 0 || read_error != 0) {
    fprintf(stderr, "dp4: cannot read the directory %s\n", directory);
    return 1;
  }
  if (count == 0u) {
    printf("%-17s FAIL  %s holds no fixture\n", "fixtures", directory);
    return 1;
  }
  qsort(names, count, sizeof names[0], compare_names);
  unsigned failures = 0;
  for (unsigned i = 0; i < count; i++) {
    failures += check_fixture(names[i]);
  }
  return failures;
}

static unsigned check_all(void) {
  size_t count;
  const dp4_effect *const *effects = dp4_effect_list(&count);
  unsigned failures = 0;
  for (size_t i = 0; i < count; i++) {
    char path[PATH_MAX_BYTES];
    const int length = snprintf(path, sizeof path, FIXTURE_DIR "/%s.bin", effects[i]->name);
    if (length < 0 || (size_t)length >= sizeof path) {
      fprintf(stderr, "dp4: fixture name too long: %s\n", effects[i]->name);
      return 1;
    }
    failures += check_fixture(path);
  }
  return failures;
}

static int is_directory(const char *path) {
  DIR *dir = opendir(path);
  if (dir == NULL) {
    return 0;
  }
  closedir(dir);
  return 1;
}

int main(int argc, char **argv) {
  if (argc < 2) {
    return check_all() == 0u ? 0 : 1;
  }
  unsigned failures = 0;
  for (int arg = 1; arg < argc; arg++) {
    failures +=
        is_directory(argv[arg]) != 0 ? check_directory(argv[arg]) : check_fixture(argv[arg]);
  }
  return failures == 0u ? 0 : 1;
}
