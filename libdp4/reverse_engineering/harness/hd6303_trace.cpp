// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Bus and co-simulation trace for the OS running on the extracted HD6303R with
// the four extracted ES5510 cores behind their windows. Used to derive the board
// map, the firmware's timing and the per-algorithm ESP pass length.
//
//   hd6303_trace [firmware-dir]                  boot for 100 ms and report the bus
//   hd6303_trace [firmware-dir] load <offset>    run the OS loader on a ucode record
//   hd6303_trace [firmware-dir] run <name>       replay an esp/<name>.stream.bin and run it

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

#include "esp_stream.h"
#include "hd6303_board.h"

namespace {

std::vector<u8> load_file(const std::string &path, size_t expected) {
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
  if ((expected != 0) && (data.size() != expected)) {
    std::fprintf(stderr, "%s: %zu bytes, expected %zu\n", path.c_str(), data.size(), expected);
    std::exit(1);
  }
  return data;
}

void report_units(dp4::board &board) {
  std::printf("ESP units:\n");
  for (int unit = 0; unit < dp4::ESP_COUNT; ++unit) {
    dp4::esp_unit &esp = board.esp(unit);
    int written = 0;
    std::printf("  unit=%d halt_bit=%d halted=%d steps=%lld passes=%d last_pass=%d ", unit,
                board.esp_halted(unit) ? 1 : 0, esp.halted() ? 1 : 0, (long long)esp.steps(),
                esp.ends(), esp.period());
    for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot) {
      if (!esp.slot_written(slot))
        continue;
      ++written;
      if ((dp4::instruction_bytes(esp.instruction(slot))[4] >> 4) == 0x0f)
        std::printf("END@%d ", slot);
    }
    std::printf("slots_written=%d executable=%d\n", written, esp.executable() ? 1 : 0);
  }
}

void trace_boot(dp4::board &board, s64 msec) {
  board.set_tracing(true);
  board.run_msec(msec);

  std::printf("boot %lld ms: pc=%04X sp=%04X latch=%02X bank=%X halt=%X unmapped=%lld ocf=%zu\n",
              (long long)msec, board.cpu().pc(), board.cpu().sp(), board.latch(), board.rom_bank(),
              board.esp_halt_bits(), (long long)board.unmapped_count(), board.ocf_entries().size());

  std::printf("latch writes:\n");
  for (auto const &event : board.latch_writes())
    std::printf("  cycle=%8lld value=%02X pc=%04X\n", (long long)event.cycle, event.data, event.pc);

  std::map<int, int> histogram;
  for (auto const &event : board.esp_writes()) {
    int const unit = int((event.addr - dp4::ESP_WINDOW_BASE) / dp4::ESP_WINDOW_STRIDE);
    histogram[(unit << 8) | (event.addr & 0xff)]++;
  }
  std::printf("ESP host writes:\n");
  for (auto const &[key, count] : histogram)
    std::printf("  unit=%d offset=%02X count=%d\n", key >> 8, key & 0xff, count);

  std::printf("ESP control writes:\n");
  for (auto const &event : board.esp_writes()) {
    offs_t const offset = event.addr & 0xff;
    if ((offset < 0x0f) || (offset >= 0x20))
      continue;
    int const unit = int((event.addr - dp4::ESP_WINDOW_BASE) / dp4::ESP_WINDOW_STRIDE);
    std::printf("  cycle=%8lld unit=%d offset=%02X value=%02X pc=%04X\n", (long long)event.cycle,
                unit, offset, event.data, event.pc);
  }

  report_units(board);

  std::printf("unmapped accesses: %zu distinct\n", board.unmapped_accesses().size());
  std::map<offs_t, int> unmapped;
  for (auto const &event : board.unmapped_accesses())
    unmapped[event.addr]++;
  for (auto const &[addr, count] : unmapped)
    std::printf("  %04X x%d\n", addr, count);
}

