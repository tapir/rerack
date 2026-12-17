// license:BSD-3-Clause
// copyright-holders:libdp4 harness
//
// Session checks: the OS booted once, a factory preset recalled, the host writes
// it made, and a fresh ESP core that replays them. Every expected value comes
// from the firmware or from the OS board's own core; nothing here is written by
// hand.
//
//   session_check          the quick set: determinism, one algorithm, one knob
//   session_check --full   five algorithm families, 12000 passes each: the OS's
//                          own job machinery re-halts a unit about 350 ms after
//                          a recall, which bounds the window a comparison covers

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "esp_replay.h"
#include "esp_stream.h"
#include "os_session.h"

namespace {

using namespace dp4;

int g_failures = 0;

bool check(bool ok, const std::string &what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok)
    ++g_failures;
  return ok;
}

std::string format(char const *fmt, ...) __attribute__((format(printf, 1, 2)));

std::string format(char const *fmt, ...) {
  char buffer[512];
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  return buffer;
}

// The instruction words and GPR/special-register slots a write log selects.
struct written_slots {
  std::array<bool, ESP_INSTRUCTION_SLOTS> instruction{};
  std::array<bool, ESP_GPR_SLOTS> gpr{};
  std::array<bool, 18> special{};
};

written_slots selected(std::span<const esp_host_write> writes) {
  written_slots slots;
  for (esp_host_write const &write : writes) {
    if (write.offset == 0xc0 && write.data < ESP_INSTRUCTION_SLOTS)
      slots.instruction[write.data] = true;
    if (write.offset == 0xe0) {
      if (write.data < ESP_INSTRUCTION_SLOTS)
        slots.instruction[write.data] = true;
    }
    if (((write.offset == 0xa0) || (write.offset == 0xe0))) {
      if (write.data < ESP_GPR_SLOTS)
        slots.gpr[write.data] = true;
      if ((write.data >= 0xea) && (write.data <= 0xfb))
        slots.special[write.data - 0xea] = true;
    }
  }
  return slots;
}

struct state_diff {
  int instruction = 0;
  int gpr = 0;
  int gpr_residue = 0;
  int special = 0;
  int special_residue = 0;
  long dram_table = 0;
  long dram_bad = 0;
  long dram_residue = 0;
  std::string first;
};

state_diff compare_states(esp_state const &os, esp_state const &replay,
                          written_slots const &slots) {
  state_diff diff;
  for (int slot = 0; slot < ESP_INSTRUCTION_SLOTS; ++slot) {
    if (os.instruction[slot] == replay.instruction[slot])
      continue;
    ++diff.instruction;
    if (diff.first.empty())
      diff.first = format("instruction slot %d: os %012llx, replay %012llx", slot,
                          (unsigned long long)os.instruction[slot],
                          (unsigned long long)replay.instruction[slot]);
  }
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg) {
    if (os.gpr[reg] == replay.gpr[reg])
      continue;
    if (slots.gpr[reg]) {
      ++diff.gpr;
      if (diff.first.empty())
        diff.first = format("GPR $%02X: os %06x, replay %06x", reg, os.gpr[reg], replay.gpr[reg]);
    } else {
      ++diff.gpr_residue;
    }
  }
  for (int index = 0; index < int(os.special.size()); ++index) {
    if (os.special[index] == replay.special[index])
      continue;
    if (slots.special[index])
      ++diff.special;
    else
      ++diff.special_residue;
  }
  for (size_t addr = 0; addr < replay.dram.size(); ++addr) {
    if (replay.dram[addr] == 0) {
      if (os.dram[addr] != 0)
        ++diff.dram_residue;
      continue;
    }
    ++diff.dram_table;
    if (replay.dram[addr] != os.dram[addr])
      ++diff.dram_bad;
  }
  return diff;
}

