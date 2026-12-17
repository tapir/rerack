// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Oracle check for the bank 9 host routines op $02 tail-calls, the ones the
// parameter records of algorithms 11 (Tempo Delay) and 16 (Rotating Speaker) name:
// each runs on the booted OS with the unit's value array staged in RAM and the
// interpreter's $fe pointing into it, and every GPR word it writes and the $5020
// load flag are compared against the C function in src/dp4_param_ops4.c for the
// same inputs.
//
// The four tempo routines read the beat period the MIDI clock and the footswitch
// tapping measured out of OS RAM, which no parameter reaches: each case writes
// $4fde and $4fe5 itself and passes the same values to the C function, so the model
// of that state is checked and not assumed.
//
// The ESP units are halted and ROM bank 9 is selected, so a host write is
// deterministic and the routines read their tables out of the real ROM. Each case
// fills the GPRs around the ones a routine names with a sentinel, so a missing or
// extra write fails the case instead of passing unnoticed.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <span>
#include <string>
#include <vector>

#include "hd6303_board.h"

extern "C" {
#include "dp4_param_ops4.h"
}

namespace {

int g_failures = 0;

bool check(bool ok, const std::string &what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok)
    ++g_failures;
  return ok;
}

std::vector<u8> read_file(const std::string &path) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file) {
    std::fprintf(stderr, "cannot open %s\n", path.c_str());
    std::exit(1);
  }

  std::vector<u8> data;
  u8 buffer[4096];
  size_t got = 0;
  while ((got = std::fread(buffer, 1, sizeof(buffer), file)) != 0)
    data.insert(data.end(), buffer, buffer + got);
  std::fclose(file);
  return data;
}

std::vector<u8> load_file(const std::string &path, size_t expected) {
  std::vector<u8> data = read_file(path);
  if (data.size() != expected) {
    std::fprintf(stderr, "%s: %zu bytes, expected %zu\n", path.c_str(), data.size(), expected);
    std::exit(1);
  }
  return data;
}

// Where the cases stage their inputs: the value array in the unit's own RAM, and
// the interpreter's variables in the direct page.
constexpr u16 UNIT_RECORD = 0x510d;
constexpr offs_t UNIT_WINDOW = 0x0800;
constexpr s64 CALL_BUDGET = 20'000;
constexpr int SENTINEL_SPAN = 4;

// The OS RAM the tempo routines read in place of their own clock: the beat period
// the MIDI clocks measured and the one the footswitch tapping measured.
constexpr offs_t MIDI_PERIOD = 0x4fde;
constexpr offs_t TAP_PERIOD = 0x4fe5;

std::string hex(u8 value) {
  char text[3];
  std::snprintf(text, sizeof(text), "%02x", value);
  return text;
}

std::string hex16(u16 value) {
  char text[5];
  std::snprintf(text, sizeof(text), "%04x", value);
  return text;
}

u8 sentinel(int index) { return u8(0xa5 ^ (index * 7)); }
u32 sentinel_word(int index) { return u32(sentinel(index)) << 16 | u32(sentinel(index)); }

// A GPR of one unit. The DDL's mode and time routines write the record's own unit's
// window and the one after it, so every case names the unit it reads.
u32 get_gpr(dp4::board &board, int unit, int index) {
  return u32(board.esp(unit).device().read_reg(u8(index))) & 0xffffffu;
}

// The host traffic $C5A9 makes: three data bytes and the select that writes them
// into the GPR.
void set_gpr(dp4::board &board, int unit, int index, u32 value) {
  board.esp_write(unit, 0, u8(value >> 16));
  board.esp_write(unit, 1, u8(value >> 8));
  board.esp_write(unit, 2, u8(value));
  board.esp_write(unit, 0xa0, u8(index));
}

// A GPR the routine did not name keeps its sentinel, so a case knows which ones it
// reached.
void fill_sentinels(dp4::board &board, int unit, int first, int last) {
  for (int index = first; index <= last; ++index)
    set_gpr(board, unit, index, sentinel_word(index));
}

// The latch's halt bit only stops a core that has seen a $1F write while its pin
// is high, which is how $8622 and $C8EC halt one. A unit that never got that write
// keeps executing the program the boot left in it and writes GPRs of its own,
// which would land inside the sentinels a case compares.
void halt_units(dp4::board &board) {
  board.write_byte(dp4::LATCH_ADDR, 0xf9);
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit)
    board.esp_write(unit, 0x1f, 0x7e);
}

