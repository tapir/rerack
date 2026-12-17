/* The bank 9 host routines op $02 tail-calls, one function per routine shape. See
 * dp4_param_ops4.h for the addresses and the windows they read. */

#include "dp4_param_ops4.h"

#include <math.h>
#include <stddef.h>

#include "dp4_base.h"

static uint16_t read16(const uint8_t *bytes) {
  return (uint16_t)(((unsigned)bytes[0] << 8) | (unsigned)bytes[1]);
}

static uint32_t read24(const uint8_t *bytes) {
  return ((uint32_t)bytes[0] << 16) | ((uint32_t)bytes[1] << 8) | (uint32_t)bytes[2];
}

static unsigned clamp(unsigned value, unsigned low, unsigned high) {
  return (value < low) ? low : (value > high) ? high : value;
}

uint32_t dp4_param_ops4_motor(uint8_t knob) {
  /* $37e7: five per knob position from $fd00 of the word's low half, under a fixed
   * $7f top byte. */
  return 0x7f0000u | (uint32_t)(uint16_t)((5u * (unsigned)knob) + 0xfd00u);
}

uint32_t dp4_param_ops4_speed(uint8_t selector, uint8_t slow, uint8_t fast) {
  /* $3859: the byte at $01,x selects, the one at $02,x or $03,x is the answer, the
   * word's top and bottom bytes stay zero. */
  return (uint32_t)((selector == 0u) ? slow : fast) << 8;
}

unsigned dp4_param_ops4_speed_stream(uint8_t speed, dp4_param_ops4_write *out) {
  const uint8_t *stream = dp4_param_ops4_stream_37fc;

  if (speed >= 2u) {
    return 0u;
  }
  if (speed != 0u) {
    stream = dp4_param_ops4_stream_3814;
  }
  for (unsigned entry = 0u; entry < 5u; entry++) {
    out[entry].gpr = stream[4u * (size_t)entry];
    out[entry].word = read24(stream + (4u * (size_t)entry) + 1u);
  }
  return 5u;
}

/* $38a4..$38e8: the beat period the clock selected, the note multiplier, the fine
 * tune and the two fixed scale steps between them and the word. */
static uint32_t tempo_word(uint16_t beat_ms, uint8_t note, int8_t fine) {
  uint8_t const multiplier = dp4_param_ops4_tab_2d11[clamp(note, 0u, DP4_PARAM_OPS4_NOTE_MAX)];
  /* $38a4: the period times four, 16-bit, so a period past $3fff loses its top. */
  uint32_t const period = (uint32_t)(uint16_t)(beat_ms << 2);
  /* $38ba: the 24-bit product of that and the multiplier, of which the routine
   * keeps the top two bytes and the fine tune's signed add lands on. */
  uint32_t const product = (period * (uint32_t)multiplier) & 0xffffffu;
  uint16_t const tuned = (uint16_t)((product >> 8) + (uint16_t)(int16_t)fine);
  /* $38cc: the same scale the other parameter routines use, $8e per unit over
   * four, then the clamp at $ffe0 and the seven the delay address generator
   * skips. The seven is a 16-bit add, so a word just under the clamp wraps. */
  uint32_t const scaled = ((uint32_t)tuned * 0x8eu) >> 2;
  uint16_t const word = (uint16_t)(((scaled > 0xffffu) ? 0xffe0u : scaled) + 7u);

  return (uint32_t)word << 8;
}

static uint16_t knob_beat_ms(uint8_t bpm) {
  unsigned const position = clamp(bpm, DP4_PARAM_OPS4_BPM_MIN, DP4_PARAM_OPS4_BPM_MAX);

  return read16(dp4_param_ops4_tab_2b7f + (2u * (size_t)(position - DP4_PARAM_OPS4_BPM_MIN)));
}

/* The same notes as the lengths of a beat they really are. The firmware's own table
 * holds them rounded to whole 64ths of a beat, which every triplet and dotted note
 * falls short of. */
static const double k_note_beats[DP4_PARAM_OPS4_NOTE_MAX + 1] = {
    0.125, 1.0 / 6.0, 0.25, 0.375, 1.0 / 3.0, 0.5, 0.75, 2.0 / 3.0, 1.0, 1.5, 4.0 / 3.0, 2.0,
};

/* The device rate counts millihertz, so a millisecond is this many samples; $38cc's
 * scale makes one Fine Tune unit the $8e over the two right shifts of them. */