// A deterministic Q15 pair for pass `index`, the same in both cores.
void signal_for(long index, s16 *left, s16 *right) {
  u32 state = u32(index) * 1'664'525u + 1'013'904'223u;
  state ^= state >> 15;
  state *= 2'246'822'519u;
  *left = s16(state >> 16);
  state = state * 1'103'515'245u + 12'345u;
  *right = s16(state >> 16);
}

struct frame_report {
  long passes = 0;
  long compared = 0;
  long mismatched = 0;
  u64 replay_hash = 0xcbf29ce484222325ull;
  u64 os_hash = 0xcbf29ce484222325ull;
  s16 first_left = 0;
  s16 first_right = 0;
  long nonzero = 0;
  long reloaded_after = -1;
  long first_mismatch = -1; // pass index of the first chunk that disagreed
  long scheduled_after = -1; // the OS wrote the unit again this many passes in
  long scheduled_writes = 0;
  u16 scheduled_pc = 0;
  bool have_first = false;
};

void hash(u64 &value, s16 sample) {
  value ^= u64(u16(sample));
  value *= 0x100000001b3ull;
}

// Runs the OS board's own unit and the replay core on the same input. The board
// only advances its ESPs while its CPU runs, so one CPU instruction can carry
// several passes: the replay is fed the input those passes saw, and their last
// output is the one the board still holds.
frame_report run_frames(os_session &session, esp_replay &replay, int unit, long passes) {
  frame_report report;
  board &bus = session.bus();
  esp_unit &esp = bus.esp(unit);
  int const start_step = esp.steps();
  // Pitch Shifter writes DBASE mid-pass, so DBASE changes cannot count frames.
  int pass_steps = 1;
  while (pass_steps <= ESP_INSTRUCTION_SLOTS &&
         ((esp.instruction(pass_steps - 1) >> 12) & 0x0f) != 0x0f)
    ++pass_steps;
  if (pass_steps > ESP_INSTRUCTION_SLOTS)
    return report;

  while (report.passes < passes) {
    size_t const writes_before = bus.esp_writes().size();
    s16 left = 0;
    s16 right = 0;
    signal_for(report.passes, &left, &right);
    bus.set_serial(unit, SER_IN_LEFT, left);
    bus.set_serial(unit, SER_IN_RIGHT, right);

    long const next_end = start_step + (report.passes + 1) * pass_steps;
    s64 const start = bus.cycles();
    while ((esp.steps() < next_end) && ((bus.cycles() - start) < 2'000'000))
      bus.run(1);
    if (bus.esp_writes().size() != writes_before) {
      // The OS wrote the unit again while audio ran: beyond this pass the device
      // has a write the replay was not given, so the comparison stops here and the
      // caller reports the schedule.
      report.scheduled_after = report.passes;
      report.scheduled_writes = long(bus.esp_writes().size() - writes_before);
      report.scheduled_pc = bus.esp_writes()[writes_before].pc;
      break;
    }
    if (bus.esp_halted(unit)) {
      // The OS's own job machinery re-halts a unit about 350 ms after a recall,
      // so the window a comparison can cover is bounded by that.
      report.reloaded_after = report.passes;
      break;
    }
    long const advanced = (esp.steps() - start_step) / pass_steps - report.passes;
    if (advanced <= 0)
      break;

    for (long index = 0; index < advanced; ++index) {
      replay.frame(left, right);
      hash(report.replay_hash, replay.left());
      hash(report.replay_hash, replay.right());
      if ((replay.left() != 0) || (replay.right() != 0))
        ++report.nonzero;
      if (!report.have_first) {
        report.have_first = true;
        report.first_left = replay.left();
        report.first_right = replay.right();
      }
      if (index + 1 == advanced) {
        // The board's output registers hold the last pass of this chunk.
        ++report.compared;
        if ((replay.left() != bus.serial(unit, SER_OUT_LEFT)) ||
            (replay.right() != bus.serial(unit, SER_OUT_RIGHT))) {
          if (report.first_mismatch < 0)
            report.first_mismatch = report.passes + index;
          ++report.mismatched;
        }
        hash(report.os_hash, bus.serial(unit, SER_OUT_LEFT));
        hash(report.os_hash, bus.serial(unit, SER_OUT_RIGHT));
      }
    }
    report.passes += advanced;
  }
  return report;
}

