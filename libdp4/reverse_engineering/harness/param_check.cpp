// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Oracle check for the parameter VM helpers in src/dp4_param.c: the firmware's
// own bank-9 handlers run on the booted OS, with the interpreter's direct-page
// variables staged in RAM, and every GPR word and unit-record field they produce
// is compared against the C function for the same decoded inputs.
//
// The ESP units are halted and ROM bank 9 is selected, so a host write is
// deterministic and the handlers read their tables out of the real ROM. Each
// case fills the GPRs around the ones the program names with a sentinel, so a
// missing or extra write fails the case instead of passing unnoticed.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "hd6303_board.h"

extern "C" {
#include "dp4_param.h"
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

// Where the cases stage their inputs: program bytes and the value array in
// external RAM, the interpreter's variables in the direct page.
constexpr u16 PROGRAM = 0x6000;
constexpr u16 UNIT_RECORD = 0x510d;
constexpr u16 RECORD_STRIDE = 0x3c;
constexpr offs_t UNIT_WINDOW = 0x0800;
constexpr s64 CALL_BUDGET = 20'000;
constexpr int SENTINEL_SPAN = 4;

// The op byte's flag variants, which select the unit the writes go to.
constexpr std::array<u8, 4> FLAGS{0x00, 0x40, 0x80, 0xc0};
constexpr int SAMPLED_VALUES = 16;

// The flag only picks a window, so the first variant sweeps every knob value and
// the others every sixteenth.
int sweep_count(u8 flags) { return (flags == 0) ? 256 : SAMPLED_VALUES; }
u8 sweep_value(u8 flags, int step) { return (flags == 0) ? u8(step) : u8(step * 16 + 15); }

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

bool is_sentinel(dp4::board &board, int unit, int index) {
  return u32(board.esp(unit).device().read_reg(u8(index))) == sentinel_word(index);
}

// The same host traffic $C5A9 makes: three data bytes and the select that writes
// them into the GPR.
void set_gpr(dp4::board &board, int unit, int index, u32 value) {
  board.esp_write(unit, 0, u8(value >> 16));
  board.esp_write(unit, 1, u8(value >> 8));
  board.esp_write(unit, 2, u8(value));
  board.esp_write(unit, 0xa0, u8(index));
}

// A GPR the program did not name keeps its sentinel, so a case knows which ones
// the handler reached.
void fill_sentinels(dp4::board &board, int unit, int first, int last) {
  for (int index = first; index <= last; ++index)
    set_gpr(board, unit, index, sentinel_word(index));
}

// The latch's halt bit only stops a core that has seen a $1F write while its pin
// is high, which is how $8622 and $C8EC halt one. A unit that never got that write
// keeps executing the program the boot left in it and writes GPRs of its own,
// which would land inside the sentinels a case compares.
void halt_units(dp4::board &board) {
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit)
    board.esp_write(unit, 0x1f, 0x7e);
}

u16 unit_record(int unit) { return u16(UNIT_RECORD + unit * RECORD_STRIDE); }

u16 unit_values(dp4::board &board, int unit) {
  u16 const record = unit_record(unit);
  return u16(board.peek(record + 0x1e) << 8 | board.peek(record + 0x1f));
}

struct stage_case {
  std::span<const u8> program; // op byte first, as the interpreter found it
  u8 op;                       // the same op byte, left in $503B
  u16 fe;                      // value array pointer for $FE
  u16 values_at;               // where the value array bytes are written
  std::span<const u8> values;
};

void stage(dp4::board &board, stage_case const &tested) {
  for (size_t i = 0; i < tested.program.size(); ++i)
    board.write_byte(u16(PROGRAM + i), tested.program[i]);
  for (size_t i = 0; i < tested.values.size(); ++i)
    board.write_byte(u16(tested.values_at + i), tested.values[i]);
  board.write_byte(0x00ee, u8(UNIT_WINDOW >> 8));
  board.write_byte(0x00ef, u8(UNIT_WINDOW));
  board.write_byte(0x00fe, u8(tested.fe >> 8));
  board.write_byte(0x00ff, u8(tested.fe));
  board.write_byte(0x503b, tested.op);
  board.write_byte(0x00fc, u8((PROGRAM + 1) >> 8));
  board.write_byte(0x00fd, u8((PROGRAM + 1) & 0xff));
}

