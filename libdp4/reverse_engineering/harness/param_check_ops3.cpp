// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Oracle check for the group 3 parameter VM helpers in src/dp4_param_ops3.c: the
// firmware's own bank-9 handlers for ops $2e, $2f, $32..$39 run on the booted OS,
// with the interpreter's direct-page variables staged in RAM, and every GPR word
// they write is compared against the C function for the same decoded inputs.
//
// The ESP units are halted and ROM bank 9 is selected, so a host write is
// deterministic and the handlers read their tables out of the real ROM. Each case
// fills the GPRs around the one the program names with a sentinel, so a missing or
// extra write fails the case instead of passing unnoticed. None of these ops reads
// a unit record, so unlike the mix ops there is no record state to stage.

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
#include "dp4_param_ops3.h"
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

// The flag only picks a window, so the first variant sweeps every knob value and
// the others every sixteenth.
int sweep_count(u8 flags) { return (flags == 0) ? 256 : 16; }
int sweep_index(u8 flags, int step) { return (flags == 0) ? step : step * 16 + 15; }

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

  // A case-level fact (the handler returned, $FC advanced as far as it should) that
  // has no GPR index of its own.
  void note(bool ok) {
    ++m_cases;
    if (ok)
      return;
    ++m_mismatches;
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s %s failed\n", m_op.c_str(), m_context.c_str(), m_detail.c_str());
  }

  // The staged inputs a failure names, set once per case, and the check inside it
  // that failed.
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

// `consumed` is the op byte plus the parameter bytes the handler reads. The handler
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

void report(const comparison &compare) {
  check(compare.mismatches() == 0, compare.op() + ": matches the firmware over " +
                                       std::to_string(compare.cases()) + " comparisons");
}