bool all_halted(dp4::board &board) {
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    if (!board.esp(unit).halted())
      return false;
  }
  return board.esp_halt_bits() == 0x0f;
}

u16 unit_values(dp4::board &board) {
  return u16(board.peek(UNIT_RECORD + 0x1e) << 8 | board.peek(UNIT_RECORD + 0x1f));
}

struct stage_case {
  u16 fe;          // value array pointer for $FE
  u16 values_at;   // where the value array bytes are written
  std::span<const u8> values;
};

void stage(dp4::board &board, stage_case const &tested) {
  for (size_t i = 0; i < tested.values.size(); ++i)
    board.write_byte(u16(tested.values_at + i), tested.values[i]);
  board.write_byte(0x00ee, u8(UNIT_WINDOW >> 8));
  board.write_byte(0x00ef, u8(UNIT_WINDOW));
  board.write_byte(0x00fe, u8(tested.fe >> 8));
  board.write_byte(0x00ff, u8(tested.fe));
}

// The OS state a tempo case stages: the two measured beat periods.
struct clock_state {
  u16 midi;
  u16 tap;
};

void stage_clock(dp4::board &board, clock_state const &clock) {
  board.write_byte(MIDI_PERIOD, u8(clock.midi >> 8));
  board.write_byte(u16(MIDI_PERIOD + 1), u8(clock.midi));
  board.write_byte(TAP_PERIOD, u8(clock.tap >> 8));
  board.write_byte(u16(TAP_PERIOD + 1), u8(clock.tap));
}

clock_state read_clock(dp4::board &board) {
  return clock_state{
      u16(board.peek(MIDI_PERIOD) << 8 | board.peek(u16(MIDI_PERIOD + 1))),
      u16(board.peek(TAP_PERIOD) << 8 | board.peek(u16(TAP_PERIOD + 1))),
  };
}

// One GPR word a case expects the routine to have written.
struct expected_gpr {
  int index;
  u32 word;
};

class comparison {
public:
  explicit comparison(std::string routine) : m_routine(std::move(routine)) {}

  // A GPR the routine named must hold the C function's word, and one it did not
  // must still hold its sentinel.
  void gpr(dp4::board &board, int index, std::span<const expected_gpr> expected) {
    ++m_cases;
    for (expected_gpr const &one : expected) {
      if (one.index != index)
        continue;
      u32 const got = get_gpr(board, 0, index);
      if (got == one.word)
        return;
      fail(index, got, one.word);
      return;
    }
    u32 const got = get_gpr(board, 0, index);
    if (got != sentinel_word(index)) {
      ++m_mismatches;
      report_one(index, got, sentinel_word(index));
    }
  }

  // A case-level fact (the routine returned, a RAM byte held) that has no GPR
  // index of its own.
  void note(bool ok) {
    ++m_cases;
    if (ok)
      return;
    ++m_mismatches;
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s %s failed\n", m_routine.c_str(), m_context.c_str(),
                   m_detail.c_str());
  }

  void context(std::string text) { m_context = std::move(text); }
  void detail(std::string text) { m_detail = std::move(text); }

  int cases() const { return m_cases; }
  int mismatches() const { return m_mismatches; }
  const std::string &routine() const { return m_routine; }

private:
  void fail(int index, u32 got, u32 want) {
    ++m_mismatches;
    report_one(index, got, want);
  }

  void report_one(int index, u32 got, u32 want) {
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s gpr $%02x: firmware $%06x, C $%06x\n", m_routine.c_str(),
                   m_context.c_str(), index, got, want);
  }

  std::string m_routine;
  std::string m_context;
  std::string m_detail;
  int m_cases = 0;
  int m_mismatches = 0;
  int m_reported = 0;
};

// A case that runs after one that loaded a stream has to see the cores stopped
// again, or its GPR reads compare against a program of the core's own.
void check_stopped(dp4::board &board, comparison &compare) {
  compare.detail("the cores are still stopped");
  compare.note(all_halted(board));
}

