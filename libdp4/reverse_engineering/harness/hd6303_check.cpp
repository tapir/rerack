// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Checks for the DP/4 host layer: the extracted HD6303R core on the board bus
// with the four extracted ES5510 cores behind their host windows, executing the
// supplied OS image. Every check runs firmware; the RAM clears, the bank and
// halt latch writes, the loader slot writes and the ESP instruction traffic are
// observed on the bus, not written by hand.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "esp_stream.h"
#include "hd6303_board.h"

namespace {

int g_failures = 0;

bool check(bool ok, const char *what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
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

// Runs until the PC reaches target, which must happen inside the budget.
bool run_to_pc(dp4::board &board, u16 target, s64 budget) {
  s64 const start = board.cycles();
  while ((board.cycles() - start) < budget) {
    board.run(1);
    if (board.cpu().pc() == target)
      return true;
  }
  return false;
}

bool run_while_irq_enabled(dp4::board &board, s64 budget) {
  s64 const start = board.cycles();
  while ((board.cycles() - start) < budget) {
    board.run(1);
    if (board.cpu().tcsr() & 0x08)
      return true;
  }
  return false;
}

bool all_of(dp4::board &board, offs_t first, offs_t last, u8 value) {
  for (offs_t addr = first; addr <= last; ++addr)
    if (board.peek(addr) != value)
      return false;
  return true;
}

// ======================> reset

void check_reset(dp4::board &board) {
  check(board.cpu().pc() == 0x84e4, "reset vector $84E4 is where the CPU starts");
  check(board.peek(0xfffe) == 0x84 && board.peek(0xffff) == 0xe4,
        "the OS image carries $84E4 at vector $FFFE");

  // $84E4: clr $0600, $84E7: lds #$510C, $84EA: ldaa #$40, $84EC: staa $14
  board.run(1);
  check(board.cpu().pc() == 0x84e7, "reset clears the latch first ($84E4, clr $0600)");
  board.run(1);
  check(board.cpu().pc() == 0x84ea, "reset runs lds #$510C ($84E7)");
  check(board.cpu().sp() == 0x510c, "stack pointer ends at $510C");

  board.run(1);
  board.run(1);
  check(board.cpu().pc() == 0x84ee, "reset writes the RAM control register ($84EC, staa $14)");
  check(board.cpu().ram_ctrl() == 0x40, "RAM control register holds $40");
}

// ======================> RAM clears

void check_ram_clears(dp4::board &board) {
  // The board fills both RAMs with $A5 at power-on, so a zero below can only
  // come from the firmware's own clear loops.
  check(all_of(board, 0x0080, 0x00ff, 0xa5), "internal RAM starts at the power-on pattern");
  check(all_of(board, 0x5041, 0x50ec, 0xa5), "external RAM starts at the power-on pattern");

  check(run_to_pc(board, 0x8510, 60'000), "reaches the end of the external clear loop ($850E)");
  check(all_of(board, 0x5041, 0x50ec, 0x00), "external clear zeroes $5041..$50EC");
  check(board.peek(0x5040) == 0xa5, "external clear stops below $5041");
  check(board.peek(0x50ed) == 0xa5, "external clear ends at $50EC");

  check(run_to_pc(board, 0x851b, 2'000), "reaches the end of the internal clear loop ($8519)");
  check(all_of(board, 0x0080, 0x00ff, 0x00), "internal clear zeroes $0080..$00FF");
}

// ======================> bank and halt latch

void check_bank_routine(dp4::board &board) {
  // Both bank routines take the halt nibble from the RAM mirror at $92, which
  // $870C also updates: it masks a requested bank to four bits, writes it to
  // latch $0600 and mirrors the latch in RAM $92.
  static constexpr std::pair<u8, u8> cases[] = {
      {0xf0, 0x03}, {0xf0, 0x09}, {0xf0, 0x00}, {0xf0, 0x0f}, {0xa0, 0x05},
  };

  bool ok = true;
  for (auto const &[mirror, bank] : cases) {
    board.write_byte(0x0092, mirror);
    board.cpu().set_a(bank);
    if (board.call(0x870c, 5'000) < 0) {
      ok = false;
      break;
    }
    u8 const expected = u8((mirror & 0xf0) | bank);
    ok = ok && (board.latch() == expected) && (board.peek(0x0092) == expected);
  }
  check(ok, "bank $870C keeps the high halt nibble of $92 in latch $0600");
}

void check_latch_trace(dp4::board &board) {
  // The same rule, observed rather than called: every latch write the OS made
  // after it halted the four ESPs kept the halt nibble while switching banks.
  bool preserved = true;
  u8 halt_nibble = 0;
  for (auto const &event : board.latch_writes()) {
    if ((event.data & 0xf0) == 0xf0)
      halt_nibble = 0xf0;
    if ((halt_nibble != 0) && ((event.data & 0xf0) != halt_nibble))
      preserved = false;
  }
  check(preserved, "no boot-time bank switch clears the halt nibble");
  check(board.latch_writes().size() >= 6, "boot performs real bank switches through $0600");
}

void check_esp_halt_mapping(dp4::board &board) {
  // $8622, $862B, $8634, $863D set one halt bit each and write host offset
  // $1F of the matching window; the window base is the only thing that
  // differs between them.
  static constexpr u16 set_routine[dp4::ESP_COUNT] = {0x8622, 0x862b, 0x8634, 0x863d};

  board.write_byte(0x0092, 0x00);
  bool ok = true;
  u8 expected_latch = 0;
  int halt_writes[dp4::ESP_COUNT] = {};
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    if (board.call(set_routine[unit], 5'000) < 0) {
      ok = false;
      break;
    }

    expected_latch |= u8(0x10 << unit);
    ok = ok && (board.latch() == expected_latch);
    for (int other = 0; other < dp4::ESP_COUNT; ++other) {
      int const before = halt_writes[other];
      halt_writes[other] = board.esp(other).halt_writes();
      ok = ok && (halt_writes[other] == before + (other == unit ? 1 : 0));
    }
  }
  check(ok, "each halt routine writes $1F at its own window base and sets its latch bit");
  check(board.latch() == 0xf0, "the four halt routines leave all four halt bits set");

  // $864C clears unit A's halt bit with a latch write only.
  board.run(1);
  board.call(0x864c, 5'000);
  check(board.latch() == 0xe0, "the clear routine drops the halt bit of unit A");

  // Host offset $1F only counts while the HALT pin is asserted, which the
  // board drives from the latch: a bare write with the bit clear is not a
  // halt.
  board.write_byte(0x0800 + 0x1f, 0x00);
  check(board.esp(0).halt_writes() == 1, "host offset $1F without the halt bit does not halt");
}

// ======================> ESP bring-up

// The four init sequences $C8E9 runs for every unit: halt enable $7E, the host
// control sequence $00,$01,$00,$02,$00,$01,$02 and host serial control $6B.
void check_esp_init(dp4::board &board) {
  static constexpr u8 control_sequence[] = {0x00, 0x01, 0x00, 0x02, 0x00, 0x01, 0x02};

  bool serial_ok = true;
  bool halt_ok = true;
  bool control_ok = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    std::vector<u8> serial_writes;
    std::vector<u8> control_writes;
    int halt_enables = 0;
    for (auto const &event : board.esp_writes()) {
      if (int((event.addr - dp4::ESP_WINDOW_BASE) / dp4::ESP_WINDOW_STRIDE) != unit)
        continue;
      offs_t const offset = event.addr & 0xff;
      if (offset == 0x18)
        serial_writes.push_back(event.data);
      else if (offset == 0x12)
        control_writes.push_back(event.data);
      else if (offset == 0x1f && event.data == 0x7e && event.pc == 0xc8ec)
        ++halt_enables;
    }

    serial_ok = serial_ok && (serial_writes.size() == 1) && (serial_writes[0] == 0x6b);
    halt_ok = halt_ok && (halt_enables == 1);
    control_ok = control_ok && (control_writes.size() == sizeof(control_sequence)) &&
                 std::equal(std::begin(control_sequence), std::end(control_sequence),
                            control_writes.begin());
  }
  check(serial_ok, "every ESP is set to host serial control $18 = $6B once at $C910");
  check(halt_ok, "every ESP receives halt enable $1F = $7E from $C8EC");
  check(control_ok, "every ESP receives the host control sequence $00,$01,$00,$02,$00,$01,$02");

  // The final $02 leaves RAM refresh enabled, so DBASE is already counting again.
  bool registers_ok = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    dp4::esp_unit &esp = board.esp(unit);
    s32 const address = esp.device().read_reg(0xf8) >> 8;
    esp.step();
    registers_ok = registers_ok && esp.halted() && esp.device().read_reg(0xf5) == 0xffffff &&
                   (esp.device().read_reg(0xf8) >> 8) == u16(address - 1);
  }
  check(registers_ok, "all four halted cores refresh the full delay line after the clear");

  // $C57E polls until the PC is at most $40, even on a halted unit.
  auto &esp = board.esp(0);
  for (int i = 0; i < dp4::ESP_INSTRUCTION_SLOTS && esp.read(0x16) != 0x50; ++i)
    esp.step();
  check(esp.halted() && esp.read(0x16) == 0x50, "internal refresh reaches slot $50 while halted");
  auto const before = board.cpu().save();
  s64 const took = board.call_preserving(0xc57e, 500, {.x = dp4::ESP_WINDOW_BASE});
  check(took > 0 && took < 200, "the OS sees the refresh PC wrap before its poll times out");
  check(board.cpu().x() == before.x && board.cpu().d() == before.d,
        "the host poll preserves the interrupted task's X and D");
}

// ======================> output compare tick

void check_ocf_tick(dp4::board &board) {
  check(run_while_irq_enabled(board, 200'000), "the OS enables the output-compare interrupt");

  // The reload that follows is the 1 ms value: $8564 loads $07D0.
  bool reloaded = false;
  s64 const reload_start = board.cycles();
  while ((board.cycles() - reload_start) < 5'000) {
    board.run(1);
    if (board.cpu().output_compare() != 0xffff) {
      reloaded = true;
      break;
    }
  }
  check(reloaded && (board.cpu().output_compare() == 0x07d0),
        "the OS reloads the compare with 2000 E cycles ($8564)");

  // The OS rearms the compare by adding $07D8 to the compare register on every
  // tick ($838C..$8391), after loading $07D0 once at $8564. Measure both the
  // register it leaves and the cycles between flag set events.
  constexpr int ticks = 20;
  std::vector<u16> compares;
  std::vector<s64> events;

  u8 previous = board.cpu().tcsr();
  s64 const start = board.cycles();
  while ((int)events.size() < ticks && (board.cycles() - start) < 200'000) {
    board.run(1);
    u8 const tcsr = board.cpu().tcsr();
    if ((tcsr & 0x40) && !(previous & 0x40)) {
      compares.push_back(board.cpu().output_compare());
      events.push_back(board.cycles());
    }
    previous = tcsr;
  }

  check((int)compares.size() == ticks, "the compare flag fires once per tick");
  if ((int)compares.size() != ticks)
    return;

  bool anchored = true;
  for (int i = 0; i < ticks; ++i)
    anchored = anchored && (((compares[i] - 0x07d0) % 0x07d8) == 0);
  check(anchored, "every compare point is the 2000-cycle reload plus whole 2008-cycle ticks");

  bool period_ok = true;
  for (int i = 1; i < ticks; ++i)
    period_ok = period_ok && (u16(compares[i] - compares[i - 1]) == 0x07d8);
  check(period_ok, "every later compare point is 2008 E cycles after the one before");

  // The first intervals are not steady state: the main code can leave the
  // interrupt masked long enough for the counter to wrap past the rearmed
  // compare, which costs a whole 65536-cycle wrap once. Measure from the third
  // tick, where the handler runs promptly.
  bool timing_ok = true;
  for (int i = 2; i < ticks; ++i) {
    s64 const delta = events[i] - events[i - 1];
    timing_ok = timing_ok && (delta >= 1990) && (delta <= 2025);
  }
  check(timing_ok, "in steady state the flag is visible within one instruction of the compare");

  // 2000 E cycles at the 2 MHz E clock is 1.000 ms; the rearmed 2008 is
  // 1.004 ms, which is what the firmware actually runs at.
  check(dp4::E_CLOCK_HZ == 2'000'000, "the host board's E clock is 2 MHz");
  check(dp4::time_of_cycles(2000).as_ticks() == 1'000'000, "2000 E cycles are 1.000 ms");
  check(dp4::time_of_cycles(2008).as_ticks() == 1'004'000, "2008 E cycles are 1.004 ms");
}

// ======================> ESP program loading

// Enters the OS's own loader with the record that starts at the given ucode
// offset, then reports which instruction slots received a host write.
struct load_result {
  std::vector<std::array<u8, 6>> slots;
  std::vector<bool> written;
  std::vector<int> ends;
};

bool load_program(dp4::board &board, offs_t rom_offset, load_result &result) {
  // The loader walks the tag stream in the bank window and pushes every
  // instruction word into the window at $EE, polling host control $12. The bank
  // switch keeps the halt nibble, as the firmware's own $870C does: the loader
  // reads every value back, and a running ESP would overwrite the GPRs it
  // compares against.
  board.write_byte(dp4::LATCH_ADDR, u8((board.latch() & 0xf0) | ((rom_offset >> 13) & 0x0f)));
  for (offs_t addr = 0x5020; addr <= 0x5024; ++addr)
    board.write_byte(addr, 0x00);
  board.write_byte(0x00ee, u8(dp4::ESP_WINDOW_BASE >> 8));
  board.write_byte(0x00ef, u8(dp4::ESP_WINDOW_BASE & 0xff));
  board.cpu().set_x(u16(dp4::ROM_WINDOW_START | (rom_offset & 0x1fff)));

  s64 const unmapped_before = board.unmapped_count();
  if (board.call(0xc2cf, 400'000) < 0)
    return false;
  if (board.unmapped_count() != unmapped_before)
    return false;

  dp4::esp_unit &esp = board.esp(0);
  for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot) {
    result.slots.push_back(dp4::instruction_bytes(esp.instruction(slot)));
    result.written.push_back(esp.slot_written(slot));
    if (esp.slot_written(slot) && ((result.slots[slot][4] >> 4) == 0x0f))
      result.ends.push_back(slot);
  }
  return true;
}

// The canonical image of one algorithm, six bytes per instruction slot.
std::vector<std::array<u8, 6>> canonical(const std::string &dir, const char *name) {
  return dp4::canonical_image(read_file(dir + "/esp/" + name + ".bin"));
}

std::vector<u8> stream(const std::string &dir, const char *name) {
  return read_file(dir + "/esp/" + name + ".stream.bin");
}

// Compares what the loader wrote with the canonical image: every written slot
// must match, and the slots it skipped must carry words in the image, which is
// what makes the skip a drop and not padding.
bool matches_canonical(load_result const &loaded, std::vector<std::array<u8, 6>> const &image,
                       bool *skipped_range_holds_words) {
  if ((int)loaded.written.size() != dp4::ESP_INSTRUCTION_SLOTS)
    return false;

  bool ok = true;
  bool holds = true;
  for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot) {
    bool const in_image = slot < (int)image.size();
    if (loaded.written[slot]) {
      ok = ok && in_image && (loaded.slots[slot] == image[slot]);
    } else if ((slot >= 0x4f) && (slot <= 0x55)) {
      holds = holds && in_image && (dp4::instruction_word(image[slot]) != 0);
    } else {
      ok = ok && !in_image;
    }
  }
  if (skipped_range_holds_words)
    *skipped_range_holds_words = holds;
  return ok;
}

int written_count(load_result const &loaded) {
  int written = 0;
  for (bool slot : loaded.written)
    written += slot ? 1 : 0;
  return written;
}

// One algorithm record, loaded by the OS's own loader on a fresh board: a
// virgin instruction memory is what makes "which slots did the loader write" a
// question with an answer.
load_result load_algorithm(std::span<const u8> os_rom, std::span<const u8> ucode_rom,
                           offs_t rom_offset) {
  dp4::board board(os_rom, ucode_rom);
  board.run_msec(5);
  dp4::halt_all_esps(board);

  load_result result;
  load_program(board, rom_offset, result);
  return result;
}

void check_program_loading(std::span<const u8> os_rom, std::span<const u8> ucode_rom,
                           const std::string &dir) {
  // Algorithm 0 (No Effect) is 86 instruction words from ucode $6000 and ends
  // with END in slot 85; the serial-I/O tail library is 98 words from $621B and
  // algorithm 25 (PitchShift-DDL) 80 words from $B4DE. The loader writes what
  // the record carries, with no padding to a common count.
  load_result const no_effect = load_algorithm(os_rom, ucode_rom, 0x6000);
  check(!no_effect.written.empty(), "the OS loader accepts the algorithm 0 record");
  if (no_effect.written.empty())
    return;
  check(no_effect.written[0] &&
            no_effect.slots[0] == std::array<u8, 6>{0xff, 0xff, 0xff, 0xff, 0x90, 0x40},
        "slot 0 holds the record's first instruction word");
  check(!no_effect.written[79] && !no_effect.written[85],
        "the loader skips instruction slots 79..85 ($4F..$55)");
  check(no_effect.ends.empty(), "the END of algorithm 0 sits in a skipped slot");
  check(written_count(no_effect) == 79,
        "algorithm 0 downloads 79 instructions, not its 86-word record");

  bool holds_words = false;
  std::vector<std::array<u8, 6>> const alg0 = canonical(dir, "alg00_no_effect");
  check(matches_canonical(no_effect, alg0, &holds_words),
        "the loader's algorithm 0 slots equal the canonical image");
  check(holds_words && (alg0.size() == 86) && ((alg0[85][4] >> 4) == 0x0f),
        "algorithm 0 slots 79..85 are seven real words ending in END, so the skip drops them");

  load_result const tail = load_algorithm(os_rom, ucode_rom, 0x621b);
  check(!tail.written.empty(), "the OS loader accepts the tail library record");
  if (tail.written.empty())
    return;
  check(written_count(tail) == 91, "the tail library downloads 91 instructions: 0..78 and 86..97");
  check(tail.written[86] && tail.written[97] && !tail.written[79] && !tail.written[85],
        "the tail library resumes at slot 86 after the skipped range");

  std::vector<std::array<u8, 6>> const library = canonical(dir, "tail_library");
  check(matches_canonical(tail, library, &holds_words),
        "the loader's tail library slots equal the canonical 98-word image");
  check(holds_words, "the tail library slots 79..85 are real words, so the skip drops them too");

  load_result const pitch = load_algorithm(os_rom, ucode_rom, 0xb4de);
  check(!pitch.written.empty(), "the OS loader accepts the algorithm 25 record");
  if (pitch.written.empty())
    return;
  check(written_count(pitch) == 79, "algorithm 25 downloads 79 instructions of its 80-word record");
  std::vector<std::array<u8, 6>> const alg25 = canonical(dir, "alg25_pitchshift_ddl");
  check(matches_canonical(pitch, alg25, &holds_words),
        "the loader's algorithm 25 slots 0..78 equal the canonical image");

  // PitchShift-DDL puts its only END in slot 79, which the same skip drops; with
  // algorithm 0 these are the two shapes a normal load can leave: an END that
  // was skipped, and an END the loader never reached.
  bool any_end = false;
  for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot)
    any_end = any_end || (((pitch.slots[slot][4] >> 4) == 0x0f) && pitch.written[slot]);
  check(!any_end && (alg25.size() == 80) && ((alg25[79][4] >> 4) == 0x0f),
        "algorithm 25's only END is in slot 79, which the loader also drops");
}

// The pass a free-running image completes is fixed by where its first END sits:
// every algorithm image has a single END, 61 of them in slot 85 and PitchShift-DDL
// in slot 79; the tail library ends fourteen seven-word blocks.
void check_canonical_rates(const std::string &dir) {
  int images = 0;
  int single_end_at_85 = 0;
  int total = 0;
  bool tail_ok = false;
  bool pitch_ok = false;

  for (auto const &entry : std::filesystem::directory_iterator(dir + "/esp")) {
    std::string const name = entry.path().filename().string();
    bool const library = (name == "tail_library.bin");
    if ((name.rfind("alg", 0) != 0 && !library) || entry.path().extension() != ".bin")
      continue;
    if (name.find(".stream.") != std::string::npos)
      continue;

    std::vector<std::array<u8, 6>> const image =
        dp4::canonical_image(read_file(entry.path().string()));
    if (!library) {
      ++images;
      total += int(image.size());
    }

    std::vector<int> ends;
    for (size_t slot = 0; slot < image.size(); ++slot) {
      if ((image[slot][4] >> 4) == 0x0f)
        ends.push_back(int(slot));
    }

    if (library) {
      tail_ok = (image.size() == 98) && (ends.size() == 14) && (ends[0] == 6) && (ends[13] == 97);
      continue;
    }
    if ((ends.size() == 1) && (ends[0] == 85))
      ++single_end_at_85;
    if (name.rfind("alg25_", 0) == 0)
      pitch_ok = (image.size() == 80) && (ends.size() == 1) && (ends[0] == 79);
  }

  check(images == 62, "the workspace carries one canonical image per algorithm 0..61");
  check(total == 5326, "the 62 images hold 5,326 instruction words in total");
  check(single_end_at_85 == 61, "61 of the 62 images are 86 words with their only END in slot 85");
  check(pitch_ok, "PitchShift-DDL is 80 words with its only END in slot 79");
  check(tail_ok, "the tail library is 14 seven-word blocks, each closed by an END at slot 7k+6");
}

// ======================> canonical stream replay

void check_canonical_replay(dp4::board &board, const std::string &dir) {
  // Replaying a typed stream through the host port must reproduce the canonical
  // image the workspace extracted, slot 79..85 included: this is the only way
  // to get a complete image, and it goes through the same select writes the OS
  // loader makes.
  bool ok = true;
  struct {
    const char *name;
    int unit;
  } static const cases[] = {
      {"alg00_no_effect", 0},
      {"tail_library", 1},
      {"alg25_pitchshift_ddl", 2},
  };

  for (auto const &tested : cases) {
    std::vector<u8> const raw = stream(dir, tested.name);
    dp4::stream_program parsed;
    ok = ok && dp4::replay_stream(board, tested.unit, raw, &parsed);

    std::vector<std::array<u8, 6>> const image = canonical(dir, tested.name);
    ok = ok && (image.size() <= dp4::ESP_STREAM_SLOTS);
    for (size_t slot = 0; slot < image.size(); ++slot)
      ok = ok && parsed.covered[slot] && (parsed.image[slot] == image[slot]);

    dp4::esp_unit &esp = board.esp(tested.unit);
    for (size_t slot = 0; slot < image.size(); ++slot)
      ok = ok && (dp4::instruction_bytes(esp.instruction(int(slot))) == image[slot]);
  }
  check(ok, "replaying the alg0, tail library and alg25 streams reproduces their canonical images");
}

// ======================> multi-chip tail

// The 60-byte per-ESP record the preset parser leaves at $510D.
u16 unit_record(int unit) { return u16(0x510d + unit * 0x3c); }

void stage_unit_record(dp4::board &board, int unit, u8 type, u8 unit_index, u16 descriptor = 0) {
  // The preset parser leaves one 60-byte record per ESP at $510D; $C247 reads
  // the stream type at $06, the unit number at $22, the ESP window at $24 and,
  // for a record with its own stream, a descriptor at $07. That descriptor is
  // dereferenced first and its $07/$08 is the stream address while its $09 is
  // the ROM bank, so the record only holds the address of the descriptor.
  u16 const base = unit_record(unit);
  for (u16 addr = base; addr < (base + 0x3c); ++addr)
    board.write_byte(addr, 0x00);
  board.write_byte(base + 0x06, type);
  board.write_byte(base + 0x22, unit_index);
  board.write_byte(base + 0x24, u8((dp4::ESP_WINDOW_BASE + unit * dp4::ESP_WINDOW_STRIDE) >> 8));
  board.write_byte(base + 0x25, 0x00);
  if (descriptor != 0) {
    board.write_byte(base + 0x07, u8(descriptor >> 8));
    board.write_byte(base + 0x08, u8(descriptor & 0xff));
  }
}

// The preset loader calls $C247 after $C200, and that is what fills slots
// 79..85: for an ordinary record it takes a seven-word window of the tail
// library stream at ucode $621B, indexed by the unit number, so a normal load is
// completed by that common serial-I/O tail instead of being left with stale words.
void check_multichip_tail(dp4::board &board, const std::string &dir) {
  std::vector<std::array<u8, 6>> const library = canonical(dir, "tail_library");

  // The retry latch at $4EDA decides whether the loader re-runs with $5024 set;
  // the OS clears it during cold start, and so the run must be past that point.
  check(board.peek(0x4eda) == 0x00, "cold start has cleared the loader retry latch at $4EDA");

  bool ok = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    stage_unit_record(board, unit, 0x00, u8(unit));
    // $870C takes the halt nibble from the $92 mirror; the firmware keeps it
    // equal to the latch, so keep that invariant while calling it directly.
    board.write_byte(0x0092, board.latch());
    board.cpu().set_x(unit_record(unit));
    ok = ok && (board.call(0xc247, 400'000) >= 0);

    dp4::esp_unit &esp = board.esp(unit);
    for (int slot = 0; slot < 7; ++slot) {
      int const target = 0x4f + slot;
      std::array<u8, 6> const expected = library[unit * 7 + slot];
      ok = ok && esp.slot_written(target) &&
           (dp4::instruction_bytes(esp.instruction(target)) == expected);
    }
  }
  check(ok, "$C247 fills slots 79..85 from the tail library window 7n..7n+6 of unit n");

  // A record whose type byte is $24 or $2B takes the other branch: the loader
  // runs the record's own stream with the window fixed at 79..85, so the tail is
  // the algorithm's own seven words instead of the common one.
  std::vector<std::array<u8, 6>> const own = canonical(dir, "alg31_esp_dram_test");
  constexpr u16 descriptor = 0x5200;
  // Algorithm 31's stream sits at ucode $64E0, which is bank 3 offset $24E0.
  board.write_byte(descriptor + 0x07, 0x24);
  board.write_byte(descriptor + 0x08, 0xe0);
  board.write_byte(descriptor + 0x09, 0x03);

  ok = true;
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    stage_unit_record(board, unit, 0x24, u8(unit), descriptor);
    board.write_byte(0x0092, board.latch());
    board.cpu().set_x(unit_record(unit));
    ok = ok && (board.call(0xc247, 400'000) >= 0);

    dp4::esp_unit &esp = board.esp(unit);
    for (int slot = 0; slot < 7; ++slot) {
      int const target = 0x4f + slot;
      ok = ok && (dp4::instruction_bytes(esp.instruction(target)) == own[target]);
    }
  }
  check(ok, "$C247 with a $24 record uses the algorithm's own words for slots 79..85");
}

int measure_period(dp4::board &board, int unit, int passes) {
  dp4::esp_unit &esp = board.esp(unit);
  int const start_ends = esp.ends();
  s64 const start = board.cycles();
  while ((esp.ends() - start_ends) < passes && ((board.cycles() - start) < 20'000))
    board.run(1);
  return esp.period();
}

// Feeds the tail's serial inputs directly and runs the pass the unit would run
// in steady state: the tail reads SER0L/SER0R into GPR $80/$81 and
// writes the MAC result to SER3L/SER3R, which is what a unit's sample tick is.
void check_serial_tail(dp4::board &board, const std::string &dir) {
  constexpr int unit = 1;
  check(dp4::replay_stream(board, unit, stream(dir, "alg00_no_effect")),
        "the tail check loads the algorithm 0 body");

  stage_unit_record(board, unit, 0x00, 0x00);
  board.write_byte(0x0092, board.latch());
  board.cpu().set_x(unit_record(unit));
  check(board.call(0xc247, 400'000) >= 0, "the tail check completes the load through $C247");

  // The block's multiplier is r7C x r82 for the left sample and r7C x r83 for
  // the right one, accumulated onto the input; these keep the expected output
  // word at 1 instead of the zero a missing store would leave.
  auto set_gpr = [&](u8 select, std::array<u8, 3> const &value) {
    for (offs_t offset = 0; offset < 3; ++offset)
      board.esp_write(unit, offset, value[offset]);
    board.esp_write(unit, 0xa0, select);
  };
  set_gpr(0x82, {0x00, 0x80, 0x00});
  set_gpr(0x83, {0x00, 0x80, 0x00});
  set_gpr(0x7c, {0x00, 0x80, 0x00});

  board.set_serial(unit, 0, 0x1234);
  board.set_serial(unit, 1, 0x0fed);
  board.set_serial(unit, 6, 0x7777);
  board.set_serial(unit, 7, 0x7777);
  board.write_byte(dp4::LATCH_ADDR, u8(board.latch() & ~(0x10 << unit)));
  int const ends_before = board.esp(unit).ends();
  s32 const dbase_before = board.esp(unit).device().read_reg(248);
  int const period = measure_period(board, unit, 2);
  int const passes = board.esp(unit).ends() - ends_before;
  s32 const dbase = board.esp(unit).device().read_reg(248);

  check(period == 86, "the completed 79-word body plus seven-word tail passes in 86 slots");
  check(board.esp(unit).device().read_reg(0x80) == 0x123400,
        "the tail copies the fed SER0L sample into GPR $80");
  check(board.esp(unit).device().read_reg(0x81) == 0x0fed00,
        "the tail copies the fed SER0R sample into GPR $81");
  // Only the upper 16 bits address RAM under MEMSIZ $0000FF.
  check(u16((dbase_before >> 8) - (dbase >> 8)) == passes,
        "each pass decrements the 64K-word delay address, including across zero");
  check((board.serial(unit, 6) == 0x0001) && (board.serial(unit, 7) == 0x0001),
        (std::string("the tail stores its MAC result to SER3L and SER3R, saw ") +
         std::to_string(board.serial(unit, 6)) + "/" + std::to_string(board.serial(unit, 7)))
            .c_str());
}

// ======================> ESP execution timing

void check_esp_execution(dp4::board &board, const std::string &dir) {
  struct case_t {
    const char *name;
    int unit;
    int pass; // microinstructions from slot 0 to the END the core stops on
  };
  static const case_t cases[] = {
      {"alg00_no_effect", 0, 86},
      {"alg01_hall_reverb", 1, 86},
      {"alg25_pitchshift_ddl", 2, 80},
  };

  board.write_byte(0x0092, board.latch());
  for (case_t const &tested : cases) {
    std::string const label =
        std::string("unit ") + std::to_string(tested.unit) + ": " + tested.name;
    check(dp4::replay_stream(board, tested.unit, stream(dir, tested.name)),
          (label + " stream replays through the host port").c_str());

    dp4::esp_unit &esp = board.esp(tested.unit);
    check(esp.halted(), (label + " is halted by its latch bit").c_str());
    s64 const steps_before = esp.steps();
    board.run(1'000);
    check(esp.steps() == steps_before, (label + " does not advance while halted").c_str());

    // Release the halt bit and let the loaded image free-run.
    board.write_byte(dp4::LATCH_ADDR, u8(board.latch() & ~(0x10 << tested.unit)));
    int const period = measure_period(board, tested.unit, 3);
    int const expected = tested.pass;
    check(period == expected, (label + " passes every " + std::to_string(expected) +
                               " microinstructions, measured " + std::to_string(period))
                                  .c_str());
    board.write_byte(dp4::LATCH_ADDR, u8(board.latch() | (0x10 << tested.unit)));
  }

  // The clock ratio turns a pass length into the harness's back-to-back pass rate (the
  // board's sample rate is lower, EFFECTS.md): 10 MHz over three clocks per instruction
  // against a 2 MHz E clock.
  check(dp4::ESP_CLOCKS_PER_E_CYCLE == 5, "the host gives the ESPs 5 clocks per E cycle");
  double const rate86 = double(dp4::ESP_XTAL_HZ) / (dp4::ESP_CLOCKS_PER_INSTRUCTION * 86.0);
  double const rate80 = double(dp4::ESP_XTAL_HZ) / (dp4::ESP_CLOCKS_PER_INSTRUCTION * 80.0);
  check((rate86 > 38'759.68) && (rate86 < 38'759.70),
        "a free-running 86-slot pass is 258 clocks, 38,759.69 Hz");
  check((rate80 > 41'666.66) && (rate80 < 41'666.67),
        "a free-running 80-slot pass is 240 clocks, 41,666.67 Hz");
}

void check_esp_pass_boundary() {
  dp4::esp_unit esp;
  esp.start();
  esp.device()._instr(0) = dp4::instruction_word(std::array<u8, 6>{0xff, 0xff, 3, 248, 0x90, 0});
  esp.device()._instr(1) = dp4::instruction_word(std::array<u8, 6>{0xff, 0xff, 0, 0xff, 0x90, 0});
  esp.device()._instr(2) =
      dp4::instruction_word(std::array<u8, 6>{0xff, 0xff, 0xff, 0xff, 0xf0, 0});
  esp.device().write_reg(3, 0x100);
  esp.set_halt(true);
  esp.step();
  esp.step();
  check(esp.device().read_reg(248) == 0x100, "MOV writes DBASE before END");
  check(!esp.halted() && esp.ends() == 0, "DBASE write does not complete or halt a pass");
  esp.step();
  check(esp.halted() && esp.ends() == 1 && esp.period() == 3, "HALT takes effect at END");

  esp.set_halt(false);
  esp.step();
  esp.device().write_reg(248, 0);
  esp.device().write_reg(3, 0);
  esp.step();
  esp.step();
  esp.step();
  check(esp.ends() == 2 && esp.period() == 3, "END counts even if DBASE stays zero");
}

void check_esp_test_program(dp4::board &board) {
  // A hand-written pair of instructions through the host port: copy GPR $0B
  // into GPR $0A, then END. It checks the host write path, the restart at slot
  // 0 and the two-instruction pass length together.
  constexpr u8 op_mov = 0x9;
  constexpr int unit = 3;

  board.write_byte(dp4::LATCH_ADDR, u8(board.latch() | (0x10 << unit)));
  dp4::esp_write_slot(
      board, unit, 0,
      dp4::instruction_word(std::array<u8, 6>{0xff, 0xff, 0x0b, 0x0a, u8(op_mov << 4), 0x00}));
  dp4::esp_write_slot(board, unit, 1,
                      dp4::instruction_word(std::array<u8, 6>{0xff, 0xff, 0xff, 0xff, 0xf0, 0x00}));

  auto set_gpr = [&](u8 select, std::array<u8, 3> const &value) {
    for (offs_t offset = 0; offset < 3; ++offset)
      board.esp_write(unit, offset, value[offset]);
    board.esp_write(unit, 0xa0, select);
  };
  set_gpr(0x0b, {0x12, 0x34, 0x56});
  set_gpr(0x0a, {0x00, 0x00, 0x00});

  dp4::esp_unit &esp = board.esp(unit);
  check(esp.executable(), "a slot pair with END makes the unit executable");
  board.write_byte(dp4::LATCH_ADDR, u8(board.latch() & ~(0x10 << unit)));
  int const ends_before = esp.ends();
  s32 const dbase_before = esp.device().read_reg(248);
  int const period = measure_period(board, unit, 3);
  int const passes = esp.ends() - ends_before;

  check(period == 2, "the two-slot test program passes every two microinstructions");
  check(esp.device().read_reg(0x0a) == 0x123456, "the test program copies GPR $0B into GPR $0A");
  check(u16((dbase_before >> 8) - (esp.device().read_reg(248) >> 8)) == passes,
        "the test program advances DBASE by one word per pass");
}

} // namespace

int main(int argc, char **argv) {
  // Unbuffered, so a check that aborts still shows what ran before it.
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  std::string const dir = (argc > 1) ? argv[1] : "../firmware";
  std::vector<u8> const os_rom = load_file(dir + "/os_8000.bin", 0x8000);
  std::vector<u8> const ucode_rom = load_file(dir + "/ucode.bin", 0x20000);

  {
    dp4::board board(os_rom, ucode_rom);
    check_reset(board);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    check_ram_clears(board);
  }

  {
    // 5 ms of boot is past the RAM clears and before the tick interrupt is
    // enabled, so the calls below are not interleaved with the handler.
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(5);
    check_bank_routine(board);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.set_tracing(true);
    board.run_msec(100);
    check_latch_trace(board);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(5);
    check_esp_halt_mapping(board);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.set_tracing(true);
    board.run_msec(100);
    check_esp_init(board);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    check_ocf_tick(board);
  }

  check_program_loading(os_rom, ucode_rom, dir);
  check_canonical_rates(dir);
  check_esp_pass_boundary();

  {
    // The streams are replayed into a booted board so the ESPs carry the
    // firmware's MEMSIZ, DLENGTH and DBASE rather than the core's reset values.
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(100);
    check_canonical_replay(board, dir);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(100);
    check_multichip_tail(board, dir);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(100);
    check_serial_tail(board, dir);
  }

  {
    dp4::board board(os_rom, ucode_rom);
    board.run_msec(100);
    check_esp_execution(board, dir);
    check_esp_test_program(board);
  }

  if (g_failures) {
    std::printf("\n%d check(s) FAILED\n", g_failures);
    return 1;
  }

  std::printf("\nall checks passed\n");
  return 0;
}
