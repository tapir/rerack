// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// The lifted ES5510 programs against the extracted core: every case esp2c.py
// generated (the canonical images, the program the OS actually loads, and two
// random families) runs in the core and in its own C function, from the same
// state, and the two must agree after every pass. The case's own state and pass
// counts say how hard each family runs.
//
// The core is also driven the way the recorder drives it: one instruction at a
// time, until the unit reports a completed pass. That report is the frame
// boundary of every recorded fixture, so it must land on the image's END.

#include <cstdint>
#include <cstdio>
#include <cstring>

// MAME headers expect the framework header first; the extracted core is kept as
// it is upstream and relies on that order.
#include "emu.h"

#include "dp4_esp_core.h"
#include "es5510.h"
#include "esp_replay.h"
#include "lift_cases.h"

namespace {

constexpr uint32_t kDelayWords = 1u << 16;
constexpr uint32_t kMaxSlots = 160;
constexpr uint8_t kRegMemsiz = 244;
constexpr uint8_t kRegDlength = 245;
constexpr uint8_t kRegAbase = 246;
constexpr uint8_t kRegBbase = 247;
constexpr uint8_t kRegDbase = 248;
constexpr uint8_t kRegSigreg = 249;
constexpr uint8_t kRegCcr = 250;
constexpr uint8_t kRegCmr = 251;
constexpr uint8_t kRegMach = 243;

// MEMSIZ keeps the delay address LSB at bit 8 or above, which is what bounds
// every address below the caller's 1<<16-word line; the first entry is what the
// DP/4 firmware writes.
// shortcut: no case writes MEMSIZ, so its write path is covered only by review;
// add one once the generated code can address the core's whole 1 MiB line.
constexpr uint32_t kMemsizValues[] = {0x0000ff, 0x0001ff, 0x0003ff, 0x0007ff,
                                      0x000fff, 0x001fff, 0x00ffff};

constexpr int kMaxReported = 16;

int failures = 0;
int reports = 0;

// xorshift64*, so the seeding does not depend on the C++ library.
class rng {
public:
  explicit rng(uint64_t seed) : state_(seed | 1u) {}

  uint32_t next() {
    state_ ^= state_ >> 12;
    state_ ^= state_ << 25;
    state_ ^= state_ >> 27;
    return uint32_t((state_ * 0x2545f4914f6cdd1dULL) >> 32);
  }

  uint32_t word24() { return next() & 0x00ffffffu; }
  uint16_t bits16() { return uint16_t(next() & 0xffffu); }

private:
  uint64_t state_;
};

int16_t as_i16(uint16_t bits) {
  return bits < 0x8000u ? int16_t(bits) : int16_t(int32_t(bits) - 0x10000);
}

void report(const dp4_lift_case &test, int state, int pass, const char *what, long value,
            long expected) {
  ++failures;
  if (reports >= kMaxReported)
    return;
  ++reports;
  std::printf("FAIL %-28s state %3d pass %2d: %s is %ld, the core has %ld\n", test.name, state,
              pass, what, value, expected);
}

struct rig {
  machine_config config{};
  address_space bus{};
  es5510_device device;