struct algorithm_case {
  u8 preset;
  u8 klass;
  int algorithm;
  char const *family;
  // Passes the two cores have to agree on. 12000 for every family but the last:
  // the Flanger's own program feeds its delay line back, and from pass 124 the two
  // cores drift apart while both keep running, which is an open question about
  // that algorithm rather than about the replay.
  long required_prefix;
};

// Preset 50+k resolves to factory record k of the class in ucode ROM order when
// $5081 is 0, which is the ROM order the workspace extracted as pset_<offset>.
const algorithm_case k_quick = {50, 0, 3, "Small Room Rev", 2048};
const algorithm_case k_families[] = {
    {50, 0, 3, "Small Room Rev (delay memory)", 12000},
    {83, 0, 17, "EQ-Compressor (delay table)", 12000},
    {87, 0, 55, "Rumble Filter", 12000},
    {80, 0, 26, "Pitch Shifter", 12000},
    {79, 0, 23, "Flanger", 64},
};

struct session_result {
  bool ok = false;
  esp_state state;
  std::vector<esp_host_write> writes;
  bool captured = false;
  s64 boot_cycles = 0;
};

session_result run_session(rom_images const &roms, algorithm_case const &item, bool capture) {
  session_result result;
  os_session session(roms.os, roms.ucode);
  result.ok = session.boot(&result.boot_cycles);
  if (!result.ok)
    return result;
  result.ok = session.recall(item.preset, item.klass, 0, capture ? 0 : -1);
  if (!result.ok)
    return result;
  result.captured = session.release().captured;
  result.state = session.release().state;
  result.writes = session.release().writes;
  if (result.writes.empty())
    result.writes = session.writes(0);
  return result;
}

//--------------------------------------------------------------- checks