// The word one table-reading op writes for one knob value, over every knob value
// the flag variants ask for.
void check_knob_op(dp4::board &board, const char *op_name, u8 op, u16 entry_point,
                   u32 (*const model)(const u8 *, u8), const u8 *table) {
  constexpr int index = 0x50;

  std::array<u8, 2> program{op, u8(index)};
  std::array<u8, 1> values{0x00};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(op | flags);
    u16 const fe = unit_values(board, unit);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = u8(sweep_index(flags, step));
      compare.context("flags $" + hex(flags) + " knob $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{{{index, model(table, values[0])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// op $36 ($37a0): the on/off word, one program byte and no table.
void check_rail(dp4::board &board) {
  constexpr u16 entry_point = 0x37a0;
  constexpr int index = 0x50;

  std::array<u8, 2> program{0x36, u8(index)};
  std::array<u8, 1> values{0x00};
  comparison compare("op $36 ($37a0)");

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(0x36 | flags);
    u16 const fe = unit_values(board, unit);
    for (int step = 0; step < sweep_count(flags); ++step) {
      values[0] = u8(sweep_index(flags, step));
      compare.context("flags $" + hex(flags) + " knob $" + hex(values[0]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{{{index, dp4_param_ops3_rail(values[0])}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, unit, checked, expected);
    }
  }
  report(compare);
}

// The interpolating reads $34 ($3606) and $35 ($3695): the value array's first byte
// indexes the curve, clamped by the handler, and its second is the fraction.
void check_interp(dp4::board &board, const char *op_name, u8 op, u16 entry_point, const u8 *table,
                  u8 last_index) {
  constexpr int index = 0x50;
  // The index sweep crosses every clamp the handlers have, and the fraction sweep
  // covers the byte a 16-bit value puts under it.
  constexpr std::array<u8, 7> FRACTIONS{0x00, 0x01, 0x40, 0x7f, 0x80, 0xfe, 0xff};
  constexpr std::array<u8, 10> INDICES{0x00, 0x01, 0x05, 0x06, 0x11, 0x28, 0x29, 0x60, 0x89, 0xff};

  std::array<u8, 2> program{op, u8(index)};
  std::array<u8, 2> values{0x00, 0x00};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(op | flags);
    u16 const fe = unit_values(board, unit);
    int const coarse = (flags == 0) ? 1 : 32;
    for (int step = 0; step < 256; step += coarse) {
      for (u8 fraction : FRACTIONS) {
        values[0] = u8(step);
        values[1] = fraction;
        compare.context("flags $" + hex(flags) + " index $" + hex(values[0]) + " fraction $" +
                        hex(values[1]));
        stage_case const tested{program, program[0], fe, fe, values};
        stage(board, tested);
        fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
        run_handler(board, compare, entry_point, tested, tested.program.size());

        u32 const want = dp4_param_ops3_interp(table, values[0], values[1], last_index);
        std::array<expected_gpr, 1> const expected{{{index, want}}};
        for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
          compare.gpr(board, unit, checked, expected);
      }
    }
  }

  // Every fraction value at the indices that bracket a clamp or a table boundary.
  program[0] = op;
  u16 const fe = unit_values(board, 0);
  for (u8 start : INDICES) {
    for (int fraction = 0; fraction < 256; ++fraction) {
      values[0] = start;
      values[1] = u8(fraction);
      compare.context("index $" + hex(values[0]) + " fraction $" + hex(values[1]));
      stage_case const tested{program, program[0], fe, fe, values};
      stage(board, tested);
      fill_sentinels(board, 0, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
      run_handler(board, compare, entry_point, tested, tested.program.size());

      std::array<expected_gpr, 1> const expected{
          {{index, dp4_param_ops3_interp(table, values[0], values[1], last_index)}}};
      for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
        compare.gpr(board, 0, checked, expected);
    }
  }
  report(compare);
}

// op $32 ($348c) and op $33 ($347d): a 16-bit value, its hundredths byte and the
// step's 16-bit offset. Both read the three value-array bytes the Dual Delay keeps
// the ms delay and its decimal digit in; they differ in where $FE points, because
// $33's wrapper steps it back two bytes for the record that names the digit alone.
void check_scaled(dp4::board &board, const char *op_name, u8 op, u16 entry_point, bool behind) {
  constexpr int index = 0x50;

  // The value's own range is a delay time in ms, and the ends of the 16-bit span
  // are where the wrap of the three sums shows.
  constexpr std::array<u16, 12> VALUES{0x0000, 0x0001, 0x0007, 0x00ff, 0x0100, 0x0348,
                                       0x4000, 0x7fff, 0x8000, 0xff00, 0xfffe, 0xffff};
  constexpr std::array<u16, 4> OFFSETS{0x0000, 0x0007, 0x8000, 0xffff};

  std::array<u8, 4> program{op, u8(index), 0x00, 0x00};
  std::array<u8, 3> values{0x00, 0x00, 0x00};
  comparison compare(op_name);

  for (u8 flags : FLAGS) {
    int const unit = flags >> 6;
    program[0] = u8(op | flags);
    u16 const base = unit_values(board, unit);
    // $32 stages its record's value at $FE; $33's record names the byte two on.
    u16 const fe = behind ? u16(base + 2) : base;
    for (u16 offset : OFFSETS) {
      program[2] = u8(offset >> 8);
      program[3] = u8(offset & 0xff);
      for (u16 value : VALUES) {
        for (int hundredths = 0; hundredths < 256; hundredths += (flags == 0) ? 1 : 32) {
          values[0] = u8(value >> 8);
          values[1] = u8(value & 0xff);
          values[2] = u8(hundredths);
          compare.context("flags $" + hex(flags) + " value $" + hex16(value) + " hundredths $" +
                          hex(values[2]) + " offset $" + hex16(offset));
          stage_case const tested{program, program[0], fe, base, values};
          stage(board, tested);
          fill_sentinels(board, unit, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
          run_handler(board, compare, entry_point, tested, tested.program.size());

          u32 const want = dp4_param_ops3_scaled_word(value, values[2], offset);
          std::array<expected_gpr, 1> const expected{{{index, want}}};
          for (int checked = index - SENTINEL_SPAN; checked <= index + SENTINEL_SPAN; ++checked)
            compare.gpr(board, unit, checked, expected);
        }
      }
    }
  }
  report(compare);
}

// The comparison is only as good as its table: flip one byte of the group's own
// copy of $2537 and the same case has to fail. The generated arrays are const, so
// the case perturbs a copy and a second run with the pristine slice has to agree.
void check_mutation(dp4::board &board) {
  constexpr u8 op = 0x2e;
  constexpr u16 entry_point = 0x3710;
  constexpr int index = 0x50;
  constexpr u8 knob = 0x05; // reads the table's bytes 10 and 11
  constexpr size_t FLIPPED = 11;

  std::array<u8, sizeof dp4_param_ops3_tab_2537> altered{};
  std::copy(std::begin(dp4_param_ops3_tab_2537), std::end(dp4_param_ops3_tab_2537),
            altered.begin());

  std::array<u8, 2> program{op, u8(index)};
  std::array<u8, 1> values{knob};
  u16 const fe = unit_values(board, 0);
  stage_case const tested{program, program[0], fe, fe, values};
  stage(board, tested);
  fill_sentinels(board, 0, index - SENTINEL_SPAN, index + SENTINEL_SPAN);
  comparison compare("op $2e ($3710) mutation");
  run_handler(board, compare, entry_point, tested, tested.program.size());

  u32 const firmware = u32(board.esp(0).device().read_reg(u8(index)));
  check(firmware == dp4_param_ops3_table16(dp4_param_ops3_tab_2537, knob),
        "the unperturbed table reproduces the firmware's word");

  altered[FLIPPED] ^= 0x40u;
  check(firmware != dp4_param_ops3_table16(altered.data(), knob),
        "flipping one table byte makes the model disagree, so a wrong table is caught");
  check(firmware == dp4_param_ops3_table16(dp4_param_ops3_tab_2537, knob),
        "and the pristine slice still agrees, so the case is not vacuous");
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
  // handlers read their tables from bank 9, so both have to be set first.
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

  u16 const values = unit_values(board, 0);
  check((values >= dp4::EXT_RAM_START) && (values < dp4::EXT_RAM_END),
        "unit 0's record names a value array in external RAM");

  check(dp4_param_write_step(0x2e) == 0 && dp4_param_write_step(0x6e) == 1 &&
            dp4_param_write_step(0xae) == 2 && dp4_param_write_step(0xee) == 3,
        "the shared write tail's window step still holds for a group 3 op byte");

  check_knob_op(board, "table $2537, op $2e ($3710)", 0x2e, 0x3710, dp4_param_ops3_table16,
                dp4_param_ops3_tab_2537);
  check_knob_op(board, "table $2364, op $2f ($3563)", 0x2f, 0x3563, dp4_param_ops3_table16_or_full,
                dp4_param_ops3_tab_2364);
  check_knob_op(board, "table $2535, op $37 ($36f0)", 0x37, 0x36f0, dp4_param_ops3_table16_repeat,
                dp4_param_ops3_tab_2535);
  check_knob_op(board, "table $257d, op $38 ($3723)", 0x38, 0x3723, dp4_param_ops3_table16_repeat,
                dp4_param_ops3_tab_257d);
  check_knob_op(board, "table $2f3c, op $39 ($35bd)", 0x39, 0x35bd, dp4_param_ops3_table24_biased,
                dp4_param_ops3_tab_2f3c);
  check_rail(board);
  check_interp(board, "table $2526, op $34 ($3606)", 0x34, 0x3606, dp4_param_ops3_tab_2526, 5);
  check_interp(board, "table $2ec1, op $35 ($3695)", 0x35, 0x3695, dp4_param_ops3_tab_2ec1, 0xff);
  check_scaled(board, "op $32 ($348c)", 0x32, 0x348c, false);
  check_scaled(board, "op $33 ($347d)", 0x33, 0x347d, true);
  check_mutation(board);

  if (g_failures != 0) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }
  std::printf("\nall checks passed\n");
  return 0;
}
