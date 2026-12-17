// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Oracle check for the parameter VM's second opcode group, ops $02 and $1d..$2b:
// the firmware's own bank-9 handlers run on the booted OS, with the interpreter's
// direct-page variables and the unit's value array staged in RAM, and every GPR
// word, the $fc advance and — for the two ops that leave the interpreter — the
// stream they hand the loader are compared against the C function in
// src/dp4_param_ops2.c for the same decoded inputs.
//
// The ESP units are halted and ROM bank 9 is selected, so a host write is
// deterministic and the handlers read their curves out of the real ROM. Each case
// fills the GPRs around the one the program names with a sentinel, so a missing or
// extra write fails the case instead of passing unnoticed.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>
#include <vector>

#include "hd6303_board.h"

extern "C" {
#include "dp4_param.h"
#include "dp4_param_ops2.h"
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

// Where the cases stage their inputs: program bytes, the op $02 stub and the two
// op $2b streams in external RAM, the interpreter's variables in the direct page.
constexpr u16 PROGRAM = 0x6000;
constexpr u16 STUB = 0x6100;
constexpr u16 STREAM_A = 0x6200;
constexpr u16 STREAM_B = 0x6220;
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

// One GPR per check, spaced so no case's sentinel span reaches another check's.
constexpr int gpr_index(unsigned which) { return 0x30 + (8 * int(which)); }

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

u32 get_gpr(dp4::board &board, int unit, int index) {
  return u32(board.esp(unit).device().read_reg(u8(index)));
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
  // The bytes past the program must not be a leftover of the previous case: a
  // handler that reads one operand too many would otherwise compare against it.
  for (size_t i = tested.program.size(); i < 8; ++i)
    board.write_byte(u16(PROGRAM + i), 0x00);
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
      u32 const got = get_gpr(board, unit, index);
      if (got == one.word)
        return;
      fail(index, got, one.word);
      return;
    }
    u32 const got = get_gpr(board, unit, index);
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

// `consumed` is the op byte plus the parameter bytes the handler read; every op in
// this group names one GPR except the two that leave the interpreter. The handler
// also has to leave the interpreter's variables alone, or the case compared
// something else.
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

// op $02 and $2b discard the interpreter's return address with two `ins` before
// they jump, so the routine they enter returns to the two stack bytes above it
// rather than to the sentinel the board's call() watches for. A case stages the
// sentinel there too and puts the bytes back afterwards.
struct dropped_return {
  u16 sp;
  u8 high;
  u8 low;
};

dropped_return stage_dropped_return(dp4::board &board) {
  u16 const sp = board.cpu().sp();
  dropped_return const saved{sp, board.peek(u16(sp + 3)), board.peek(u16(sp + 4))};
  board.write_byte(u16(sp + 3), 0xe7);
  board.write_byte(u16(sp + 4), 0xe7);
  return saved;
}

void restore_dropped_return(dp4::board &board, dropped_return const &saved) {
  board.write_byte(u16(saved.sp + 3), saved.high);
  board.write_byte(u16(saved.sp + 4), saved.low);
}

void report(const comparison &compare) {
  check(compare.mismatches() == 0, compare.op() + ": matches the firmware over " +
                                       std::to_string(compare.cases()) + " comparisons");
}

// op $1d ($35ee): the negation of the word the previous op left staged in
// $e5/$e6/$e7, one program byte.
void check_negate(dp4::board &board) {
  constexpr u16 entry_point = 0x35ee;
  constexpr int index = gpr_index(0);

  std::array<u8, 2> program{0x1d, u8(index)};
  comparison compare("op $1d ($35ee)");

  // The staged word is the op's only input, so sweep each of its three bytes and
  // the boundaries a 24-bit two's complement cares about.
  std::vector<u32> staged;
  for (int low = 0; low < 256; ++low)
    staged.push_back(0x123400u | u32(low));
  for (int middle = 0; middle < 256; ++middle)
    staged.push_back(0x120056u | (u32(middle) << 8));
  for (int high = 0; high < 256; ++high)
    staged.push_back(0x003456u | (u32(high) << 16));
  for (u32 edge : {0x000000u, 0x000001u, 0x000002u, 0x7fffffu, 0x800000u, 0x800001u, 0xffffffu})
    staged.push_back(edge);

  for (u8 flags : FLAGS) {
    program[0] = u8(0x1d | flags);
    int const unit = flags >> 6;
    u16 const fe = unit_values(board, unit);
    size_t const step = (flags == 0) ? 1 : 32;
    for (size_t which = 0; which < staged.size(); which += step) {
      u32 const word = staged[which];
      compare.context("flags $" + hex(flags) + " staged $" + hex16(u16(word >> 8)) + hex(u8(word)));
      stage_case const tested{program, program[0], fe, fe, {}};
      stage(board, tested);
      board.write_byte(0x00e5, u8(word >> 16));
      board.write_byte(0x00e6, u8(word >> 8));
      board.write_byte(0x00e7, u8(word));
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{{{index, dp4_param_negate(word)}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// The value array bytes a knob pair comes from, relative to $FE: the ops that read
// the byte before the knob enter with the pair one byte lower.
constexpr int PAIR_AT_FE = 0;
constexpr int PAIR_BEFORE_FE = -1;

struct pair_case {
  u8 first;
  u8 second;
};

// The knob sweeps of a pair op: every first byte at five weights, then every
// weight at the first bytes the handler treats differently.
std::vector<pair_case> pair_steps() {
  std::vector<pair_case> steps;
  for (u8 second : {0x00, 0x01, 0x40, 0x80, 0xff}) {
    for (int first = 0; first < 256; ++first)
      steps.push_back({u8(first), second});
  }
  for (int second = 0; second < 256; ++second) {
    for (int first : {0x00, 0x01, 0x10, 0x17, 0x18, 0x19, 0x28, 0x29, 0x80, 0xff})
      steps.push_back({u8(first), u8(second)});
  }
  return steps;
}

// ops $1e ($3617) and $1f ($36a1) read the pair at $FE, $27 ($374e) and $29
// ($375f) at $FE-1, and $28 ($3757) and $2a ($3768) at $FE.
void check_pair_op(dp4::board &board, const char *op_name, u8 op, u16 entry_point,
                   uint32_t (*model)(uint8_t, uint8_t), int pair_at, unsigned which) {
  int const index = gpr_index(which);

  std::array<u8, 2> program{op, u8(index)};
  std::array<u8, 2> values{0, 0};
  comparison compare(op_name);
  std::vector<pair_case> const steps = pair_steps();

  for (u8 flags : FLAGS) {
    program[0] = u8(op | flags);
    int const unit = flags >> 6;
    u16 const fe = unit_values(board, unit);
    u16 const values_at = u16(fe + pair_at);
    size_t const step = (flags == 0) ? 1 : 32;
    for (size_t which_step = 0; which_step < steps.size(); which_step += step) {
      values[0] = steps[which_step].first;
      values[1] = steps[which_step].second;
      compare.context("flags $" + hex(flags) + " pair $" + hex(values[0]) + "/$" + hex(values[1]));
      stage_case const tested{program, program[0], fe, values_at, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{{{index, model(values[0], values[1])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// ops $20 ($36c4), $22 ($3700), $23 ($3733), $24 ($373c), $25 ($36e1) and $26
// ($3745) index a curve with the knob byte alone.
void check_curve(dp4::board &board, const char *op_name, u8 op, u16 entry_point,
                 uint32_t (*model)(uint8_t), unsigned which) {
  int const index = gpr_index(which);

  std::array<u8, 2> program{op, u8(index)};
  std::array<u8, 1> values{0};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    program[0] = u8(op | flags);
    int const unit = flags >> 6;
    u16 const fe = unit_values(board, unit);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = sweep_value(flags, step);
      compare.context("flags $" + hex(flags) + " knob $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{{{index, model(values[0])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// op $02 ($3239): the op loads the 16-bit address the program carries and jumps
// to it with $fc, $fe and $5020 untouched. A stub in RAM records that control
// arrived and returns, which the handler's own tail does not do.
void check_tail_call(dp4::board &board) {
  constexpr u16 entry_point = 0x3239;
  // lda #$5a / sta MARKER / rts, at STUB, with MARKER past the rts.
  constexpr u16 MARKER = STUB + 6;
  constexpr std::array<u8, 6> stub{0x86, 0x5a, 0xb7, u8(MARKER >> 8), u8(MARKER & 0xff), 0x39};
  for (size_t i = 0; i < stub.size(); ++i)
    board.write_byte(u16(STUB + i), stub[i]);

  std::array<u8, 3> program{0x02, u8(STUB >> 8), u8(STUB & 0xff)};
  std::array<u8, 1> values{0};
  comparison compare("op $02 ($3239)");

  check(dp4_param_jump_target(u8(STUB >> 8), u8(STUB & 0xff)) == STUB,
        "op $02's operand bytes are the address it jumps to");

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    u16 const fe = unit_values(board, unit);
    program[0] = u8(0x02 | flags);
    compare.context("flags $" + hex(flags));
    stage_case const tested{program, program[0], fe, fe, values};
    stage(board, tested);
    board.write_byte(MARKER, 0x00);
    fill_sentinels(board, unit, gpr_index(13) - SENTINEL_SPAN, gpr_index(13) + SENTINEL_SPAN);

    dropped_return const saved = stage_dropped_return(board);
    run_handler(board, compare, entry_point, tested, 1);
    restore_dropped_return(board, saved);

    compare.detail("the stub marker holds $" + hex(board.peek(MARKER)));
    compare.note(board.peek(MARKER) == 0x5a);
    // The handler writes no GPR at all: the routine it enters owns that.
    compare.detail("a $02 that jumps to a stub wrote a GPR");
    compare.note(is_sentinel(board, unit, gpr_index(13)));
  }
  report(compare);
}

// The two op $2b streams: type $03 writes count GPR values, so each one names a
// different GPR and the case can tell which entry the handler chose.
constexpr std::array<u8, 7> STREAM_A_BYTES{0x03, 0x01, 0x40, 0x12, 0x34, 0x56, 0xff};
constexpr std::array<u8, 7> STREAM_B_BYTES{0x03, 0x01, 0x41, 0x65, 0x43, 0x21, 0xff};

// op $2b ($3787): a knob below the program's count selects one of the stream
// addresses after it, clears $5020 and hands the loader at $c2cf that address; a
// knob at or past the count returns with everything untouched, and the
// interpreter then dispatches the count byte itself.
void check_stream_select(dp4::board &board) {
  constexpr u16 entry_point = 0x3787;
  constexpr u8 COUNT = 2;

  for (size_t i = 0; i < STREAM_A_BYTES.size(); ++i)
    board.write_byte(u16(STREAM_A + i), STREAM_A_BYTES[i]);
  for (size_t i = 0; i < STREAM_B_BYTES.size(); ++i)
    board.write_byte(u16(STREAM_B + i), STREAM_B_BYTES[i]);

  // op $2b, count, then one 16-bit stream address per entry.
  std::array<u8, 6> program{
      0x2b, COUNT, u8(STREAM_A >> 8), u8(STREAM_A & 0xff), u8(STREAM_B >> 8), u8(STREAM_B & 0xff)};
  std::array<u8, 1> values{0};
  std::span<const u8> const entries(program.data() + 2, 2 * size_t(COUNT));
  comparison compare("op $2b ($3787)");

  struct step_t {
    u8 knob;
    bool loads;
    u16 address;
    int written; // the GPR the selected stream writes, or -1
  };
  std::array<step_t, 7> const steps{{{0x00, true, STREAM_A, 0x40},
                                     {0x01, true, STREAM_B, 0x41},
                                     {0x02, false, 0, -1},
                                     {0x03, false, 0, -1},
                                     {0x40, false, 0, -1},
                                     {0x80, false, 0, -1},
                                     {0xff, false, 0, -1}}};

  for (step_t const &tested_step : steps) {
    values[0] = tested_step.knob;
    compare.context("knob $" + hex(values[0]));
    dp4_param_stream const want = dp4_param_select_stream(tested_step.knob, COUNT, entries.data());
    compare.detail("the C model disagrees on the decision");
    compare.note(want.loads == tested_step.loads && want.address == tested_step.address);

    // The knob sits at the value array's first byte, the same $fe the handler reads.
    u16 const fe = unit_values(board, 0);
    stage_case const tested{program, program[0], fe, fe, values};
    stage(board, tested);
    board.write_byte(0x5020, 0xa5);
    fill_sentinels(board, 0, 0x40 - SENTINEL_SPAN, 0x41 + SENTINEL_SPAN);

    dropped_return const saved = stage_dropped_return(board);
    run_handler(board, compare, entry_point, tested, 1);
    restore_dropped_return(board, saved);

    compare.detail("$5020 holds $" + hex(board.peek(0x5020)));
    compare.note(board.peek(0x5020) == (tested_step.loads ? 0x00 : 0xa5));
    for (int checked = 0x40 - SENTINEL_SPAN; checked <= 0x41 + SENTINEL_SPAN; ++checked) {
      if (checked == tested_step.written)
        continue;
      compare.detail("gpr $" + hex(u8(checked)) + " must keep its sentinel");
      compare.note(is_sentinel(board, 0, checked));
    }
    if (tested_step.written >= 0) {
      u32 const want_word = (tested_step.written == 0x40) ? 0x123456u : 0x654321u;
      compare.detail("gpr $" + hex(u8(tested_step.written)) + " holds $" +
                     hex(u8(get_gpr(board, 0, tested_step.written) >> 16)) +
                     hex(u8(get_gpr(board, 0, tested_step.written) >> 8)) +
                     hex(u8(get_gpr(board, 0, tested_step.written))));
      compare.note(get_gpr(board, 0, tested_step.written) == want_word);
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
  // handlers read their curves from bank 9, so both have to be set first.
  board.write_byte(dp4::LATCH_ADDR, 0xf9);
  // $838A is the 1 ms tick, and it runs firmware timer callbacks that use the same
  // direct page the handlers read. Masking interrupts keeps a case's staged inputs
  // whole; the handlers themselves never wait on the tick.
  board.cpu().set_cc(u8(board.cpu().cc() | 0x10));
  halt_units(board);
  bool stopped = board.rom_bank() == 9 && board.esp_halt_bits() == 0x0f;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit)
    stopped = stopped && board.esp(unit).halted();
  check(stopped, "bank 9 selected with all four ESP cores stopped");

  // The ops that read a byte before the knob need the value array to start one
  // byte into external RAM.
  bool arrays = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    u16 const values = unit_values(board, unit);
    arrays = arrays && (u16(values - 1) >= dp4::EXT_RAM_START) && (values < dp4::EXT_RAM_END);
  }
  check(arrays, "every unit's value array is in external RAM with a byte below it");

  check_negate(board);
  check_pair_op(board, "op $1e ($3617) curve $246c", 0x1e, 0x3617, dp4_param_interp_246c,
                PAIR_AT_FE, 1);
  check_pair_op(board, "op $1f ($36a1) curve $247b", 0x1f, 0x36a1, dp4_param_interp_247b,
                PAIR_AT_FE, 2);
  check_curve(board, "op $20 ($36c4) curve $24f3", 0x20, 0x36c4, dp4_param_curve_24f3, 3);
  check_curve(board, "op $21 ($35b5) curve $2302", 0x21, 0x35b5, dp4_param_curve_2302, 4);
  check_curve(board, "op $22 ($3700) curve $2537", 0x22, 0x3700, dp4_param_curve_2537, 5);
  check_curve(board, "op $23 ($3733) curve $25fc", 0x23, 0x3733, dp4_param_curve_25fc, 6);
  check_curve(board, "op $24 ($373c) curve $260b", 0x24, 0x373c, dp4_param_curve_260b, 7);
  check_curve(board, "op $25 ($36e1) curve $25c3", 0x25, 0x36e1, dp4_param_curve_25c3, 8);
  check_curve(board, "op $26 ($3745) curve $26ad", 0x26, 0x3745, dp4_param_curve_26ad, 9);
  check_pair_op(board, "op $27 ($374e) curve $276a before the knob", 0x27, 0x374e,
                dp4_param_interp_276a, PAIR_BEFORE_FE, 10);
  check_pair_op(board, "op $28 ($3757) curve $276a", 0x28, 0x3757, dp4_param_interp_276a,
                PAIR_AT_FE, 11);
  check_pair_op(board, "op $29 ($375f) curve $27b8 before the knob", 0x29, 0x375f,
                dp4_param_interp_27b8, PAIR_BEFORE_FE, 12);
  check_pair_op(board, "op $2a ($3768) curve $27b8", 0x2a, 0x3768, dp4_param_interp_27b8,
                PAIR_AT_FE, 13);
  check_tail_call(board);
  check_stream_select(board);

  if (g_failures != 0) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }
  std::printf("\nall checks passed\n");
  return 0;
}