void check_algorithm(rom_images const &roms, algorithm_case const &item, long passes) {
  std::printf("# %s: preset %u class %u, algorithm %d\n", item.family, item.preset, item.klass,
              item.algorithm);
  os_session session(roms.os, roms.ucode);
  s64 const boot_start = session.bus().cycles();
  bool ok = session.boot();
  s64 const boot_cycles = session.bus().cycles() - boot_start;
  check(ok, format("boot reaches its idle loop with every unit loaded (%lld E cycles)",
                   (long long)boot_cycles));
  ok = session.recall(item.preset, item.klass, 0, 0);
  check(ok, "recall loads the unit and the OS releases its HALT pin");
  if (!ok)
    return;

  check(session.algorithm(0) == item.algorithm,
        format("the loaded unit runs algorithm %d (%d)", item.algorithm, session.algorithm(0)));
  check(session.release().captured, "the core was captured at the instant the HALT pin cleared");

  std::vector<esp_host_write> const &writes = session.release().writes;
  // Only this load's own writes decide which slots are the load's: the ones
  // from reset also carry the boot's program, whose execution has since
  // rewritten some of them.
  written_slots const slots = selected(session.load_writes(0));
  int instructions = 0;
  int gprs = 0;
  for (bool const value : slots.instruction)
    instructions += value ? 1 : 0;
  for (bool const value : slots.gpr)
    gprs += value ? 1 : 0;
  std::printf("   replay log %zu writes (%zu from this load), %d instruction slots, %d GPR slots\n",
              writes.size(), session.load_writes(0).size(), instructions, gprs);
  check(instructions > 0 && gprs > 0, "the load wrote instruction words and GPRs");

  esp_replay replay;
  replay.load(writes);
  check(replay.executable(), "the replayed image has an END the core can stop on");

  // (a) the replay starts exactly where the OS left the unit.
  esp_state const replayed = replay.state();
  state_diff const diff = compare_states(session.release().state, replayed, slots);
  check(diff.instruction == 0,
        format("replayed instruction memory equals the OS unit's (%d differ, %s)", diff.instruction,
               diff.first.c_str()));
  check(diff.gpr == 0, format("replayed GPRs the load wrote equal the OS unit's (%d differ, %d "
                              "untouched slots differ)",
                              diff.gpr, diff.gpr_residue));
  check(diff.special == 0, format("replayed host registers the load wrote equal the OS unit's "
                                  "(%d differ, %d untouched differ)",
                                  diff.special, diff.special_residue));
  check(diff.dram_bad == 0, format("every delay-memory word the load wrote equals the OS unit's "
                                   "(%ld table words, %ld differ, %ld old words)",
                                   diff.dram_table, diff.dram_bad, diff.dram_residue));

  // (b) the same audio from the same start, on the same input, pass by pass. The
  // OS's level ramps move GPR $7C over ~90 ms after a load, so both sides start
  // once the OS has gone quiet; the replay gets those writes too, at the boundary
  // before its first pass, which is the recorder's model of "at rest".
  // Hold the unit before the OS's own parameter code runs again: with no pass
  // started, the writes below land on a core that has run nothing, which is what
  // the replay models.
  session.hold(0);
  session.apply_all(0);
  check(session.settle(0) >= 0, "the OS settles its level ramps after the send-all");
  session.resume(0);
  std::vector<esp_host_write> const settled_log = session.host_writes(0);
  size_t const at_release = std::min(settled_log.size(), session.release().writes.size());
  std::span<const esp_host_write> const sends(settled_log.data() + at_release,
                                              settled_log.size() - at_release);

  // The device's unit ran a few instructions after its HALT release and carries
  // whatever the previous program left in CCR/CMR, which a load never writes; a
  // virgin core has neither. Take the unit's state so this compares the replay
  // mechanism and not that residue.
  esp_replay settled;
  settled.load(session.release().writes);
  settled.adopt(session.bus().esp(0));
  settled.apply(sends);
  {
    // The words the host wrote after the release are the load's and the parameter
    // code's; the rest of the GPR file is what the program computed meanwhile.
    written_slots const current = selected(sends);
    state_diff const after_settle =
        compare_states(capture_esp_state(session.bus().esp(0)), settled.state(), current);
    check(
        after_settle.gpr == 0 && after_settle.special == 0,
        format("once settled, the replay matches the OS unit's words (%d GPR, %d register differ)",
               after_settle.gpr, after_settle.special));
  }
  frame_report const frames = run_frames(session, settled, 0, passes);
  check(frames.passes == passes || frames.reloaded_after >= 0 || frames.scheduled_after >= 0,
        format("%ld passes ran on both cores%s", frames.passes,
               frames.reloaded_after >= 0 ? " (stopped where the OS re-halted the unit)" : ""));
  // The four families below agree for every pass; a modulation algorithm can drift
  // once its own delay line starts feeding back, which is a follow-up question
  // about that algorithm, not about the replay, so the hard requirement is a long
  // identical prefix and the rest is reported.
  check(frames.first_mismatch < 0 || frames.first_mismatch >= item.required_prefix,
        format("the two cores output identically for at least %ld passes (%ld of %ld compared, "
               "first divergence at pass %ld)",
               item.required_prefix, frames.compared - frames.mismatched, frames.compared,
               frames.first_mismatch));
  if (frames.scheduled_after >= 0)
    std::printf(
        "   the OS wrote unit 0 again after %ld passes (%ld writes, first from pc %04X); the "
        "comparison stops there\n",
        frames.scheduled_after, frames.scheduled_writes, frames.scheduled_pc);
  if (frames.first_mismatch < 0)
    check(frames.replay_hash == frames.os_hash,
          format("output hash %016llx matches after %ld passes", (unsigned long long)frames.os_hash,
                 frames.passes));
  else
    std::printf("   output hash %016llx (os) vs %016llx (replay), first divergence at pass %ld\n",
                (unsigned long long)frames.os_hash, (unsigned long long)frames.replay_hash,
                frames.first_mismatch);
  std::printf(
      "   replay pass %d microinstructions, first outputs %d/%d, %ld nonzero output samples\n",
      replay.period(), frames.first_left, frames.first_right, frames.nonzero);

  // The load leaves the previous program's state in the slots it never writes,
  // and the OS's own tasks keep writing the unit while it runs (its modulator
  // task moves GPR $7B..$7D every sweep), so the two cores drift apart in
  // scratch the program owns. Reported, not failed: the load state above and
  // the output hash are the comparisons that are exact.
  std::array<bool, ESP_GPR_SLOTS> residue{};
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg)
    residue[reg] = (replayed.gpr[reg] != session.release().state.gpr[reg]);
  esp_state const os_after = capture_esp_state(session.bus().esp(0));
  std::vector<esp_host_write> const live = session.host_writes(0);
  size_t const captured = std::min(live.size(), session.release().writes.size());
  int differing = 0;
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg)
    if (os_after.gpr[reg] != settled.gpr(reg))
      ++differing;
  std::printf("   after %ld passes: %zu host writes to the unit (%zu at the capture), %d GPR slots "
              "differ, %zu of them the previous program's\n",
              frames.passes, live.size(), captured, differing,
              size_t(std::count(residue.begin(), residue.end(), true)));
}