void trace_loader(dp4::board &board, offs_t rom_offset) {
  board.set_tracing(true);
  board.run_msec(5);
  // The OS halts the ESPs before it loads: the loader reads every value back,
  // and a running ESP would overwrite the GPRs it compares against.
  dp4::halt_all_esps(board);

  board.write_byte(dp4::LATCH_ADDR, u8((board.latch() & 0xf0) | ((rom_offset >> 13) & 0x0f)));
  for (offs_t addr = 0x5020; addr <= 0x5024; ++addr)
    board.write_byte(addr, 0x00);
  board.write_byte(0x00ee, u8(dp4::ESP_WINDOW_BASE >> 8));
  board.write_byte(0x00ef, u8(dp4::ESP_WINDOW_BASE & 0xff));
  board.cpu().set_x(u16(dp4::ROM_WINDOW_START | (rom_offset & 0x1fff)));

  s64 const took = board.call(0xc2cf, 400'000);
  std::printf("loader on ucode %05X: %s after %lld cycles\n", rom_offset,
              took < 0 ? "did not return" : "returned", (long long)took);

  dp4::esp_unit &esp = board.esp(0);
  int written = 0;
  int ends = 0;
  for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot) {
    if (!esp.slot_written(slot))
      continue;

    ++written;
    std::array<u8, 6> const word = dp4::instruction_bytes(esp.instruction(slot));
    bool const end = ((word[4] >> 4) == 0x0f);
    ends += end ? 1 : 0;
    std::printf("  %3d %02x%02x%02x%02x%02x%02x%s\n", slot, word[0], word[1], word[2], word[3],
                word[4], word[5], end ? "  END" : "");
  }
  std::printf("  slots written=%d ends=%d executable=%d\n", written, ends,
              esp.executable() ? 1 : 0);
  if (!esp.executable())
    std::printf("  no END in any of the 160 slots: the loader alone leaves nothing to run\n");
}

// Replays one canonical stream and reports the pass the free-running core
// completes: from slot 0 to the first END, which is what the HALT pin and the
// END statement make the sample period.
void trace_stream(dp4::board &board, const std::string &path) {
  std::vector<u8> const raw = load_file(path, 0);
  board.run_msec(100);
  if (!dp4::replay_stream(board, 0, raw))
    std::printf("replay of %s failed its read-back\n", path.c_str());

  dp4::esp_unit &esp = board.esp(0);
  int slots = 0;
  std::printf("stream %s:\n", path.c_str());
  for (int slot = 0; slot < dp4::ESP_INSTRUCTION_SLOTS; ++slot) {
    if (!esp.slot_written(slot))
      continue;
    ++slots;
    if ((dp4::instruction_bytes(esp.instruction(slot))[4] >> 4) == 0x0f)
      std::printf("  END in slot %d\n", slot);
  }
  std::printf("  slots written=%d executable=%d halted=%d\n", slots, esp.executable() ? 1 : 0,
              esp.halted() ? 1 : 0);

  board.write_byte(dp4::LATCH_ADDR, u8(board.latch() & ~0x10));
  int const start_passes = esp.ends();
  s64 const start = board.cycles();
  while ((esp.ends() - start_passes) < 4 && ((board.cycles() - start) < 20'000))
    board.run(1);

  int const pass = esp.period();
  std::printf("  free-run pass=%d microinstructions over %d passes\n", pass, esp.ends());
  if (pass > 0) {
    double const rate = double(dp4::ESP_XTAL_HZ) / (dp4::ESP_CLOCKS_PER_INSTRUCTION * double(pass));
    std::printf("  pass rate=%.2f Hz at %u MHz / %u clocks\n", rate, dp4::ESP_XTAL_HZ / 1'000'000,
                dp4::ESP_CLOCKS_PER_INSTRUCTION);
  }
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  std::string const dir = (argc > 1) ? argv[1] : "../firmware";
  std::vector<u8> const os_rom = load_file(dir + "/os_8000.bin", 0x8000);
  std::vector<u8> const ucode_rom = load_file(dir + "/ucode.bin", 0x20000);

  if ((argc > 3) && (std::string(argv[2]) == "load")) {
    dp4::board board(os_rom, ucode_rom);
    trace_loader(board, offs_t(std::strtoul(argv[3], nullptr, 0)));
  } else if ((argc > 3) && (std::string(argv[2]) == "run")) {
    dp4::board board(os_rom, ucode_rom);
    trace_stream(board, dir + "/esp/" + argv[3] + ".stream.bin");
  } else if (argc > 2) {
    std::fprintf(stderr, "usage: %s [firmware-dir] [load <offset> | run <name>]\n", argv[0]);
    return 1;
  } else {
    dp4::board board(os_rom, ucode_rom);
    trace_boot(board, 100);
  }
  return 0;
}