static const double k_samples_per_ms = (double)DP4_DEVICE_RATE_MHZ / 1e6;
static const double k_fine_step = 142.0 / 4.0;

/* The samples between the delay word and the echo the program plays, measured with an
 * impulse through the Tempo Delay's process path, and the word's own ends: the zero the
 * scale starts at and the $ffe0 it clamps to, plus the seven the delay address generator
 * skips. */
enum { k_tempo_echo_offset = 5 };
enum { k_tempo_word_min = 7, k_tempo_word_max = 0xffe0 + 7 };

/* The exact path: the true length of the note at the device rate, to the nearest
 * sample, held at the ends of the word's scale. A `limited` pointer receives whether
 * the length had to be held there. */
static uint32_t tempo_exact_word(double beat_ms, uint8_t note, int8_t fine, int *limited) {
  double const beats = k_note_beats[clamp(note, 0u, DP4_PARAM_OPS4_NOTE_MAX)];
  double const length = (beat_ms * beats * k_samples_per_ms) + ((double)fine * k_fine_step);
  double const top = (double)(k_tempo_word_max - k_tempo_echo_offset) + 0.5;
  double const bottom = (double)(k_tempo_word_min - k_tempo_echo_offset) - 0.5;
  uint32_t samples;
  int held = 0;

  /* A length that rounds to one past the end is held there, so a note longer than the
   * memory reaches never wraps the word into a short delay. */
  if (!(length < top)) {
    held = 1;
    samples = (uint32_t)(k_tempo_word_max - k_tempo_echo_offset);
  } else if (length < bottom) {
    held = 1;
    samples = (uint32_t)(k_tempo_word_min - k_tempo_echo_offset);
  } else {
    samples = (uint32_t)(length + 0.5);
  }
  if (limited != NULL) {
    *limited = held;
  }
  return (samples + (uint32_t)k_tempo_echo_offset) << 8;
}

uint32_t dp4_param_ops4_tempo(uint8_t note, uint8_t bpm, uint8_t control, int8_t fine,
                              const dp4_param_ops4_clock *clock) {
  uint16_t beat_ms;

  if (control == 0u) {
    beat_ms = knob_beat_ms(bpm);
  } else if (control == 1u) {
    beat_ms = clock->midi;
  } else {
    beat_ms = clock->tap;
  }
  return tempo_word(beat_ms, note, fine);
}

uint32_t dp4_param_ops4_tempo_host(double beat_ms, uint8_t note, uint8_t bpm, int8_t fine) {
  if (!isfinite(beat_ms) || !(beat_ms > 0.0)) {
    return tempo_word(knob_beat_ms(bpm), note, fine);
  }
  return tempo_exact_word(beat_ms, note, fine, NULL);
}

double dp4_param_ops4_tempo_ms(uint32_t word) {
  uint32_t const samples =
      (((word >> 8) & 0xffffu) + 0x10000u - (uint32_t)k_tempo_echo_offset) & 0xffffu;

  return (double)samples / k_samples_per_ms;
}

int dp4_param_ops4_tempo_limited(double beat_ms, uint8_t note, int8_t fine) {
  int limited = 0;

  if (isfinite(beat_ms) && (beat_ms > 0.0)) {
    (void)tempo_exact_word(beat_ms, note, fine, &limited);
  }
  return limited;
}

uint32_t dp4_param_ops4_ddl_word(uint16_t ms) {
  /* $37ca: the eight-bit multiplier $8e over the millisecond count, two 24-bit
   * right shifts, then the top two bytes of the result with seven added. */
  uint32_t const scaled = ((uint32_t)ms * 0x8eu) >> 2;
  uint16_t const word = (uint16_t)((uint16_t)scaled + 7u);

  return (uint32_t)word << 8;
}

/* $3bfa: one delay memory covers 1834 ms, so the first unit takes at most that and
 * the second the rest, and past two memories both are clamped. */
static dp4_param_ops4_ddl_pair ddl_split(uint16_t ms) {
  dp4_param_ops4_ddl_pair words;
  uint16_t const full = DP4_PARAM_OPS4_DDL_UNIT_MS;

  if (ms < full) {
    words.own = dp4_param_ops4_ddl_word(ms);
    words.next = dp4_param_ops4_ddl_word(0u);
    return words;
  }
  uint32_t const rest = (uint32_t)ms - (uint32_t)full;
  // cppcheck-suppress knownConditionTrueFalse
  uint32_t const second = (rest > (uint32_t)full) ? (uint32_t)full : rest;
  words.own = dp4_param_ops4_ddl_word(full);
  /* A knob past two memories clamps both units; cppcheck only traces the firmware's
   * own 3668 ms and calls the comparison dead. */
  words.next = dp4_param_ops4_ddl_word((uint16_t)second);
  return words;
}