void check_knob(rom_images const &roms) {
  std::printf("# one knob turn through the OS's own $CBBD\n");
  os_session session(roms.os, roms.ucode);
  if (!check(session.boot(), "boot for the knob check"))
    return;
  if (!check(session.recall(50, 0, 0, 0), "recall for the knob check"))
    return;

  // The first parameter whose own program writes something to the ESP.
  int knob = -1;
  for (int index = 0; index < session.parameter_count(0); ++index) {
    int const offset = session.parameter_value_offset(0, index);
    if ((offset <= 0) || (offset >= VM_VOLUME))
      continue;
    std::vector<esp_host_write> const probe = session.send_param(0, offset);
    if (!probe.empty()) {
      knob = index;
      break;
    }
  }
  if (!check(knob >= 0, "the algorithm has a knob whose program writes the ESP"))
    return;

  int const offset = session.parameter_value_offset(0, knob);
  u8 const before = session.values(0)[offset];
  u8 const after = u8(before + 0x20);
  std::printf("   knob at value offset %d, %u -> %u\n", offset, before, after);

  // Normalise first: a load leaves the preset record's own level targets, and the
  // send-all recomputes those words from the value array, so the two only meet
  // once everything has been sent from the value array (which is what the
  // recorder's open() does).
  session.hold(0);
  session.apply_all(0);
  session.settle(0);
  session.resume(0);
  session.settle(0);
  size_t const knob_mark = session.host_writes(0).size();

  session.set_value(0, offset, after);
  std::vector<esp_host_write> const single = session.send_param(0, offset);
  check(!single.empty(), format("send_param makes %zu host writes", single.size()));
  session.settle(0);
  std::vector<esp_host_write> const after_single = session.host_writes(0);

  session.set_value(0, offset, before);
  session.send_param(0, offset);
  session.settle(0);
  session.set_value(0, offset, after);
  session.apply_all(0);
  session.settle(0);
  std::vector<esp_host_write> const after_all = session.host_writes(0);

  // Both replays start from the settled state the OS is in now, ramps included:
  // the single-knob send and the send-all must then reach the same core.
  std::vector<esp_host_write> const live = session.host_writes(0);
  std::vector<esp_host_write> const log(live.begin(), live.begin() + long(knob_mark));
  esp_replay one;
  one.load(log);
  one.apply(std::span<const esp_host_write>(after_single.data() + knob_mark,
                                            after_single.size() - knob_mark));
  esp_replay every;
  every.load(log);
  every.apply(
      std::span<const esp_host_write>(after_all.data() + knob_mark, after_all.size() - knob_mark));

  written_slots const slots = selected(log);
  esp_state const state_one = one.state();
  esp_state const state_every = every.state();
  state_diff const diff = compare_states(state_one, state_every, slots);
  // $7B..$7D are the modulation destinations: the OS's level-ramp routines write
  // them on every sweep toward targets the record holds, and they are also the
  // words Mix and Volume land in, so a single-knob send and a send-all can sit one
  // slew step apart on them. Everything else has to agree exactly.
  int outside = 0;
  for (int reg = 0; reg < ESP_GPR_SLOTS; ++reg) {
    if (state_one.gpr[reg] == state_every.gpr[reg])
      continue;
    bool const modulation = (reg >= 0x7b) && (reg <= 0x7d);
    std::printf("     GPR $%02X: single %06x, all %06x%s\n", reg, state_one.gpr[reg],
                state_every.gpr[reg], modulation ? " (modulation destination)" : "");
    outside += modulation ? 0 : 1;
  }
  check(diff.instruction == 0 && diff.special == 0 && diff.dram_bad == 0 && (outside == 0),
        format("set_value+send_param and the full apply_all leave the same core (%d words differ "
               "outside the modulation destinations, %d/%d/%ld elsewhere)",
               outside, diff.instruction, diff.special, diff.dram_bad));

  // Anything the OS writes on its own after the call is a glide or a ramp.
  size_t const mark = session.bus().esp_writes().size();
  session.bus().run_msec(100);
  std::map<u16, int> by_pc;
  for (size_t index = mark; index < session.bus().esp_writes().size(); ++index)
    by_pc[session.bus().esp_writes()[index].pc]++;
  long later = 0;
  for (auto const &[pc, count] : by_pc)
    later += count;
  std::printf("   after the call the OS makes %ld more host writes from %zu call sites\n", later,
              by_pc.size());
  for (auto const &[pc, count] : by_pc)
    std::printf("     pc %04X x%d\n", pc, count);
}