// The routine ran and left the interpreter's window, value and load pointer alone,
// which is what makes the entry a tail call the interpreter does not return from.
void check_untouched(dp4::board &board, comparison &compare, stage_case const &tested) {
  u16 const fe = u16(board.peek(0x00fe) << 8 | board.peek(0x00ff));
  u16 const window = u16(board.peek(0x00ee) << 8 | board.peek(0x00ef));
  compare.detail("$fe $" + hex16(fe) + " $ee $" + hex16(window));
  compare.note(fe == tested.fe && window == UNIT_WINDOW);
}

void report(const comparison &compare) {
  check(compare.mismatches() == 0, compare.routine() + ": matches the firmware over " +
                                       std::to_string(compare.cases()) + " comparisons");
}

// $37e5: one knob byte, five per position from $fd00, into GPR $b1.
void check_motor(dp4::board &board) {
  constexpr int GPR = 0xb1;
  std::array<u8, 1> values{0};
  comparison compare("$37e5 Rotating Speaker motor");

  u16 const fe = unit_values(board);
  for (int knob = 0; knob < 256; ++knob) {
    values[0] = u8(knob);
    compare.context("knob $" + hex(values[0]));
    stage_case const tested{fe, fe, values};
    stage(board, tested);
    check_stopped(board, compare);
    fill_sentinels(board, 0, GPR - SENTINEL_SPAN, GPR + SENTINEL_SPAN);
    if (board.call_preserving(0x37e5, CALL_BUDGET) < 0) {
      compare.detail("the routine did not return");
      compare.note(false);
      continue;
    }
    check_untouched(board, compare, tested);

    std::array<expected_gpr, 1> const expected{{{GPR, dp4_param_ops4_motor(values[0])}}};
    for (int index = GPR - SENTINEL_SPAN; index <= GPR + SENTINEL_SPAN; ++index)
      compare.gpr(board, index, expected);
  }
  report(compare);
}

// $3833 ($fe-3) and $383d ($fe-2): the speed byte the speed knob selects out of the
// slow/fast pair, into GPR $6c. Both read the pair at $fe-3, so the knob position
// only decides where $fe sits.
void check_speed(dp4::board &board, u16 entry_point, int knob_at) {
  constexpr int GPR = 0x6c;
  std::array<u8, 4> values{16, 0, 0, 0}; // algorithm, Speed, Slow Speed, Fast Speed
  comparison compare("$" + hex16(entry_point) + " Rotating Speaker speed");

  u16 const fe = u16(unit_values(board) + knob_at);
  u16 const values_at = u16(fe - knob_at);
  for (u8 selector : {0x00, 0x01, 0x02, 0x80, 0xff}) {
    for (u8 slow : {0x00, 0x01, 0x03, 0x29, 0x7f, 0x80, 0xff}) {
      for (u8 fast : {0x00, 0x01, 0x03, 0x29, 0x7f, 0x80, 0xff}) {
        values[1] = selector;
        values[2] = slow;
        values[3] = fast;
        compare.context("Speed $" + hex(selector) + " pair $" + hex(slow) + "/$" + hex(fast));
        stage_case const tested{fe, values_at, values};
        stage(board, tested);
        check_stopped(board, compare);
        fill_sentinels(board, 0, GPR - SENTINEL_SPAN, GPR + SENTINEL_SPAN);
        if (board.call_preserving(entry_point, CALL_BUDGET) < 0) {
          compare.detail("the routine did not return");
          compare.note(false);
          continue;
        }
        check_untouched(board, compare, tested);

        std::array<expected_gpr, 1> const expected{
            {{GPR, dp4_param_ops4_speed(selector, slow, fast)}}};
        for (int index = GPR - SENTINEL_SPAN; index <= GPR + SENTINEL_SPAN; ++index)
          compare.gpr(board, index, expected);
      }
    }
  }
  report(compare);
}

