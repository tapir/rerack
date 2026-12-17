// Prints the words and MDAC codes the firmware sends for every value of one NRPN parameter.
#include "h35k_cosim.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

static const char *const kMdacNames[] = {"L_IN", "R_IN", "L_OUT", "R_OUT",
                                         "L_FB", "R_FB", "MIX_A", "MIX_B"};

static void usage() {
  std::fprintf(
      stderr,
      "usage: h35k_sweep --program P --nrpn N --from A --to B [--step S]\n"
      "                  [--after N:V ...] [--trace FILE] [--rom-dir DIR] [--settle FRAMES]\n"
      "One line per value: value, then the host words (index=value) in send\n"
      "order and the MDAC codes (select=code), after the OS settles. Each\n"
      "--after sends NRPN N = V once the value has settled, logged on the same line.\n"
      "--trace logs every 6809 instruction (bank pc) the edits run.\n");
}

int main(int argc, char **argv) {
  std::string rom_dir = "reverse_engineering/firmware";
  const char *trace = nullptr;
  int program = -1, nrpn = -1, from = 0, to = 0, step = 1, settle = 4000;
  bool have_range = false;
  std::vector<std::pair<int, int>> after;
  for (int i = 1; i < argc; i += 2) {
    const char *a = argv[i];
    const char *v = i + 1 < argc ? argv[i + 1] : nullptr;
    if (!v) {
      usage();
      return 2;
    }
    if (!std::strcmp(a, "--program"))
      program = std::atoi(v);
    else if (!std::strcmp(a, "--nrpn"))
      nrpn = std::atoi(v);
    else if (!std::strcmp(a, "--from"))
      from = std::atoi(v), have_range = true;
    else if (!std::strcmp(a, "--to"))
      to = std::atoi(v);
    else if (!std::strcmp(a, "--step"))
      step = std::atoi(v);
    else if (!std::strcmp(a, "--rom-dir"))
      rom_dir = v;
    else if (!std::strcmp(a, "--after")) {
      int n, val;
      if (std::sscanf(v, "%d:%d", &n, &val) != 2) {
        usage();
        return 2;
      }
      after.emplace_back(n, val);
    } else if (!std::strcmp(a, "--trace"))
      trace = v;
    else if (!std::strcmp(a, "--settle"))
      settle = std::atoi(v);
    else {
      usage();
      return 2;
    }
  }
  if (program < 0 || nrpn < 0 || !have_range || step == 0) {
    usage();
    return 2;
  }

  h35k_cosim_config cfg;
  h35k_cosim_config_default(&cfg);
  cfg.rom_dir = rom_dir.c_str();
  cfg.instant_host = 1;
  h35k_cosim *cosim = h35k_cosim_create(&cfg);
  if (!cosim) {
    std::fprintf(stderr, "cannot create simulator (ROM path %s)\n", rom_dir.c_str());
    return 1;
  }
  if (h35k_cosim_boot(cosim, 30 * 44100) != 0 || h35k_cosim_load_program(cosim, program) < 0) {
    std::fprintf(stderr, "boot or load failed: %s\n", h35k_cosim_last_error(cosim));
    h35k_cosim_destroy(cosim);
    return 1;
  }
  const std::string lcd = h35k_cosim_lcd_text(cosim);
  std::printf("# program %d (%s) nrpn %d\n", program, lcd.substr(0, lcd.find('\n')).c_str(), nrpn);
  h35k_cosim_host_trace(cosim, trace);
  for (int value = from; step > 0 ? value <= to : value >= to; value += step) {
    h35k_cosim_clear_host_words(cosim);
    h35k_cosim_clear_mdac(cosim);
    bool ok = h35k_cosim_nrpn(cosim, nrpn, value) == 0 && h35k_cosim_settle(cosim, settle) >= 0;
    for (const auto &[n, val] : after)
      ok = ok && h35k_cosim_nrpn(cosim, n, val) == 0 && h35k_cosim_settle(cosim, settle) >= 0;
    if (!ok) {
      std::fprintf(stderr, "value %d: %s\n", value, h35k_cosim_last_error(cosim));
      h35k_cosim_destroy(cosim);
      return 1;
    }
    std::printf("%d", value);
    for (size_t i = 0; i < h35k_cosim_host_word_count(cosim); ++i) {
      int64_t frame;
      uint16_t index, word;
      h35k_cosim_host_word(cosim, i, &frame, &index, &word);
      std::printf(" %04X=%04X", index, word);
    }
    std::printf(" ;");
    for (size_t i = 0; i < h35k_cosim_mdac_count(cosim); ++i) {
      int64_t frame;
      int select;
      uint8_t code;
      h35k_cosim_mdac(cosim, i, &frame, &select, &code);
      std::printf(" %s=%02X", select >= 0 && select < 8 ? kMdacNames[select] : "?", code);
    }
    std::printf("\n");
  }
  h35k_cosim_destroy(cosim);
  return 0;
}