dp4_param_ops4_ddl_pair dp4_param_ops4_ddl_time(uint16_t ms) { return ddl_split(ms); }

/* $3bb8 and $3bbe: the same word into GPR `gpr` of the record's own window and of
 * the one after it. */
static unsigned emit(dp4_param_ops4_ddl_write *out, unsigned count, uint8_t window, uint8_t gpr,
                     uint32_t word) {
  out[count].window = window;
  out[count].gpr = gpr;
  out[count].word = word;
  return count + 1u;
}

/* Mode words: $3bb1 stages $0100 and $3baa $ff00 into $e5/$e6, and both leave $e7
 * as the interpreter held it, so the low byte is the byte the previous op left
 * behind. */
static uint32_t mode_word(uint8_t high, uint8_t staged) {
  return ((uint32_t)high << 16) | (uint32_t)staged;
}

/* The GPRs each mode writes, in the routine's own order: $11 in the record's
 * window, $13 in the next unit's and $15 back in the record's, each with the byte
 * the mode stages. */
static unsigned emit_mode_words(dp4_param_ops4_ddl_write *out, uint8_t high11, uint8_t high13,
                                uint8_t high15, uint8_t staged) {
  unsigned count = emit(out, 0u, 0u, 0x11u, mode_word(high11, staged));
  count = emit(out, count, 1u, 0x13u, mode_word(high13, staged));
  return emit(out, count, 0u, 0x15u, mode_word(high15, staged));
}

unsigned dp4_param_ops4_ddl_mode(dp4_param_ops4_ddl_state *state, uint8_t staged, uint32_t loop,
                                 dp4_param_ops4_ddl_write *out) {
  unsigned count;
  dp4_param_ops4_ddl_pair words;

  switch (state->mode) {
  case 0u:
    /* $3b49: continuous, the time words go out with the mode words. */
    count = emit_mode_words(out, 0x01u, 0x01u, 0x01u, staged);
    words = ddl_split(state->ms);
    count = emit(out, count, 0u, 0x1fu, words.own);
    return emit(out, count, 1u, 0x1fu, words.next);
  case 1u:
    /* $3b64: loop and muted, which keeps the time words the units already have. */
    return emit_mode_words(out, 0xffu, 0xffu, 0xffu, staged);
  case 2u:
    /* $3b79: loop and recording, which starts the two memories over at their own
     * fullest length and clears the loop flags of GPRs $16/$17. */
    count = emit_mode_words(out, 0x01u, 0xffu, 0xffu, staged);
    count = emit(out, count, 0u, 0x17u, 0x000000u);
    count = emit(out, count, 0u, 0x16u, 0x000000u);
    count = emit(out, count, 0u, 0x17u, 0x000001u);
    words = ddl_split((uint16_t)(2u * DP4_PARAM_OPS4_DDL_UNIT_MS));
    count = emit(out, count, 0u, 0x1fu, words.own);
    return emit(out, count, 1u, 0x1fu, words.next);
  default:
    /* $3b96: loop and replay, which runs the loop position the OS reads back from
     * GPR $39: below 300 ms of recorded loop the mode falls back to Loop/Muted,
     * and past the whole memory the knob's own count takes over again. */
    count = emit_mode_words(out, 0xffu, 0x01u, 0x01u, staged);
    if ((loop >> 16) == 0u) {
      uint16_t const position = (uint16_t)loop;
      if (position < 300u) {
        /* The read of GPR $39 left the loop position in $e5..$e7 and that low byte
         * is what the fallback's three words carry. */
        count = emit_mode_words(out, 0xffu, 0xffu, 0xffu, (uint8_t)loop);
        /* A loop shorter than 300 ms is muted: the routine writes the words of
         * Loop/Muted and leaves the time the value array holds. */
        state->mode = 1u;
      } else {
        state->ms =
            (position < ((uint16_t)(2u * DP4_PARAM_OPS4_DDL_UNIT_MS))) ? position : state->ms;
      }
    }
    words = ddl_split(state->ms);
    count = emit(out, count, 0u, 0x1fu, words.own);
    return emit(out, count, 1u, 0x1fu, words.next);
  }
}