// $3847 ($fe-1): the same word, then the program at $382c, which loads one of the
// two five-word streams the Speed knob selects.
void check_speed_program(dp4::board &board) {
  std::array<u8, 4> values{16, 0, 0, 0}; // algorithm, Speed, Slow Speed, Fast Speed
  comparison compare("$3847 Rotating Speaker speed and stream");

  u16 const fe = u16(unit_values(board) + 1);
  u16 const values_at = u16(fe - 1);
  for (u8 selector : {0x00, 0x01}) {
    for (u8 slow : {0x03, 0x29}) {
      for (u8 fast : {0x03, 0x29, 0xff}) {
        values[1] = selector;
        values[2] = slow;
        values[3] = fast;
        compare.context("Speed $" + hex(selector) + " pair $" + hex(slow) + "/$" + hex(fast));
        stage_case const tested{fe, values_at, values};
        stage(board, tested);
        board.write_byte(0x5020, 0xa5);
        fill_sentinels(board, 0, 0x5c, 0x6e);
        if (board.call_preserving(0x3847, CALL_BUDGET) < 0) {
          compare.detail("the routine did not return");
          compare.note(false);
          continue;
        }
        // The loader starts the cores it wrote to, and a running core answers the
        // host port differently, so the case stops them again before reading back.
        halt_units(board);
        check_untouched(board, compare, tested);

        std::array<u8, 1> const speed{selector};
        std::array<dp4_param_ops4_write, 5> writes{};
        unsigned const count = dp4_param_ops4_speed_stream(speed[0], writes.data());
        compare.detail("the stream loaded " + std::to_string(count) + " words");
        compare.note(count == 5u);

        std::array<expected_gpr, 6> expected{};
        expected[0] = {0x6c, dp4_param_ops4_speed(selector, slow, fast)};
        for (unsigned entry = 0; entry < count; ++entry)
          expected[entry + 1] = {int(writes[entry].gpr), writes[entry].word};
        for (int index = 0x5c; index <= 0x6e; ++index)
          compare.gpr(board, index, std::span<const expected_gpr>(expected.data(), count + 1));

        compare.detail("$5020 holds $" + hex(board.peek(0x5020)));
        compare.note(board.peek(0x5020) == 0x00);
      }
    }
  }
  report(compare);
}

// One tempo case: the four value bytes the routines read, the clock select, and the
// OS RAM state the non-knob clocks come from.
struct tempo_case {
  u8 note;
  u8 bpm;
  u8 control;
  s8 fine;
  clock_state clock;
};

// $3872, $3879, $387f and $3884: the delay time into GPR $1f. The four differ only
// in where $fe sits, so `window_at` is 0..3 bytes below where the four value bytes
// are staged.
void check_tempo(dp4::board &board, u16 entry_point, int window_at) {
  constexpr int GPR = 0x1f;
  std::array<u8, 4> values{0, 0, 0, 0};
  comparison compare("$" + hex16(entry_point) + " Tempo Delay time");

  u16 const fe = u16(unit_values(board) + 4 - window_at);
  u16 const values_at = u16(fe - window_at);

  std::vector<tempo_case> const steps = [] {
    std::vector<tempo_case> out;
    clock_state const clock{0x01f4, 0x0258};
    for (int bpm = DP4_PARAM_OPS4_BPM_MIN; bpm <= DP4_PARAM_OPS4_BPM_MAX; ++bpm)
      out.push_back({5, u8(bpm), 0, 0, clock});
    for (int note = 0; note <= DP4_PARAM_OPS4_NOTE_MAX; ++note)
      out.push_back({u8(note), 120, 0, 0, clock});
    for (u8 control : {0x00, 0x01, 0x02, 0x03, 0xff})
      for (u8 bpm : {50, 90, 120, 250})
        out.push_back({7, bpm, control, 0, clock});
    for (s8 fine : {s8(-99), s8(-10), s8(-1), s8(0), s8(1), s8(10), s8(99)})
      for (int bpm : {50, 120, 250})
        out.push_back({5, u8(bpm), 0, fine, clock});
    for (clock_state const state :
         {clock_state{0x0000, 0xffff}, clock_state{0x0001, 0x0002}, clock_state{0x04b0, 0x0012}})
      for (u8 control : {0x01, 0x02})
        out.push_back({11, 120, control, 0, state});
    return out;
  }();

  for (tempo_case const &step : steps) {
    values[0] = step.note;
    values[1] = step.bpm;
    values[2] = step.control;
    values[3] = u8(step.fine);
    compare.context("note $" + hex(step.note) + " bpm $" + hex(step.bpm) + " control $" +
                    hex(step.control) + " fine " + std::to_string(int(step.fine)) + " clock $" +
                    hex16(step.clock.midi) + "/$" + hex16(step.clock.tap));
    stage_case const tested{fe, values_at, values};
    stage(board, tested);
    stage_clock(board, step.clock);
    check_stopped(board, compare);
    fill_sentinels(board, 0, GPR - SENTINEL_SPAN, GPR + SENTINEL_SPAN);
    if (board.call_preserving(entry_point, CALL_BUDGET) < 0) {
      compare.detail("the routine did not return");
      compare.note(false);
      continue;
    }
    check_untouched(board, compare, tested);

    dp4_param_ops4_clock const model_clock{step.clock.midi, step.clock.tap};
    std::array<expected_gpr, 1> const expected{
        {{GPR, dp4_param_ops4_tempo(step.note, step.bpm, step.control, step.fine, &model_clock)}}};
    for (int index = GPR - SENTINEL_SPAN; index <= GPR + SENTINEL_SPAN; ++index)
      compare.gpr(board, index, expected);

    clock_state const left = read_clock(board);
    compare.detail("the measured beat periods are now $" + hex16(left.midi) + "/$" +
                   hex16(left.tap));
    compare.note(left.midi == step.clock.midi && left.tap == step.clock.tap);
  }
  report(compare);
}

