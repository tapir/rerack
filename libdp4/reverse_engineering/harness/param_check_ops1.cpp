// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Oracle check for group 1 of the parameter VM's ops, the helpers in
// src/dp4_param_ops1.c: the firmware's own bank-9 handlers run on the booted OS,
// with the interpreter's direct-page variables staged in RAM, and every GPR word
// they write is compared against the C function for the same decoded inputs.
//
// The ESP units are halted and ROM bank 9 is selected, so a host write is
// deterministic and the handlers read their tables out of the real ROM. Each case
// fills the GPRs around the ones the program names with a sentinel, so a missing or
// extra write fails the case instead of passing unnoticed.

#include <array>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "hd6303_board.h"

extern "C" {
#include "dp4_param.h"
#include "dp4_param_ops1.h"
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

// Where the cases stage their inputs: program bytes and the value array in external
// RAM, the interpreter's variables in the direct page.
constexpr u16 PROGRAM = 0x6000;
constexpr u16 UNIT_RECORD = 0x510d;
constexpr offs_t UNIT_WINDOW = 0x0800;
constexpr s64 CALL_BUDGET = 20'000;
constexpr int SENTINEL_SPAN = 4;
constexpr u8 GPR = 0x60; // the two indices every case's program names

// The op byte's flag variants, which select the unit the writes go to.
constexpr std::array<u8, 4> FLAGS{0x00, 0x40, 0x80, 0xc0};
constexpr int SAMPLED_VALUES = 16;

// The flag only picks a window, so the first variant sweeps every knob value and the
// others every sixteenth.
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

u16 unit_values(dp4::board &board, int unit) {
  u16 const record = u16(UNIT_RECORD + unit * 0x3c);
  return u16(board.peek(record + 0x1e) << 8 | board.peek(record + 0x1f));
}

// One GPR word a case expects the program to have written.
struct expected_gpr {
  int index;
  u32 word;
};

class comparison {
public:
  explicit comparison(std::string op) : m_op(std::move(op)) {}

  void gpr(dp4::board &board, int unit, int index, std::span<const expected_gpr> expected) {
    ++m_cases;
    for (expected_gpr const &one : expected) {
      if (one.index != index)
        continue;
      u32 const got = u32(board.esp(unit).device().read_reg(u8(index)));
      if (got == one.word)
        return;
      ++m_mismatches;
      report_one(index, got, one.word);
      return;
    }
    u32 const got = u32(board.esp(unit).device().read_reg(u8(index)));
    if (got != sentinel_word(index)) {
      ++m_mismatches;
      report_one(index, got, sentinel_word(index));
    }
  }

  void note(bool ok) {
    ++m_cases;
    if (ok)
      return;
    ++m_mismatches;
    if (m_reported++ < 8)
      std::fprintf(stderr, "%s: %s %s failed\n", m_op.c_str(), m_context.c_str(), m_detail.c_str());
  }

  // The staged inputs a failure names, set once per case, and the check inside it.
  void context(std::string text) { m_context = std::move(text); }
  void detail(std::string text) { m_detail = std::move(text); }

  int cases() const { return m_cases; }
  int mismatches() const { return m_mismatches; }
  const std::string &op() const { return m_op; }

private:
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

// A staged op: the program bytes, the value bytes staged at the unit's value array,
// how far $FE steps into them, how many program bytes the handler consumes, and a
// model that turns the swept knob into the words it should write.
struct op_under_test {
  std::string name;
  u8 op;
  u16 entry;
  std::vector<u8> program; // op byte first; the flags are ORed into it per case
  std::vector<u8> values;  // the knob is the first byte and is swept
  u8 fe_offset = 0;
  size_t consumed = 0; // 0 means the whole program
  std::function<dp4_param_ops1_step(u8)> model;
};

// Stages one case, calls the handler and compares every GPR in the sentinel window.
void run_case(dp4::board &board, comparison &compare, op_under_test const &tested, u8 flags,
              u8 knob) {
  int const unit = flags >> 6;
  u16 const base = unit_values(board, unit);
  u16 const fe = u16(base + tested.fe_offset);
  std::vector<u8> const program = [&] {
    std::vector<u8> bytes = tested.program;
    bytes[0] = u8(tested.op | flags);
    return bytes;
  }();
  std::vector<u8> const values = [&] {
    std::vector<u8> bytes = tested.values;
    bytes[0] = knob;
    return bytes;
  }();
  size_t const consumed = (tested.consumed != 0) ? tested.consumed : program.size();

  for (size_t i = 0; i < program.size(); ++i)
    board.write_byte(u16(PROGRAM + i), program[i]);
  for (size_t i = 0; i < values.size(); ++i)
    board.write_byte(u16(base + i), values[i]);
  board.write_byte(0x00ee, u8(UNIT_WINDOW >> 8));
  board.write_byte(0x00ef, u8(UNIT_WINDOW));
  board.write_byte(0x00fe, u8(fe >> 8));
  board.write_byte(0x00ff, u8(fe));
  board.write_byte(0x503b, program[0]);
  board.write_byte(0x00fc, u8((PROGRAM + 1) >> 8));
  board.write_byte(0x00fd, u8((PROGRAM + 1) & 0xff));
  fill_sentinels(board, unit, GPR - SENTINEL_SPAN, GPR + 1 + SENTINEL_SPAN);

  if (board.call_preserving(tested.entry, CALL_BUDGET) < 0) {
    compare.detail("the handler did not return");
    compare.note(false);
    return;
  }

  // The handler advances $FC past the bytes it consumed and leaves the interpreter's
  // variables alone, or the case compared something else.
  u16 const next = u16(board.peek(0x00fc) << 8 | board.peek(0x00fd));
  u16 const held = u16(board.peek(0x00fe) << 8 | board.peek(0x00ff));
  compare.detail("$fc $" + hex16(next) + " $fe $" + hex16(held) + " op $" +
                 hex(board.peek(0x503b)));
  compare.note(next == u16(PROGRAM + consumed) && held == fe && board.peek(0x503b) == program[0] &&
               board.peek(0x00ee) == u8(UNIT_WINDOW >> 8) && board.peek(0x00ef) == u8(UNIT_WINDOW));

  dp4_param_ops1_step const want = tested.model(knob);
  std::array<expected_gpr, 2> const expected{{{GPR, want.word[0]}, {GPR + 1, want.word[1]}}};
  for (int index = GPR - SENTINEL_SPAN; index <= GPR + 1 + SENTINEL_SPAN; ++index) {
    if (index == GPR + 1 && want.count < 2u) {
      compare.detail("gpr $" + hex(u8(index)) + " must keep its sentinel");
      compare.note(is_sentinel(board, unit, index));
      continue;
    }
    compare.gpr(board, unit, index, expected);
  }
}

void sweep(dp4::board &board, op_under_test const &tested) {
  comparison compare(tested.name);

  for (u8 flags : FLAGS) {
    for (int step = 0; step < sweep_count(flags); ++step) {
      u8 const knob = sweep_value(flags, step);
      compare.context("flags $" + hex(flags) + " knob $" + hex(knob));
      run_case(board, compare, tested, flags, knob);
    }
  }
  check(compare.mismatches() == 0, compare.op() + ": matches the firmware over " +
                                       std::to_string(compare.cases()) + " comparisons");
}

// A one-GPR op whose only knob byte is [FE].
op_under_test single_operand(const char *name, u8 op, u16 entry, dp4_param_ops1_step (*model)(u8)) {
  op_under_test tested{name, op, entry, {op, GPR}, {0x00}, 0, 2, nullptr};
  tested.model = model;
  return tested;
}

// A two-GPR op whose knob byte is [FE], or [FE-1] behind a wrapper.
op_under_test pair_operand(const char *name, u8 op, u16 entry, u8 fe_offset,
                           std::function<dp4_param_ops1_step(u8)> model) {
  return {name, op, entry, {op, GPR, u8(GPR + 1)}, {0x00}, fe_offset, 3, std::move(model)};
}

void check_ops(dp4::board &board) {
  sweep(board, single_operand("op $04 ($3253)", 0x04, 0x3253, dp4_param_ops1_signed_value));
  sweep(board, single_operand("op $05 ($3268)", 0x05, 0x3268, dp4_param_ops1_doubled_value));
  sweep(board,
        single_operand("op $06 ($326e)", 0x06, 0x326e, dp4_param_ops1_negated_doubled_value));
  sweep(board, single_operand("op $07 ($35a3)", 0x07, 0x35a3, dp4_param_ops1_table_2002));
  sweep(board, single_operand("op $08 ($3550)", 0x08, 0x3550, dp4_param_ops1_table_2366));

  sweep(board, pair_operand("op $09 ($3287)", 0x09, 0x3287, 0, dp4_param_ops1_pair_2102));
  sweep(board, pair_operand("op $0a ($32ad)", 0x0a, 0x32ad, 0, dp4_param_ops1_pair_2202));
  sweep(board, pair_operand("op $0b ($327d)", 0x0b, 0x327d, 0, dp4_param_ops1_pair_2102_centred));

  // $0c and $0d scale by the entry the second value byte picks, so each is swept at
  // three of those.
  for (u8 index : {u8(0x71), u8(0x0e), u8(0xff)}) {
    op_under_test scaled{"op $0c ($32e3) index $" + hex(index),
                         0x0c,
                         0x32e3,
                         {0x0c, GPR, u8(GPR + 1)},
                         {0x00, index},
                         0,
                         3,
                         nullptr};
    scaled.model = [index](u8 level) { return dp4_param_ops1_scaled_pair(level, index); };
    sweep(board, scaled);

    scaled.name = "op $0d ($32d6) index $" + hex(index);
    scaled.op = 0x0d;
    scaled.entry = 0x32d6;
    scaled.fe_offset = 1; // the wrapper steps $FE back onto the level byte
    sweep(board, scaled);
  }

  sweep(board,
        pair_operand("op $0e ($352b)", 0x0e, 0x352b, 0, dp4_param_ops1_value_and_complement));
  sweep(board, pair_operand("op $0f ($353e)", 0x0f, 0x353e, 0,
                            dp4_param_ops1_negated_value_and_complement));

  // $10 and $11 write the second GPR only when the byte naming it is nonzero, and
  // leave a zero there unconsumed, so the step ends after the first write.
  for (u8 const limit : {u8(0x00), u8(0x08), u8(0x7f), u8(0x81)}) {
    op_under_test delta{"op $10 ($33f0) limit $" + hex(limit),
                        0x10,
                        0x33f0,
                        {0x10, GPR, u8(GPR + 1)},
                        {0x00, limit},
                        0,
                        3,
                        nullptr};
    delta.model = [limit](u8 knob) {
      return dp4_param_ops1_value_and_delta(knob, limit, u8(GPR + 1));
    };
    sweep(board, delta);

    delta.name = "op $11 ($33e3) limit $" + hex(limit);
    delta.op = 0x11;
    delta.entry = 0x33e3;
    delta.fe_offset = 1; // the wrapper steps $FE back onto the knob byte
    sweep(board, delta);
  }
  op_under_test ends_early{"op $10 ($33f0) ending after the first write",
                           0x10,
                           0x33f0,
                           {0x10, GPR, 0x00},
                           {0x00, 0x08},
                           0,
                           2,
                           nullptr};
  ends_early.model = [](u8 knob) { return dp4_param_ops1_value_and_delta(knob, 0x08, 0x00); };
  sweep(board, ends_early);
  ends_early.name = "op $11 ($33e3) ending after the first write";
  ends_early.op = 0x11;
  ends_early.entry = 0x33e3;
  ends_early.fe_offset = 1;
  sweep(board, ends_early);

  // $12 clamps into the signed window its own two bytes carry; every record uses
  // $0c..$40.
  for (auto const &window :
       std::array<std::pair<u8, u8>, 4>{{{0x0c, 0x40}, {0x00, 0x7f}, {0x80, 0xff}, {0x40, 0x0c}}}) {
    op_under_test clamped{"op $12 ($3416) window $" + hex(window.first) + "..$" +
                              hex(window.second),
                          0x12,
                          0x3416,
                          {0x12, window.first, window.second, GPR, u8(GPR + 1)},
                          {0x00, 0x00},
                          0,
                          5,
                          nullptr};
    clamped.model = [window](u8 knob) {
      return dp4_param_ops1_clamped_value(knob, window.first, window.second);
    };
    sweep(board, clamped);
  }

  // $15 reads a 16-bit knob, so the sweep drives its high byte and each case fixes
  // the low byte and the offset.
  for (auto const &measured : std::array<std::pair<u8, u16>, 4>{
           {{0x00, 0x0000}, {0x01, 0x0007}, {0x80, 0xffff}, {0xff, 0x1234}}}) {
    op_under_test scaled{"op $15 ($345e) low $" + hex(measured.first) + " offset $" +
                             hex16(measured.second),
                         0x15,
                         0x345e,
                         {0x15, GPR, u8(measured.second >> 8), u8(measured.second & 0xff)},
                         {0x00, measured.first},
                         0,
                         4,
                         nullptr};
    u8 const low = measured.first;
    u16 const offset = measured.second;
    scaled.model = [low, offset](u8 high) {
      return dp4_param_ops1_scaled_value(u16(high << 8 | low), offset);
    };
    sweep(board, scaled);
  }

  // $19 is $30's gain block with the knob doubled; $1a multiplies the knob plus 8 by
  // the 16-bit scale the step carries.
  for (dp4_param_gain const &term : std::array<dp4_param_gain, 3>{
           {{0x00, 0x40, 0x0000}, {0x10, 0x00, 0x0000}, {0x01, 0xb7, 0x0000}}}) {
    op_under_test gain{"op $19 ($34d9) scale $" + hex(term.hi) + hex(term.lo),
                       0x19,
                       0x34d9,
                       {0x19, GPR, term.hi, term.lo, u8(term.offset >> 8), u8(term.offset & 0xff)},
                       {0x00},
                       0,
                       6,
                       nullptr};
    gain.model = [term](u8 knob) { return dp4_param_ops1_doubled_gain(knob, term); };
    sweep(board, gain);
  }
  for (u16 const scale : {u16(0x07f7), u16(0x0c91), u16(0xffff)}) {
    op_under_test gain{"op $1a ($3574) scale $" + hex16(scale),
                       0x1a,
                       0x3574,
                       {0x1a, GPR, u8(scale >> 8), u8(scale & 0xff)},
                       {0x00},
                       0,
                       4,
                       nullptr};
    gain.model = [scale](u8 knob) { return dp4_param_ops1_scaled_gain(knob, scale); };
    sweep(board, gain);
  }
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
  check((unit_values(board, 0) >= dp4::EXT_RAM_START) && (unit_values(board, 0) < dp4::EXT_RAM_END),
        "unit 0's record names a value array in external RAM");

  check_ops(board);

  if (g_failures != 0) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }
  std::printf("\nall checks passed\n");
  return 0;
}
