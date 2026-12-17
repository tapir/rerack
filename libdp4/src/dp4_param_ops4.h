/* The bank 9 host routines op $02 tail-calls, the eight the parameter records of
 * algorithms 11 and 16 name.
 *
 * op $02 ($3239 in dp4_param_ops2.h) loads the 16-bit address its two program
 * bytes hold and jumps to it with the value pointer $fe still on the knob, so the
 * routine it enters, not the interpreter, decides what the knob writes. Two of the
 * ten addresses the records carry belong to algorithms this library does not port
 * ($3b3c and $3bf6, the 3.3 sec DDL 2U). The eight the records of algorithms 11,
 * 16 and 43 name are all covered:
 *
 *   $37e5  Rotating Spkr, the motor level from one knob byte into GPR $b1
 *   $3833  Rotating Spkr, the selected speed byte into GPR $6c, pair at $fe-3
 *   $383d  the same with the pair at $fe-2
 *   $3847  the same with the pair at $fe-1, then runs the program at $382c, which
 *          loads one of two five-word streams into GPRs $60, $61, $62, $69, $6a
 *   $3872  Tempo Delay, the delay time into GPR $1f, window at $fe-3
 *   $3879  the same with the window at $fe-2
 *   $387f  the same with the window at $fe-1
 *   $3884  the same with the window at $fe
 *   $3b3c  3.3 sec DDL 2U, the Delay Mode knob: the mode words of the two units
 *          and, apart from Loop/Muted, the delay time they are running at
 *   $3bf6  3.3 sec DDL 2U, the Delay Time knob: the milliseconds split between the
 *          two units' memories, 1834 ms each
 *
 * The four tempo routines are one computation over the same four value bytes
 * (TempoDelayTime, Internal Clock Tempo, Tempo Control, TempoDelay Fine Tune) and
 * differ only in where $fe sits, so one function serves all four. Their owner is
 * the host in this library: dp4_param_ops4_tempo() is the firmware's own rule,
 * clock variables and all, and dp4_param_ops4_tempo_host() is the host's beat
 * length in place of the Internal Clock knob.
 *
 * The tables these routines read are in dp4_param_tables_ops4.c, generated from
 * bank 9 by gen_param_tables.py. Every function is pure: no allocation, no
 * global state, no I/O.
 */
#ifndef DP4_PARAM_OPS4_H
#define DP4_PARAM_OPS4_H

#include <stdint.h>

/* The Internal Clock Tempo knob's window. */
#define DP4_PARAM_OPS4_BPM_MIN 50
#define DP4_PARAM_OPS4_BPM_MAX 250

/* One delay memory of the 3.3 sec DDL 2U: the 3668 ms the Delay Time knob spans,
 * halved, which is the most a unit's memory holds. */
#define DP4_PARAM_OPS4_DDL_UNIT_MS 1834

/* TempoDelayTime's window: 12 note lengths from a 1/32 note to a whole one. */
#define DP4_PARAM_OPS4_NOTE_MAX 11

/* The beat period per Internal Clock Tempo position, floor(60000/bpm) ms for bpm
 * 50..250, and the note index as the multiplier the delay length is that fraction
 * of a beat. */
extern const uint8_t dp4_param_ops4_tab_2b7f[402];
extern const uint8_t dp4_param_ops4_tab_2d11[12];

/* The two streams the program at $382c selects between: five entries of a select
 * byte and a 24-bit value each, the speeds' motor words. */
extern const uint8_t dp4_param_ops4_stream_37fc[20];
extern const uint8_t dp4_param_ops4_stream_3814[20];

/* The OS state the tempo routines read in place of their own clock: the beat
 * period in milliseconds that MIDI clocks measured ($4fde) and the one footswitch
 * tapping measured ($4fe5). */
typedef struct {
  uint16_t midi;
  uint16_t tap;
} dp4_param_ops4_clock;

/* One GPR word a stream writes: the select byte the loader passes as the GPR
 * number and the 24-bit value. */
typedef struct {
  uint8_t gpr;
  uint32_t word;
} dp4_param_ops4_write;

/* $37e5: the Rotating Speaker motor level into GPR $b1, $7f0000 plus the knob's
 * own five-step offset from $fd00 in the word's low 16 bits, which a knob of 0
 * makes $7ffd00 and the Inertia knob's top $7fff7b. Alg 16 with the Inertia knob. */
uint32_t dp4_param_ops4_motor(uint8_t knob);

/* $3859, the tail the three $38xx speed routines share: the byte the speed knob
 * selects out of a slow/fast pair, into GPR $6c's middle byte. `selector` is the Speed knob and
 * the other two are the pair's bytes in the routine's own order, so which value
 * byte is which belongs to the caller. Alg 16 with the Slow Speed, Fast Speed and
 * Speed knobs. */
uint32_t dp4_param_ops4_speed(uint8_t selector, uint8_t slow, uint8_t fast);