// The host's beat rule, which no parameter record can reach. A beat of NaN, zero,
// negative or infinite leaves the Internal Clock Tempo knob the source, word for word.
// Any other beat runs the note at its true length at the device rate: the words below are
// the nearest sample of each length, plus the five samples between the word and the echo,
// and one Fine Tune step is 35.5 samples.
void check_host_tempo() {
  comparison compare("the host's beat length");
  dp4_param_ops4_clock const clock{0x0000, 0x0000};
  double const nan = std::numeric_limits<double>::quiet_NaN();
  double const inf = std::numeric_limits<double>::infinity();

  for (int bpm = DP4_PARAM_OPS4_BPM_MIN; bpm <= DP4_PARAM_OPS4_BPM_MAX; ++bpm) {
    for (u8 note : {u8(0), u8(2), u8(4), u8(DP4_PARAM_OPS4_NOTE_MAX)}) {
      for (s8 fine : {s8(0), s8(-99), s8(99)}) {
        u32 const knob = dp4_param_ops4_tempo(note, u8(bpm), 0, fine, &clock);
        compare.context("bpm " + std::to_string(bpm) + " note $" + hex(note) + " fine " +
                        std::to_string(int(fine)));
        for (double beat : {nan, 0.0, -480.0, inf}) {
          compare.detail("a beat of " + std::to_string(beat) + " does not fall back to the knob");
          compare.note(dp4_param_ops4_tempo_host(beat, note, u8(bpm), fine) == knob);
          compare.detail("a beat of " + std::to_string(beat) + " is reported limited");
          compare.note(dp4_param_ops4_tempo_limited(beat, note, fine) == 0);
        }
      }
    }
  }

  // One sample of the device rate is 27.99 microseconds: 500 ms is 17860.48 of them, so a
  // 1/4 note at that bpm is 17860 and the word the program reads is 17865. The firmware's
  // own 1/8 triplet would be 5829, a 1/3 note being 5953.49 samples and not 21/64 of a
  // beat.
  compare.context("the exact note length");
  compare.detail("a 1/4 note at 500 ms is not 500 ms of samples");
  compare.note(dp4_param_ops4_tempo_host(500.0, u8(8), u8(120), s8(0)) == (17865u << 8));
  compare.detail("a 1/8 triplet at 500 ms is not the firmware's 21/64 of a beat");
  compare.note(dp4_param_ops4_tempo_host(500.0, u8(4), u8(120), s8(0)) == (5958u << 8));
  compare.detail("a Fine Tune step is not 35.5 samples");
  compare.note(dp4_param_ops4_tempo_host(500.0, u8(8), u8(120), s8(99)) == (21380u << 8));
  compare.note(dp4_param_ops4_tempo_host(500.0, u8(8), u8(120), s8(-99)) == (14351u << 8));

  // The ends of the word's scale hold a note that reaches past them, instead of wrapping.
  compare.context("the ends of the delay word");
  compare.detail("a 1/2 note past the memory wraps instead of holding");
  compare.note(dp4_param_ops4_tempo_host(2500.0, u8(11), u8(120), s8(0)) == (0xffe7u << 8));
  compare.detail("a note past the memory is not reported limited");
  compare.note(dp4_param_ops4_tempo_limited(2500.0, u8(11), s8(0)) != 0);
  compare.detail("a note shorter than two samples does not hold");
  compare.note(dp4_param_ops4_tempo_host(0.1, u8(0), u8(120), s8(-99)) == (7u << 8));
  compare.note(dp4_param_ops4_tempo_limited(0.1, u8(0), s8(-99)) != 0);
  compare.detail("a note inside the memory is reported limited");
  compare.note(dp4_param_ops4_tempo_limited(500.0, u8(8), s8(0)) == 0);
  report(compare);
}