  explicit rig(const dp4_lift_case &test) : device(config, "esp0", nullptr, 10000000) {
    device.start_device();
    // The core never initialises mac_overflow -- neither its constructor nor
    // device_reset() touches it -- so a read of MACL or MACH before the first
    // multiplier write-back returns whatever that byte held. Writing MACH puts
    // the accumulator in the rest state the lift starts from.
    device.write_reg(kRegMach, 0);
    for (uint32_t slot = 0; slot < test.slots; ++slot)
      device._instr(slot) = test.words[slot];
  }
};

// One state's random data path, applied to the core and to the lifted state. The
// pipeline, the accumulator and the delay line are left as the previous state
// left them, in both.
void seed(rig &core, dp4_esp_state &state, rng &random, const dp4_lift_case &test) {
  uint32_t const memsiz =
      kMemsizValues[random.next() % (sizeof kMemsizValues / sizeof kMemsizValues[0])];
  dp4_esp_memsiz const decoded = dp4_esp_memsiz_decode(memsiz);
  uint32_t const units = decoded.mask / decoded.increment;
  auto const aligned = [&] { return uint32_t(random.next() % (units + 1u)) * decoded.increment; };
  uint32_t const dlength = aligned();
  uint32_t const values[] = {aligned(), aligned(), aligned()};  // ABASE, BBASE, DBASE

  core.device.write_reg(kRegMemsiz, memsiz);
  core.device.write_reg(kRegDlength, dlength);
  core.device.write_reg(kRegAbase, values[0]);
  core.device.write_reg(kRegBbase, values[1]);
  core.device.write_reg(kRegDbase, values[2]);
  uint32_t const sigreg = random.word24();
  core.device.write_reg(kRegSigreg, sigreg);
  uint8_t const ccr = uint8_t(random.next() & 0xf8u);
  uint8_t const cmr = uint8_t(random.next() & 0xfcu);
  core.device.write_reg(kRegCcr, uint32_t(ccr) << 16);
  core.device.write_reg(kRegCmr, uint32_t(cmr) << 16);

  for (uint8_t reg = 0; reg < 0xc0; ++reg) {
    // A case that dumped the registers the loaded program starts from seeds those
    // instead, so the state is one a kernel really begins from.
    uint32_t const value =
        (test.gpr_seed != nullptr) ? uint32_t(test.gpr_seed[reg]) & 0x00ffffffu : random.word24();
    core.device.write_reg(reg, value);
    state.gpr[reg] = dp4_esp_sext24(value);
  }
  state.memsiz = memsiz;
  state.dlength = dlength;
  state.abase = values[0];
  state.bbase = values[1];
  state.dbase = values[2];
  state.sigreg = sigreg;
  state.ccr = ccr;
  state.cmr = cmr;
}

// The serial words are the frame's input and the program's output, so both sides
// get the same sample before a pass and are compared after it.
void feed(rig &core, dp4_esp_state &state, rng &random) {
  int16_t samples[8];
  for (int at = 0; at < 8; ++at)
    samples[at] = as_i16(random.bits16());
  for (int at = 0; at < 8; ++at)
    core.device.ser_w(at, samples[at]);
  state.ser0l = samples[0];
  state.ser0r = samples[1];
  state.ser1l = samples[2];
  state.ser1r = samples[3];
  state.ser2l = samples[4];
  state.ser2r = samples[5];
  state.ser3l = samples[6];
  state.ser3r = samples[7];
}

void compare(rig &core, const dp4_esp_state &state, const int16_t *delay, const dp4_lift_case &test,
             int at, int pass) {
  char what[32];
  for (uint8_t reg = 0; reg < 0xc0; ++reg) {
    long const got = long(uint32_t(state.gpr[reg]) & 0x00ffffffu);
    long const want = core.device.read_reg(reg);
    if (got != want) {
      std::snprintf(what, sizeof what, "r%02x", reg);
      report(test, at, pass, what, got, want);
      return;
    }
  }

  int16_t const serial[8] = {state.ser0l, state.ser0r, state.ser1l, state.ser1r,
                             state.ser2l, state.ser2r, state.ser3l, state.ser3r};
  for (int reg = 0; reg < 8; ++reg) {
    if (serial[reg] != core.device.ser_r(reg)) {
      std::snprintf(what, sizeof what, "SER%d%c", reg / 2, (reg % 2) == 0 ? 'L' : 'R');
      report(test, at, pass, what, serial[reg], core.device.ser_r(reg));
      return;
    }
  }

  int32_t const words[] = {dp4_esp_read_macl(&state), dp4_esp_read_mach(&state),
                           int32_t(state.dlength),    int32_t(state.abase),
                           int32_t(state.bbase),      int32_t(state.dbase),
                           int32_t(state.sigreg)};
  uint8_t const numbers[] = {242, 243, kRegDlength, kRegAbase, kRegBbase, kRegDbase, kRegSigreg};
  const char *const names[] = {"MACL", "MACH", "DLENGTH", "ABASE", "BBASE", "DBASE", "SIGREG"};
  for (size_t reg = 0; reg < sizeof numbers / sizeof numbers[0]; ++reg) {
    int32_t const want = core.device.read_reg(numbers[reg]);
    if (words[reg] != want) {
      report(test, at, pass, names[reg], words[reg], want);
      return;
    }
  }

  // DIL, CCR and CMR are narrower than a word and their register read widens
  // them, so the register read is what to compare against.
  auto const widened = [&](uint8_t reg, int shift, uint32_t mask) {
    return (uint32_t(core.device.read_reg(reg)) >> shift) & mask;
  };
  struct {
    const char *name;
    uint32_t got;
    uint32_t want;
  } const narrow[] = {
      {"DIL", uint16_t(state.dil), widened(kRegMemsiz, 8, 0xffffu)},
      {"CCR", state.ccr, widened(kRegCcr, 16, 0xffu)},
      {"CMR", state.cmr, widened(kRegCmr, 16, 0xffu)},
  };
  for (auto const &item : narrow) {
    if (item.got != item.want) {
      report(test, at, pass, item.name, item.got, item.want);
      return;
    }
  }

  int16_t const *ram = &core.device._dram(0);
  if (std::memcmp(ram, delay, kDelayWords * sizeof(int16_t)) != 0) {
    for (uint32_t word = 0; word < kDelayWords; ++word) {
      if (ram[word] == delay[word])
        continue;
      std::snprintf(what, sizeof what, "delay line word %04x", word);
      report(test, at, pass, what, delay[word], ram[word]);
      return;
    }
  }
}

// A device construction allocates and clears the core's whole 1 MiB delay memory,
// so one device serves every state of a case: the first state starts from the
// core's own power-on pipeline and an empty delay line, and each later state
// reseeds the data path on top of the pipeline and the delay line the state
// before it left, which the pass before it proved the lift reproduces exactly.
int run_case(const dp4_lift_case &test, int states, int passes, uint64_t seed_base) {
  static int16_t delay[kDelayWords];
  std::memset(delay, 0, sizeof delay);
  dp4_esp_state state{};
  rig core(test);
  int checked = 0;

  for (int at = 0; at < states; ++at) {
    rng random(seed_base + uint64_t(at) * 0x9e3779b97f4a7c15ULL);
    seed(core, state, random, test);
    feed(core, state, random);

    for (int pass = 0; pass < passes; ++pass) {
      if (pass != 0)
        feed(core, state, random);
      core.device.step(int(test.slots));
      test.pass(&state, delay);
      compare(core, state, delay, test, at, pass);
      ++checked;
    }
  }
  return checked;
}

// The recorder runs a frame by stepping one unit until the unit reports a
// completed pass, and that report is the frame boundary every fixture is cut at.
// The unit reports a pass when DBASE moves, which the END does -- but so does a
// program that writes DBASE itself: the frame then ends mid-pass, before the
// program's output slots, and the fixture disagrees with the lift from frame 1.
// Run a frame the recorder's way and require it to stop on the image's own END.
// Only the two families a recorder runs are worth this; a random program is never
// recorded.
int check_frame(const dp4_lift_case &test) {
  if ((std::strcmp(test.family, "real") != 0) && (std::strcmp(test.family, "rest") != 0))
    return 0;

  dp4::esp_replay replay;
  es5510_device &device = replay.device();
  // The loader's own idle state, so the END's DBASE step always moves.
  device.write_reg(kRegMemsiz, 0x0000ff);
  device.write_reg(kRegDlength, 0x000005ff);
  device.write_reg(kRegAbase, 0x0000060f);
  device.write_reg(kRegBbase, 0x0040020f);
  device.write_reg(kRegDbase, 0);
  for (uint8_t reg = 0; reg < 0xc0; ++reg) {
    // Non-zero, so a program staging DBASE from a register really moves it.
    uint32_t const value = (test.gpr_seed != nullptr) ? uint32_t(test.gpr_seed[reg]) & 0x00ffffffu
                                                      : 0x010001u * (uint32_t(reg) + 1u);
    device.write_reg(reg, value);
  }
  for (uint32_t slot = 0; slot < test.slots; ++slot)
    device._instr(int(slot)) = test.words[slot];

  // The halt-enable write with the pin high, then the pin released: the chip's own
  // restart, which runs no instruction (esp_replay::adopt).
  replay.unit().write(0x1f, 0x7e, true);
  replay.unit().set_halt(false);
  if (replay.unit().halted())
    replay.unit().step();

  int const steps = replay.unit().steps();
  replay.frame(0, 0);
  int const frame = replay.unit().steps() - steps;
  if (frame != int(test.slots)) {
    std::printf("FAIL %-28s the recorder's frame is %d instructions of %u\n", test.name, frame,
                test.slots);
    ++failures;
    return 1;
  }
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  // An optional argument narrows the run to the cases whose name contains it.
  const char *filter = argc > 1 ? argv[1] : "";
  std::printf("ES5510 lift check: %zu cases\n", dp4_lift_case_count);
  int passes = 0;
  for (size_t at = 0; at < dp4_lift_case_count; ++at) {
    dp4_lift_case const &test = dp4_lift_cases[at];
    if (*filter != '\0' && std::strstr(test.name, filter) == nullptr)
      continue;
    if (test.slots == 0u || test.slots > kMaxSlots) {
      std::printf("FAIL %s: %u slots is not a pass\n", test.name, test.slots);
      ++failures;
      continue;
    }
    if (check_frame(test) != 0)
      continue;
    uint64_t const seed_base = 0x5eed0000u + uint64_t(at) * 0x10001u;
    passes += run_case(test, int(test.states), int(test.passes), seed_base);
  }

  if (failures != 0) {
    std::printf("%d difference(s) in %d passes\n", failures, passes);
    return 1;
  }
  std::printf("all %zu cases agree with the core over %d passes\n", dp4_lift_case_count, passes);
  return 0;
}