/* $382c, the program op $3847 runs once it has written GPR $6c: op $2b over two
 * entries, so the Speed knob loads the stream its value selects. Writes the five
 * GPR words of that stream to `out` in the order the loader writes them and
 * returns five; a knob past the program's count of two loads nothing and returns
 * zero. Alg 16 with the Speed knob. */
unsigned dp4_param_ops4_speed_stream(uint8_t speed, dp4_param_ops4_write *out);

/* The four tempo routines, which land on GPR $1f: the delay time in the
 * interpreter's scale, from the note index `note`, the clock `bpm`, the Tempo
 * Control byte and the signed fine tune. `control` picks the clock the way the
 * firmware's own selector does: 0 the Internal Clock Tempo knob, 1 `clock.midi`,
 * anything else `clock.tap`. Alg 11 with all four of its tempo knobs. */
uint32_t dp4_param_ops4_tempo(uint8_t note, uint8_t bpm, uint8_t control, int8_t fine,
                              const dp4_param_ops4_clock *clock);

/* The same word with the host's beat length standing in for the Internal Clock
 * Tempo knob, which is the whole tempo source the library exposes. A beat that is
 * NaN, zero, negative or infinite is the host saying it has no tempo, and leaves the
 * knob the source with the firmware's own math, bit for bit. Any other beat runs the
 * note at its exact length: the beat times the note's true ratio times the device
 * rate, plus 35.5 samples per Fine Tune step, rounded to the nearest sample the delay
 * word can hold and held at the ends of its scale instead of wrapping. */
uint32_t dp4_param_ops4_tempo_host(double beat_ms, uint8_t note, uint8_t bpm, int8_t fine);

/* The delay a tempo word runs, in milliseconds at the device rate, for the report:
 * the word's own sample count less the five samples between it and the echo, and so
 * what the effect plays even where the firmware's scale wraps. */
double dp4_param_ops4_tempo_ms(uint32_t word);

/* Whether the exact path held `beat_ms` at one of those ends: nonzero only for a
 * positive finite beat whose note is out of reach, so a beat that follows the
 * firmware's clock is never limited. */
int dp4_param_ops4_tempo_limited(double beat_ms, uint8_t note, int8_t fine);

/* One GPR word a $3b3c case writes: `window` is 0 for the record's own unit ($ee in
 * the interpreter) and 1 for the unit after it ($ee + $200), which is where the
 * knob's own program sends the second half of the DDL. */
typedef struct {
  uint8_t window;
  uint8_t gpr;
  uint32_t word;
} dp4_param_ops4_ddl_write;

/* The delay-time word one unit's address generator takes for `ms` milliseconds:
 * the $37ca scale, ((ms * $8e) >> 2) + 7 in the word's top two bytes. The whole
 * scale overflows 16 bits for a delay past $ffe0/0x8e*4 ms, and the routine keeps
 * what the 16-bit add leaves, so a delay that long wraps. */
uint32_t dp4_param_ops4_ddl_word(uint16_t ms);

/* $3bf6: the Delay Time knob, 0..3668 ms, split between the two units because the
 * memories run in series: the first unit takes at most 1834 ms and the second the
 * rest, and both clamp there. `own` is the word for the record's own unit's GPR
 * $1f and `next` the one for the unit after it. Alg 43 with the Delay Time knob. */
typedef struct {
  uint32_t own;
  uint32_t next;
} dp4_param_ops4_ddl_pair;

dp4_param_ops4_ddl_pair dp4_param_ops4_ddl_time(uint16_t ms);

/* The value bytes $3b3c leaves behind: the Delay Mode byte and the Delay Time word
 * of the unit's array, which the routine itself clamps and the loop modes rewrite. */
typedef struct {
  uint8_t mode;
  uint16_t ms;
} dp4_param_ops4_ddl_state;

/* $3b3c: the Delay Mode knob (0 Continuous, 1 Loop/Muted, 2 Loop/Record, 3
 * Loop/Replay), which rewrites the words the two units' programs read as their
 * mode and, apart from Loop/Muted, sends the delay time again. `staged` is the
 * interpreter's $e7 on entry, which the mode words take as their low byte; `loop`
 * is the word the OS reads back from GPR $39 of the record's own unit, the loop
 * position Loop/Replay runs at. `state` carries the value bytes in and out. Writes
 * up to eight entries to `out` in the routine's own order and returns how many.
 *
 * Loop/Replay re-splits a count it reads back off the unit's own running program, so
 * its GPR $1f words are only exact where the read-back word's top byte is set and
 * the routine keeps the value array's own count; the oracle check compares its mode
 * words and value bytes and leaves those two words to the live loop position. */
unsigned dp4_param_ops4_ddl_mode(dp4_param_ops4_ddl_state *state, uint8_t staged, uint32_t loop,
                                 dp4_param_ops4_ddl_write *out);

#endif /* DP4_PARAM_OPS4_H */