// One GPR word a DDL case expects, and the unit it lands in.
struct expected_ddl_gpr {
  int unit;
  int index;
  u32 word;
};

// Both units from `first` to `last`: a GPR a routine names must hold the C
// function's word and one it does not must still hold its sentinel.
void compare_ddl(dp4::board &board, comparison &compare, int first, int last,
                 std::span<const expected_ddl_gpr> expected) {
  for (int unit = 0; unit < 2; ++unit) {
    for (int index = first; index <= last; ++index) {
      u32 want = sentinel_word(index);
      for (expected_ddl_gpr const &one : expected) {
        if ((one.unit == unit) && (one.index == index))
          want = one.word;
      }
      u32 const got = get_gpr(board, unit, index);
      compare.detail("unit " + std::string(1, char('A' + unit)) + " GPR $" + hex(u8(index)) +
                     ": firmware $" + hex16(u16(got >> 8)) + hex(got) + ", C $" +
                     hex16(u16(want >> 8)) + hex(want));
      compare.note(got == want);
    }
  }
}

// $3bf6: the Delay Time knob split between the two units' GPR $1f.
void check_ddl_time(dp4::board &board) {
  std::array<u8, 3> values{};
  comparison compare("$3bf6 3.3 sec DDL delay time");

  u16 const array = unit_values(board);
  u16 const fe = u16(array + 1);
  std::vector<int> const sweep = [] {
    std::vector<int> list;
    for (int ms = 0; ms <= 40; ++ms)
      list.push_back(ms);
    for (int ms = 41; ms <= 3700; ms += 7)
      list.push_back(ms);
    for (int ms : {1833, 1834, 1835, 2500, 3667, 3668, 3669, 4000, 0xfffe, 0xffff})
      list.push_back(ms);
    return list;
  }();

  for (int const ms : sweep) {
    values[0] = 0x2b; // the algorithm byte the value array starts with
    values[1] = u8(unsigned(ms) >> 8);
    values[2] = u8(unsigned(ms));
    compare.context("ms $" + hex16(u16(ms)));
    stage_case const tested{fe, u16(fe - 1), values};
    stage(board, tested);
    for (int unit = 0; unit < 2; ++unit)
      fill_sentinels(board, unit, 0x1f - SENTINEL_SPAN, 0x1f + SENTINEL_SPAN);
    if (board.call_preserving(0x3bf6, CALL_BUDGET) < 0) {
      compare.detail("the routine did not return");
      compare.note(false);
      continue;
    }
    check_stopped(board, compare);

    dp4_param_ops4_ddl_pair const words = dp4_param_ops4_ddl_time(u16(ms));
    std::array<expected_ddl_gpr, 2> const expected{{{0, 0x1f, words.own}, {1, 0x1f, words.next}}};
    compare_ddl(board, compare, 0x1f - SENTINEL_SPAN, 0x1f + SENTINEL_SPAN, expected);
  }
  report(compare);
}