// The handler advances $FC past the bytes it consumed, which is where the
// interpreter resumes reading ops, and leaves the direct-page inputs alone: both
// have to hold or the case compared the wrong thing.
// One GPR word a case expects the program to have written.
struct expected_gpr {
  int index;
  u32 word;
};

class comparison {
public:
  explicit comparison(std::string op) : m_op(std::move(op)) {}

  // A GPR the program named must hold the C function's word, and one it did not
  // must still hold its sentinel.
  void gpr(dp4::board &board, int unit, int index, std::span<const expected_gpr> expected) {
    ++m_cases;
    for (expected_gpr const &one : expected) {
      if (one.index != index)
        continue;
      u32 const got = u32(board.esp(unit).device().read_reg(u8(index)));
      if (got == one.word)
        return;
      fail(index, got, one.word);
      return;
    }
    u32 const got = u32(board.esp(unit).device().read_reg(u8(index)));
    if (got != sentinel_word(index)) {
      ++m_mismatches;
      report_one(index, got, sentinel_word(index));
    }
  }

  // A case-level fact (the handler returned, a record byte held) that has no GPR
  // index of its own.
  void note(bool ok) {
    ++m_cases;
    if (ok)
      return;
    ++m_mismatches;
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s %s failed\n", m_op.c_str(), m_context.c_str(), m_detail.c_str());
  }

  // The staged inputs a failure names, set once per case, and the check inside
  // it that failed.
  void context(std::string text) { m_context = std::move(text); }
  void detail(std::string text) { m_detail = std::move(text); }

  int cases() const { return m_cases; }
  int mismatches() const { return m_mismatches; }
  const std::string &op() const { return m_op; }

private:
  void fail(int index, u32 got, u32 want) {
    ++m_mismatches;
    report_one(index, got, want);
  }

  void report_one(int index, u32 got, u32 want) {
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s gpr $%02x: firmware $%06x, C $%06x\n", m_op.c_str(),
                   m_context.c_str(), index, got, want);
  }

  std::string m_op;
  std::string m_context;
  std::string m_detail;
  int m_cases = 0;
  int m_mismatches = 0;
  int m_reported = 0;
};

// `consumed` is the op byte plus the parameter bytes the handler reads; the mix
// ops skip the GPR index bytes along with the write they describe, so a
// suppressed step leaves $FC on them. The handler also has to leave the
// interpreter's variables alone, or the case compared something else.
void run_handler(dp4::board &board, comparison &compare, u16 entry, stage_case const &tested,
                 size_t consumed) {
  if (board.call_preserving(entry, CALL_BUDGET) < 0) {
    compare.detail("the handler did not return");
    compare.note(false);
    return;
  }
  u16 const pc = u16(board.peek(0x00fc) << 8 | board.peek(0x00fd));
  u16 const fe = u16(board.peek(0x00fe) << 8 | board.peek(0x00ff));
  u16 const window = u16(board.peek(0x00ee) << 8 | board.peek(0x00ef));
  compare.detail("$fc $" + hex16(pc) + " $fe $" + hex16(fe) + " $ee $" + hex16(window) + " op $" +
                 hex(board.peek(0x503b)));
  compare.note(pc == u16(PROGRAM + consumed) && fe == tested.fe && window == UNIT_WINDOW &&
               board.peek(0x503b) == tested.op);
}

void report(const comparison &compare) {
  check(compare.mismatches() == 0, compare.op() + ": matches the firmware over " +
                                       std::to_string(compare.cases()) + " comparisons");
}