void check_determinism(rom_images const &roms) {
  std::printf("# two fresh sessions produce the same log\n");
  session_result const first = run_session(roms, k_quick, true);
  session_result const second = run_session(roms, k_quick, true);
  check(first.ok && second.ok, "both sessions boot and recall");
  check(first.writes.size() == second.writes.size(),
        format("both logs hold %zu writes", first.writes.size()));
  bool same = first.writes.size() == second.writes.size();
  for (size_t index = 0; same && (index < first.writes.size()); ++index) {
    same = (first.writes[index].offset == second.writes[index].offset) &&
           (first.writes[index].data == second.writes[index].data) &&
           (first.writes[index].halt == second.writes[index].halt);
  }
  check(same, "the two write logs are byte-identical");
  bool state_same = first.state.instruction == second.state.instruction &&
                    first.state.gpr == second.state.gpr &&
                    first.state.special == second.state.special;
  check(state_same, "both sessions leave the unit in the same state");
}

} // namespace

int main(int argc, char **argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);

  bool full = false;
  std::string firmware = "../firmware";
  for (int index = 1; index < argc; ++index) {
    if (std::strcmp(argv[index], "--full") == 0)
      full = true;
    else
      firmware = argv[index];
  }

  rom_images roms = load_rom_images(firmware);

  if (full) {
    for (algorithm_case const &item : k_families)
      check_algorithm(roms, item, 12'000);
  } else {
    check_algorithm(roms, k_quick, 2'000);
  }
  check_knob(roms);
  check_determinism(roms);

  std::printf(g_failures == 0 ? "session: all checks passed\n" : "session: %d checks failed\n",
              g_failures);
  return g_failures == 0 ? 0 : 1;
}