// $3b3c: the Delay Mode knob, the mode words of both units and the time they run
// at, plus the value bytes it leaves behind.
void check_ddl_mode(dp4::board &board) {
  comparison compare("$3b3c 3.3 sec DDL delay mode");

  u16 const array = unit_values(board);
  u16 const fe = u16(array + 10);
  for (int mode : {0, 1, 2, 3, 4, 0xff}) {
    for (int ms : {0, 7, 300, 500, 1833, 1834, 2500, 3667, 3668, 4000}) {
      for (u8 staged : {u8(0x00), u8(0x5a), u8(0xff)}) {
        for (u32 loop :
             {0x000000u, 0x00012bu, 0x00012cu, 0x000e54u, 0x000e55u, 0x00ffffu, 0x010000u}) {
          compare.context("mode $" + hex(u8(mode)) + " ms $" + hex16(u16(ms)) + " staged $" +
                          hex(staged) + " loop $" + hex16(u16(loop)));
          std::array<u8, 11> values{};
          values[0] = 0x2b; // the algorithm byte the value array starts with
          values[1] = u8(unsigned(ms) >> 8);
          values[2] = u8(unsigned(ms));
          values[10] = u8(mode);
          stage_case const tested{fe, array, values};
          stage(board, tested);
          set_gpr(board, 0, 0x39, loop);
          board.write_byte(0x00e7, staged);
          for (int unit = 0; unit < 2; ++unit)
            fill_sentinels(board, unit, 0x0f, 0x24);
          if (board.call_preserving(0x3b3c, CALL_BUDGET) < 0) {
            compare.detail("the routine did not return");
            compare.note(false);
            continue;
          }
          check_stopped(board, compare);

          dp4_param_ops4_ddl_state state{u8(mode), u16(ms)};
          std::array<dp4_param_ops4_ddl_write, 8> words{};
          unsigned const count = dp4_param_ops4_ddl_mode(&state, staged, loop, words.data());
          std::vector<expected_ddl_gpr> expected;
          expected.reserve(count);
          for (unsigned index = 0; index < count; ++index) {
            // Loop/Replay re-splits a position it reads off the unit's own core,
            // which a knob vector cannot carry: its mode words and value bytes are
            // compared and its GPR $1f words are not. See the header.
            if ((mode >= 3) && (words[index].gpr == 0x1fu))
              continue;
            expected.push_back(expected_ddl_gpr{int(words[index].window), int(words[index].gpr),
                                                words[index].word});
          }
          if (mode >= 3) {
            compare_ddl(board, compare, 0x0f, 0x1e, expected);
            compare_ddl(board, compare, 0x20, 0x24, expected);
          } else {
            compare_ddl(board, compare, 0x0f, 0x24, expected);
          }

          // The value bytes the routine left: the mode byte and the time word,
          // which is what the next Delay Time send reads back.
          u8 const left_mode = board.peek(u16(array + 10));
          u16 const left_ms = u16(board.peek(u16(array + 1)) << 8 | board.peek(u16(array + 2)));
          compare.detail("the value array holds mode $" + hex(left_mode) + " ms $" +
                         hex16(left_ms) + ", C $" + hex(state.mode) + " ms $" + hex16(state.ms));
          compare.note((left_mode == state.mode) && (left_ms == state.ms));

          // $3b3c rewrites the interpreter's value pointer to the array base, which
          // is the one direct-page word it does not leave alone.
          u16 const after = u16(board.peek(0x00fe) << 8 | board.peek(0x00ff));
          compare.detail("$fe $" + hex16(after) + " after the routine");
          compare.note(after == array);
        }
      }
    }
  }
  report(compare);
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  std::string const dir = (argc > 1) ? argv[1] : "../firmware";
  std::vector<u8> const os_rom = load_file(dir + "/os_8000.bin", 0x8000);
  std::vector<u8> const ucode_rom = load_file(dir + "/ucode.bin", 0x20000);

  dp4::board board(os_rom, ucode_rom);
  board.run_msec(4000);

  // A halted unit takes the host GPR write the OS makes without running, and the
  // routines read their tables from bank 9, so both have to be set first.
  board.write_byte(dp4::LATCH_ADDR, 0xf9);
  // $838A is the 1 ms tick, and it runs firmware timer callbacks that use the same
  // direct page the cases stage; masking interrupts keeps their inputs whole.
  board.cpu().set_cc(u8(board.cpu().cc() | 0x10));
  halt_units(board);
  bool stopped = board.rom_bank() == 9 && board.esp_halt_bits() == 0x0f;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit)
    stopped = stopped && board.esp(unit).halted();
  check(stopped, "bank 9 selected with all four ESP cores stopped");

  check_motor(board);
  check_speed(board, 0x3833, 3);
  check_speed(board, 0x383d, 2);
  check_speed_program(board);
  check_tempo(board, 0x3872, 3);
  check_tempo(board, 0x3879, 2);
  check_tempo(board, 0x387f, 1);
  check_tempo(board, 0x3884, 0);
  check_host_tempo();
  check_ddl_time(board);
  check_ddl_mode(board);

  if (g_failures != 0) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }
  std::printf("\nall checks passed\n");
  return 0;
}