// op $3c ($36b3): the 24-bit table entry a knob selects, three program bytes.
void check_table24(dp4::board &board, const char *op_name) {
  constexpr u16 entry_point = 0x36b3;
  constexpr int index = 0x40;

  std::array<u8, 4> program{0x3c, u8(index), 0x30, 0x5f}; // table $305f
  std::array<u8, 1> values{0x00};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(0x3c | flags);
    u16 const fe = unit_values(board, unit);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = sweep_value(flags, step);
      compare.context("flags $" + hex(flags) + " knob $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{
          {{index, dp4_param_table24(dp4_param_tab_305f, values[0])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// op $1c ($35c9): a 16-bit table entry in the high or the low half of the word,
// one program byte.
void check_table16_signed(dp4::board &board, const char *op_name) {
  constexpr u16 entry_point = 0x35c9;
  constexpr int index = 0x42;

  std::array<u8, 2> program{0x1c, u8(index)};
  std::array<u8, 1> values{0x00};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(0x1c | flags);
    u16 const fe = unit_values(board, unit);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = sweep_value(flags, step);
      compare.context("flags $" + hex(flags) + " knob $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{
          {{index, dp4_param_table16_signed(dp4_param_tab_2302, values[0])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// op $30 ($34c3) and $31 ($34b4): three level-scaled words from one knob, five
// program bytes each.
void check_gain(dp4::board &board, const char *op_name, u8 op) {
  // $31 is the same body behind a wrapper that steps $FE back two bytes and
  // returns it, so the wrapper is the entry point the interpreter would use.
  u16 const entry_point = (op == 0x30) ? 0x34c3 : 0x34b4;
  constexpr int first_index = 0x43;
  constexpr size_t TERMS = 3;

  std::array<dp4_param_gain, TERMS> const terms{
      {{0x12, 0x80, 0x1234}, {0x00, 0x40, 0x0000}, {0x01, 0xff, 0xffff}}};
  std::array<u8, 1 + 5 * TERMS> program{};
  std::array<u8, 3> values{0x00, 0x00, 0x33}; // level, unused, the byte the level adds
  comparison compare(op_name);

  for (size_t i = 0; i < TERMS; ++i) {
    std::array<u8, 5> const block{u8(first_index + int(i)), terms[i].hi, terms[i].lo,
                                  u8(terms[i].offset >> 8), u8(terms[i].offset & 0xff)};
    std::copy(block.begin(), block.end(), program.begin() + 1 + long(5 * i));
  }

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    // Both read the knob at $FE and add the byte at $FE+2; $31's wrapper steps
    // $FE back two bytes first, so its case enters with $FE two bytes on.
    u16 const base = unit_values(board, unit);
    u16 const fe = (op == 0x30) ? base : u16(base + 2);
    program[0] = u8(op | flags);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = sweep_value(flags, step);
      compare.context("flags $" + hex(flags) + " level $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, base, values};
      stage(board, tested);
      fill_sentinels(board, unit, first_index - SENTINEL_SPAN,
                     first_index + int(TERMS) - 1 + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<uint32_t, TERMS> want{};
      dp4_param_gain_words(values[0], values[2], terms.data(), want.data());
      std::array<expected_gpr, TERMS> expected{};
      for (size_t i = 0; i < TERMS; ++i)
        expected[i] = {first_index + int(i), want[i]};
      for (int checked = first_index - SENTINEL_SPAN;
           checked < first_index + int(TERMS) + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// The eight unit-record bytes a mix step touches run +$12..+$19: the staged words
// land at +$18 and +$14 always, and at +$16 and +$12 only when the flags let the
// words reach the unit, so the copies otherwise keep what was there before.
void compare_record(dp4::board &board, comparison &compare, u16 record,
                    const std::array<u8, 8> &before, const dp4_param_mix &want) {
  std::array<u8, 8> const held{u8(want.staged[1] >> 8), u8(want.staged[1] & 0xff),
                               u8(want.staged[1] >> 8), u8(want.staged[1] & 0xff),
                               u8(want.staged[0] >> 8), u8(want.staged[0] & 0xff),
                               u8(want.staged[0] >> 8), u8(want.staged[0] & 0xff)};
  for (size_t i = 0; i < held.size(); ++i) {
    bool const copy = (i == 0 || i == 1 || i == 4 || i == 5);
    u8 const want_byte = (!want.writes_gpr && copy) ? before[i] : held[i];
    u8 const got_byte = board.peek(u16(record + 0x12 + i));
    compare.detail("record +$" + hex(u8(0x12 + i)) + " want $" + hex(want_byte) + " got $" +
                   hex(got_byte));
    compare.note(got_byte == want_byte);
  }
}

// op $17/$18 ($335a/$334d) and $3a/$3b ($3345/$3338): two balance-scaled words,
// two program bytes, and four unit-record fields.
void check_mix(dp4::board &board, const char *op_name, u8 op) {
  constexpr int index = 0x46;

  bool const other_curve = (op == 0x3a || op == 0x3b); // $2883 instead of $2803
  bool const behind = (op == 0x18 || op == 0x3b);      // the knob is at $FE-1, FE
  // $18 and $3b are wrappers that step $FE back one byte for the same body, so
  // the case enters at the wrapper the interpreter would find in the table.
  u16 const entry_point =
      behind ? (other_curve ? 0x3338 : 0x334d) : (other_curve ? 0x3345 : 0x335a);
  const uint8_t *curve = other_curve ? dp4_param_tab_2883 : dp4_param_tab_2803;

  std::array<u8, 3> program{op, u8(index), u8(index + 1)};
  std::array<u8, 3> values{0x00, 0x00, 0x00};
  comparison compare(op_name);

  struct step_t {
    u8 flags;
    u8 level;
    int balance;
  };
  // The balance sweeps every value at one level, the level sweeps every value at
  // one balance, and the flag variants take a coarse grid across both.
  std::vector<step_t> steps;
  for (int balance = 0; balance < 256; ++balance)
    steps.push_back({0x00, 0x40, balance});
  for (int level = 0; level < 256; ++level)
    steps.push_back({0x00, u8(level), 0x40});
  for (u8 flags : FLAGS) {
    for (int level = 0; flags != 0 && level < 256; level += 32) {
      for (int balance = 0; balance < 256; balance += 32)
        steps.push_back({flags, u8(level), balance});
    }
  }

  for (step_t const &tested_step : steps) {
    int const unit = tested_step.flags >> 6;
    program[0] = u8(op | tested_step.flags);
    // The words go to the unit the flags select, but the record they come from is
    // only one window step away.
    u16 const record = unit_record(int(dp4_param_mix_record_step(program[0])));
    // The knob bytes sit at the start of that unit's own value array; a wrapper
    // that steps back enters with $FE one byte on.
    u16 const base = unit_values(board, unit);
    u16 const fe = behind ? u16(base + 1) : base;
    values[0] = tested_step.level;
    values[1] = u8(tested_step.balance);
    compare.context("flags $" + hex(tested_step.flags) + " level $" + hex(values[0]) +
                    " balance $" + hex(values[1]));

    stage_case const tested{program, program[0], fe, base, values};
    stage(board, tested);
    // The record bytes the handler reads are the booted unit's; the ones it
    // writes are the model's to compare against.
    dp4_param_mix_record const state{board.peek(record), board.peek(u16(record + 0x32))};
    std::array<u8, 8> const before{board.peek(u16(record + 0x12)), board.peek(u16(record + 0x13)),
                                   board.peek(u16(record + 0x14)), board.peek(u16(record + 0x15)),
                                   board.peek(u16(record + 0x16)), board.peek(u16(record + 0x17)),
                                   board.peek(u16(record + 0x18)), board.peek(u16(record + 0x19))};
    dp4_param_mix const want = dp4_param_mix_step(curve, state, values[0], values[1]);
    fill_sentinels(board, unit, index - SENTINEL_SPAN, index + 1 + SENTINEL_SPAN);
    run_handler(board, compare, entry_point, tested, want.writes_gpr ? tested.program.size() : 1);
    // The knob bytes the body read, at the start of the value array, have to be
    // the staged ones.
    compare.detail("value array $" + hex16(base) + " holds $" + hex(board.peek(base)) + "/$" +
                   hex(board.peek(u16(base + 1))) + ", staged $" + hex(values[0]) + "/$" +
                   hex(values[1]) + " for $fe $" + hex16(fe));
    compare.note(board.peek(base) == values[0] && board.peek(u16(base + 1)) == values[1]);
    std::array<expected_gpr, 2> const expected{{{index, want.word[0]}, {index + 1, want.word[1]}}};
    for (int checked = index - SENTINEL_SPAN; checked <= index + 1 + SENTINEL_SPAN; ++checked) {
      if (!want.writes_gpr && (checked == index || checked == index + 1)) {
        compare.note(is_sentinel(board, unit, checked));
        continue;
      }
      compare.gpr(board, unit, checked, expected);
    }

    compare_record(board, compare, record, before, want);
  }
  report(compare);
}

// A record whose flags carry bit 7 or bit 4 keeps the two GPRs and the +$16/+$12
// copies back; the staged words at +$18 and +$14 are still written.
void check_mix_suppressed(dp4::board &board) {
  constexpr int index = 0x46;
  constexpr u16 entry_point = 0x335a;

  std::array<u8, 3> program{0x17, u8(index), u8(index + 1)};
  std::array<u8, 3> values{0x54, 0x40, 0x00};
  u16 const fe = unit_values(board, 0);
  comparison compare("op $17 ($335a) with a suppressing record");
  for (u8 flags : {0x80, 0x10, 0x90}) {
    board.write_byte(UNIT_RECORD, flags);
    stage_case const tested{program, program[0], fe, fe, values};
    stage(board, tested);
    compare.context("record flags $" + hex(flags));

    dp4_param_mix const want = dp4_param_mix_step(
        dp4_param_tab_2803, {flags, board.peek(u16(UNIT_RECORD + 0x32))}, values[0], values[1]);
    std::array<u8, 8> const before{
        board.peek(u16(UNIT_RECORD + 0x12)), board.peek(u16(UNIT_RECORD + 0x13)),
        board.peek(u16(UNIT_RECORD + 0x14)), board.peek(u16(UNIT_RECORD + 0x15)),
        board.peek(u16(UNIT_RECORD + 0x16)), board.peek(u16(UNIT_RECORD + 0x17)),
        board.peek(u16(UNIT_RECORD + 0x18)), board.peek(u16(UNIT_RECORD + 0x19))};
    fill_sentinels(board, 0, index - SENTINEL_SPAN, index + 1 + SENTINEL_SPAN);
    compare.note(!want.writes_gpr);
    run_handler(board, compare, entry_point, tested, want.writes_gpr ? tested.program.size() : 1);

    for (int checked = index - SENTINEL_SPAN; checked <= index + 1 + SENTINEL_SPAN; ++checked) {
      compare.detail("gpr $" + hex(u8(checked)) + " must keep its sentinel");
      compare.note(is_sentinel(board, 0, checked));
    }
    compare_record(board, compare, UNIT_RECORD, before, want);
  }
  board.write_byte(UNIT_RECORD, 0x00);
  report(compare);
}

// The window a write goes to is the record's own plus $200 per step the op
// byte's bits 7..6 ask for, which the flag sweeps depend on.
void check_write_step() {
  check(dp4_param_write_step(0x17) == 0 && dp4_param_write_step(0x57) == 1 &&
            dp4_param_write_step(0x97) == 2 && dp4_param_write_step(0xd7) == 3,
        "the op byte's bits 7..6 are the write's window step");
  // $3365 tests bit 6 alone, so two or three steps still read the first unit's
  // record while the write moves on.
  check(dp4_param_mix_record_step(0x17) == 0 && dp4_param_mix_record_step(0x57) == 1 &&
            dp4_param_mix_record_step(0x97) == 0 && dp4_param_mix_record_step(0xd7) == 1,
        "the mix ops step their unit-record window once, for bit 6 alone");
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
  // handlers read their tables from bank 9, so both have to be set first.
  board.write_byte(dp4::LATCH_ADDR, 0xf9);
  // $838A is the 1 ms tick, and it runs firmware timer callbacks that use the same
  // direct page the handlers read and the same unit records they write. Masking
  // interrupts keeps a case's staged inputs and its record comparisons whole; the
  // handlers themselves never wait on the tick.
  board.cpu().set_cc(u8(board.cpu().cc() | 0x10));
  halt_units(board);
  bool stopped = board.rom_bank() == 9 && board.esp_halt_bits() == 0x0f;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit)
    stopped = stopped && board.esp(unit).halted();
  check(stopped, "bank 9 selected with all four ESP cores stopped");

  u16 const values = unit_values(board, 0);
  check((values >= dp4::EXT_RAM_START) && (values < dp4::EXT_RAM_END),
        "unit 0's record names a value array in external RAM");

  bool records = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    u16 const record = unit_record(unit);
    u16 const window = u16(UNIT_WINDOW + unit * 0x200);
    records = records && (board.peek(record) == 0x00) && (board.peek(u16(record + 0x32)) == 0x7f) &&
              (board.peek(u16(record + 0x24)) == u8(window >> 8)) &&
              (board.peek(u16(record + 0x25)) == u8(window & 0xff));
    for (int other = 0; other < unit; ++other)
      records = records && (unit_values(board, unit) != unit_values(board, other));
  }
  check(records,
        "the four booted unit records name their own window and value array, flags $00 code $7f");

  check_write_step();
  check_table24(board, "table $305f, op $3c ($36b3)");
  check_table16_signed(board, "table $2302, op $1c ($35c9)");
  check_gain(board, "op $30 ($34c3)", 0x30);
  check_gain(board, "op $31 ($34b4)", 0x31);
  check_mix(board, "op $17 ($335a)", 0x17);
  check_mix(board, "op $18 ($334d)", 0x18);
  check_mix(board, "op $3a ($3345)", 0x3a);
  check_mix(board, "op $3b ($3338)", 0x3b);
  check_mix_suppressed(board);

  if (g_failures != 0) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }
  std::printf("\nall checks passed\n");
  return 0;
}
